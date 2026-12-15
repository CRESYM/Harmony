/**
 * @file named_blocks.cpp
 * @brief Named-block JSON form of the MMC and WT4 plant, turned into the numeric vectors.
 */
#include "named_blocks.h"

#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace named_blocks {

namespace {

// Number of reference values each PI/P loop takes (the "n_ref" of the vector form).
const std::map<std::string, int>& wt4Refs() {
	static const std::map<std::string, int> m = {
		{ "pll", 1 }, { "dc_voltage", 1 }, { "active_power", 1 }, { "ac_voltage", 1 }, { "reactive_power", 1 },
		{ "machine_voltage", 1 }, { "occ", 2 }, { "msc", 2 }, { "pitch", 1 }, { "pll_machine", 1 }, { "msc_q", 1 } };
	return m;
}
const std::map<std::string, int>& pvRefs() {
	static const std::map<std::string, int> m = {
		{ "pll", 1 }, { "dc_voltage", 1 }, { "boost_power", 1 }, { "boost_voltage", 1 }, { "reactive_power", 1 },
		{ "occ", 2 } };
	return m;
}
const std::map<std::string, int>& wt3Refs() {
	static const std::map<std::string, int> m = {
		{ "pll_gsc", 1 }, { "pll_rsc", 1 }, { "dc_voltage", 1 }, { "gsc_q", 1 }, { "gsc", 2 }, { "active_power", 1 },
		{ "reactive_power", 1 }, { "ac_voltage", 1 }, { "rsc_d", 1 }, { "rsc_q", 1 }, { "pitch", 1 } };
	return m;
}
const std::map<std::string, int>& mmcRefs() {
	static const std::map<std::string, int> m = {
		{ "pll", 1 }, { "dc_voltage", 1 }, { "active_power", 1 }, { "ac_voltage", 1 }, { "reactive_power", 1 },
		{ "energy", 1 }, { "zcc", 1 }, { "occ", 2 }, { "ccc", 2 }, { "droop", 1 }, { "gfm", 4 } };
	return m;
}

bool isConverter(const std::string& type) { return type == "mmc" || type == "2lc"; }

void rejectUnknown(const JSON& obj, const std::vector<std::string>& names, const std::string& ctx) {
	if (!obj.is_object())
		throw std::invalid_argument(ctx + " must be an object");
	const std::set<std::string> known(names.begin(), names.end());
	for (auto it = obj.begin(); it != obj.end(); ++it) {
		if (!known.count(it.key())) {
			std::string list;
			for (const auto& n : names)
				list += (list.empty() ? "" : ", ") + n;
			throw std::invalid_argument(ctx + ": unknown name '" + it.key() + "' (allowed: " + list + ")");
		}
	}
}

double num(const JSON& obj, const char* key, double fallback, const JsonParameterTable& params, const std::string& ctx) {
	if (!obj.contains(key))
		return fallback;
	return params.resolveScalar(obj.at(key), (ctx + "." + key).c_str());
}

// plant / converter: named scalars in vector order; the first `required` are required
std::vector<double> scalarBlock(const JSON& block, const std::vector<std::string>& names, size_t required,
	const JsonParameterTable& params, const std::string& ctx) {
	rejectUnknown(block, names, ctx);
	std::vector<double> v;
	std::string missing;
	size_t last = 0;
	for (size_t k = 0; k < names.size(); ++k)
		if (block.contains(names[k]))
			last = k + 1;
	for (size_t k = 0; k < std::max(required, last); ++k) {
		if (block.contains(names[k]))
			v.push_back(params.resolveScalar(block.at(names[k]), (ctx + "." + names[k]).c_str()));
		else if (k < required)
			missing += (missing.empty() ? "" : ", ") + names[k];
		else
			v.push_back(0.0);   // optional value before a later one that is given: 0 = off
	}
	if (!missing.empty())
		throw std::invalid_argument(ctx + ": missing " + missing);
	return v;
}

// controllers: { loop: false | { "type": "PI"|"P", kp, ki, ref: number | [..] } }, "decoupling": true/false (wt4)
std::vector<double> controllerBlock(const JSON& block, const std::vector<std::string>& names,
	const std::map<std::string, int>& refs, const JsonParameterTable& params, const std::string& ctx) {
	rejectUnknown(block, names, ctx);
	std::vector<double> v;
	for (const auto& name : names) {
		const std::string c = ctx + "." + name;
		if (!block.contains(name) || block.at(name).is_null() || (block.at(name).is_boolean() && !block.at(name).get<bool>())) {
			v.push_back(0.0);
			continue;
		}
		const JSON& slot = block.at(name);
		if (name == "decoupling" || name == "cf_compensation") {   // WT4, 2LC: enable flag only
			if (!slot.is_boolean())
				throw std::invalid_argument(c + " must be true or false");
			v.push_back(1.0);
			continue;
		}
		if (!slot.is_object())
			throw std::invalid_argument(c + " must be an object { kp, ki, ref } or false");
		for (auto it = slot.begin(); it != slot.end(); ++it)
			if (it.key() != "type" && it.key() != "kp" && it.key() != "ki" && it.key() != "ref")
				throw std::invalid_argument(c + ": unknown key '" + it.key() + "' (allowed: type, kp, ki, ref)");
		const std::string kind = slot.value("type", std::string("PI"));
		if (kind != "PI" && kind != "P")
			throw std::invalid_argument(c + ".type must be \"PI\" or \"P\"");
		if (!slot.contains("kp"))
			throw std::invalid_argument(c + ": missing kp");
		if (kind == "PI" && !slot.contains("ki"))
			throw std::invalid_argument(c + ": missing ki");
		const int n = refs.at(name);
		std::vector<double> r(static_cast<size_t>(n), 0.0);
		if (slot.contains("ref")) {
			const JSON& rj = slot.at("ref");
			if (rj.is_array()) {
				if (static_cast<int>(rj.size()) != n)
					throw std::invalid_argument(c + ".ref needs " + std::to_string(n) + " values");
				r = params.resolveArray(rj, (c + ".ref").c_str());
			}
			else {
				if (n != 1)
					throw std::invalid_argument(c + ".ref needs " + std::to_string(n) + " values");
				r[0] = params.resolveScalar(rj, (c + ".ref").c_str());
			}
		}
		v.push_back(1.0);
		v.push_back(kind == "PI" ? 0.0 : 1.0);
		v.push_back(num(slot, "kp", 0.0, params, c));
		if (kind == "PI")
			v.push_back(num(slot, "ki", 0.0, params, c));
		v.push_back(static_cast<double>(n));
		v.insert(v.end(), r.begin(), r.end());
	}
	return v;
}

// PV: 22 base values, then either Rsr, Rsh (24) or the Source 2 module data (35, 36 with G, 37 with diode_ideality)
std::vector<double> pvPlantBlock(const JSON& block, const JsonParameterTable& params, const std::string& ctx) {
	std::vector<std::string> all = pvPlantNames();
	const std::vector<std::string>& ds = pvDatasheetNames();
	all.insert(all.end(), ds.begin(), ds.end());
	rejectUnknown(block, all, ctx);
	const std::vector<std::string>& base = pvPlantNames();   // 22 base + Rsr, Rsh
	std::vector<double> v;
	std::string missing;
	for (size_t k = 0; k < 22; ++k) {
		if (block.contains(base[k]))
			v.push_back(params.resolveScalar(block.at(base[k]), (ctx + "." + base[k]).c_str()));
		else
			missing += (missing.empty() ? "" : ", ") + base[k];
	}
	if (!missing.empty())
		throw std::invalid_argument(ctx + ": missing " + missing);
	const bool resistances = block.contains("Rsr") || block.contains("Rsh");
	bool datasheet = false;
	for (const auto& n : ds)
		datasheet = datasheet || block.contains(n);
	if (resistances && datasheet)
		throw std::invalid_argument(ctx + ": give either Rsr/Rsh or the module data (" + ds[0] + ", ...), not both");
	if (resistances) {
		v.push_back(num(block, "Rsr", 0.0, params, ctx));
		v.push_back(num(block, "Rsh", 0.0, params, ctx));
	}
	if (datasheet) {
		for (size_t k = 0; k + 2 < ds.size(); ++k) {   // the module data; G and diode_ideality are optional
			if (!block.contains(ds[k]))
				missing += (missing.empty() ? "" : ", ") + ds[k];
			else
				v.push_back(params.resolveScalar(block.at(ds[k]), (ctx + "." + ds[k]).c_str()));
		}
		if (!missing.empty())
			throw std::invalid_argument(ctx + ": module data incomplete, missing " + missing);
		const std::string& g_name = ds[ds.size() - 2];
		const std::string& ideality_name = ds.back();
		if (block.contains(g_name) || block.contains(ideality_name))
			v.push_back(block.contains(g_name) ? params.resolveScalar(block.at(g_name), (ctx + "." + g_name).c_str()) : 1000.0);
		if (block.contains(ideality_name))
			v.push_back(params.resolveScalar(block.at(ideality_name), (ctx + "." + ideality_name).c_str()));
	}
	return v;
}

// WT3: 40 values, or 43 with Rconv_ohm, Imag_pu, NLL_pu (all three)
std::vector<double> wt3PlantBlock(const JSON& block, const JsonParameterTable& params, const std::string& ctx) {
	const std::vector<std::string>& names = wt3PlantNames();
	rejectUnknown(block, names, ctx);
	JSON base = block;   // the 40 required values; the optional ones follow (Rconv_ohm, Imag_pu, NLL_pu; Sconv_VA, control_mode)
	for (size_t k = 40; k < names.size(); ++k)
		base.erase(names[k]);
	std::vector<double> v = scalarBlock(base, std::vector<std::string>(names.begin(), names.begin() + 40), 40, params, ctx);
	int extra = 0;
	for (size_t k = 40; k < 43; ++k)
		extra += block.contains(names[k]) ? 1 : 0;
	if (extra != 0 && extra != 3)
		throw std::invalid_argument(ctx + ": give all of Rconv_ohm, Imag_pu, NLL_pu or none");
	const bool gd = block.contains("gsc_delay_s");
	const bool go = gd || block.contains("gsc_only");
	const bool pr = go || block.contains("Prated_W");
	const bool tb = pr || block.contains("Ptorque_base_W");
	const bool brk = tb || block.contains("Rbrk_ohm");
	const bool mode = brk || block.contains("Sconv_VA") || block.contains("control_mode");
	if (mode && extra == 0)
		throw std::invalid_argument(ctx + ": Sconv_VA, control_mode, Rbrk_ohm, Ptorque_base_W and Prated_W need Rconv_ohm, Imag_pu and NLL_pu");
	for (size_t k = 40; extra == 3 && k < 43; ++k)
		v.push_back(params.resolveScalar(block.at(names[k]), (ctx + "." + names[k]).c_str()));
	if (mode) {   // absent = 0 (Sconv_VA: slip_max Smachine; control_mode: the default controls)
		v.push_back(num(block, "Sconv_VA", 0.0, params, ctx));
		v.push_back(num(block, "control_mode", 0.0, params, ctx));
	}
	if (brk)      // stator breaker on-resistance, absent = 0
		v.push_back(num(block, "Rbrk_ohm", 0.0, params, ctx));
	if (tb)       // base of the aerodynamic torque, absent = Smachine
		v.push_back(num(block, "Ptorque_base_W", 0.0, params, ctx));
	if (pr)       // rated power (base of the P and Q loops), absent = Pref
		v.push_back(num(block, "Prated_W", 0.0, params, ctx));
	if (go)       // grid-side converter alone (stator open, rotor-side converter blocked)
		v.push_back(num(block, "gsc_only", 0.0, params, ctx));
	if (gd)       // delay of the grid-side modulation (s)
		v.push_back(num(block, "gsc_delay_s", 0.0, params, ctx));
	return v;
}

int shapeCode(const JSON& s, const std::string& ctx) {
	if (s.is_number())
		return static_cast<int>(std::lround(s.get<double>()));
	const std::string name = s.get<std::string>();
	if (name == "low_pass") return 0;
	if (name == "high_reject") return 1;
	if (name == "moving_average") return 2;
	if (name == "lead_lag") return 3;
	if (name == "butterworth3") return 4;
	throw std::invalid_argument(ctx + ".shape must be low_pass, high_reject, moving_average, lead_lag or butterworth3");
}

// filters: WT4 { name: { shape, T, zeta, f [Hz] } (lead_lag: T, T_lead) }, MMC { name: { T, zeta, omega_n [rad/s] } }
std::vector<double> filterBlock(const JSON& block, const std::vector<std::string>& names, bool wt4,
	const JsonParameterTable& params, const std::string& ctx) {
	rejectUnknown(block, names, ctx);
	std::vector<double> v;
	for (const auto& name : names) {
		const std::string c = ctx + "." + name;
		if (!block.contains(name) || block.at(name).is_null() || (block.at(name).is_boolean() && !block.at(name).get<bool>())) {
			v.push_back(0.0);
			continue;
		}
		const JSON& slot = block.at(name);
		if (!slot.is_object())
			throw std::invalid_argument(c + " must be an object or false");
		const std::set<std::string> allowed = wt4
			? std::set<std::string>{ "shape", "T", "zeta", "f", "T_lead" }
			: std::set<std::string>{ "T", "zeta", "omega_n" };
		for (auto it = slot.begin(); it != slot.end(); ++it)
			if (!allowed.count(it.key()))
				throw std::invalid_argument(c + ": unknown key '" + it.key() + "'");
		v.push_back(1.0);
		v.push_back(num(slot, "T", 0.0, params, c));
		if (wt4) {
			const int shape = slot.contains("shape") ? shapeCode(slot.at("shape"), c) : 0;
			v.push_back(shape == 3 ? num(slot, "T_lead", num(slot, "zeta", 0.0, params, c), params, c)
				: num(slot, "zeta", 0.0, params, c));
			v.push_back(num(slot, "f", 0.0, params, c));
			v.push_back(static_cast<double>(shape));
		}
		else {
			v.push_back(num(slot, "zeta", 0.0, params, c));
			v.push_back(num(slot, "omega_n", 0.0, params, c));
		}
	}
	// trailing off slots are not needed
	return v;
}

}  // namespace

