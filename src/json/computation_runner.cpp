/**
 * @file computation_runner.cpp
 * @brief Extensible JSON computation dispatch (OPF, DQsym, …).
 */
#include "computation_runner.h"

#include "analysis_computations.h"
#include "core/Output_paths.h"

#include "Elements/Element.h"
#include "Elements/Load/Load.h"
#include "Elements/Load/Load_PQ.h"
#include "Elements/Source/AC_source.h"
#include "Elements/Machine/Generator.h"
#include "Elements/Source/DC_source.h"
#include "Elements/Transmission_Line/Cable.h"
#include "Elements/Converter/Converter.h"
#include "Elements/Converter/MMC.h"
#include "Solver/State_Space_Model/State_Space_Model.h"
#include "Solver/DQsym/DQsym.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"
#include "Solver/Stability_Estimate/Stability_scan.h"
#include "json_overrides.h"
#include "Solver/OPF/Powerflow.h"
#include "Solver/State_Space_Model/State_Space_Model.h"

#include <cctype>
#include <tuple>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cmath>
#include <sstream>
#include <iomanip>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace {

bool jsonPlotRequested(const JSON& calc, const bool plottingEnabled) {
	return plottingEnabled && calc.value("plot", false);
}

bool jsonPlotResultRequested(const JSON& calc, const bool plottingEnabled) {
	return plottingEnabled && calc.value("plot_result", false);
}

