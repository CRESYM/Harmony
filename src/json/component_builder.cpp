/**
 * @file component_builder.cpp
 * @brief Implementation of JSON-based Element factory (ComponentBuilder).
 */
#include "component_builder.h"
#include "named_blocks.h"

#include <algorithm>
#include <complex>
#include <map>
#include <symengine/matrix.h>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace {

// "ideal_transformer": { "grid_voltage": V }: ideal unit transformer between the unit terminal and a bus of
// nominal line-to-line RMS voltage V. The flat key "grid_voltage" (deltas 17-19) is still read.
template <class Unit>
void applyIdealTransformer(Unit* unit, const JSON& comp, const JsonParameterTable& params) {
	if (comp.contains("ideal_transformer") && comp.at("ideal_transformer").contains("grid_voltage"))
		unit->setGridVoltage(params.resolveScalar(comp.at("ideal_transformer").at("grid_voltage"), "ideal_transformer.grid_voltage"));
	else if (comp.contains("grid_voltage"))
		unit->setGridVoltage(params.resolveScalar(comp.at("grid_voltage"), "grid_voltage"));
}

std::map<std::string, double> readOpfInfo(const JSON& comp, const JsonParameterTable& params) {
	std::map<std::string, double> info;
	if (!comp.contains("opf_info") || !comp.at("opf_info").is_object()) {
		return info;
	}
	for (auto it = comp.at("opf_info").begin(); it != comp.at("opf_info").end(); ++it) {
		info[it.key()] = params.resolveScalar(it.value(), "opf_info");
	}
	return info;
}

void applyOpfInfo(Element* element, const JSON& comp, const JsonParameterTable& params) {
	if (!comp.contains("opf_info")) {
		return;
	}
	auto info = readOpfInfo(comp, params);
	if (!info.empty()) {
		element->setOPFInfo(info);
	}
}

} // namespace


std::unique_ptr<Element> ComponentBuilder::buildFromJSON(
	const JSON& comp,
	const unsigned int i,
	const JsonParameterTable& params)
{
	std::string comptype = "unknown";

	try {
		findNonEmptyString("type", comp);
		findNonEmptyString("id", comp);

		comptype = comp["type"];
		std::transform(comptype.begin(), comptype.end(), comptype.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });

		Element* raw = nullptr;
		if (comptype == "load") { raw = buildLoad(comp, params); }
		else if (comptype == "load_pq") { raw = buildLoadPQ(comp, params); }
		else if (comptype == "ac_source") { raw = buildACSource(comp, params); }
		else if (comptype == "generator") { raw = buildGenerator(comp, params); }
		else if (comptype == "dc_source") { raw = buildDCSource(comp, params); }
		else if (comptype == "capacitor") { raw = buildCapacitor(comp, params); }
		else if (comptype == "inductor") { raw = buildInductor(comp, params); }
		else if (comptype == "resistor") { raw = buildResistor(comp, params); }
		else if (comptype == "impedance") { raw = buildImpedance(comp, params); }
		else if (comptype == "admittance") { raw = buildAdmittance(comp, params); }
		else if (comptype == "switch") { raw = buildSwitch(comp); }
		else if (comptype == "transmission_line") { raw = buildTransmissionLine(comp, params); }
		else if (comptype == "pi_line") { raw = buildPiLine(comp, params); }
		else if (comptype == "cable") { raw = buildCable(comp, params); }
		else if (comptype == "overhead_line") { raw = buildOverheadLine(comp, params); }
		else if (comptype == "mmc") { raw = buildMMC(comp, params); }
		else if (comptype == "2lc") { raw = buildTwoLC(comp, params); }
		else if (comptype == "pv_plant") { raw = buildPVplant(comp, params); }
		else if (comptype == "wt4_plant") { raw = buildWT4plant(comp, params); }
		else if (comptype == "wt3_plant") { raw = buildWT3plant(comp, params); }
		else if (comptype == "transformer_real") { raw = buildTransformerReal(comp, params); }
		else if (comptype == "transformer_classic") { raw = buildTransformerClassic(comp, params); }
		else if (comptype == "transformer_yy") { raw = buildTransformerYY(comp, params); }
		else if (comptype == "transformer_yy_real") { raw = buildTransformerYYReal(comp, params); }
		else if (comptype == "transformer_deltay") { raw = buildTransformerDeltaY(comp, params); }
		else if (comptype == "transformer_deltay_real") { raw = buildTransformerDeltaYReal(comp, params); }
		else if (comptype == "transformer_ydelta") { raw = buildTransformerYDelta(comp, params); }
		else if (comptype == "transformer_ydelta_real") { raw = buildTransformerYDeltaReal(comp, params); }
		else if (comptype == "transformer_deltadelta") { raw = buildTransformerDeltaDelta(comp, params); }
		else if (comptype == "transformer_deltadelta_real") { raw = buildTransformerDeltaDeltaReal(comp, params); }
		else {
			throw std::invalid_argument("unknown type '" + comptype + "'");
		}

		// A pi line is one lumped section in every study: no ladder settings.
		if (dynamic_cast<PiLine*>(raw)) {
			for (const char* key : { "sections", "fit_frequency", "line_model", "wideband_max_frequency", "wideband_poles",
				"front_damping", "dc_resistance_scale" })
				if (comp.contains(key))
					throw std::invalid_argument(std::string("'") + key + "' does not apply to a pi_line (one lumped pi section); "
						"use transmission_line for a distributed line");
		}
		// Lines: optional lumped-ladder settings for the network state-space model (DQsym).
		else if (auto* ladder = dynamic_cast<LadderLine*>(raw)) {
			const int sections = comp.contains("sections")
				? static_cast<int>(params.resolveScalar(comp.at("sections"), "sections")) : 0;
			const double fit = comp.contains("fit_frequency")
				? params.resolveScalar(comp.at("fit_frequency"), "fit_frequency") : 0.0;
			ladder->setLadderOptions(sections, fit);
			// "line_model": "ladder" (default) | "wideband"
			if (comp.contains("line_model")) {
				const std::string model = comp.at("line_model").get<std::string>();
				if (model != "ladder" && model != "wideband")
					throw std::invalid_argument("'line_model' must be \"ladder\" or \"wideband\"");
				ladder->setLineModel(model == "wideband",
					comp.contains("wideband_max_frequency") ? params.resolveScalar(comp.at("wideband_max_frequency"), "wideband_max_frequency") : 0.0,
					comp.contains("wideband_poles") ? static_cast<int>(params.resolveScalar(comp.at("wideband_poles"), "wideband_poles")) : 0);
			}
			// "front_damping" (0 = off): damps the ladder cut-off for travelling-wave fronts (wideband model)
			if (comp.contains("front_damping")) {
				const double g = params.resolveScalar(comp.at("front_damping"), "front_damping");
				if (!(g >= 0.0) || g > 0.9) throw std::invalid_argument("'front_damping' must be between 0 and 0.9");
				ladder->setFrontDamping(g);
			}
			// "dc_resistance_scale" (wideband model): scales the fit's DC resistance
			if (comp.contains("dc_resistance_scale")) {
				const double k = params.resolveScalar(comp.at("dc_resistance_scale"), "dc_resistance_scale");
				if (!(k > 0.5) || k > 2.0) throw std::invalid_argument("'dc_resistance_scale' must be between 0.5 and 2");
				ladder->setDcResistanceScale(k);
			}
		}
		// Transformers: "neutral_primary" / "neutral_secondary": "grounded" (default) | "floating" for a star winding.
		if (auto* tr = dynamic_cast<Transformer_base*>(raw)) {
			auto neutral = [&](const char* key) {
				if (!comp.contains(key)) return false;
				const std::string v = comp.at(key).get<std::string>();
				if (v != "grounded" && v != "floating")
					throw std::invalid_argument(std::string("'") + key + "' must be \"grounded\" or \"floating\"");
				return v == "floating";
			};
			tr->setFloatingNeutral(neutral("neutral_primary"), neutral("neutral_secondary"));
		}
		// OPF data (bus/branch/generator rows) may be attached to any component.
		applyOpfInfo(raw, comp, params);

		return std::unique_ptr<Element>(raw);
	}
	catch (const std::invalid_argument& e) {
		std::cerr << e.what();
		throw std::invalid_argument(
			"ERROR: unable to create component [" + std::to_string(i) + "] of type " + comptype + ".\n");
	}
}


