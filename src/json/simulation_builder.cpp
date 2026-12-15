/**
 * @file simulation_builder.cpp
 * @brief Implementation of JSON simulation orchestration (SimulationBuilder).
 */
#include "simulation_builder.h"

#include "computation_runner.h"
#include "json_validator.h"
#include "json_parameters.h"
#include "named_blocks.h"

#include "network/Bus.h"
#include "Elements/Impedance/Impedance.h"

#include <cmath>
#include <iostream>
#include <sstream>
#include <vector>

#include <set>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


void SimulationBuilder::buildFromJSON(const JSON& sim, Network& network) {
	JsonValidator::validateRoot(sim);
	simulationConfig_ = sim["simulation"];

	JsonParameterTable rootParams;
	if (sim.contains("parameters")) {
		rootParams.mergeFromObject(sim.at("parameters"), "parameters");
	}

	buildBusesFromJSON(sim, network);

	// Rated angular frequency omega_0 of every MMC (its "converter" block): part of the network-frequency
	// inference below (the MMC has no dq-injection hook; the plants, machines and 2LC have).
	std::vector<std::pair<std::string, double>> mmcOmega;
	unsigned int i = 0;
	for (const auto& comp : sim["components"]) {
		if (comp.value("enabled", true) == false) {
			++i;
			continue;
		}

		JsonParameterTable compParams = rootParams;
		if (comp.contains("local_parameters")) {
			compParams.mergeFromObject(
				comp.at("local_parameters"),
				("local_parameters of component '" + comp.at("id").get<std::string>() + "'").c_str());
		}

		auto elem = ComponentBuilder::buildFromJSON(comp, i, compParams);
		if (network.getElements().count(comp["id"].get<std::string>()))   // JsonValidator rejects it already
			throw std::invalid_argument("ERROR: duplicate component id '" + comp["id"].get<std::string>() + "'.\n");
		network.addElement(comp["id"].get<std::string>(), std::move(elem));
		if (comp.value("type", std::string()) == "mmc") {
			const std::vector<double> cv = named_blocks::groupVector(comp, "mmc", "converter", compParams);
			if (!cv.empty() && cv[0] > 0.0) mmcOmega.emplace_back(comp["id"].get<std::string>(), cv[0]);   // omega_0
		}
		++i;
	}

	connectElementsToBuses(sim, network);

	// Network frequency omega_0 (simulation.omega, else the rated frequency the plants, machines, 2LC and MMC
	// agree on, else 50 Hz). Devices with different rated frequencies are reported; without simulation.omega the
	// network-wide frequency-domain studies then fail (ComputationRunner), since no single omega_0 fits them all.
	ratedFrequencyConflict_.clear();
	{
		constexpr double kPi = 3.14159265358979323846;
		std::vector<std::pair<std::string, double>> rated;
		for (const auto& [name, elem] : network.getElements())
			if (elem && elem->hasDqInjection() && elem->dqInjectionOmega() > 0.0)
				rated.emplace_back(name, elem->dqInjectionOmega());
		rated.insert(rated.end(), mmcOmega.begin(), mmcOmega.end());
		const bool given = simulationConfig_.contains("omega") && simulationConfig_.at("omega").is_number();
		std::vector<std::string> mismatches;
		for (const auto& [name, w] : rated) {
			const double wRef = given ? simulationConfig_.at("omega").get<double>() : rated.front().second;
			if (std::abs(w - wRef) <= 1e-6 * wRef) continue;
			std::ostringstream os;
			if (given)
				os << "'" << name << "' is rated " << w / (2.0 * kPi) << " Hz, the network (simulation.omega) "
				   << wRef / (2.0 * kPi) << " Hz";
			else
				os << "plants with different rated frequencies (" << wRef / (2.0 * kPi) << " Hz at '"
				   << rated.front().first << "' and " << w / (2.0 * kPi) << " Hz at '" << name << "')";
			mismatches.push_back(os.str());
		}
		if (!given && mismatches.empty() && !mmcOmega.empty()
			&& std::abs(2.0 * kPi * networkFrequencyHz(network, simulationConfig_) - rated.front().second) > 1e-6 * rated.front().second) {
			// MMC only, all agreeing: their rated frequency is the network frequency (also for the runner's defaults)
			simulationConfig_["omega"] = rated.front().second;
			std::cout << "[NOTE] network frequency " << rated.front().second / (2.0 * kPi) << " Hz from the MMC rated "
			          << "frequency (omega_0 of '" << mmcOmega.front().first << "').\n";
		}
		if (!given && !mismatches.empty()) {
			// no single rated frequency: 50 Hz for the whole network, also when the plants alone would agree
			simulationConfig_["omega"] = 2.0 * kPi * 50.0;
			ratedFrequencyConflict_ = mismatches.front();
		}
		for (const auto& m : mismatches)
			std::cerr << "[WARN] [SimulationBuilder] " << m
			          << (given ? ".\n" : ": the network frequency is set to 50 Hz; set simulation \"omega\" to choose it.\n");
	}
	const double w0 = 2.0 * 3.14159265358979323846 * networkFrequencyHz(network, simulationConfig_);

	if (simulationConfig_.contains("line_charging"))
		throw std::invalid_argument("simulation 'line_charging' is not an option: a branch with line charging is a pi_line, "
			"which the OPF and the dynamic studies both see.");

	// omega_0 of every element: the dq transformation Y(w -/+ omega_0) and, for
	// a numeric impedance R + jX, L = X/omega_0 (or C). A 60 Hz network is transformed and built at 60 Hz.
	for (const auto& [name, elem] : network.getElements()) {
		if (!elem) continue;
		elem->setNominalAngularFrequency(w0);
		if (auto* z = dynamic_cast<Impedance*>(elem))
			z->setNominalFrequency(w0 / (2.0 * 3.14159265358979323846));
	}

	// Notes on voltage levels that the per-unit OPF cannot see but the dynamic model can.
	{
		const double kvNom = simulationConfig_.value("nominal_voltage", 0.0);
		for (const auto& comp : sim["components"]) {
			if (comp.value("enabled", true) == false || !comp.contains("type") || !comp.contains("id")) continue;
			const std::string type = comp["type"].get<std::string>();
			const std::string id = comp["id"].get<std::string>();
			if (type == "ac_source" && kvNom > 0.0 && comp.contains("voltage") && comp["voltage"].is_number()
				&& comp.value("pins", 3) == 3) {
				// "voltage" is the peak phase value; a value equal to the nominal line-to-line RMS voltage is 22 % high
				const double v = comp["voltage"].get<double>();
				if (std::abs(v / (kvNom * 1e3) - 1.0) < 0.03)
					std::cout << "[NOTE] ac_source '" << id << "': voltage " << v << " V is the peak phase value; a "
					          << kvNom << " kV (line-to-line RMS) grid has " << kvNom * 1e3 * std::sqrt(2.0 / 3.0)
					          << " V. As given the source is at " << v / (kvNom * 1e3 * std::sqrt(2.0 / 3.0)) << " p.u.\n";
			}
			if (type == "mmc" && comp.contains("converter") && comp["converter"].is_object()
				&& comp["converter"].contains("V_ac") && comp["converter"]["V_ac"].is_number()
				&& comp["converter"].contains("V_dc") && comp["converter"]["V_dc"].is_number()) {
				// arm voltage headroom: peak phase voltage up to Vdc/2 (Vdc/sqrt(3) with third-harmonic injection)
				const double vac = comp["converter"]["V_ac"].get<double>();
				const double vdc = comp["converter"]["V_dc"].get<double>();
				if (vdc > 0.0 && vac > vdc / std::sqrt(3.0))
					std::cout << "[NOTE] mmc '" << id << "': AC voltage " << vac << " V (peak phase) is above Vdc/sqrt(3) = "
					          << vdc / std::sqrt(3.0) << " V; a real converter cannot modulate it (the averaged model has no limit).\n";
			}
		}
	}
}