std::string lowerCopy(std::string value) {
	std::transform(value.begin(), value.end(), value.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return value;
}

FrequencyRange parseFrequencyRangeLocal(const JSON& rangeJson) {
	FrequencyRange range;
	range.start = rangeJson.value("start", range.start);
	range.end = rangeJson.value("end", range.end);
	// the sweeps are logarithmic: start > 0 (start = 0 gave NaN frequencies), end > start
	if (!rangeJson.contains("frequencies") && !(range.start > 0.0 && range.end > range.start))
		throw std::invalid_argument("frequency_range needs 0 < start < end (logarithmic grid), got start "
			+ std::to_string(range.start) + ", end " + std::to_string(range.end) + ".");
	// "step" only sets the number of points, (end - start) / step + 1, of the logarithmic grid
	if (rangeJson.contains("step") && rangeJson.at("step").is_number()) {
		const double step = rangeJson.at("step").get<double>();
		if (step > 0.0 && range.end >= range.start) {
			range.points = static_cast<int>((range.end - range.start) / step) + 1;
		}
	}
	else if (rangeJson.contains("points") && rangeJson.at("points").is_number_integer()) {
		range.points = rangeJson.at("points").get<int>();
	}
	range.points = std::max(range.points, 2);
	return range;
}

bool networkHasAcDcOpf(const Network& network) {
	bool hasMmc = false;
	bool hasAcSource = false;
	bool hasDc = false;
	for (const auto& entry : network.getElements()) {
		Element* elem = entry.second;
		if (!elem) {
			continue;
		}
		if (dynamic_cast<Converter*>(elem)) {   // MMC or 2LC
			hasMmc = true;
		}
		if (dynamic_cast<AC_source*>(elem)) {
			hasAcSource = true;
		}
		if (dynamic_cast<Cable*>(elem)) {
			hasDc = true;
		}
	}
	for (const auto& entry : network.getBuses()) {
		Bus* bus = entry.second;
		if (bus && bus->getPinNumber() == 2) {
			hasDc = true;
		}
	}
	return hasMmc && hasAcSource && hasDc;
}

void linearizeConverters(Network& network, const char* tag) {
	{
		std::ofstream hdr(harmony_output::file("harmony_linearization_op.csv"), std::ios::trunc);
		hdr << "id,Pac_MW,Qac_MVAR,Pdc_MW,Vac_pu,theta_deg,Vdc_kV,Vgd_kV,Vgq_kV,"
			"Id_A,Iq_A,iSz_A,Pac_ss_MW,Qac_ss_MW,Pdc_ss_MW\n";
	}
	std::vector<std::string> failed;
	for (const auto& [id, elem] : network.getElements()) {
		try {
			if (auto* dev = dynamic_cast<DynamicDevice*>(elem)) {
				dev->solveEquilibrium();
				dev->computeABCD();
				if (auto* conv = dynamic_cast<Converter*>(elem)) conv->dumpLinearizationOp(id);
			}
		}
		catch (const std::exception& ex) {
			std::cerr << "[" << tag << "] '" << id << "' linearisation failed: "
				<< ex.what() << "\n";
			failed.push_back(id);
		}
	}
	analysis_computations::throwIfLinearisationFailed(failed, tag);
}

void runYMatrix(const JSON& calc, Network& network, const JSON& defaultRange, const bool plottingEnabled) {
	const JSON rangeJson = calc.value("frequency_range", defaultRange);
	const FrequencyRange range = parseFrequencyRangeLocal(rangeJson);
	if (calc.contains("component_id") && (!calc.at("component_id").is_string()
		|| !network.getElements().count(calc.at("component_id").get<std::string>())))
		throw std::invalid_argument("y_matrix: component_id " + calc.at("component_id").dump() + " is not a component of the network.");
	std::vector<std::string> failed;
	for (const auto& [id, elem] : network.getElements()) {
		if (calc.contains("component_id") && calc.at("component_id") != id) {
			continue;
		}
		// State-space plants need an equilibrium before Y(s) = C(sI-A)^{-1}B+D.
		try {
			if (auto* dev = dynamic_cast<DynamicDevice*>(elem)) {
				dev->solveEquilibrium();
				dev->computeABCD();
			}
		}
		catch (const std::exception& ex) {
			std::cerr << "[y_matrix] '" << id << "' linearisation failed: "
				<< ex.what() << "\n";
			failed.push_back(id);
			continue;
		}
		// y_matrix writes an element in its own frame (a passive: its abc / pin admittance, a DC element unreduced),
		// whatever ran before: an earlier study's add_areas sets the element's dq (Park) flag, which turned the same
		// request into a dq file. The flag is restored afterwards (the areas' studies need it).
		struct OwnFrame {
			Element* e; bool saved;
			explicit OwnFrame(Element* el) : e(el), saved(el->getTransformation()) { e->setTransformation(false); }
			~OwnFrame() { e->setTransformation(saved); }
		} ownFrame(elem);
		if (rangeJson.contains("frequencies") && rangeJson.at("frequencies").is_array()) {
			std::vector<double> frequencies;
			frequencies.reserve(rangeJson.at("frequencies").size());
			for (const auto& item : rangeJson.at("frequencies"))
				frequencies.push_back(item.get<double>());
			std::cout << "Computing Y-matrix for '" << id << "' ("
				<< frequencies.size() << " listed frequencies)\n";
			elem->writeFile(frequencies);
		}
		else {
			std::cout << "Computing Y-matrix for '" << id << "' ("
				<< range.start << "-" << range.end << " Hz, "
				<< range.points << " points)\n";
			elem->writeFile(range.start, range.end, range.points);
		}
		if (jsonPlotRequested(calc, plottingEnabled)) {
			elem->plotYParameters(range.start, range.end, range.points);
		}
	}
	analysis_computations::throwIfLinearisationFailed(failed, "y_matrix");
}

/// y_matrix_hss: a device (MMC, 2LC, plant) linearised about a periodic operating point (Dynamic_device_hss.cpp). Writes <id>_hss.csv (the blocks
/// of the harmonic transfer function per frequency) and <id>_hss_orbit.json (the operating point).
void runYMatrixHss(const JSON& calc, Network& network, const JSON& defaultRange) {
	const JSON rangeJson = calc.value("frequency_range", defaultRange);
	std::vector<double> frequencies;
	if (rangeJson.contains("frequencies") && rangeJson.at("frequencies").is_array())
		for (const auto& item : rangeJson.at("frequencies")) frequencies.push_back(item.get<double>());
	else {
		const FrequencyRange range = parseFrequencyRangeLocal(rangeJson);
		for (int i = 0; i < range.points; ++i)
			frequencies.push_back(range.start * std::pow(range.end / range.start, range.points > 1 ? double(i) / (range.points - 1) : 0.0));
	}
	const int K = calc.value("hss_order", 1);
	const int N = calc.value("hss_points", 17);
	if (calc.contains("component_id")) {
		const auto found = calc.at("component_id").is_string()
			? network.getElements().find(calc.at("component_id").get<std::string>()) : network.getElements().end();
		auto* dev = found == network.getElements().end() ? nullptr : dynamic_cast<DynamicDevice*>(found->second);
		if (!dev || !dev->supportsPeriodicLinearisation())
			throw std::invalid_argument("y_matrix_hss: component_id " + calc.at("component_id").dump()
				+ " is not an MMC, 2LC or plant of the network.");
	}
	auto phasor = [&](const char* key) {
		if (!calc.contains("periodic_input") || !calc.at("periodic_input").contains(key)) return std::complex<double>(0.0, 0.0);
		const auto& v = calc.at("periodic_input").at(key);
		return std::complex<double>(v.at(0).get<double>(), v.at(1).get<double>());
	};
	std::vector<std::string> failed;
	for (const auto& [id, elem] : network.getElements()) {
		if (calc.contains("component_id") && calc.at("component_id") != id) continue;
		auto* mmc = dynamic_cast<DynamicDevice*>(elem);   // MMC, 2LC or a plant
		if (!mmc || !mmc->supportsPeriodicLinearisation()) continue;
		try {
			mmc->solveEquilibrium();
			mmc->computeABCD();
			mmc->setPeriodicInput(phasor("vd"), phasor("vq"), phasor("vdc"));
			const int iterations = mmc->solvePeriodicOrbit(N);
			mmc->computePeriodicJacobians();
			std::cout << "Computing the harmonic transfer function of '" << id << "' (order " << K << ", "
				<< frequencies.size() << " frequencies; harmonic balance: " << iterations << " iterations)\n";
			// operating point: mean and 100 Hz phasor (x = mean + Re{X e^{j 2 w0 t}}) of every state
			const Eigen::MatrixXd& X = mmc->periodicOrbit();
			JSON op = JSON::object();
			op["iterations"] = iterations;
			op["last_step"] = mmc->periodicOrbitStep();
			op["points"] = N;
			op["jacobian_norms_A_m"] = mmc->periodicJacobianNorms();
			op["state_labels"] = mmc->stateLabels();
			JSON mean = JSON::array(), h1 = JSON::array(), h2 = JSON::array();
			for (int i = 0; i < X.rows(); ++i) {
				std::complex<double> c1 = 0.0, c2 = 0.0;
				for (int k = 0; k < X.cols(); ++k) {
					c1 += X(i, k) * std::exp(std::complex<double>(0.0, -2.0 * M_PI * k / X.cols()));
					c2 += X(i, k) * std::exp(std::complex<double>(0.0, -4.0 * M_PI * k / X.cols()));
				}
				mean.push_back(X.row(i).mean());
				h1.push_back({ 2.0 * c1.real() / X.cols(), 2.0 * c1.imag() / X.cols() });
				h2.push_back({ 2.0 * c2.real() / X.cols(), 2.0 * c2.imag() / X.cols() });
			}
			op["mean"] = mean;
			op["phasor_100Hz"] = h1;
			op["phasor_200Hz"] = h2;
			std::ofstream(harmony_output::file(id + "_hss_orbit.json")) << op.dump(1);
			std::ofstream csv(harmony_output::file(id + "_hss.csv"), std::ios::trunc);
			harmony_output::applyCsvPrecision(csv);
			// block size: 3 ([dc, d, q]) for a converter, 2 ([d, q]) for a plant
			const int p = frequencies.empty() ? 0 : static_cast<int>(mmc->compute_y_parameters_hss(frequencies.front(), K).rows()) / (2 * K + 1);
			csv << "f";
			for (int k = -K; k <= K; ++k)
				for (int l = -K; l <= K; ++l)
					for (int i = 0; i < p; ++i)
						for (int j = 0; j < p; ++j)
							csv << ",H" << k << "_" << l << "_" << i << j << "_re,H" << k << "_" << l << "_" << i << j << "_im";
			csv << "\n";
			for (double f : frequencies) {
				const Eigen::MatrixXcd H = mmc->compute_y_parameters_hss(f, K);
				csv << f;
				for (int k = 0; k <= 2 * K; ++k)
					for (int l = 0; l <= 2 * K; ++l)
						for (int i = 0; i < p; ++i)
							for (int j = 0; j < p; ++j)
								csv << "," << H(p * k + i, p * l + j).real() << "," << H(p * k + i, p * l + j).imag();
				csv << "\n";
			}
		}
		catch (const std::exception& ex) {
			std::cerr << "[y_matrix_hss] '" << id << "' failed: " << ex.what() << "\n";
			failed.push_back(id);
		}
	}
	analysis_computations::throwIfLinearisationFailed(failed, "y_matrix_hss");
}

void runStabilityPlots(
	StabilityEstimate& stability,
	const JSON& calc,
	const FrequencyRange& range,
	const bool plottingEnabled)
{
	if (!jsonPlotRequested(calc, plottingEnabled)) {
		return;
	}
	if (!calc.contains("converter_id") || !calc.contains("location")) {
		throw std::invalid_argument(
			"stability_assessment 'plot' requires 'converter_id' and 'location'.\n");
	}

	const std::string converterId = calc.at("converter_id").get<std::string>();
	const std::string location = calc.at("location").get<std::string>();
	const std::string plotType = lowerCopy(calc.value("plot_type", std::string("bode")));

	if (plotType == "bode") {
		stability.bodeplotTF(converterId, location, range.start, range.end, range.points);
	}
	else if (plotType == "nyquist") {
		stability.nyquistplotTF(converterId, location, range.start, range.end, range.points);
	}
	else {
		throw std::invalid_argument(
			"stability_assessment 'plot_type' must be 'bode' or 'nyquist', got '" + plotType + "'.\n");
	}
}

void runOpf(const JSON& calc, Network& network, const JSON& simulationConfig, const bool plottingEnabled) {
	PowerFlow pf;
	// "solver" of the computation, else simulation.opf_solver, else auto (--opf-solver, HARMONY_OPF_SOLVER, first usable)
	pf.setSolver(calc.value("solver", simulationConfig.value("opf_solver", std::string("auto"))));
	pf.setAcPolish(calc.value("ac_polish", false));   // AC power flow at the OPF dispatch (both OPF modes)
	pf.setExactAc(calc.value("exact_ac", false));     // exact AC OPF after the relaxation (both OPF modes)
	pf.setTimeLimit(calc.value("time_limit", 600.0));  // s, per solver
	if (calc.contains("case_name")) {
		const std::string acCase = calc.at("case_name").get<std::string>();
		const std::string dcCase = calc.value("dc_case_name", acCase);
		pf.solve_opf(
			dcCase,
			acCase,
			nullptr,
			calc.value("vsc_control", true),
			calc.value("write_txt", false),
			jsonPlotResultRequested(calc, plottingEnabled),
			calc.value("print_info", false));
		if (!pf.opfSolved())
			throw std::runtime_error("the OPF did not solve (see the solver status above)");
		return;
	}

	std::map<std::string, double> globalParams;
	globalParams["baseMVA"] = simulationConfig.value("nominal_power", 100.0);
	globalParams["ACbaseKV"] = simulationConfig.value("nominal_voltage", 345.0);
	globalParams["DCbaseKV"] = simulationConfig.value("dc_nominal_voltage", 400.0);
	// Network frequency of the OPF branches (simulation.omega, else the rated frequency the devices agree on,
	// else 50 Hz: the frequency the network was built at); set before the load evaluation below reads it.
	globalParams["omega"] = 2.0 * M_PI * SimulationBuilder::networkFrequencyHz(network, simulationConfig);
	// Without "nominal_voltage" / "dc_nominal_voltage" the per-unit bases follow the network (an AC source,
	// else a generator, else a converter; a DC source, else a converter), not 345 kV / 400 kV: a 200 V
	// laboratory case is otherwise at 0.001 pu and the OPF is infeasible.
	{
		std::vector<std::pair<std::string, Element*>> elems(network.getElements().begin(), network.getElements().end());
		std::sort(elems.begin(), elems.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		auto pick = [&](auto&& kvOf) -> std::pair<double, std::string> {
			for (const auto& [id, el] : elems) {
				const double kv = kvOf(el);
				if (kv > 0.0) return { kv, id };
			}
			return { 0.0, "" };
		};
		if (!simulationConfig.contains("nominal_voltage")) {
			auto [kv, id] = pick([](Element* el) {
				if (auto* s = dynamic_cast<AC_source*>(el)) return s->getVg() * std::sqrt(1.5) / 1e3;   // peak phase -> LL RMS
				return 0.0; });
			if (kv <= 0.0) std::tie(kv, id) = pick([](Element* el) {
				if (auto* g = dynamic_cast<Generator*>(el)) return g->getVg() / 1e3;
				return 0.0; });
			if (kv <= 0.0) std::tie(kv, id) = pick([](Element* el) {
				if (auto* c = dynamic_cast<Converter*>(el)) return c->getVm() * std::sqrt(1.5) / 1e3;
				return 0.0; });
			if (kv > 0.0 && std::abs(kv / globalParams["ACbaseKV"] - 1.0) > 0.05) {
				const double kv0 = globalParams["ACbaseKV"];
				globalParams["ACbaseKV"] = kv;
				std::cout << "[NOTE] opf: no simulation.nominal_voltage; AC base " << kv << " kV from " << id << ".\n";
				if (!simulationConfig.contains("nominal_power")) {
					// Base power: the largest converter set-point or the total AC load at the base voltage,
					// else the default base impedance kept.
					double mva = 0.0, load = 0.0;
					std::map<std::string, double> gp = { {"ACbaseKV", kv}, {"omega", globalParams["omega"]} };
					for (const auto& [cid, el] : elems) {
						if (auto* c = dynamic_cast<Converter*>(el))
							mva = std::max({ mva, std::abs(c->getP()) / 1e6, std::abs(c->getQ()) / 1e6 });
						const std::string loc = el->getElementLocation();
						if ((dynamic_cast<Load*>(el) || dynamic_cast<LoadPQ*>(el)) && loc.size() >= 2
							&& std::toupper(static_cast<unsigned char>(loc[0])) == 'A') {
							std::map<std::string, double> row = { {"Pd", 0.0}, {"Qd", 0.0} };
							try { el->computePowerFlow(row, gp); } catch (...) {}
							load += std::hypot(row["Pd"], row["Qd"]);
						}
					}
					mva = std::max(mva, load);
					if (mva <= 0.0) mva = globalParams["baseMVA"] * (kv / kv0) * (kv / kv0);
					globalParams["baseMVA"] = mva;
					std::cout << "[NOTE] opf: no simulation.nominal_power; base " << mva << " MVA.\n";
				}
			}
		}
		if (!simulationConfig.contains("dc_nominal_voltage")) {
			auto [kv, id] = pick([](Element* el) {
				if (auto* s = dynamic_cast<DC_source*>(el)) return std::abs(s->getVspan()) / 1e3;
				return 0.0; });
			if (kv <= 0.0) std::tie(kv, id) = pick([](Element* el) {
				if (auto* c = dynamic_cast<Converter*>(el)) return std::abs(c->getVdc()) / 1e3;
				return 0.0; });
			if (kv > 0.0 && std::abs(kv / globalParams["DCbaseKV"] - 1.0) > 0.05) {
				globalParams["DCbaseKV"] = kv;
				std::cout << "[NOTE] opf: no simulation.dc_nominal_voltage; DC base " << kv << " kV from " << id << ".\n";
			}
		}
	}
	globalParams["ACZbase"] =
		globalParams["ACbaseKV"] * globalParams["ACbaseKV"] / globalParams["baseMVA"];
	globalParams["DCZbase"] =
		globalParams["DCbaseKV"] * globalParams["DCbaseKV"] / globalParams["baseMVA"];

	pf.make_OPF(&network, globalParams,
		calc.value("vsc_control", true),
		calc.value("write_txt", false),
		jsonPlotResultRequested(calc, plottingEnabled),
		calc.value("print_info", true),
		calc.value("include_dc", true),
		calc.value("misocp", false));
	// The solver reports a failed or infeasible OPF on the console only and the devices keep their old
	// operating points: the step fails here, and the studies after it do not take it as an OPF result.
	if (!pf.opfSolved())
		throw std::runtime_error("the OPF did not solve (see the solver status above)");
}

// "operating_point": "power_flow" of the frequency-domain studies. The start power flow of
// the time-domain solver (P, Q set-points of the devices, sources and generators as voltage sources)
// gives every MMC, RES plant and generator its terminal voltage and angle; no time-domain run.
// Stability boundary scan of a JSON case ("type": "stability_scan"). At every
// value of the variable the case is copied, the "set" targets are moved (linear between start and
// end, or a list per value), the network is built anew and the "study" (a stability_assessment) runs
// with its usual operating point (OPF / power flow). See Stability_scan.h.
void runStabilityScanJson(const JSON& calc, const JSON& root, const bool plottingEnabled) {
	StabilityScanSettings st;
	st.name = calc.value("name", std::string("scan"));
	const JSON& var = calc.at("variable");
	st.variable = var.value("name", std::string("x"));
	st.unit = var.value("unit", std::string());
	if (var.contains("values")) st.values = var.at("values").get<std::vector<double>>();
	else {
		const double a = var.at("start").get<double>(), b = var.at("end").get<double>();
		const int n = std::max(2, var.at("points").get<int>());
		for (int k = 0; k < n; ++k) st.values.push_back(a + (b - a) * k / (n - 1));
	}
	st.criterion = calc.value("criterion", std::string("stable"));
	st.threshold = calc.value("threshold", 0.0);
	st.bisectSteps = calc.value("bisect_steps", 6);
	st.plot = jsonPlotRequested(calc, plottingEnabled);
	const std::vector<double> grid = st.values;
	const JSON sets = calc.at("set");
	JSON study = calc.at("study");
	study["type"] = "stability_assessment";
	study["plot"] = false;
	// The scan runs the study alone (the case's other computations are dropped): an opf step's vsc_control
	// would be lost, so the study takes it unless it gives its own.
	if (!study.contains("vsc_control") && root.contains("computations") && root.at("computations").is_array())
		for (const auto& c : root.at("computations")) {
			const std::string t = c.is_object() ? lowerCopy(c.value("type", std::string())) : std::string();
			if ((t == "opf" || t == "power_flow") && c.contains("vsc_control") && c.at("vsc_control").is_boolean()) {
				study["vsc_control"] = c.at("vsc_control");
				std::cout << "[NOTE] stability_scan: vsc_control " << (c.at("vsc_control").get<bool>() ? "true" : "false")
					<< " from the case's opf step\n";
				break;
			}
		}
	const std::string lower = lowerCopy(study.value("location", std::string()));
	std::string stem;
	if (study.contains("cuts")) stem = study.value("name", std::string("cut"));
	else if (lower == "system") stem = study.value("name", std::string("system"));
	else stem = StabilityEstimate::cutStem(study.value("converter_id", std::string()), study.value("location", std::string()))
		+ (study.value("yeff", false) ? "_yeff" : "");
	// value of a set entry at x: linear in x (start..end over the variable range) or piecewise linear in its list
	auto valueAt = [&](const JSON& e, double x) {
		const double x0 = grid.front(), x1 = grid.back();
		if (e.contains("values")) {
			const std::vector<double> v = e.at("values").get<std::vector<double>>();
			if (grid.size() == 1) return v.front();
			for (size_t k = 0; k + 1 < grid.size(); ++k) {
				const double a = grid[k], b = grid[k + 1];
				if ((x - a) * (x - b) <= 0.0 && a != b) return v[k] + (v[k + 1] - v[k]) * (x - a) / (b - a);
			}
			return std::abs(x - x0) < std::abs(x - x1) ? v.front() : v.back();
		}
		const double a = e.at("start").get<double>(), b = e.at("end").get<double>();
		return x1 == x0 ? a : a + (b - a) * (x - x0) / (x1 - x0);
	};
	JSON base = root;
	base["computations"] = JSON::array({ study });
	runStabilityScan(st, [&](double x) -> std::string {
		JSON doc = base;
		for (const auto& e : sets) {
			double v = valueAt(e, x);
			if (e.value("integer", false)) v = std::round(v);
			std::ostringstream os;
			os << std::setprecision(15) << v;
			harmony_json::applyOverride(doc, e.at("target").get<std::string>() + "=" + os.str());
			std::cout << "[stability_scan] " << e.at("target").get<std::string>() << " = " << os.str() << "\n";
		}
		doc["simulation"]["output_directory"] = harmony_output::directory().string();
		Network net;
		SimulationBuilder builder;
		builder.buildFromJSON(doc, net);
		const int failures = builder.runComputationsWithStatus(doc, net, false);
		if (failures > 0) {
			std::cout << "[stability_scan] the study reported " << failures << " failure(s)\n";
			// no result of the study at this point: not evaluated (Stability_scan reads operating_point.failed otherwise)
			if (!std::filesystem::exists(harmony_output::directory() / (stem + "_nyquist.json"))) return std::string();
		}
		return stem;
	});
}

// Network frequency of a time-domain run without "frequency": the simulation omega, otherwise the
// rated frequency of the plants and machines when they all agree (a 60 Hz case), otherwise 50 Hz.
static double defaultNetworkFrequency(const Network& network, const JSON& simCfg) {
	return SimulationBuilder::networkFrequencyHz(network, simCfg);
}

void applyPowerFlowOperatingPoint(const JSON& calc, Network& network, const JSON& simCfg) {
	DQsym dq;
	dq.initialize(&network);
	Config cfg;
	cfg.f = calc.value("frequency", defaultNetworkFrequency(network, simCfg));
	cfg.omega = 2.0 * M_PI * cfg.f;
	cfg.dt = 1e-4;
	cfg.t_start = 0.0;
	cfg.t_end = cfg.dt;
	cfg.nKeep = 2;
	cfg.initSteadyState = true;
	cfg.resOperatingPointFromPowerFlow = true;
	cfg.operatingPointOnly = true;
	for (const auto& [id, bus] : network.getBuses())
		if (id != "gnd") { cfg.outputBuses.push_back(bus); break; }
	std::cout << "[operating point] power flow on the network (no OPF, no time-domain run)\n";
	// A power flow that does not converge is an error here (DQsym would keep the device
	// set-points, which are no operating point of the case); its console output is passed on.
	std::ostringstream captured;
	std::streambuf* old = std::cout.rdbuf(captured.rdbuf());
	try { dq.run(cfg); }
	catch (...) { std::cout.rdbuf(old); std::cout << captured.str(); throw; }
	std::cout.rdbuf(old);
	std::cout << captured.str();
	// Start fallbacks ("DQsym start fallback") of the power flow or of a device equilibrium at the solved point
	// leave no operating point. The MMC time-domain start state (its own fallback line, "controllers start from
	// zero") is not used by the frequency-domain studies: its [WARN] from DQsym stays a warning.
	const std::string text = captured.str();
	if (text.find("power flow did not converge") != std::string::npos
		|| text.find("operating point from the power flow failed") != std::string::npos)
		throw std::runtime_error("no operating point: the power flow or a device equilibrium at the solved point failed "
			"(DQsym start fallback)");
}

void runDqsym(const JSON& calc, Network& network, const JSON& simCfg, const bool plottingEnabled) {
	DQsym dq;
	dq.initialize(&network);

	Config cfg;
	cfg.dt = calc.value("dt", 2e-5);
	cfg.t_start = calc.value("t_start", 0.0);
	cfg.t_end = calc.value("t_end", 0.1);
	cfg.f = calc.value("frequency", defaultNetworkFrequency(network, simCfg));
	cfg.omega = 2.0 * M_PI * cfg.f;
	cfg.nKeep = calc.value("n_keep", 5);

	const int swCount = calc.value("switch_count", 1);
	cfg.swOnRes = Eigen::VectorXd::Constant(swCount, 0.01);
	cfg.swOffRes = Eigen::VectorXd::Constant(swCount, 1e6);
	cfg.swType = Eigen::VectorXi::Zero(swCount);

	if (calc.contains("switch_on_resistance") && calc.at("switch_on_resistance").is_array()) {
		const auto& arr = calc.at("switch_on_resistance");
		cfg.swOnRes.resize(arr.size());
		for (size_t i = 0; i < arr.size(); ++i) {
			cfg.swOnRes(static_cast<Eigen::Index>(i)) = arr.at(i).get<double>();
		}
	}
	if (calc.contains("switch_off_resistance") && calc.at("switch_off_resistance").is_array()) {
		const auto& arr = calc.at("switch_off_resistance");
		cfg.swOffRes.resize(arr.size());
		for (size_t i = 0; i < arr.size(); ++i) {
			cfg.swOffRes(static_cast<Eigen::Index>(i)) = arr.at(i).get<double>();
		}
	}
	if (calc.contains("switch_types") && calc.at("switch_types").is_array()) {
		const auto& arr = calc.at("switch_types");
		cfg.swType.resize(arr.size());
		for (size_t i = 0; i < arr.size(); ++i) {
			cfg.swType(static_cast<Eigen::Index>(i)) = arr.at(i).get<int>();
		}
	}

	cfg.initSteadyState = calc.value("initial_state", std::string("zero")) == "steady_state";
	cfg.resOperatingPointFromPowerFlow = calc.value("res_operating_point", std::string("power_flow")) != "parameters";
	cfg.mmcMeasurementFilterHz = calc.value("measurement_filter_hz", 0.0);
	cfg.mmcStartRamp = calc.value("mmc_start_ramp", 0.0);
	cfg.mmcPllRelease = calc.value("mmc_pll_release", 0.0);
	cfg.mmcPrechargeVoltage = calc.value("mmc_precharge_voltage_V", 0.0);
	{
		int def = 2;
		if (const char* e = std::getenv("HARMONY_DQ_COUPLING")) def = std::atoi(e);   // developer knob: default order
		cfg.couplingOrder = calc.value("coupling_order", def);
	}
	cfg.outputStep = calc.value("output_step", 0.0);
	if (calc.contains("setpoint_events"))
		for (const auto& ev : calc.at("setpoint_events")) {
			Config::SetpointEvent e;
			e.component = ev.at("component").get<std::string>();
			e.quantity = ev.at("quantity").get<std::string>();
			e.time = ev.at("time").get<double>();
			e.hasValue = ev.contains("value");
			e.value = ev.value("value", 0.0);
			e.ramp = ev.value("ramp", 0.0);
			e.hasFrom = ev.contains("from");
			e.from = ev.value("from", 0.0);
			e.tau = ev.value("tau", 0.0);
			cfg.setpointEvents.push_back(e);
		}
	if (calc.contains("switch_events"))
		for (const auto& ev : calc.at("switch_events")) {
			Config::SwitchEvent e;
			e.component = ev.at("component").get<std::string>();
			e.time = ev.at("time").get<double>();
			e.closed = ev.value("closed", true);
			cfg.switchEvents.push_back(e);
		}
	cfg.breakerFunction = nullptr;
	cfg.outputBuses.clear();
	if (calc.contains("output_bus_ids") && calc.at("output_bus_ids").is_array()) {
		for (const auto& busId : calc.at("output_bus_ids")) {
			const std::string id = busId.get<std::string>();
			auto it = network.getBuses().find(id);
			if (it == network.getBuses().end()) {
				throw std::invalid_argument("DQsym output bus '" + id + "' not found.\n");
			}
			cfg.outputBuses.push_back(it->second);
		}
	}
	else {
		for (const auto& [id, bus] : network.getBuses()) {
			if (id != "gnd") {
				cfg.outputBuses.push_back(bus);
				break;
			}
		}
	}

	// Named signals written during the run, and the option to keep no network history in memory
	cfg.storeHistory = calc.value("store_history", true);
	cfg.signalsFile = calc.value("signals_file", std::string());
	if (!cfg.signalsFile.empty()) {
		if (calc.contains("signal_bus_ids")) {
			for (const auto& busId : calc.at("signal_bus_ids")) {
				const std::string id = busId.get<std::string>();
				auto it = network.getBuses().find(id);
				if (it == network.getBuses().end())
					throw std::invalid_argument("DQsym signal bus '" + id + "' not found.\n");
				cfg.signalBuses.push_back({ id, it->second });
			}
		}
		else if (calc.contains("output_bus_ids") && calc.at("output_bus_ids").is_array()) {   // default: the output buses
			for (const auto& busId : calc.at("output_bus_ids")) {
				const std::string id = busId.get<std::string>();
				cfg.signalBuses.push_back({ id, network.getBuses().at(id) });
			}
		}
		for (const auto& id : calc.value("signal_element_ids", std::vector<std::string>{}))
			cfg.signalElements.push_back(id);
	}
	else if (calc.contains("signal_bus_ids") || calc.contains("signal_element_ids"))
		throw std::invalid_argument("DQsym: 'signal_bus_ids' and 'signal_element_ids' need 'signals_file'.\n");
	if (!cfg.storeHistory && (calc.contains("csv_file") || jsonPlotRequested(calc, plottingEnabled)))
		throw std::invalid_argument("DQsym: 'store_history': false keeps no network history; 'csv_file' and the plot are not available with it (use 'signals_file').\n");

	dq.run(cfg);
	// RES plants: terminal voltage / injected current (pos.-seq. fundamental phasor) and P, Q.
	dq.exportInjectionCSV();
	dq.exportConverterCSV();   // MMC terminal quantities
	dq.exportPlantStatesCSV(); // packed states of the other plants (PV, wind, 2LC, generator)
	if (calc.contains("csv_file")) {
		// Waveforms for scripting tools and the web GUI (t, <group>_a, _b, _c, ...).
		const std::filesystem::path csvPath(calc.at("csv_file").get<std::string>());
		if (csvPath.has_parent_path()) {
			std::filesystem::create_directories(csvPath.parent_path());
		}
		dq.exportCSV(csvPath.string());
	}
	if (jsonPlotRequested(calc, plottingEnabled)) {
		dq.plot();
	}
	if (calc.contains("snapshot_time")) {
		const double tSnap = calc.at("snapshot_time").get<double>();
		double fStart = 0.1;
		double fEnd = 10000.0;
		int fPoints = 500;
		JSON rangeJson = JSON::object();
		if (calc.contains("frequency_range"))
			rangeJson = calc.at("frequency_range");
		else if (simCfg.contains("frequency_range"))
			rangeJson = simCfg.at("frequency_range");
		if (!rangeJson.empty()) {
			const FrequencyRange range = parseFrequencyRangeLocal(rangeJson);
			fStart = range.start;
			fEnd = range.end;
			fPoints = range.points;
		}
		dq.analyzeAtTime(tSnap, jsonPlotRequested(calc, plottingEnabled),
			fStart, fEnd, fPoints);
		// Eigenvalues and participation factors of every device linearized at t*
		// (<id>_eig.csv, <id>_participation.csv, the same files as eigen_analysis).
		for (const auto& [name, hist] : dq.getResult().stateHist) {
			(void)hist;
			const auto it = network.getElements().find(name);
			if (it != network.getElements().end() && it->second)
				analysis_computations::writeEigenFiles(it->second, name, false);
		}
	}
}

} // namespace


ComputationRunner::ComputationRunner(const bool plottingEnabled)
	: plottingEnabled_(plottingEnabled) {
	registerBuiltins();
}


std::string ComputationRunner::normalizeType(const JSON& calc) {
	std::string type = calc.at("type").get<std::string>();
	std::transform(type.begin(), type.end(), type.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return type;
}


void ComputationRunner::registerBuiltins() {
	handlers_["y_matrix"] = [this](const JSON& calc, Network& net, const JSON& simCfg) {
		runYMatrix(calc, net, simCfg.value("frequency_range", JSON::object()), plottingEnabled_);
	};
	handlers_["y_matrx"] = handlers_["y_matrix"];
	handlers_["y_matrix_hss"] = [](const JSON& calc, Network& net, const JSON& simCfg) {
		runYMatrixHss(calc, net, simCfg.value("frequency_range", JSON::object()));
	};

	handlers_["network_summary"] = [](const JSON&, Network& net, const JSON&) {
		net.print_summary();
	};

	handlers_["print_connections"] = [](const JSON&, Network& net, const JSON&) {
		net.printConnections();
	};

	handlers_["stability_assessment"] = [this](const JSON& calc, Network& net, const JSON& simCfg) {
		// What to cut: "cuts", "location": "system", or "converter_id" with "location". An unknown device
		// failed at every frequency with files of zeros and exit code 0; converter_id alone did nothing.
		auto requireDevice = [&](const JSON& id, const char* what) {
			if (!id.is_string() || !net.getElements().count(id.get<std::string>()))
				throw std::invalid_argument(std::string("stability_assessment: ") + what + " " + id.dump()
					+ " is not a component of the network.");
		};
		if (calc.contains("cuts")) {
			for (const auto& c : calc.at("cuts")) requireDevice(c.at("device"), "cut device");
		}
		else if (lowerCopy(calc.value("location", std::string())) != "system") {
			if (!calc.contains("converter_id") || !calc.contains("location"))
				throw std::invalid_argument("stability_assessment needs \"converter_id\" and \"location\" (AC, DC or device), "
					"\"location\": \"system\" or \"cuts\".");
			requireDevice(calc.at("converter_id"), "converter_id");
		}
		linearizeConverters(net, "stability_assessment");
		net.add_areas();
		StabilityEstimate stability;
		stability.add_areas(&net);
		stability.setOperatingPointInfo(opInfo_.source, opInfo_.vscControl, opInfo_.note, opInfo_.failed);
		if (calc.contains("park_per_component"))
			stability.setParkPerComponent(calc.at("park_per_component").get<bool>());
		if (calc.contains("yeff"))
			stability.setYeff(calc.at("yeff").get<bool>());
		if (calc.contains("yeff_zero_sequence")) stability.setYeffZeroSequenceOpen(calc.at("yeff_zero_sequence").get<std::string>() != "grounded"); if (calc.contains("yeff_order")) stability.setYeffOrder(calc.at("yeff_order").get<int>());
		std::string quantity = "h";
		if (calc.contains("quantity")) {
			quantity = lowerCopy(calc.at("quantity").get<std::string>());
			stability.setQuantity(quantity);
		}
		stability.print_summary();
		{
			std::vector<std::string> details;
			int P = analysis_computations::countOpenLoopRhpPoles(net, details);
			if (calc.value("periodic_linearisation", false)) {
				// Stations about their periodic operating point: the 100 Hz component of the dq terminal voltage is
				// given per station ("periodic_input": {"<id>": {"vd": [re, im], "vq": [re, im]}}); a station
				// without an entry has no ripple (its sidebands are then closed by its own admittance), or with
				// "periodic_operating_point" its ripple is solved with its grid (<id>_hss_operating_point.json).
				const int K = calc.value("hss_order", 1);
				const bool solveInput = calc.value("periodic_operating_point", false);
				const JSON inputs = calc.value("periodic_input", JSON::object());
				stability.setPeriodicLinearisation(true, K);   // before the devices: an invalid order fails before P is counted
				const std::map<std::string, Element*> sorted(net.getElements().begin(), net.getElements().end());
				for (const auto& [id, elem] : sorted) {
					auto* mmc = dynamic_cast<DynamicDevice*>(elem);   // MMC, 2LC or a plant
					if (!mmc || !mmc->supportsPeriodicLinearisation()) continue;
					auto phasor = [&](const char* key) {
						if (!inputs.contains(id) || !inputs.at(id).contains(key)) return std::complex<double>(0.0, 0.0);
						const auto& v = inputs.at(id).at(key);
						return std::complex<double>(v.at(0).get<double>(), v.at(1).get<double>());
					};
					const int lti = mmc->periodicRhpPoles(-1);
					int iterations = 0;
					if (solveInput && !inputs.contains(id)) {
						const auto op = stability.solvePeriodicOperatingPoint(mmc, calc.value("hss_points", 17));
						iterations = op.orbit_iterations;
						auto ri = [](std::complex<double> v) { return JSON::array({ v.real(), v.imag() }); };
						JSON o = JSON::object();
						o["periodic_input"] = { { "vd", ri(op.Ud) }, { "vq", ri(op.Uq) }, { "vdc", ri(op.Udc) } };
						o["current_100Hz"] = { { "id", ri(op.Id) }, { "iq", ri(op.Iq) }, { "idc", ri(op.Idc) } };
						o["mean_voltage"] = { op.V0(0), op.V0(1) };
						o["mean_current"] = { op.I0(0), op.I0(1) };
						o["source_scale"] = ri(op.source_scale);
						o["V_neg"] = op.v_neg;
						o["I_neg"] = op.i_neg;
						o["V_3rd"] = op.v_3rd;
						o["iterations"] = op.iterations;
						o["last_step"] = op.step;
						o["residual"] = op.residual;
						std::ofstream(harmony_output::file(id + "_hss_operating_point.json")) << o.dump(1);
						std::cout << "Periodic operating point of '" << id << "': negative-sequence voltage "
							<< 100.0 * op.v_neg / op.V0.norm() << " % (" << op.v_neg << " V), current " << op.i_neg
							<< " A; sources x " << std::abs(op.source_scale) << " at "
							<< std::arg(op.source_scale) * 180.0 / M_PI << " deg; " << op.iterations
							<< " iterations, residual " << op.residual << "\n";
					}
					else {
						auto dcPhasor = phasor("vdc");
						mmc->setPeriodicInput(phasor("vd"), phasor("vq"), dcPhasor);
						iterations = mmc->solvePeriodicOrbit(calc.value("hss_points", 17));
					}
					mmc->computePeriodicJacobians();
					const int lifted = mmc->periodicRhpPoles(K);
					std::cout << "Periodic linearisation of '" << id << "': order " << K << ", harmonic balance "
						<< iterations << " iterations (last step " << mmc->periodicOrbitStep() << "), open-loop RHP poles "
						<< lifted << " (LTI " << lti << ")\n";
					P += lifted - lti;
					if (lifted > 0) details.push_back(id + " (bands -" + std::to_string(K) + ".." + std::to_string(K) + "): " + std::to_string(lifted));
				}
			}
			stability.setOpenLoopRhp(P, details);
		}
		const FrequencyRange range = parseFrequencyRangeLocal(
			calc.value("frequency_range", simCfg.value("frequency_range", JSON::object())));
		if (calc.contains("cuts")) {
			// Cut at several device ports at once; output <name>.csv
			std::vector<StabilityEstimate::CutPort> cuts;
			for (const auto& c : calc.at("cuts"))
				cuts.push_back({ c.at("device").get<std::string>(), c.value("port", std::string("ALL")) });
			stability.setCuts(cuts);
			const std::string name = calc.value("name", std::string("cut"));
			stability.writeFilesTFandZin(name, "cuts", range.start, range.end, range.points, quantity != "zeq");
			if (jsonPlotRequested(calc, plottingEnabled_)) {
				const std::string plotType = lowerCopy(calc.value("plot_type", std::string("bode")));
				if (plotType == "nyquist") stability.nyquistplotTF(name, "cuts", range.start, range.end, range.points);
				else stability.bodeplotTF(name, "cuts", range.start, range.end, range.points);
			}
		}
		else if (lowerCopy(calc.value("location", std::string())) == "system") {
			// Whole-system generalized Nyquist (every device at every port); output <name>.csv
			const std::string name = calc.value("name", std::string("system"));
			stability.writeFilesTFandZin(name, "system", range.start, range.end, range.points, quantity != "zeq");
			if (jsonPlotRequested(calc, plottingEnabled_)) {
				const std::string plotType = lowerCopy(calc.value("plot_type", std::string("bode")));
				if (plotType == "nyquist") stability.nyquistplotTF(name, "system", range.start, range.end, range.points);
				else stability.bodeplotTF(name, "system", range.start, range.end, range.points);
			}
		}
		else if (calc.contains("converter_id") && calc.contains("location")) {
			stability.writeFilesTFandZin(
				calc.at("converter_id").get<std::string>(),
				calc.at("location").get<std::string>(),
				range.start, range.end, range.points,
				/*write_zin*/ quantity != "zeq");
			runStabilityPlots(stability, calc, range, plottingEnabled_);
		}
	};
	handlers_["stability_assesment"] = handlers_["stability_assessment"];

	handlers_["power_flow"] = [this](const JSON& calc, Network& net, const JSON& simCfg) {
		runOpf(calc, net, simCfg, plottingEnabled_);
	};
	handlers_["opf"] = handlers_["power_flow"];

	handlers_["dqsym"] = [this](const JSON& calc, Network& net, const JSON& simCfg) {
		runDqsym(calc, net, simCfg, plottingEnabled_);
	};
	handlers_["time_domain"] = handlers_["dqsym"];

	handlers_["equivalent_impedance"] = [](const JSON& calc, Network& net, const JSON& simCfg) {
		analysis_computations::runEquivalentImpedance(calc, net, simCfg);
	};
	handlers_["state_space"] = [](const JSON& calc, Network& net, const JSON&) {
		// Network state-space model x' = A x + B u, y = C x + D u (outputs: bus voltages).
		std::vector<Bus*> outputs;
		for (const auto& id : calc.value("output_bus_ids", std::vector<std::string>{})) {
			const auto it = net.getBuses().find(id);
			Bus* b = it == net.getBuses().end() ? nullptr : it->second;
			if (!b) throw std::runtime_error("state_space: unknown output bus '" + id + "'.");
			outputs.push_back(b);
		}
		StateSpaceModel::requireTimeDomainModels(&net, "state_space");
		StateSpaceModel model;
		model.formState(&net, outputs);
		std::cout << "State-space matrices:\n"
			<< "A matrix:\n" << model.getA() << "\n"
			<< "B matrix:\n" << model.getB() << "\n"
			<< "C matrix:\n" << model.getC() << "\n"
			<< "D matrix:\n" << model.getD() << "\n";
		model.writeCSV(calc.value("file_prefix", std::string("state_space")));
	};
	handlers_["eigen_analysis"] = [](const JSON& calc, Network& net, const JSON& simCfg) {
		analysis_computations::runEigenAnalysis(calc, net, simCfg);
	};
	handlers_["certificate"] = [this](const JSON& calc, Network& net, const JSON& simCfg) {
		analysis_computations::runCertificate(calc, net, simCfg, plottingEnabled_);
	};
}


int ComputationRunner::runAll(
	const JSON& sim,
	Network& network,
	const JSON& simulationConfig) const
{
	if (!sim.contains("computations") || !sim.at("computations").is_array()) {
		return 0;
	}

	// All result files of this run go to simulation.output_directory
	// (default ./files; Harmony --output-dir overrides it).
	const std::string outputDir = simulationConfig.value("output_directory", std::string("./files"));
	harmony_output::setDirectory(outputDir);
	std::filesystem::create_directories(harmony_output::directory());
	if (simulationConfig.contains("csv_precision"))
		harmony_output::setCsvPrecision(simulationConfig.at("csv_precision").get<int>());

	// DC constant-power loads (load_pq on a DC network) without an operating voltage: the simulation's
	// dc_nominal_voltage, else the DC voltage of a converter on the same DC network. An OPF replaces it by the
	// DC voltage of the load's bus.
	for (const auto& [id, el] : network.getElements()) {
		auto* cpl = dynamic_cast<LoadPQ*>(el);
		if (!cpl || !cpl->onDcNetwork() || cpl->dcOperatingVoltage() > 0.0) continue;
		double v = simulationConfig.value("dc_nominal_voltage", 0.0) * 1e3;
		std::string from = "simulation.dc_nominal_voltage";
		if (!(v > 0.0)) {
			const std::string loc = el->getElementLocation();
			for (const auto& [cid, other] : network.getElements()) {
				auto* conv = dynamic_cast<Converter*>(other);
				const std::string cloc = other->getElementLocation();
				const auto us = cloc.find('_');
				if (conv && us != std::string::npos && cloc.substr(us + 1) == loc && std::abs(conv->getVdc()) > 0.0) {
					v = std::abs(conv->getVdc());
					from = cid;
					break;
				}
			}
		}
		if (v > 0.0) {
			cpl->setDcOperatingVoltage(v);
			std::cout << "[NOTE] " << id << ": constant-power DC load at " << v / 1e3 << " kV (" << from
				<< "; an OPF sets the voltage of its bus).\n";
		}
		else
			std::cout << "[NOTE] " << id << ": no DC voltage for the constant-power load (give simulation."
				"dc_nominal_voltage); it has no circuit model.\n";
	}

	int failures = 0;
	bool opfAlreadyRun = false;
	bool opfSolved = false;   // an OPF result is on the devices
	int opfVscControl = -1;   // vsc_control of the OPF whose result is on the devices
	for (const auto& calc : sim.at("computations")) {
		if (!calc.contains("type")) {
			std::cerr << "[WARN] Skipping computation without 'type'.\n";
			++failures;
			continue;
		}

		const std::string type = normalizeType(calc);
		if (type == "stability_scan") {
			// needs the whole case (it rebuilds the network at every value), not the built network
			try {
				runStabilityScanJson(calc, sim, plottingEnabled_);
			}
			catch (const std::exception& e) {
				std::cerr << "[WARN] Computation 'stability_scan' failed: " << e.what() << '\n';
				++failures;
			}
			harmony_output::setDirectory(outputDir);
			continue;
		}
		const auto it = handlers_.find(type);
		if (it == handlers_.end()) {
			std::cerr << "[WARN] Unknown computation type '" << type
				<< "'. Register handlers in ComputationRunner.\n";
			++failures;
			continue;
		}

		const bool isStability =
			(type == "stability_assessment" || type == "stability_assesment"
				|| type == "certificate" || type == "eigen_analysis");
		if (!ratedFrequencyConflict_.empty() && (type == "stability_assessment" || type == "stability_assesment"
				|| type == "certificate" || type == "equivalent_impedance")) {
			// one omega_0 for the whole network is not defined (see the [WARN] of the build)
			std::cerr << "[WARN] Computation '" << type << "' failed: " << ratedFrequencyConflict_
				<< "; give simulation \"omega\" (rad/s) for a network-wide frequency-domain study.\n";
			++failures;
			continue;
		}
		// With generators the parameter point is not an operating point of the network (every
		// machine at its own default P and V, no dispatch). Without an OPF result the studies therefore
		// take the power-flow point, unless "operating_point": "parameters" asks for the parameter point.
		const std::string opChoice = lowerCopy(calc.value("operating_point", std::string("")));
		// the operating point this step uses (recorded in the stability results)
		opInfo_ = OperatingPointInfo();
		if (opfSolved && opChoice != "parameters") {
			opInfo_.source = "opf (earlier step)";
			opInfo_.vscControl = opfVscControl;
		}
		bool pfPoint = isStability && opChoice == "power_flow";
		if (isStability && !pfPoint && opChoice != "parameters" && !opfAlreadyRun && calc.value("skip_opf", false)) {
			for (const auto& [id, element] : network.getElements())
				if (dynamic_cast<Generator*>(element)) { pfPoint = true; break; }
			if (pfPoint)
				std::cout << "[NOTE] " << type << ": the network has generators and no OPF result; the operating point is taken "
					"from the power flow (\"operating_point\": \"parameters\" keeps the parameter point).\n";
		}
		if (pfPoint) {
			try {
				applyPowerFlowOperatingPoint(calc, network, simulationConfig);
				opInfo_ = OperatingPointInfo();
				opInfo_.source = "power_flow";
			}
			catch (const std::exception& e) {
				if (opChoice != "power_flow") {
					// chosen automatically (generators, no OPF): a device without a network keeps its parameter point
					std::cout << "[NOTE] " << type << ": no power flow on this network (" << e.what()
						<< "); the parameter point is used.\n";
					pfPoint = false;
				}
				else {
				std::cerr << "[WARN] Computation '" << type << "' failed: operating point from the power flow: "
					<< e.what() << '\n';
				++failures;
				continue;
				}
			}
		}
		if (isStability
			&& !pfPoint
			&& !opfAlreadyRun
			&& !calc.value("skip_opf", false)
			&& networkHasAcDcOpf(network)) {
			JSON opfCalc = JSON::object();
			opfCalc["vsc_control"] = calc.value("vsc_control", true);
			opfCalc["write_txt"] = calc.value("write_txt", false);
			opfCalc["print_info"] = calc.value("print_info", true);
			if (calc.contains("solver")) opfCalc["solver"] = calc.at("solver");
			for (const char* key : { "misocp", "include_dc", "ac_polish", "exact_ac", "time_limit" })
				if (calc.contains(key)) opfCalc[key] = calc.at(key);
			std::cout << "[stability_assessment] Running AC-DC OPF before linearisation.\n";
			try {
				runOpf(opfCalc, network, simulationConfig, plottingEnabled_);
				opfAlreadyRun = true;
				opfSolved = true;
				opfVscControl = opfCalc.at("vsc_control").get<bool>() ? 1 : 0;
				opInfo_ = OperatingPointInfo();
				opInfo_.source = "opf";
				opInfo_.vscControl = opfVscControl;
			}
			catch (const std::exception& e) {
				std::cerr << "[WARN] AC-DC OPF before " << type << " failed: "
					<< e.what() << '\n';
				opInfo_ = OperatingPointInfo();
				opInfo_.source = "parameters";
				opInfo_.failed = true;
				opInfo_.note = std::string("the OPF before the study failed: ") + e.what();
				if (type != "stability_assessment" && type != "stability_assesment")
					std::cerr << "[WARN] " << type << " continues at each device's own (parameter) operating point, "
						"not at an OPF result; this step is not counted as failed.\n";
				// eigen_analysis / certificate fall back to each device's own
				// operating point, so only stability_assessment counts this as a failure.
				if (type == "stability_assessment" || type == "stability_assesment") {
					++failures;
				}
				else {
					opfAlreadyRun = true;  // do not retry before every later analysis step
				}
			}
		}

		// After an OPF on a network with generators the studies re-solve the operating point with the
		// power flow of the dynamic network at the OPF dispatch (generator P and V, converter set-points). The
		// OPF solves its own model of the network; its point is not an operating point of
		// the dynamic network: the modes at s = 0 of the machine areas move off the origin, and the count
		// shows right-half-plane poles (opf_double_area: 3). "operating_point": "opf" keeps the OPF point.
		if (isStability && !pfPoint && opfSolved && opChoice != "parameters" && opChoice != "opf") {
			bool hasGenerator = false;
			for (const auto& [id, element] : network.getElements())
				if (dynamic_cast<Generator*>(element)) { hasGenerator = true; break; }
			if (hasGenerator) {
				std::cout << "[NOTE] " << type << ": operating point re-solved by the power flow of the dynamic network at the "
					"OPF dispatch (\"operating_point\": \"opf\" keeps the OPF point).\n";
				try {
					applyPowerFlowOperatingPoint(calc, network, simulationConfig);
					opInfo_.source = "power_flow at the OPF dispatch";
					opInfo_.vscControl = opfVscControl;
				}
				catch (const std::exception& e) {
					std::cerr << "[WARN] " << type << ": that power flow failed (" << e.what() << "); the OPF point is used.\n";
					opInfo_.source = "opf";
					opInfo_.vscControl = opfVscControl;
					opInfo_.note = std::string("the power flow at the OPF dispatch failed: ") + e.what();
				}
			}
		}

		try {
			it->second(calc, network, simulationConfig);
			if (type == "power_flow" || type == "opf") {
				opfAlreadyRun = true;
				opfSolved = true;
				opfVscControl = calc.value("vsc_control", true) ? 1 : 0;
			}
		}
		catch (const std::exception& e) {
			std::cerr << "[WARN] Computation '" << type << "' failed: " << e.what() << '\n';
			++failures;
		}
	}
	return failures;
}