void ComponentBuilder::checkNamedComponent(const JSON& comp, const std::string& type, const JsonParameterTable& params) {
	std::unique_ptr<Element> e;
	try {
		if (type == "mmc") e.reset(buildMMC(comp, params));
		else if (type == "2lc") e.reset(buildTwoLC(comp, params));
		else if (type == "pv_plant") e.reset(buildPVplant(comp, params));
		else if (type == "wt4_plant") e.reset(buildWT4plant(comp, params));
		else if (type == "wt3_plant") e.reset(buildWT3plant(comp, params));
	}
	catch (const std::invalid_argument&) {
		throw;
	}
	catch (const std::exception& ex) {
		throw std::invalid_argument(ex.what());
	}
}


std::vector<double> ComponentBuilder::readNumericArray(
	const JSON& comp,
	const std::string& key,
	const JsonParameterTable& params)
{
	findNumericOrReferenceArray(key, comp, params);
	return params.resolveArray(comp.at(key), ("'" + key + "'").c_str());
}


DenseMatrix ComponentBuilder::readDenseMatrixValues(
	const JSON& comp,
	const std::string& key,
	const JsonParameterTable& params)
{
	const auto values = readNumericArray(comp, key, params);
	DenseMatrix matrix(1, static_cast<unsigned>(values.size()));
	for (size_t i = 0; i < values.size(); ++i) {
		matrix.set(0, static_cast<unsigned>(i), real_double(values[i]));
	}
	return matrix;
}


double ComponentBuilder::readScalarField(
	const JSON& comp,
	const std::string& key,
	const JsonParameterTable& params)
{
	findScalar(key, comp, params);
	return params.resolveScalar(comp.at(key), ("'" + key + "'").c_str());
}


std::vector<double> ComponentBuilder::readVoltageVector(const JSON& comp, const JsonParameterTable& params) {
	if (comp.at("voltage").is_number() || JsonParameterTable::isReference(comp.at("voltage"))) {
		return { readScalarField(comp, "voltage", params) };
	}
	if (comp.at("voltage").is_array()) {
		findNumericOrReferenceArray("voltage", comp, params);
		return params.resolveArray(comp.at("voltage"), "'voltage'");
	}
	throw std::invalid_argument("ERROR: 'voltage' must be a number, parameter name, or numeric array.\n");
}


Capacitor* ComponentBuilder::buildCapacitor(const JSON& comp, const JsonParameterTable& params) {
	return new Capacitor(comp["id"], comp["location"], comp["pins"], readNumericArray(comp, "values", params));
}

Inductor* ComponentBuilder::buildInductor(const JSON& comp, const JsonParameterTable& params) {
	return new Inductor(comp["id"], comp["location"], comp["pins"], readNumericArray(comp, "values", params));
}

Resistor* ComponentBuilder::buildResistor(const JSON& comp, const JsonParameterTable& params) {
	return new Resistor(comp["id"], comp["location"], comp["pins"], readNumericArray(comp, "values", params));
}