const std::vector<std::string>& wt4PlantNames() {
	static const std::vector<std::string> n = {
		"Pref", "Qref", "Vll_rms", "f_Hz", "theta", "Vdc", "Rf", "Lf", "Rs", "Ls", "psi",
		"pole_pairs", "omega_m", "Cdc", "k_ff", "radius", "rho", "v_wind", "v_cutin",
		"v_cutout", "pitch_min_deg", "pitch_max_deg", "J", "B", "Cf", "Rdamp", "Ldamp",
		"Cdamp", "f_meas", "R_chop", "V_chop", "i_max_pu", "m_max_pu",
		"Lq", "L_mr", "V_msc_max", "i_feedback", "L_ls", "R_kd", "L_kd", "R_kq", "L_kq", "T_dc_source",
		"msc_mode", "Cf_m", "Rdamp_m", "Ldamp_m", "Cdamp_m", "L_dec_m", "pitch_speed_gain", "P_aero_max_pu",
		"pitch_rate_deg_s", "R_mr", "S_rated_VA" };
	return n;
}
const std::vector<std::string>& mmcConverterNames() {
	static const std::vector<std::string> n = {
		"omega_0", "P_nom", "Q_nom", "theta_nom", "V_ac", "P_dc", "V_dc",
		"L_arm", "R_arm", "C_arm", "N_sm", "L_reactor", "R_reactor", "t_delay", "pade_order" };
	return n;
}
const std::vector<std::string>& twoLcConverterNames() {
	static const std::vector<std::string> n = {
		"omega_0", "P_nom", "Q_nom", "theta_nom", "V_ac", "P_dc", "V_dc",
		"L_reactor", "R_reactor", "t_delay", "pade_order",
		"C_f", "L_f2", "R_f2", "R_damp", "L_damp", "C_damp" };
	return n;
}
const std::vector<std::string>& twoLcControllerNames() {
	static const std::vector<std::string> n = {
		"pll", "dc_voltage", "active_power", "ac_voltage", "reactive_power", "energy", "zcc", "occ", "ccc",
		"droop", "gfm", "frequency_droop", "cf_compensation", "voltage_droop" };
	return n;
}
const std::vector<std::string>& twoLcFilterNames() {
	static const std::vector<std::string> n = { "pll_voltage", "ff_voltage", "power_meter", "voltage_meter" };
	return n;
}
const std::vector<std::string>& pvPlantNames() {
	static const std::vector<std::string> n = {
		"Pref", "Qref", "Ns", "Np", "n", "Isc", "Io", "Cpv", "Vdc", "Lboost", "Cdc",
		"L1", "R1", "Cf", "Rc", "L2", "Vll_rms", "f_Hz", "theta", "tau_boost", "Dmax", "k_ff",
		"Rsr", "Rsh" };
	return n;
}
const std::vector<std::string>& pvDatasheetNames() {
	static const std::vector<std::string> n = {
		"modules_series", "modules_parallel", "cells", "module_Voc", "module_Isc", "module_Vmpp", "module_Impp",
		"ct_isc_pct", "ct_voc_pct", "Tnoct_C", "Gnoct", "Vocnoct", "Tcell_C", "G", "diode_ideality" };
	return n;
}
const std::vector<std::string>& wt3PlantNames() {
	static const std::vector<std::string> n = {
		"Pref", "Qref", "Vll_rms", "f_Hz", "theta", "Vdc", "Smachine", "Vstator", "Vgsc",
		"Rs_pu", "Rr_pu", "Rc_pu", "Xm_pu", "Xls_pu", "Xlr_pu", "Xlc_pu", "Xrc_pu",
		"turns", "J", "D", "speed_pu", "slip_max", "Cdc", "Lgsc", "Lrsc", "f_cut",
		"radius", "rho", "v_wind", "v_cutin", "v_cutout", "pitch_min_deg",
		"pitch_max_deg", "rpm_nom", "Xl12", "Xl13", "Xl23", "CuL", "i_max_pu",
		"m_max_pu", "Rconv_ohm", "Imag_pu", "NLL_pu", "Sconv_VA", "control_mode", "Rbrk_ohm", "Ptorque_base_W", "Prated_W", "gsc_only", "gsc_delay_s" };
	return n;
}
const std::vector<std::string>& pvControllerNames() {
	static const std::vector<std::string> n = {
		"pll", "dc_voltage", "boost_power", "boost_voltage", "reactive_power", "occ", "decoupling" };
	return n;
}
const std::vector<std::string>& wt3ControllerNames() {
	static const std::vector<std::string> n = {
		"pll_gsc", "pll_rsc", "dc_voltage", "gsc_q", "gsc",
		"active_power", "reactive_power", "ac_voltage", "rsc_d", "rsc_q",
		"pitch", "decoupling" };
	return n;
}
const std::vector<std::string>& wt4ControllerNames() {
	static const std::vector<std::string> n = {
		"pll", "dc_voltage", "active_power", "ac_voltage", "reactive_power",
		"machine_voltage", "occ", "msc", "pitch", "decoupling", "pll_machine", "msc_q" };
	return n;
}
const std::vector<std::string>& wt4FilterNames() {
	static const std::vector<std::string> n = {
		"pll_voltage", "ff_voltage_d", "ff_voltage_q", "grid_current", "power_meter",
		"voltage_meter", "dc_voltage", "modulation_dc", "machine_voltage", "machine_current",
		"machine_voltage_q", "machine_voltage_meter" };
	return n;
}
const std::vector<std::string>& wt3FilterNames() {
	static const std::vector<std::string> n = {
		"gsc_voltage", "gsc_current", "rotor_current", "gsc_reactive_power", "dc_voltage", "modulation_dc",
		"rsc_power", "rsc_voltage" };
	return n;
}
const std::vector<std::string>& mmcControllerNames() {
	static const std::vector<std::string> n = {
		"pll", "dc_voltage", "active_power", "ac_voltage", "reactive_power", "energy", "zcc", "occ", "ccc",
		"droop", "gfm" };
	return n;
}
const std::vector<std::string>& mmcFilterNames() {
	static const std::vector<std::string> n = {
		"ac_voltage_dq", "ac_voltage", "active_power", "reactive_power", "dc_voltage" };
	return n;
}