void SimulationBuilder::validateJSON(const JSON& j) const {
	JsonValidator::validateRoot(j);
}


void SimulationBuilder::buildBusesFromJSON(const JSON& sim, Network& network) const {
	for (const auto& busJson : sim["buses"]) {
		if (busJson.value("enabled", true) == false) {
			continue;
		}

		const std::string id = busJson["id"];
		const int pinCount = busJson["pins"];
		const std::string location = busJson.value("location", "AC1");

		auto bus = std::make_unique<Bus>(id, location, pinCount);
		// OPF bus data (Vmax, Vmin, baseKV, ...) override the defaults of the OPF bus row.
		if (busJson.contains("opf_info") && busJson["opf_info"].is_object()) {
			std::map<std::string, double> info;
			for (auto it = busJson["opf_info"].begin(); it != busJson["opf_info"].end(); ++it)
				if (it.value().is_number()) info[it.key()] = it.value().get<double>();
			bus->setOPFInfo(info);
		}
		network.addBus(id, std::move(bus));
	}
}


void SimulationBuilder::connectComponent(const JSON& comp, Element* elem, Network& network) {
	auto connectOne = [&](const JSON& conn) {
		if (!conn.contains("bus_id") || !conn["bus_id"].is_string()) {
			throw std::invalid_argument(
				"ERROR: connection for component '" + comp["id"].get<std::string>() + "' missing 'bus_id'.\n");
		}

		const std::string busId = conn["bus_id"];
		const int terminal = conn.value("terminal", 1);

		const auto& buses = network.getBuses();
		auto busIt = buses.find(busId);
		if (busIt == buses.end()) {
			throw std::invalid_argument("ERROR: bus '" + busId + "' not found for component '" +
				comp["id"].get<std::string>() + "'.\n");
		}

		network.connectElementToBus(elem, terminal, busIt->second);
	};

	if (comp.contains("connected_buses") && comp["connected_buses"].is_array()) {
		for (const auto& conn : comp["connected_buses"]) {
			connectOne(conn);
		}
	}
	else if (comp.contains("connected_bus") && comp["connected_bus"].is_object()) {
		connectOne(comp["connected_bus"]);
	}
}