Impedance* ComponentBuilder::buildImpedance(const JSON& comp, const JsonParameterTable& params) {
	const int pins = comp["pins"].get<int>();
	if (comp.contains("complex")) {
		const auto z = readNumericArray(comp, "complex", params);
		if (z.size() != 2) {
			throw std::invalid_argument("impedance 'complex' must contain [R, X]");
		}
		return new Impedance(
			comp["id"], comp["location"], pins,
			std::complex<double>(z[0], z[1]));
	}

	const auto values = readNumericArray(comp, "values", params);
	if (values.size() == 1u) {
		return new Impedance(comp["id"], comp["location"], pins, values[0]);
	}
	return new Impedance(comp["id"], comp["location"], pins, values);
}

Admittance* ComponentBuilder::buildAdmittance(const JSON& comp, const JsonParameterTable& params) {
	return new Admittance(comp["id"], comp["location"], comp["pins"], readDenseMatrixValues(comp, "values", params));
}

Load* ComponentBuilder::buildLoad(const JSON& comp, const JsonParameterTable& params) {
	return new Load(comp["id"], comp["location"], comp["pins"], readNumericArray(comp, "values", params));
}

LoadPQ* ComponentBuilder::buildLoadPQ(const JSON& comp, const JsonParameterTable& params) {
	return new LoadPQ(comp["id"], comp["location"], comp["pins"], readNumericArray(comp, "values", params));
}

AC_source* ComponentBuilder::buildACSource(const JSON& comp, const JsonParameterTable& params) {
	findScalar("voltage", comp, params);
	const auto values = readNumericArray(comp, "values", params);
	const double voltage = readScalarField(comp, "voltage", params);
	AC_source* src = nullptr;
	if (values.size() == 1u) {
		src = new AC_source(comp["id"], comp["location"], comp["pins"], voltage, values[0]);
	}
	else {
		src = new AC_source(comp["id"], comp["location"], comp["pins"], voltage, values);
	}
	if (comp.contains("angle"))   // degrees; DQsym only (the frequency-domain studies do not depend on it)
		src->setAngle(readScalarField(comp, "angle", params) * 3.14159265358979323846 / 180.0);
	applyOpfInfo(src, comp, params);
	return src;
}