bool usesNamedForm(const JSON& comp, const std::string& type) {
	const char* first = isConverter(type) ? "converter" : "plant";
	return comp.contains(first) || comp.contains("controllers") || comp.contains("filters");
}

bool hasGroup(const JSON& comp, const std::string& /*type*/, const std::string& group) {
	return comp.contains(group);
}

bool hasVectorForm(const JSON& comp) {
	for (const char* k : { "converter_params", "plant_params", "controller_params", "filter_params" })
		if (comp.contains(k))
			return true;
	return false;
}

std::string vectorFormMessage(const JSON& comp) {
	std::string keys;
	for (const char* k : { "converter_params", "plant_params", "controller_params", "filter_params" })
		if (comp.contains(k))
			keys += (keys.empty() ? "'" : ", '") + std::string(k) + "'";
	return "component '" + comp.value("id", std::string("?")) + "': " + keys
		+ " (numeric vectors) are no longer read; give the named blocks ('converter' or 'plant', 'controllers', "
		  "'filters'). python tools/convert_named_blocks.py <case.json> converts a case.";
}

std::vector<double> groupVector(const JSON& comp, const std::string& type, const std::string& group,
	const JsonParameterTable& params) {
	const std::string ctx = "component '" + comp.value("id", std::string("?")) + "' " + group;
	if (hasVectorForm(comp))
		throw std::invalid_argument(vectorFormMessage(comp));
	if (!comp.contains(group))
		return {};
	const JSON& block = comp.at(group);
	const bool conv = isConverter(type);   // the MMC and the 2LC share the controller list
	if ((group == "plant" && conv) || (group == "converter" && !conv))
		throw std::invalid_argument(ctx + ": not a block of " + type);
	if (group == "plant" || group == "converter") {
		if (type == "2lc")
			return scalarBlock(block, twoLcConverterNames(), 10, params, ctx);
		if (type == "mmc")
			return scalarBlock(block, mmcConverterNames(), 14, params, ctx);
		if (type == "pv_plant")
			return pvPlantBlock(block, params, ctx);
		if (type == "wt3_plant")
			return wt3PlantBlock(block, params, ctx);
		return scalarBlock(block, wt4PlantNames(), 33, params, ctx);
	}
	if (group == "controllers") {
		if (type == "2lc") {
			static const std::map<std::string, int> refs = [] {
				auto m = mmcRefs();
				m["frequency_droop"] = 1;
				m["voltage_droop"] = 1;
				m["gfm"] = 6;   // type, T_r, tau_f, damping, k2, tau_v
				return m;
			}();
			if (block.is_object() && block.contains("frequency_droop") && block.at("frequency_droop").is_object()
				&& block.at("frequency_droop").value("type", std::string("PI")) != "P")
				throw std::invalid_argument(ctx + ".frequency_droop: give \"type\": \"P\" (kp in W per rad/s, ref = frequency offset in rad/s)");
			if (block.is_object() && block.contains("voltage_droop") && block.at("voltage_droop").is_object()
				&& block.at("voltage_droop").value("type", std::string("PI")) != "P")
				throw std::invalid_argument(ctx + ".voltage_droop: give \"type\": \"P\" (kp in V per var, ref = Q reference in var)");
			return controllerBlock(block, twoLcControllerNames(), refs, params, ctx);
		}
		if (conv)
			return controllerBlock(block, mmcControllerNames(), mmcRefs(), params, ctx);
		if (type == "pv_plant")
			return controllerBlock(block, pvControllerNames(), pvRefs(), params, ctx);
		if (type == "wt3_plant")
			return controllerBlock(block, wt3ControllerNames(), wt3Refs(), params, ctx);
		return controllerBlock(block, wt4ControllerNames(), wt4Refs(), params, ctx);
	}
	if (group == "filters") {
		if (type == "mmc")
			return filterBlock(block, mmcFilterNames(), false, params, ctx);
		if (type == "wt4_plant")
			return filterBlock(block, wt4FilterNames(), true, params, ctx);
		if (type == "wt3_plant")
			return filterBlock(block, wt3FilterNames(), true, params, ctx);
		if (type == "2lc") {
			if (block.is_object())
				for (auto it = block.begin(); it != block.end(); ++it)
					if (it.value().is_object() && it.value().contains("shape")) {
						const int s = shapeCode(it.value().at("shape"), ctx + "." + it.key());
						if (s != 0 && s != 4)
							throw std::invalid_argument(ctx + "." + it.key() + ".shape: the 2LC filters are low_pass or butterworth3");
					}
			return filterBlock(block, twoLcFilterNames(), true, params, ctx);
		}
		throw std::invalid_argument(ctx + ": " + type + " has no measurement filters");
	}
	throw std::invalid_argument("unknown group " + group);
}

}  // namespace named_blocks