void SimulationBuilder::connectElementsToBuses(const JSON& sim, Network& network) const {
	for (const auto& comp : sim["components"]) {
		if (comp.value("enabled", true) == false) {
			continue;
		}

		const std::string id = comp["id"];
		auto elemIt = network.getElements().find(id);
		if (elemIt == network.getElements().end()) {
			throw std::runtime_error("ERROR: component '" + id + "' was not added to the network.\n");
		}

		connectComponent(comp, elemIt->second, network);
	}
}


FrequencyRange SimulationBuilder::parseFrequencyRange(const JSON& rangeJson) {
	FrequencyRange range;
	range.start = rangeJson.value("start", range.start);
	range.end = rangeJson.value("end", range.end);

	if (rangeJson.contains("step") && rangeJson["step"].is_number()) {
		const double step = rangeJson["step"].get<double>();
		if (step > 0.0 && range.end >= range.start) {
			range.points = static_cast<int>((range.end - range.start) / step) + 1;
		}
	}
	else if (rangeJson.contains("points") && rangeJson["points"].is_number_integer()) {
		range.points = rangeJson["points"].get<int>();
	}

	range.points = std::max(range.points, 2);
	return range;
}


void SimulationBuilder::runComputations(
	const JSON& sim,
	Network& network,
	const bool plottingEnabled) const
{
	(void)runComputationsWithStatus(sim, network, plottingEnabled);
}


int SimulationBuilder::runComputationsWithStatus(
	const JSON& sim,
	Network& network,
	const bool plottingEnabled) const
{
	ComputationRunner runner(plottingEnabled);
	runner.setRatedFrequencyConflict(ratedFrequencyConflict_);
	return runner.runAll(sim, network, simulationConfig_);
}

// Disagreeing rated frequencies give 50 Hz here; buildFromJSON reports them ([WARN]) and then sets simulation
// omega itself, so this branch is not reached silently for a JSON-built network.
double SimulationBuilder::networkFrequencyHz(const Network& network, const JSON& simCfg) {
	constexpr double kPi = 3.14159265358979323846;
	if (simCfg.contains("omega") && simCfg.at("omega").is_number()) return simCfg.at("omega").get<double>() / (2.0 * kPi);
	double w = 0.0;
	for (const auto& [name, elem] : network.getElements()) {
		if (!elem || !elem->hasDqInjection()) continue;
		const double wp = elem->dqInjectionOmega();
		if (wp <= 0.0) continue;
		if (w == 0.0) w = wp;
		else if (std::abs(wp - w) > 1e-6 * w) return 50.0;
	}
	return w > 0.0 ? w / (2.0 * kPi) : 50.0;
}