Generator* ComponentBuilder::buildGenerator(const JSON& comp, const JsonParameterTable& params) {
	// Synchronous generator (PSCAD-style dq machine). "values" of the former phasor model are
	// accepted and ignored; "machine", "exciter", "governor", "operating_point" are optional.
	findScalar("voltage", comp, params);
	const double voltage = readScalarField(comp, "voltage", params);
	if (comp.value("pins", 3) != 3)
		throw std::invalid_argument("generator must be three-phase (\"pins\": 3)");
	auto num = [&](const JSON& obj, const char* key, double fallback) {
		return obj.contains(key) ? params.resolveScalar(obj.at(key), key) : fallback;
	};
	const JSON empty = JSON::object();
	const JSON& opf = comp.contains("opf_info") ? comp.at("opf_info") : empty;

	SgMachineData m;
	const JSON& mj = comp.contains("machine") ? comp.at("machine") : empty;
	// rating: S_MVA, else 1.1 x the largest OPF limit (Pmax, |Qmax|, |Qmin|), else 100 MVA.
	double sDefault = 100.0;
	{
		const double lim = std::max({ std::abs(num(opf, "Pmax", 0.0)), std::abs(num(opf, "Qmax", 0.0)), std::abs(num(opf, "Qmin", 0.0)) });
		if (lim > 0.0) sDefault = 1.1 * lim;
	}
	m.S = 1e6 * num(mj, "S_MVA", sDefault);
	m.V_ll = 1e3 * num(mj, "V_kV", voltage / 1e3);
	m.f = num(mj, "f_Hz", m.f);
	m.Ra = num(mj, "Ra", m.Ra); m.Xl = num(mj, "Xl", m.Xl);
	m.Xd = num(mj, "Xd", m.Xd); m.Xd_p = num(mj, "Xd_p", m.Xd_p); m.Xd_pp = num(mj, "Xd_pp", m.Xd_pp);
	m.Xq = num(mj, "Xq", m.Xq); m.Xq_p = num(mj, "Xq_p", m.Xq_p); m.Xq_pp = num(mj, "Xq_pp", m.Xq_pp);
	m.Td0_p = num(mj, "Td0_p", m.Td0_p); m.Td0_pp = num(mj, "Td0_pp", m.Td0_pp);
	m.Tq0_p = num(mj, "Tq0_p", m.Tq0_p); m.Tq0_pp = num(mj, "Tq0_pp", m.Tq0_pp);
	m.H = num(mj, "H", m.H); m.D = num(mj, "D", m.D);

	SgExciterData ex;
	if (comp.contains("exciter")) {
		const JSON& e = comp.at("exciter");
		ex.type = e.value("type", std::string("st1a"));
		if (ex.type == "ac1a") {   // IEEE 421.5 sample data of AC1A where not given
			ex.TR = 0.0; ex.TB = 0.0; ex.TC = 0.0; ex.KA = 400.0;
		}
		ex.TR = num(e, "TR", ex.TR); ex.TS = num(e, "TS", 0.0); ex.KA = num(e, "KA", ex.KA); ex.TA = num(e, "TA", ex.TA);
		ex.TC = num(e, "TC", ex.TC); ex.TB = num(e, "TB", ex.TB);
		ex.Efd_max = num(e, "Efd_max", ex.Efd_max); ex.Efd_min = num(e, "Efd_min", ex.Efd_min);
		ex.TE = num(e, "TE", ex.TE);
		ex.VA_max = num(e, "VA_max", ex.VA_max); ex.VA_min = num(e, "VA_min", ex.VA_min);
		ex.VR_max = num(e, "VR_max", ex.VR_max); ex.VR_min = num(e, "VR_min", ex.VR_min);
		ex.KE = num(e, "KE", ex.KE); ex.KF = num(e, "KF", ex.KF); ex.TF = num(e, "TF", ex.TF);
		ex.KC = num(e, "KC", ex.KC); ex.KD = num(e, "KD", ex.KD);
		ex.E1 = num(e, "E1", ex.E1); ex.SE1 = num(e, "SE1", ex.SE1); ex.E2 = num(e, "E2", ex.E2); ex.SE2 = num(e, "SE2", ex.SE2);
	}
	SgGovernorData gov;
	if (comp.contains("governor")) {
		const JSON& g = comp.at("governor");
		gov.type = g.value("type", std::string("tgov1"));
		gov.R = num(g, "R", gov.R); gov.T1 = num(g, "T1", gov.T1); gov.T2 = num(g, "T2", gov.T2);
		gov.T3 = num(g, "T3", gov.T3); gov.Vmax = num(g, "Vmax", gov.Vmax); gov.Vmin = num(g, "Vmin", gov.Vmin);
		gov.Dt = num(g, "Dt", gov.Dt);
		gov.r = num(g, "r", gov.r); gov.Tr = num(g, "Tr", gov.Tr); gov.Tf = num(g, "Tf", gov.Tf);
		gov.Tg = num(g, "Tg", gov.Tg); gov.Velm = num(g, "Velm", gov.Velm);
		gov.Gmax = num(g, "Gmax", gov.Gmax); gov.Gmin = num(g, "Gmin", gov.Gmin);
		gov.Tw = num(g, "Tw", gov.Tw); gov.At = num(g, "At", gov.At); gov.Dturb = num(g, "Dturb", gov.Dturb);
		gov.qNL = num(g, "qNL", gov.qNL);
	}
	SgPssData pss;
	if (comp.contains("pss")) {
		const JSON& q = comp.at("pss");
		pss.type = q.value("type", std::string("pss1a"));
		pss.Ks = num(q, "Ks", pss.Ks); pss.Tw = num(q, "Tw", pss.Tw);
		pss.T1 = num(q, "T1", pss.T1); pss.T2 = num(q, "T2", pss.T2); pss.T3 = num(q, "T3", pss.T3); pss.T4 = num(q, "T4", pss.T4);
		pss.Vs_max = num(q, "Vs_max", pss.Vs_max); pss.Vs_min = num(q, "Vs_min", pss.Vs_min);
		pss.Ks1 = num(q, "Ks1", pss.Ks1); pss.Ks2 = num(q, "Ks2", pss.Ks2); pss.Ks3 = num(q, "Ks3", pss.Ks3);
		pss.Tw1 = num(q, "Tw1", pss.Tw1); pss.Tw2 = num(q, "Tw2", pss.Tw2); pss.Tw3 = num(q, "Tw3", pss.Tw3); pss.Tw4 = num(q, "Tw4", pss.Tw4);
		pss.T6 = num(q, "T6", pss.T6); pss.T7 = num(q, "T7", pss.T7); pss.T8 = num(q, "T8", pss.T8); pss.T9 = num(q, "T9", pss.T9);
		pss.T10 = num(q, "T10", pss.T10); pss.T11 = num(q, "T11", pss.T11);
		pss.M = static_cast<int>(std::lround(num(q, "M", pss.M))); pss.N = static_cast<int>(std::lround(num(q, "N", pss.N)));
	}
	SgOperatingPoint op;
	const JSON& oj = comp.contains("operating_point") ? comp.at("operating_point") : empty;
	op.P = 1e6 * num(oj, "P_MW", 0.0);
	op.Q = 1e6 * num(oj, "Q_MVAr", 0.0);
	op.Vm = num(oj, "V_pu", voltage / m.V_ll) * m.V_ll * std::sqrt(2.0 / 3.0);
	op.theta = num(oj, "angle_deg", 0.0) * 3.14159265358979323846 / 180.0;

	Generator* gen = new Generator(comp["id"], comp["location"], voltage, m, ex, gov, op, pss);
	if (comp.contains("units")) gen->setUnits(params.resolveScalar(comp.at("units"), "units"));
	applyIdealTransformer(gen, comp, params);
	applyOpfInfo(gen, comp, params);
	return gen;
}

DC_source* ComponentBuilder::buildDCSource(const JSON& comp, const JsonParameterTable& params) {
	const auto voltages = readVoltageVector(comp, params);
	const double resistance = comp.contains("resistance")
		? readScalarField(comp, "resistance", params)
		: 0.0;
	if (voltages.size() == 1) {
		if (comp.contains("values")) {
			const auto z = readNumericArray(comp, "values", params);
			if (z.size() == 1) {
				return new DC_source(comp["id"], comp["location"], comp["pins"], voltages[0], z[0]);
			}
			return new DC_source(comp["id"], comp["location"], comp["pins"], voltages[0], z);
		}
		return new DC_source(comp["id"], comp["location"], comp["pins"], voltages[0], resistance);
	}
	if (comp.contains("values")) {
		const auto z = readNumericArray(comp, "values", params);
		if (z.size() == 1) {
			return new DC_source(comp["id"], comp["location"], comp["pins"], voltages, z[0]);
		}
		return new DC_source(comp["id"], comp["location"], comp["pins"], voltages, z);
	}
	return new DC_source(comp["id"], comp["location"], comp["pins"], voltages, resistance);
}

Switch* ComponentBuilder::buildSwitch(const JSON& comp) {
	const int pinCount = comp["pins"].get<int>();
	std::vector<bool> state(static_cast<size_t>(pinCount), true);
	if (comp.contains("state") && comp.at("state").is_array()) {
		const auto& arr = comp.at("state");
		for (size_t i = 0; i < arr.size() && i < state.size(); ++i) {
			state[i] = arr.at(i).get<bool>();
		}
	}
	else if (comp.contains("closed")) {
		const bool closed = comp.at("closed").get<bool>();
		std::fill(state.begin(), state.end(), closed);
	}
	return new Switch(comp["id"], comp["location"], pinCount, state);
}

TransmissionLine* ComponentBuilder::buildTransmissionLine(const JSON& comp, const JsonParameterTable& params) {
	return new TransmissionLine(comp["id"], comp["location"], comp["pins"], readNumericArray(comp, "values", params));
}

PiLine* ComponentBuilder::buildPiLine(const JSON& comp, const JsonParameterTable& params) {
	return new PiLine(comp["id"], comp["location"], comp["pins"], readNumericArray(comp, "values", params));
}

Cable* ComponentBuilder::buildCable(const JSON& comp, const JsonParameterTable& params) {
	std::map<string, Cable::Conductor*> conductors;
	for (const auto& c : comp.at("conductors")) {
		const std::string key = c.at("id").get<std::string>();
		conductors[key] = new Cable::Conductor(
			params.resolveScalar(c.value("ri", JSON(0.0)), "cable conductor ri"),
			params.resolveScalar(c.value("ro", JSON(0.0)), "cable conductor ro"),
			params.resolveScalar(c.value("resistivity", JSON(0.0)), "cable conductor resistivity"),
			params.resolveScalar(c.value("permeability", JSON(1.0)), "cable conductor permeability"),
			params.resolveScalar(c.value("area", JSON(0.0)), "cable conductor area"));
	}

	std::map<string, Cable::Insulator*> insulators;
	for (const auto& ins : comp.at("insulators")) {
		const std::string key = ins.at("id").get<std::string>();
		insulators[key] = new Cable::Insulator(
			params.resolveScalar(ins.value("ri", JSON(0.0)), "cable insulator ri"),
			params.resolveScalar(ins.value("ro", JSON(0.0)), "cable insulator ro"),
			params.resolveScalar(ins.value("permittivity", JSON(1.0)), "cable insulator permittivity"),
			params.resolveScalar(ins.value("permeability", JSON(1.0)), "cable insulator permeability"),
			params.resolveScalar(ins.value("inner_semiconductor_outer_radius", JSON(0.0)), "cable insulator inner_semiconductor_outer_radius"),
			params.resolveScalar(ins.value("outer_semiconductor_inner_radius", JSON(0.0)), "cable insulator outer_semiconductor_inner_radius"));
	}

	const auto& earthArr = comp.at("earth");
	std::tuple<double, double, double> earth = {
		params.resolveScalar(earthArr.at(0), "cable earth"),
		params.resolveScalar(earthArr.at(1), "cable earth"),
		params.resolveScalar(earthArr.at(2), "cable earth")
	};

	std::vector<std::pair<double, double>> positions;
	for (const auto& pos : comp.at("positions")) {
		positions.emplace_back(
			params.resolveScalar(pos.at(0), "cable position"),
			params.resolveScalar(pos.at(1), "cable position"));
	}

	return new Cable(
		comp["id"], comp["location"],
		comp.contains("pins") ? static_cast<int>(readScalarField(comp, "pins", params)) : 1,
		comp.at("cable_type").get<std::string>(),
		readScalarField(comp, "length", params),
		earth, conductors, insulators, positions);
}

Overhead_Line* ComponentBuilder::buildOverheadLine(const JSON& comp, const JsonParameterTable& params) {
	const auto& earthArr = comp.at("earth");
	const std::tuple<double, double, double> earth = {
		params.resolveScalar(earthArr.at(0), "overhead_line earth"),
		params.resolveScalar(earthArr.at(1), "overhead_line earth"),
		params.resolveScalar(earthArr.at(2), "overhead_line earth")
	};

	const JSON& cond = comp.at("conductor");
	params.validateNumericOrReferenceArray(cond.at("number_bundles"), "overhead_line conductor number_bundles");
	params.validateNumericOrReferenceArray(cond.at("geometry"), "overhead_line conductor geometry");
	const auto numbers = params.resolveArray(cond.at("number_bundles"), "overhead_line conductor number_bundles");
	std::vector<int> numbersInt;
	numbersInt.reserve(numbers.size());
	for (double n : numbers) {
		numbersInt.push_back(static_cast<int>(n));
	}
	const auto geometry = params.resolveArray(cond.at("geometry"), "overhead_line conductor geometry");
	const auto conductor = std::make_tuple(
		cond.at("organization").get<std::string>(),
		numbersInt,
		geometry,
		params.resolveScalar(cond.value("rc", JSON(0.0)), "overhead_line conductor rc"),
		params.resolveScalar(cond.value("Rdc", JSON(0.0)), "overhead_line conductor Rdc"),
		params.resolveScalar(cond.value("dsag", JSON(0.0)), "overhead_line conductor dsag"),
		params.resolveScalar(cond.value("dsb", JSON(0.0)), "overhead_line conductor dsb"));

	const JSON& gw = comp.at("groundwire");
	std::vector<double> gwGeo;
	if (gw.contains("geometry")) {
		params.validateNumericOrReferenceArray(gw.at("geometry"), "overhead_line groundwire geometry");
		gwGeo = params.resolveArray(gw.at("geometry"), "overhead_line groundwire geometry");
	}
	const auto groundwire = std::make_tuple(
		static_cast<int>(params.resolveScalar(gw.at("count"), "overhead_line groundwire count")),
		gwGeo,
		params.resolveScalar(gw.value("mu_g", JSON(1.0)), "overhead_line groundwire mu_g"));

	double length_m = 0.0;
	if (comp.contains("length") && comp.contains("length_km")) {
		throw std::invalid_argument(
			"ERROR: overhead_line has both 'length' (metres) and 'length_km'.\n");
	}
	if (comp.contains("length")) {
		length_m = readScalarField(comp, "length", params);
	}
	else if (comp.contains("length_km")) {
		length_m = readScalarField(comp, "length_km", params) * 1000.0;
	}
	else {
		throw std::invalid_argument(
			"ERROR: overhead_line requires 'length' (metres) or 'length_km'.\n");
	}

	// "absolute" organisation: bundle centres [[x, y], ...] in m before the sag correction
	std::vector<double> posX, posY;
	if (cond.contains("positions")) {
		const JSON& pos = cond.at("positions");
		if (!pos.is_array())
			throw std::invalid_argument("ERROR: overhead_line conductor 'positions' must be an array of [x, y] (m).\n");
		for (const auto& p : pos) {
			if (!p.is_array() || p.size() != 2)
				throw std::invalid_argument("ERROR: overhead_line conductor 'positions' must be an array of [x, y] (m).\n");
			posX.push_back(params.resolveScalar(p.at(0), "overhead_line conductor positions x"));
			posY.push_back(params.resolveScalar(p.at(1), "overhead_line conductor positions y"));
		}
	}

	auto* line = new Overhead_Line(
		comp["id"],
		comp.value("location", "AC1"),
		length_m,
		earth, conductor, groundwire, std::make_tuple(posX, posY));
	// shunt conductance per conductor [S/m]; default 1e-11 (PSCAD's line constants accept down to 1e-38)
	if (cond.contains("gc"))
		line->setShuntConductance(params.resolveScalar(cond.at("gc"), "overhead_line conductor gc"));
	// ideal transposition: equal self and equal mutual per-length impedances and potential coefficients
	if (comp.value("transposed", false))
		line->setTransposed();
	return line;
}

MMC* ComponentBuilder::buildMMC(const JSON& comp, const JsonParameterTable& params) {
	// named blocks "converter", "controllers", "filters" (named_blocks.h)
	const auto converterParams = named_blocks::groupVector(comp, "mmc", "converter", params);
	MMC* mmc = nullptr;
	if (named_blocks::hasGroup(comp, "mmc", "filters")) {
		mmc = new MMC(
			comp["id"], comp["location"], converterParams,
			named_blocks::groupVector(comp, "mmc", "controllers", params),
			named_blocks::groupVector(comp, "mmc", "filters", params));
	}
	else if (named_blocks::hasGroup(comp, "mmc", "controllers")) {
		mmc = new MMC(
			comp["id"], comp["location"], converterParams,
			named_blocks::groupVector(comp, "mmc", "controllers", params));
	}
	else {
		mmc = new MMC(comp["id"], comp["location"], converterParams);
	}
	if (comp.contains("control_options")) {
		const JSON& co = comp["control_options"];
		MMC::ControlOptions o;
		o.decoupling_at_pll_frequency = co.value("decoupling_frequency", std::string("pll")) != "nominal";
		o.decoupling_reactance = co.value("decoupling_reactance_ohm", -1.0);
		o.ccc_decoupling = co.value("ccc_decoupling", true);
		o.id_ref_max = co.value("id_ref_max_A", 0.0);
		o.iq_ref_max = co.value("iq_ref_max_A", 0.0);
		o.i_ref_max = co.value("i_ref_max_A", 0.0);
		o.freeze_above = co.value("freeze_above_A", 0.0);
		o.i_ref_d_priority = co.value("i_ref_priority", std::string("proportional")) == "d";
		o.modulation_max = co.value("modulation_max", 0.0);
		o.occ_pi_max = co.value("occ_pi_max_V", 0.0);
		o.occ_aw_gain = co.value("occ_aw_gain_S", 0.0);
		o.outer_aw_kaw = co.value("outer_aw_kaw", 0.0);
		o.outer_pi_max = co.value("outer_pi_max_A", 0.0);
		o.outer_q_pi_max = co.value("outer_q_pi_max_A", 0.0);
		o.outer_i_base = co.value("outer_i_base_A", 0.0);
		o.pll_dw_max = co.value("pll_dw_max_pu", 0.0);
		o.ccc_h3_on_base = co.value("ccc_h3_on_base", false);
		o.ccc_all_components = co.value("ccc_all_components", false);
		o.measurement_step_delay = co.value("measurement_step_delay", false);
		o.instantaneous_measurement = co.value("instantaneous_measurement", true);
		o.dqsym_modulation_delay = co.value("dqsym_modulation_delay", false);
		// CIGRE B4 control features, off by default
		o.outer_voltage_base = co.value("outer_voltage_base_V", 0.0);
		o.measurement_filter_f = co.value("measurement_filter_Hz", 0.0);
		o.measurement_filter_zeta = co.value("measurement_filter_zeta", 0.7);
		o.modulation_gain = co.value("modulation_gain", 1.0);
		o.third_harmonic = co.value("third_harmonic", 0.0);
		o.dc_droop = co.value("dc_droop_W_per_V", 0.0);
		o.dc_droop_ref = co.value("dc_droop_ref_V", 0.0);
		o.ac_zero_sequence = co.value("ac_zero_sequence", false);
		if (co.contains("dc_voltage_limiter")) {
			const JSON& l = co.at("dc_voltage_limiter");
			o.dc_vlim_gain = l.value("gain", 0.0);
			o.dc_vlim_low = l.value("low_pu", 0.95);
			o.dc_vlim_high = l.value("high_pu", 1.05);
			o.dc_vlim_S = l.value("S_base_VA", 0.0);
			o.dc_vlim_V = l.value("V_base_V", 0.0);
		}
		o.p_ref_max = co.value("p_ref_max_W", 0.0);
		if (co.contains("island_voltage_loop")) {
			const JSON& l = co.at("island_voltage_loop");
			o.isl_kp = l.value("kp", 0.0);
			o.isl_ti = l.value("ti_s", 0.0);
			o.isl_gain = l.value("gain", 1.0);
			o.isl_limit = l.value("limit_pu", 0.5);
			o.isl_meter_T = l.value("meter_T_s", 0.02);
			o.isl_v_base = l.value("V_base_V", 0.0);
			o.isl_vdc_base = l.value("Vdc_base_V", 0.0);
			o.isl_ff = l.value("feedforward", 0.5);
			o.isl_r = l.value("r_ohm", 0.0);
			o.isl_x = l.value("x_ohm", 0.0);
		}
		mmc->setControlOptions(o);
	}
	applyOpfInfo(mmc, comp, params);
	return mmc;
}

TwoLC* ComponentBuilder::buildTwoLC(const JSON& comp, const JsonParameterTable& params) {
	// named blocks "converter", "controllers", "filters" (named_blocks.h)
	const auto converterParams = named_blocks::groupVector(comp, "2lc", "converter", params);
	// the 2LC model has no open-loop form: without controllers its constructor indexed empty vectors (crash)
	if (!named_blocks::hasGroup(comp, "2lc", "controllers") || !comp.at("controllers").is_object()
		|| comp.at("controllers").empty())
		throw std::invalid_argument("ERROR: 2lc '" + comp["id"].get<std::string>()
			+ "' needs a non-empty 'controllers' block (pll, active_power or ac_voltage, occ, ...).\n");
	TwoLC* converter = nullptr;
	if (named_blocks::hasGroup(comp, "2lc", "filters")) {
		converter = new TwoLC(
			comp["id"], comp["location"], converterParams,
			named_blocks::groupVector(comp, "2lc", "controllers", params),
			named_blocks::groupVector(comp, "2lc", "filters", params));
	}
	else if (named_blocks::hasGroup(comp, "2lc", "controllers")) {
		converter = new TwoLC(
			comp["id"], comp["location"], converterParams,
			named_blocks::groupVector(comp, "2lc", "controllers", params));
	}
	else {
		converter = new TwoLC(comp["id"], comp["location"], converterParams);
	}
	applyOpfInfo(converter, comp, params);
	return converter;
}

PVplant* ComponentBuilder::buildPVplant(const JSON& comp, const JsonParameterTable& params) {
	// named blocks "plant", "controllers" (named_blocks.h)
	PVplant* plant = new PVplant(
		comp["id"], comp["location"],
		named_blocks::groupVector(comp, "pv_plant", "plant", params),
		named_blocks::groupVector(comp, "pv_plant", "controllers", params));
	if (comp.contains("units"))   // N identical units in parallel (park)
		plant->setUnits(params.resolveScalar(comp.at("units"), "units"));
	applyIdealTransformer(plant, comp, params);
	return plant;
}

WT4plant* ComponentBuilder::buildWT4plant(const JSON& comp, const JsonParameterTable& params) {
	// named blocks "plant", "controllers", "filters" (named_blocks.h)
	WT4plant* plant = new WT4plant(
		comp["id"], comp["location"],
		named_blocks::groupVector(comp, "wt4_plant", "plant", params),
		named_blocks::groupVector(comp, "wt4_plant", "controllers", params),
		named_blocks::groupVector(comp, "wt4_plant", "filters", params));
	if (comp.contains("units"))   // N identical units in parallel (park)
		plant->setUnits(params.resolveScalar(comp.at("units"), "units"));
	applyIdealTransformer(plant, comp, params);
	return plant;
}

WT3plant* ComponentBuilder::buildWT3plant(const JSON& comp, const JsonParameterTable& params) {
	// named blocks "plant", "controllers" (named_blocks.h)
	WT3plant* plant = new WT3plant(
		comp["id"], comp["location"],
		named_blocks::groupVector(comp, "wt3_plant", "plant", params),
		named_blocks::groupVector(comp, "wt3_plant", "controllers", params),
		named_blocks::groupVector(comp, "wt3_plant", "filters", params));
	if (comp.contains("units"))   // N identical units in parallel (park)
		plant->setUnits(params.resolveScalar(comp.at("units"), "units"));
	applyIdealTransformer(plant, comp, params);
	return plant;
}

std::vector<double> ComponentBuilder::readTransformerClassicValues(
	const JSON& comp,
	const JsonParameterTable& params)
{
	if (!comp.contains("values") || !comp["values"].is_object()) {
		throw std::invalid_argument("ERROR: transformer requires object 'values'.\n");
	}
	const JSON& v = comp["values"];
	findScalar("R_primary", v, params);
	findScalar("L_primary", v, params);
	findScalar("R_secondary", v, params);
	findScalar("L_secondary", v, params);
	findScalar("M", v, params);
	return {
		readScalarField(v, "R_primary", params),
		readScalarField(v, "L_primary", params),
		readScalarField(v, "R_secondary", params),
		readScalarField(v, "L_secondary", params),
		readScalarField(v, "M", params)
	};
}

std::vector<double> ComponentBuilder::readTransformerRealValues(
	const JSON& comp,
	const JsonParameterTable& params)
{
	if (!comp.contains("values") || !comp["values"].is_object()) {
		throw std::invalid_argument("ERROR: transformer requires object 'values'.\n");
	}
	const JSON& v = comp["values"];
	findScalar("R_primary", v, params);
	findScalar("L_primary", v, params);
	findScalar("R_secondary", v, params);
	findScalar("L_secondary", v, params);
	findScalar("turns_ratio", v, params);
	findScalar("phase_shift", v, params);

	const bool hasRm = v.contains("R_magnetizing");
	const bool hasLm = v.contains("L_magnetizing");
	if (hasRm != hasLm) {
		throw std::invalid_argument(
			"ERROR: R_magnetizing and L_magnetizing must both be provided.\n");
	}

	if (hasRm) {
		findScalar("R_magnetizing", v, params);
		findScalar("L_magnetizing", v, params);
		return {
			readScalarField(v, "R_primary", params),
			readScalarField(v, "L_primary", params),
			readScalarField(v, "R_secondary", params),
			readScalarField(v, "L_secondary", params),
			readScalarField(v, "R_magnetizing", params),
			readScalarField(v, "L_magnetizing", params),
			readScalarField(v, "turns_ratio", params),
			readScalarField(v, "phase_shift", params)
		};
	}

	return {
		readScalarField(v, "R_primary", params),
		readScalarField(v, "L_primary", params),
		readScalarField(v, "R_secondary", params),
		readScalarField(v, "L_secondary", params),
		readScalarField(v, "turns_ratio", params),
		readScalarField(v, "phase_shift", params)
	};
}

Transformer_real* ComponentBuilder::buildTransformerReal(const JSON& comp, const JsonParameterTable& params) {
	return new Transformer_real(comp["id"], comp["location"], comp["pins"], readTransformerRealValues(comp, params));
}

Transformer_classic* ComponentBuilder::buildTransformerClassic(const JSON& comp, const JsonParameterTable& params) {
	return new Transformer_classic(comp["id"], comp["location"], comp["pins"], readTransformerClassicValues(comp, params));
}

TransformerYY* ComponentBuilder::buildTransformerYY(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerYY(comp["id"], comp["location"], comp["pins"], readTransformerClassicValues(comp, params));
}

TransformerYY_real* ComponentBuilder::buildTransformerYYReal(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerYY_real(comp["id"], comp["location"], comp["pins"], readTransformerRealValues(comp, params));
}

TransformerDeltaY* ComponentBuilder::buildTransformerDeltaY(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerDeltaY(comp["id"], comp["location"], comp["pins"], readTransformerClassicValues(comp, params));
}

TransformerDeltaY_real* ComponentBuilder::buildTransformerDeltaYReal(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerDeltaY_real(comp["id"], comp["location"], comp["pins"], readTransformerRealValues(comp, params));
}

TransformerYDelta* ComponentBuilder::buildTransformerYDelta(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerYDelta(comp["id"], comp["location"], comp["pins"], readTransformerClassicValues(comp, params));
}

TransformerYDelta_real* ComponentBuilder::buildTransformerYDeltaReal(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerYDelta_real(comp["id"], comp["location"], comp["pins"], readTransformerRealValues(comp, params));
}

TransformerDeltaDelta* ComponentBuilder::buildTransformerDeltaDelta(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerDeltaDelta(comp["id"], comp["location"], comp["pins"], readTransformerClassicValues(comp, params));
}

TransformerDeltaDelta_real* ComponentBuilder::buildTransformerDeltaDeltaReal(const JSON& comp, const JsonParameterTable& params) {
	return new TransformerDeltaDelta_real(comp["id"], comp["location"], comp["pins"], readTransformerRealValues(comp, params));
}

void ComponentBuilder::findNumber(const std::string& key, const JSON& j) {
	if (!j.contains(key) || !j[key].is_number()) {
		throw std::invalid_argument("ERROR: missing or invalid '" + key + "' in component.\n");
	}
}


void ComponentBuilder::findScalar(const std::string& key, const JSON& j, const JsonParameterTable& params) {
	if (!j.contains(key)) {
		throw std::invalid_argument("ERROR: missing '" + key + "' in component.\n");
	}
	const JSON& value = j.at(key);
	if (value.is_number()) {
		return;
	}
	if (JsonParameterTable::isReference(value) && params.contains(value.get<std::string>())) {
		return;
	}
	throw std::invalid_argument("ERROR: missing or invalid '" + key + "' in component.\n");
}


void ComponentBuilder::findNonEmptyString(const std::string& key, const JSON& j) {
	if (!j.contains(key) || !j[key].is_string() || j[key].get<std::string>().empty()) {
		throw std::invalid_argument("ERROR: missing, invalid or empty '" + key + "' in component.\n");
	}
}


void ComponentBuilder::findNonEmptyNumericArray(const std::string& key, const JSON& j, int arraysize) {
	if (!j.contains(key) || !j[key].is_array() || j[key].empty()) {
		throw std::invalid_argument("ERROR: missing, invalid or empty '" + key + "' in component.\n");
	}
	for (size_t i = 0; i < j[key].size(); ++i) {
		if (!j[key][i].is_number()) {
			throw std::invalid_argument(
				"ERROR: '" + key + "' contains a non-numeric element at index " + std::to_string(i));
		}
	}
	if (arraysize != -1 && static_cast<int>(j[key].size()) != arraysize) {
		throw std::runtime_error(
			"ERROR: '" + key + "' must have exactly " + std::to_string(arraysize) + " elements.");
	}
}


void ComponentBuilder::findNumericOrReferenceArray(
	const std::string& key,
	const JSON& j,
	const JsonParameterTable& params,
	int arraysize)
{
	if (!j.contains(key)) {
		throw std::invalid_argument("ERROR: missing '" + key + "' in component.\n");
	}
	params.validateNumericOrReferenceArray(j.at(key), ("'" + key + "'").c_str(), arraysize);
}
