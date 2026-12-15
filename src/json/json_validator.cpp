/**
 * @file json_validator.cpp
 * @brief Strict per-component JSON validation. The allowed keys of every object come from the input schema
 *        (schema/harmony-input.schema.json, embedded: Input_schema.h); the value checks are here.
 */
#include <set>
#include "json_validator.h"
#include "Input_schema.h"
#include "named_blocks.h"

#include "component_builder.h"
#include "json_parameters.h"

#include <cctype>
#include <cmath>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace {

/// Builds the converter or plant and discards it, so that its constructor's checks run in --validate.
void checkBuild(const JSON& comp, const std::string& type, const JsonParameterTable& params, const std::string& ctx) {
	try {
		ComponentBuilder::checkNamedComponent(comp, type, params);
	}
	catch (const std::invalid_argument& e) {
		std::string msg = e.what();
		while (!msg.empty() && (msg.back() == '\n' || msg.back() == ' ')) msg.pop_back();
		throw std::invalid_argument(ctx + ": " + msg + "\n");
	}
}

std::string lowerType(const JSON& comp) {
	std::string type = comp.at("type").get<std::string>();
	std::transform(type.begin(), type.end(), type.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return type;
}

void requireKeys(const JSON& j, const std::set<std::string>& keys, const char* context) {
	for (const auto& key : keys) {
		if (!j.contains(key)) {
			throw std::invalid_argument(std::string("ERROR: missing '") + key + "' in " + context + ".\n");
		}
	}
}

/** Pin count is fixed inside the C++ model; JSON must not supply `pins`. */
bool componentUsesJsonPins(const std::string& type) {
	return type != "overhead_line"
		&& type != "mmc"
		&& type != "2lc"
		&& type != "wt4_plant"
		&& type != "wt3_plant"
		&& type != "pv_plant"
		&& type != "cable";
}

/** `location` on the component is optional (builder supplies a default). */
bool componentRequiresJsonLocation(const std::string& type) {
	return type != "overhead_line";
}

/** Keys allowed on any component in addition to type-specific fields. */

JsonParameterTable mergedComponentParameters(
	const JsonParameterTable& rootParams,
	const JSON& comp,
	const char* componentId)
{
	JsonParameterTable params = rootParams;
	if (comp.contains("local_parameters")) {
		params.mergeFromObject(
			comp.at("local_parameters"),
			(std::string("local_parameters of component '") + componentId + "'").c_str());
	}
	return params;
}

void requireExclusiveValueSpec(
	const JSON& comp,
	const std::initializer_list<const char*> fields,
	const char* context)
{
	int count = 0;
	for (const char* field : fields) {
		if (comp.contains(field)) {
			++count;
		}
	}
	if (count == 0) {
		throw std::invalid_argument(
			std::string("ERROR: ") + context + " requires one of the value/expression fields.\n");
	}
	if (count > 1) {
		throw std::invalid_argument(
			std::string("ERROR: ") + context + " has multiple conflicting value/expression fields.\n");
	}
}

} // namespace


void JsonValidator::requireObject(const JSON& j, const char* context) {
	if (!j.is_object()) {
		throw std::invalid_argument(std::string("ERROR: expected object for ") + context + ".\n");
	}
}


void JsonValidator::rejectUnknownKeys(
	const JSON& j,
	const std::set<std::string>& allowed,
	const char* context)
{
	for (auto it = j.begin(); it != j.end(); ++it) {
		if (allowed.find(it.key()) == allowed.end()) {
			throw std::invalid_argument(
				std::string("ERROR: unknown key '") + it.key() + "' in " + context + ".\n");
		}
	}
}


void JsonValidator::validateRoot(const JSON& root) {
	requireObject(root, "root document");
	rejectUnknownKeys(root, harmony_schema::keys(""), "root document");

	JsonParameterTable rootParams;
	if (root.contains("parameters")) {
		JsonParameterTable::validateObject(root.at("parameters"), "parameters");
		rootParams.mergeFromObject(root.at("parameters"), "parameters");
	}

	validateSimulation(root.at("simulation"));
	// A case whose computations all read their network from src/data CSV files
	// (opf/power_flow with "case_name") needs no buses or components.
	bool csvCaseOnly = root.contains("computations") && root.at("computations").is_array()
		&& !root.at("computations").empty();
	if (csvCaseOnly) {
		for (const auto& c : root.at("computations")) {
			const std::string t = c.is_object() ? c.value("type", std::string()) : std::string();
			if (!((t == "opf" || t == "power_flow") && c.contains("case_name"))) csvCaseOnly = false;
		}
	}
	if (!root.at("buses").is_array() || (root.at("buses").empty() && !csvCaseOnly)) {
		throw std::invalid_argument("ERROR: 'buses' must be a non-empty array.\n");
	}
	if (!root.at("components").is_array() || (root.at("components").empty() && !csvCaseOnly)) {
		throw std::invalid_argument("ERROR: 'components' must be a non-empty array.\n");
	}

	unsigned i = 0;
	for (const auto& bus : root.at("buses")) {
		validateBus(bus, i++);
	}

	i = 0;
	for (const auto& comp : root.at("components")) {
		validateComponent(comp, i++, rootParams);
	}

	if (root.contains("computations")) {
		if (!root.at("computations").is_array()) {
			throw std::invalid_argument("ERROR: 'computations' must be an array.\n");
		}
		i = 0;
		for (const auto& calc : root.at("computations")) {
			validateComputation(calc, i++);
		}
	}

	// References between the sections (enabled buses and components only: the builder skips the others):
	// unique ids, connections to existing buses, computations naming existing components.
	std::set<std::string> busIds, compIds;
	for (const auto& bus : root.at("buses")) {
		if (bus.value("enabled", true) == false) continue;
		const std::string id = bus.at("id").get<std::string>();
		if (!busIds.insert(id).second)
			throw std::invalid_argument("ERROR: duplicate bus id '" + id + "'.\n");
	}
	for (const auto& comp : root.at("components")) {
		if (comp.value("enabled", true) == false) continue;
		const std::string id = comp.at("id").get<std::string>();
		if (!compIds.insert(id).second)
			throw std::invalid_argument("ERROR: duplicate component id '" + id + "' (each component needs its own id).\n");
		std::vector<JSON> conns;
		if (comp.contains("connected_buses") && comp.at("connected_buses").is_array())
			for (const auto& c : comp.at("connected_buses")) conns.push_back(c);
		else if (comp.contains("connected_bus") && comp.at("connected_bus").is_object())
			conns.push_back(comp.at("connected_bus"));
		for (const auto& c : conns) {
			if (!c.is_object() || !c.contains("bus_id") || !c.at("bus_id").is_string())
				throw std::invalid_argument("ERROR: a connection of component '" + id + "' needs a string 'bus_id'.\n");
			if (!busIds.count(c.at("bus_id").get<std::string>()))
				throw std::invalid_argument("ERROR: component '" + id + "' is connected to bus '"
					+ c.at("bus_id").get<std::string>() + "', which is not an (enabled) bus.\n");
		}
	}
	if (root.contains("computations")) {
		auto requireComponent = [&](const JSON& calc, const char* key, const JSON& v, unsigned index) {
			if (!v.is_string() || !compIds.count(v.get<std::string>()))
				throw std::invalid_argument("ERROR: computation[" + std::to_string(index) + "] '" + key + "' "
					+ v.dump() + " is not an (enabled) component.\n");
			(void)calc;
		};
		i = 0;
		for (const auto& c0 : root.at("computations")) {
			const unsigned index = i++;
			const JSON& calc = (c0.value("type", std::string()) == "stability_scan" && c0.contains("study")) ? c0.at("study") : c0;
			std::string type = c0.at("type").get<std::string>();
			std::transform(type.begin(), type.end(), type.begin(),
				[](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
			if (type == "stability_scan") type = "stability_assessment";
			if ((type == "y_matrix" || type == "y_matrx" || type == "y_matrix_hss") && calc.contains("component_id"))
				requireComponent(calc, "component_id", calc.at("component_id"), index);
			if (type == "stability_assessment" || type == "stability_assesment") {
				std::string loc = calc.contains("location") && calc.at("location").is_string() ? calc.at("location").get<std::string>() : "";
				std::transform(loc.begin(), loc.end(), loc.begin(),
					[](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
				if (calc.contains("cuts")) {
					for (const auto& cut : calc.at("cuts")) requireComponent(calc, "cuts.device", cut.at("device"), index);
				}
				else if (loc != "system") {
					if (!calc.contains("converter_id") || !calc.contains("location"))
						throw std::invalid_argument("ERROR: computation[" + std::to_string(index) + "] (stability_assessment) needs "
							"\"converter_id\" and \"location\" (AC, DC or device), \"location\": \"system\" or \"cuts\".\n");
					requireComponent(calc, "converter_id", calc.at("converter_id"), index);
				}
			}
		}
	}
}


namespace {
// OPF solver names; whether the solver is in this build is checked when the OPF runs.
void requireOpfSolver(const JSON& v, const char* what) {
	static const std::set<std::string> names = { "auto", "gurobi", "clarabel", "scip", "ipopt" };
	if (!v.is_string() || !names.count(v.get<std::string>()))
		throw std::invalid_argument(std::string("ERROR: ") + what + " must be one of \"auto\", \"gurobi\", \"clarabel\", \"scip\", \"ipopt\".\n");
}
// A frequency sweep: a list "frequencies" (Hz, non-zero, either sign), or a logarithmic grid 0 < start < end with "points" (>= 2) or
// "step" (which only sets the number of points, (end - start) / step + 1).
void validateFrequencyRange(const JSON& r, const char* what) {
	const std::string w(what);
	if (!r.is_object())
		throw std::invalid_argument("ERROR: " + w + " must be an object {start, end, points} or {frequencies}.\n");
	if (r.contains("frequencies")) {
		if (!r.at("frequencies").is_array() || r.at("frequencies").empty())
			throw std::invalid_argument("ERROR: " + w + ".frequencies must be a non-empty array of numbers (Hz).\n");
		for (const auto& f : r.at("frequencies"))
			// a listed frequency may be negative (Y(-f) for the sideband assembly of the unbalanced studies), not zero
			if (!f.is_number() || !std::isfinite(f.get<double>()) || f.get<double>() == 0.0)
				throw std::invalid_argument("ERROR: " + w + ".frequencies must be finite numbers other than 0 (Hz).\n");
		return;
	}
	for (const char* k : { "start", "end", "step" })
		if (r.contains(k) && !r.at(k).is_number())
			throw std::invalid_argument("ERROR: " + w + "." + k + " must be a number.\n");
	const double start = r.value("start", 1.0), end = r.value("end", 1000.0);
	if (!(start > 0.0) || !(end > start))
		throw std::invalid_argument("ERROR: " + w + " needs 0 < start < end (logarithmic grid), got start "
			+ std::to_string(start) + ", end " + std::to_string(end) + ".\n");
	if (r.contains("points") && !(r.at("points").is_number_integer() && r.at("points").get<int>() >= 2))
		throw std::invalid_argument("ERROR: " + w + ".points must be an integer >= 2.\n");
	if (r.contains("step") && !(r.at("step").get<double>() > 0.0))
		throw std::invalid_argument("ERROR: " + w + ".step must be > 0.\n");
}
}

void JsonValidator::validateSimulation(const JSON& sim) {
	requireObject(sim, "simulation");
	rejectUnknownKeys(sim, harmony_schema::keys("/$defs/simulation"), "simulation");
	if (sim.contains("csv_precision")) {
		const auto& p = sim.at("csv_precision");
		if (!p.is_number_integer() || p.get<int>() < 1 || p.get<int>() > 17)
			throw std::invalid_argument("ERROR: simulation.csv_precision must be an integer from 1 to 17.\n");
	}
	if (sim.contains("opf_solver")) requireOpfSolver(sim.at("opf_solver"), "simulation.opf_solver");
	if (sim.contains("frequency_range")) validateFrequencyRange(sim.at("frequency_range"), "simulation.frequency_range");
	if (sim.contains("omega") && !(sim.at("omega").is_number() && sim.at("omega").get<double>() > 0.0))
		throw std::invalid_argument("ERROR: simulation.omega must be a number > 0 (rad/s).\n");
}


void JsonValidator::validateBus(const JSON& bus, const unsigned index) {
	requireObject(bus, ("bus[" + std::to_string(index) + "]").c_str());
	rejectUnknownKeys(bus, harmony_schema::keys("/$defs/bus"), ("bus[" + std::to_string(index) + "]").c_str());
	if (bus.contains("opf_info") && !bus.at("opf_info").is_object())
		throw std::invalid_argument("ERROR: bus[" + std::to_string(index) + "].opf_info must be an object of numbers.\n");
	ComponentBuilder::findNonEmptyString("id", bus);
	ComponentBuilder::findNumber("pins", bus);
	if (!bus.at("pins").is_number_integer() || bus.at("pins").get<int>() < 1)
		throw std::invalid_argument("ERROR: bus[" + std::to_string(index) + "].pins must be an integer >= 1.\n");
}


void JsonValidator::validateByType(
	const JSON& comp,
	const std::string& type,
	const JsonParameterTable& params)
{
	const std::string ctx = "component '" + comp.at("id").get<std::string>() + "'";
	// allowed keys: the component's definition in the input schema
	const std::string def = harmony_schema::componentDefinition(type);
	if (def.empty())
		throw std::invalid_argument("ERROR: unknown component type '" + type + "'.\n");
	// the old vector form (controller_params, ...) gets its own message, with the converter script, before the
	// key check would only call its keys unknown
	if ((type == "mmc" || type == "2lc" || type == "pv_plant" || type == "wt4_plant" || type == "wt3_plant")
		&& named_blocks::hasVectorForm(comp))
		throw std::invalid_argument("ERROR: " + named_blocks::vectorFormMessage(comp) + "\n");
	rejectUnknownKeys(comp, harmony_schema::keys(def), ctx.c_str());
	auto blockKeys = [&](const std::string& name) { return harmony_schema::keys(def + "/properties/" + name); };

	if (type == "load" || type == "load_pq" || type == "capacitor" || type == "inductor"
		|| type == "resistor") {
		requireExclusiveValueSpec(comp, { "values" }, ctx.c_str());
		params.validateNumericOrReferenceArray(comp.at("values"), "'values'");
		return;
	}

	if (type == "impedance") {
		requireExclusiveValueSpec(comp, { "values", "complex" }, ctx.c_str());
		if (comp.contains("values")) {
			params.validateNumericOrReferenceArray(comp.at("values"), "'values'");
		}
		if (comp.contains("complex")) {
			params.validateNumericOrReferenceArray(comp.at("complex"), "'complex'", 2);
		}
		return;
	}

	if (type == "generator") {
		if (comp.contains("grid_voltage") && comp.contains("ideal_transformer"))
			throw std::invalid_argument(ctx + ": give 'ideal_transformer' only (the flat key 'grid_voltage' is its old form)");
		if (comp.contains("grid_voltage") && !(params.resolveScalar(comp.at("grid_voltage"), "grid_voltage") >= 0.0))
			throw std::invalid_argument(ctx + ": 'grid_voltage' must be >= 0");
		if (comp.contains("ideal_transformer")) {
			const JSON& it = comp.at("ideal_transformer");
			if (!it.is_object())
				throw std::invalid_argument(ctx + ": 'ideal_transformer' must be an object { \"grid_voltage\": V }");
			rejectUnknownKeys(it, blockKeys("ideal_transformer"), (ctx + " ideal_transformer").c_str());
			if (it.contains("grid_voltage") && !(params.resolveScalar(it.at("grid_voltage"), "ideal_transformer.grid_voltage") >= 0.0))
				throw std::invalid_argument(ctx + ": 'ideal_transformer.grid_voltage' must be >= 0");
		}
		if (comp.contains("units") && !(params.resolveScalar(comp.at("units"), "units") > 0.0))
			throw std::invalid_argument("ERROR: " + ctx + ": 'units' (number of identical parallel machines) must be > 0.\n");
		if (comp.contains("values"))
			params.validateNumericOrReferenceArray(comp.at("values"), "'values'");
		ComponentBuilder::findScalar("voltage", comp, params);
		if (comp.value("pins", 3) != 3)
			throw std::invalid_argument("ERROR: " + ctx + ": generator must be three-phase (\"pins\": 3).\n");
		auto checkBlock = [&](const char* name) {
			if (!comp.contains(name)) return;
			const JSON& b = comp.at(name);
			if (!b.is_object())
				throw std::invalid_argument("ERROR: " + ctx + ": '" + name + "' must be an object.\n");
			const std::set<std::string> keys = blockKeys(name);
			for (auto it = b.begin(); it != b.end(); ++it) {
				if (!keys.count(it.key()))
					throw std::invalid_argument("ERROR: " + ctx + ": unknown key '" + it.key() + "' in '" + name + "'.\n");
				if (it.key() == "type") {
					const std::string t = it.value().is_string() ? it.value().get<std::string>() : "";
					const std::string n(name);
					const bool ok = n == "exciter" ? (t == "none" || t == "st1a" || t == "sexs" || t == "ac1a")
						: n == "governor" ? (t == "none" || t == "tgov1" || t == "hygov")
						: (t == "none" || t == "pss1a" || t == "pss2b");
					if (!ok)
						throw std::invalid_argument("ERROR: " + ctx + ": " + name + " type must be "
							+ (n == "exciter" ? "\"none\", \"st1a\", \"sexs\" or \"ac1a\"" : n == "governor" ? "\"none\", \"tgov1\" or \"hygov\"" : "\"none\", \"pss1a\" or \"pss2b\"") + ".\n");
				}
				else
					params.resolveScalar(it.value(), it.key().c_str());
			}
		};
		checkBlock("machine");
		checkBlock("exciter");
		checkBlock("governor");
		checkBlock("pss");
		checkBlock("operating_point");
		return;
	}

	if (type == "ac_source") {
		params.validateNumericOrReferenceArray(comp.at("values"), "'values'");
		ComponentBuilder::findScalar("voltage", comp, params);
		return;
	}

	if (type == "dc_source") {
		if (!comp.contains("voltage")) {
			throw std::invalid_argument("ERROR: dc_source requires 'voltage'.\n");
		}
		return;
	}

	if (type == "admittance") {
		requireExclusiveValueSpec(comp, { "values" }, ctx.c_str());
		params.validateNumericOrReferenceArray(comp.at("values"), "'values'");
		return;
	}

	if (type == "switch") {
		if (!comp.contains("state") && !comp.contains("closed")) {
			throw std::invalid_argument("ERROR: switch requires 'state' or 'closed'.\n");
		}
		return;
	}

	if (type == "transmission_line" || type == "pi_line") {
		params.validateNumericOrReferenceArray(comp.at("values"), "'values'", 5);
		return;
	}

	if (type.rfind("transformer_", 0) == 0) {
		if (!comp.contains("values") || !comp.at("values").is_object()) {
			throw std::invalid_argument("ERROR: transformer requires object 'values'.\n");
		}
		return;
	}

	if (type == "cable") {
		requireKeys(comp, { "cable_type", "length", "earth", "conductors", "insulators", "positions" }, ctx.c_str());
		if (comp.contains("pins")) {
			ComponentBuilder::findScalar("pins", comp, params);
		}
		return;
	}

	if (type == "overhead_line") {
		requireKeys(comp, { "earth", "conductor", "groundwire" }, ctx.c_str());
		requireExclusiveValueSpec(comp, { "length", "length_km" }, ctx.c_str());
		if (comp.contains("length")) {
			ComponentBuilder::findScalar("length", comp, params);
		}
		if (comp.contains("length_km")) {
			ComponentBuilder::findScalar("length_km", comp, params);
		}

		const JSON& cond = comp.at("conductor");
		requireObject(cond, (std::string(ctx) + " conductor").c_str());
		rejectUnknownKeys(cond, blockKeys("conductor"), (std::string(ctx) + " conductor").c_str());
		requireKeys(cond, { "organization", "number_bundles", "geometry" },
			(std::string(ctx) + " conductor").c_str());

		const JSON& gw = comp.at("groundwire");
		requireObject(gw, (std::string(ctx) + " groundwire").c_str());
		rejectUnknownKeys(gw, blockKeys("groundwire"), (std::string(ctx) + " groundwire").c_str());
		requireKeys(gw, { "count" }, (std::string(ctx) + " groundwire").c_str());
		return;
	}

	if (type == "mmc" || type == "2lc") {
		if (!comp.contains("converter"))
			throw std::invalid_argument("ERROR: missing 'converter' in " + ctx + ".\n");
		// the named blocks: unknown names, missing values
		for (const char* g : { "converter", "controllers", "filters" })
			named_blocks::groupVector(comp, type, g, params);
		checkBuild(comp, type, params, ctx);
		if (comp.contains("control_options")) {
			if (type != "mmc")
				throw std::invalid_argument(ctx + ": 'control_options' is only supported for mmc.\n");
			const JSON& co = comp.at("control_options");
			if (!co.is_object())
				throw std::invalid_argument(ctx + ": 'control_options' must be an object.\n");
			rejectUnknownKeys(co, blockKeys("control_options"), (ctx + " control_options").c_str());
			if (co.contains("island_voltage_loop")) {
				const JSON& l = co.at("island_voltage_loop");
				if (!l.is_object())
					throw std::invalid_argument(ctx + ": control_options.island_voltage_loop must be an object.\n");
				rejectUnknownKeys(l, harmony_schema::keys(def + "/properties/control_options/properties/island_voltage_loop"), (ctx + " island_voltage_loop").c_str());
				for (auto it = l.begin(); it != l.end(); ++it)
					if (!it.value().is_number())
						throw std::invalid_argument(ctx + ": control_options.island_voltage_loop." + it.key() + " must be a number.\n");
				if (!(l.value("ti_s", 0.0) > 0.0) || !(l.value("V_base_V", 0.0) > 0.0) || !(l.value("Vdc_base_V", 0.0) > 0.0) || !(l.value("meter_T_s", 0.02) > 0.0))
					throw std::invalid_argument(ctx + ": control_options.island_voltage_loop needs ti_s, V_base_V, Vdc_base_V > 0 (and meter_T_s > 0).\n");
				if (!comp.contains("controllers") || !comp.at("controllers").contains("gfm"))
					throw std::invalid_argument(ctx + ": control_options.island_voltage_loop needs the gfm controller.\n");
			}
			if (co.contains("dc_voltage_limiter")) {
				const JSON& l = co.at("dc_voltage_limiter");
				if (!l.is_object())
					throw std::invalid_argument(ctx + ": control_options.dc_voltage_limiter must be an object {gain, low_pu, high_pu, S_base_VA, V_base_V}.\n");
				rejectUnknownKeys(l, harmony_schema::keys(def + "/properties/control_options/properties/dc_voltage_limiter"), (ctx + " dc_voltage_limiter").c_str());
				for (auto it = l.begin(); it != l.end(); ++it)
					if (!it.value().is_number() || it.value().get<double>() < 0.0)
						throw std::invalid_argument(ctx + ": control_options.dc_voltage_limiter." + it.key() + " must be a number >= 0.\n");
				if (l.value("gain", 0.0) > 0.0 && !(l.value("S_base_VA", 0.0) > 0.0 && l.value("V_base_V", 0.0) > 0.0))
					throw std::invalid_argument(ctx + ": control_options.dc_voltage_limiter needs S_base_VA and V_base_V.\n");
			}
			if (co.contains("i_ref_priority")) {
				const auto& p = co.at("i_ref_priority");
				if (!p.is_string() || (p != "proportional" && p != "d"))
					throw std::invalid_argument(ctx + ": control_options.i_ref_priority must be \"proportional\" or \"d\".\n");
			}
			for (const char* bk : { "ccc_all_components", "measurement_step_delay", "instantaneous_measurement", "dqsym_modulation_delay" })
				if (co.contains(bk) && !co.at(bk).is_boolean())
					throw std::invalid_argument(ctx + ": control_options." + bk + " must be true or false.\n");
			if (co.contains("ccc_h3_on_base") && !co.at("ccc_h3_on_base").is_boolean())
				throw std::invalid_argument(ctx + ": control_options.ccc_h3_on_base must be true or false.\n");
			if (co.contains("ac_zero_sequence") && !co.at("ac_zero_sequence").is_boolean())
				throw std::invalid_argument(ctx + ": control_options.ac_zero_sequence must be true or false.\n");
			if (co.contains("decoupling_frequency")) {
				const auto& f = co.at("decoupling_frequency");
				if (!f.is_string() || (f != "pll" && f != "nominal"))
					throw std::invalid_argument(ctx + ": control_options.decoupling_frequency must be \"pll\" or \"nominal\".\n");
			}
			if (co.contains("ccc_decoupling") && !co.at("ccc_decoupling").is_boolean())
				throw std::invalid_argument(ctx + ": control_options.ccc_decoupling must be true or false.\n");
			for (const char* key : { "decoupling_reactance_ohm", "id_ref_max_A", "iq_ref_max_A", "i_ref_max_A", "freeze_above_A",
					"outer_voltage_base_V", "measurement_filter_Hz", "third_harmonic", "dc_droop_W_per_V", "dc_droop_ref_V", "p_ref_max_W", "modulation_max", "occ_pi_max_V", "occ_aw_gain_S", "pll_dw_max_pu",
					"outer_aw_kaw", "outer_pi_max_A", "outer_q_pi_max_A", "outer_i_base_A" }) {
				if (co.contains(key) && (!co.at(key).is_number() || co.at(key).get<double>() < 0.0))
					throw std::invalid_argument(ctx + ": control_options." + key + " must be a number >= 0.\n");
			}
			for (const char* key : { "measurement_filter_zeta", "modulation_gain" }) {
				if (co.contains(key) && (!co.at(key).is_number() || !(co.at(key).get<double>() > 0.0)))
					throw std::invalid_argument(ctx + ": control_options." + key + " must be a number > 0.\n");
			}
		}
		return;
	}

	if (type == "pv_plant" || type == "wt4_plant" || type == "wt3_plant") {
		if (type == "pv_plant" && comp.contains("filters"))
			throw std::invalid_argument(ctx + ": 'filters' is not used by pv_plant.\n");
		if (comp.contains("grid_voltage") && comp.contains("ideal_transformer"))
			throw std::invalid_argument(ctx + ": give 'ideal_transformer' only (the flat key 'grid_voltage' is its old form)");
		if (comp.contains("grid_voltage") && !(params.resolveScalar(comp.at("grid_voltage"), "grid_voltage") >= 0.0))
			throw std::invalid_argument(ctx + ": 'grid_voltage' must be >= 0");
		if (comp.contains("ideal_transformer")) {
			const JSON& it = comp.at("ideal_transformer");
			if (!it.is_object())
				throw std::invalid_argument(ctx + ": 'ideal_transformer' must be an object { \"grid_voltage\": V }");
			rejectUnknownKeys(it, blockKeys("ideal_transformer"), (ctx + " ideal_transformer").c_str());
			if (it.contains("grid_voltage") && !(params.resolveScalar(it.at("grid_voltage"), "ideal_transformer.grid_voltage") >= 0.0))
				throw std::invalid_argument(ctx + ": 'ideal_transformer.grid_voltage' must be >= 0");
		}
		requireKeys(comp, { "plant", "controllers" }, ctx.c_str());
		// the named blocks: unknown names, missing values
		for (const char* g : { "plant", "controllers", "filters" })
			named_blocks::groupVector(comp, type, g, params);
		checkBuild(comp, type, params, ctx);
		if (comp.contains("units") && !(params.resolveScalar(comp.at("units"), "units") > 0.0))
			throw std::invalid_argument("ERROR: " + ctx + ": 'units' (number of identical parallel units) must be > 0.\n");
		return;
	}

	throw std::invalid_argument("ERROR: unknown component type '" + type + "'.\n");
}


void JsonValidator::validateComponent(
	const JSON& comp,
	const unsigned index,
	const JsonParameterTable& rootParams)
{
	requireObject(comp, ("component[" + std::to_string(index) + "]").c_str());
	ComponentBuilder::findNonEmptyString("type", comp);
	ComponentBuilder::findNonEmptyString("id", comp);

	const std::string type = lowerType(comp);
	const std::string id = comp.at("id").get<std::string>();
	const JsonParameterTable params = mergedComponentParameters(rootParams, comp, id.c_str());

	if (componentRequiresJsonLocation(type)) {
		ComponentBuilder::findNonEmptyString("location", comp);
	}
	if (componentUsesJsonPins(type)) {
		ComponentBuilder::findNumber("pins", comp);
		if (!comp.at("pins").is_number_integer() || comp.at("pins").get<int>() < 1)
			throw std::invalid_argument("ERROR: component '" + id + "': 'pins' must be an integer >= 1.\n");
	}

	validateByType(comp, type, params);
}


void JsonValidator::validateComputation(const JSON& calc, const unsigned index) {
	const std::string ctx = "computation[" + std::to_string(index) + "]";
	requireObject(calc, ctx.c_str());
	if (calc.contains("type") && calc.at("type").is_string() && calc.at("type").get<std::string>() == "stability_scan") {
		// Stability boundary scan
		rejectUnknownKeys(calc, harmony_schema::keys("/$defs/c_stability_scan"), ctx.c_str());
		auto bad = [&](const std::string& what) { throw std::invalid_argument("ERROR: " + ctx + " (stability_scan): " + what + "\n"); };
		if (!calc.contains("variable") || !calc.at("variable").is_object()) bad("needs an object 'variable' {name, unit, start, end, points} or {name, unit, values}");
		const JSON& v = calc.at("variable");
		const std::set<std::string> variableKeys = harmony_schema::keys("/$defs/c_stability_scan/properties/variable");
		for (auto it = v.begin(); it != v.end(); ++it)
			if (!variableKeys.count(it.key()))
				bad("unknown key '" + it.key() + "' in 'variable'");
		const bool list = v.contains("values");
		if (list && (!v.at("values").is_array() || v.at("values").empty())) bad("'variable.values' must be a non-empty array of numbers");
		if (list) for (const auto& x : v.at("values")) if (!x.is_number()) bad("'variable.values' must be numbers");
		if (!list && !(v.contains("start") && v.at("start").is_number() && v.contains("end") && v.at("end").is_number()
			&& v.contains("points") && v.at("points").is_number_integer() && v.at("points").get<int>() >= 2))
			bad("'variable' needs numbers start, end and an integer points >= 2 (or a list 'values')");
		if (!calc.contains("set") || !calc.at("set").is_array() || calc.at("set").empty())
			bad("needs a non-empty array 'set' of {target, start, end} or {target, values}");
		for (const auto& e : calc.at("set")) {
			if (!e.is_object() || !e.contains("target") || !e.at("target").is_string() || e.at("target").get<std::string>().empty())
				bad("each 'set' entry needs a string 'target' (JSON pointer such as /components/2/units, or a parameter name)");
			static const std::set<std::string> setKeys = harmony_schema::keys("/$defs/c_stability_scan/properties/set/items");
			for (auto it = e.begin(); it != e.end(); ++it)
				if (!setKeys.count(it.key()))
					bad("unknown key '" + it.key() + "' in a 'set' entry (use target, start, end, values, integer)");
			const bool hasLin = e.contains("start") && e.at("start").is_number() && e.contains("end") && e.at("end").is_number();
			const bool hasVals = e.contains("values") && e.at("values").is_array();
			if (!hasLin && !hasVals) bad("a 'set' entry needs numbers start and end, or a list 'values'");
			if (hasVals && (!list || e.at("values").size() != v.at("values").size()))
				bad("'set' values need 'variable.values' of the same length");
			if (e.contains("integer") && !e.at("integer").is_boolean()) bad("'integer' must be a boolean");
		}
		if (calc.contains("criterion")) {
			const std::string c = calc.at("criterion").is_string() ? calc.at("criterion").get<std::string>() : "";
			if (c != "stable" && c != "min_distance" && c != "damping") bad("'criterion' must be \"stable\", \"min_distance\" or \"damping\"");
		}
		if (calc.contains("threshold") && !calc.at("threshold").is_number()) bad("'threshold' must be a number");
		if (calc.contains("bisect_steps") && (!calc.at("bisect_steps").is_number_integer() || calc.at("bisect_steps").get<int>() < 0))
			bad("'bisect_steps' must be an integer >= 0");
		if (calc.contains("plot") && !calc.at("plot").is_boolean()) bad("'plot' must be a boolean");
		if (!calc.contains("study") || !calc.at("study").is_object()) bad("needs an object 'study' (the stability_assessment at every value)");
		JSON study = calc.at("study");
		if (study.contains("type") && study.at("type") != "stability_assessment") bad("'study.type' must be stability_assessment");
		study["type"] = "stability_assessment";
		validateComputation(study, index);
		return;
	}
	rejectUnknownKeys(calc, harmony_schema::keys("/$defs/computation"), ctx.c_str());
	if (calc.contains("solver")) requireOpfSolver(calc.at("solver"), (ctx + ".solver").c_str());
	for (const char* key : { "system_check", "ac_dq_block", "require_passivity", "require_phase",
			"require_shifted", "require_nr_phase", "require_nr_zero_outside", "require_small_gain",
			"require_dw", "require_sector", "skip_opf", "vsc_control", "write_txt", "plot", "plot_result",
			"print_info", "include_dc", "misocp", "ac_polish", "exact_ac" }) {
		if (calc.contains(key) && !calc.at(key).is_boolean()) {
			throw std::invalid_argument(std::string("ERROR: computation '") + key + "' must be a boolean.\n");
		}
	}
	if (calc.contains("time_limit") && !(calc.at("time_limit").is_number() && calc.at("time_limit").get<double>() > 0.0))
		throw std::invalid_argument("ERROR: computation 'time_limit' must be a positive number (seconds).\n");
	for (const char* key : { "phase_limit_deg", "passivity_eps", "shift_delta", "gain_limit",
			"sector_alpha", "sector_beta" }) {
		if (calc.contains(key) && !calc.at(key).is_number()) {
			throw std::invalid_argument(std::string("ERROR: computation '") + key + "' must be a number.\n");
		}
	}
	if (!calc.contains("type") || !calc.at("type").is_string()) {
		throw std::invalid_argument("ERROR: computation requires string 'type'.\n");
	}
	{
		// the computation types of ComputationRunner::registerBuiltins (and stability_scan, checked above)
		static const std::set<std::string> types = { "y_matrix", "y_matrx", "y_matrix_hss", "network_summary",
			"print_connections", "stability_assessment", "stability_assesment", "power_flow", "opf", "dqsym",
			"time_domain", "equivalent_impedance", "state_space", "eigen_analysis", "certificate" };
		std::string t = calc.at("type").get<std::string>();
		std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (!types.count(t))
			throw std::invalid_argument("ERROR: " + ctx + ": unknown computation type '" + calc.at("type").get<std::string>() + "'.\n");
	}
	if (calc.contains("frequency_range")) validateFrequencyRange(calc.at("frequency_range"), (ctx + ".frequency_range").c_str());
	if (calc.contains("csv_file")
		&& (!calc.at("csv_file").is_string() || calc.at("csv_file").get<std::string>().empty())) {
		throw std::invalid_argument("ERROR: computation 'csv_file' must be a non-empty string.\n");
	}
	if (calc.contains("initial_state") && (!calc.at("initial_state").is_string() ||
		(calc.at("initial_state") != "zero" && calc.at("initial_state") != "steady_state"))) {
		throw std::invalid_argument("ERROR: computation 'initial_state' must be \"zero\" or \"steady_state\".\n");
	}
	if (calc.contains("setpoint_events")) {
		if (!calc.at("setpoint_events").is_array())
			throw std::invalid_argument("ERROR: computation 'setpoint_events' must be an array.\n");
		for (const auto& ev : calc.at("setpoint_events")) {
			if (!ev.is_object() || !ev.contains("component") || !ev.at("component").is_string() || !ev.contains("quantity")
				|| !ev.at("quantity").is_string() || !ev.contains("time") || !ev.at("time").is_number()
				|| (ev.contains("value") && !ev.at("value").is_number()) || (ev.contains("ramp") && !ev.at("ramp").is_number())
				|| (ev.contains("from") && !ev.at("from").is_number()) || (ev.contains("tau") && !ev.at("tau").is_number())
				|| (!ev.contains("value") && !ev.contains("from")
					&& !(ev.at("quantity").is_string() && ev.at("quantity") == "block_reset")))   // block_reset: no value
				throw std::invalid_argument("ERROR: each 'setpoint_events' entry needs component (id), quantity (\"P\", \"Q\", \"Vdc\", \"V\", \"x<k>\"), time, "
					"value and/or from (a missing value or from is the reference before the event), and optional ramp or tau (s).\n");
			static const std::set<std::string> eventKeys = harmony_schema::keys("/$defs/computation/properties/setpoint_events/items");
			for (auto it = ev.begin(); it != ev.end(); ++it)
				if (!eventKeys.count(it.key()))
					throw std::invalid_argument("ERROR: unknown key '" + it.key() + "' in a 'setpoint_events' entry.\n");
			const std::string q = ev.at("quantity").get<std::string>();
			// "x<k>": state k of a PV / wind plant (the columns of <id>_states.csv), to start from a state off the equilibrium
			const bool state = q.size() > 1 && q[0] == 'x' && q.find_first_not_of("0123456789", 1) == std::string::npos;
			if (q != "P" && q != "Q" && q != "Vdc" && q != "V" && q != "dc_droop" && q != "block_reset" && !state)
				throw std::invalid_argument("ERROR: 'setpoint_events' quantity must be \"P\", \"Q\", \"Vdc\" (MMC), \"dc_droop\" (droop gain of an MMC droop station, W/V), \"block_reset\" (one blocked step of an MMC: PI integrators 0, arm capacitor sums to the pre-charge voltage), \"V\" (generator, AC source, grid-forming MMC) or \"x<k>\" (state k of a PV / wind plant).\n");
		}
	}
	if (calc.contains("switch_events")) {
		if (!calc.at("switch_events").is_array())
			throw std::invalid_argument("ERROR: computation 'switch_events' must be an array.\n");
		for (const auto& ev : calc.at("switch_events"))
			if (!ev.is_object() || !ev.contains("component") || !ev.at("component").is_string() || !ev.contains("time")
				|| !ev.at("time").is_number() || (ev.contains("closed") && !ev.at("closed").is_boolean()))
				throw std::invalid_argument("ERROR: each 'switch_events' entry needs component (an impedance id), time and closed (true / false).\n");
		static const std::set<std::string> switchKeys = harmony_schema::keys("/$defs/computation/properties/switch_events/items");
		for (const auto& ev : calc.at("switch_events"))
			for (const auto& [key, v] : ev.items()) {
				(void)v;
				if (!switchKeys.count(key))
					throw std::invalid_argument("ERROR: unknown key '" + key + "' in 'switch_events' (component, time, closed).\n");
			}
	}
	if (calc.contains("res_operating_point") && (!calc.at("res_operating_point").is_string() ||
		(calc.at("res_operating_point") != "power_flow" && calc.at("res_operating_point") != "parameters"))) {
		throw std::invalid_argument("ERROR: computation 'res_operating_point' must be \"power_flow\" or \"parameters\".\n");
	}
	if (calc.contains("cuts")) {
		const JSON& cuts = calc.at("cuts");
		if (!cuts.is_array() || cuts.empty())
			throw std::invalid_argument("ERROR: computation 'cuts' must be a non-empty array of {\"device\", \"port\"}.\n");
		for (const auto& c : cuts) {
			if (!c.is_object() || !c.contains("device") || !c.at("device").is_string())
				throw std::invalid_argument("ERROR: each entry of 'cuts' needs a string 'device'.\n");
			static const std::set<std::string> cutKeys = harmony_schema::keys("/$defs/computation/properties/cuts/items");
			for (auto it = c.begin(); it != c.end(); ++it)
				if (!cutKeys.count(it.key()))
					throw std::invalid_argument("ERROR: unknown key '" + it.key() + "' in 'cuts' (use device, port).\n");
			if (c.contains("port")) {
				std::string p = c.at("port").is_string() ? c.at("port").get<std::string>() : "";
				for (auto& ch : p) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
				if (p != "AC" && p != "DC" && p != "ALL")
					throw std::invalid_argument("ERROR: 'cuts' port must be \"AC\", \"DC\" or \"ALL\".\n");
			}
		}
	}
	if (calc.contains("name") && (!calc.at("name").is_string() || calc.at("name").get<std::string>().empty()))
		throw std::invalid_argument("ERROR: computation 'name' must be a non-empty string.\n");
	if (calc.contains("snapshot_time") && !calc.at("snapshot_time").is_number()) {
		throw std::invalid_argument("ERROR: computation 'snapshot_time' must be a number (seconds).\n");
	}
	if (calc.contains("plot_type")) {
		if (!calc.at("plot_type").is_string()) {
			throw std::invalid_argument("ERROR: computation 'plot_type' must be a string.\n");
		}
		const std::string plotType = calc.at("plot_type").get<std::string>();
		std::string lower = plotType;
		std::transform(lower.begin(), lower.end(), lower.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (lower != "bode" && lower != "nyquist") {
			throw std::invalid_argument(
				"ERROR: computation 'plot_type' must be 'bode' or 'nyquist'.\n");
		}
	}
	if (calc.contains("park_per_component") && !calc.at("park_per_component").is_boolean()) {
		throw std::invalid_argument("ERROR: computation 'park_per_component' must be a boolean.\n");
	}
	if (calc.contains("yeff") && !calc.at("yeff").is_boolean()) {
		throw std::invalid_argument("ERROR: computation 'yeff' must be a boolean.\n");
	}
	if (calc.contains("yeff_zero_sequence") && !(calc.at("yeff_zero_sequence").is_string()
		&& (calc.at("yeff_zero_sequence") == "open" || calc.at("yeff_zero_sequence") == "grounded"))) {
		throw std::invalid_argument("ERROR: computation 'yeff_zero_sequence' must be \"open\" or \"grounded\".\n");
	}
	if (calc.contains("periodic_linearisation") && !calc.at("periodic_linearisation").is_boolean())
		throw std::invalid_argument("ERROR: computation 'periodic_linearisation' must be true or false.\n");
	if (calc.contains("periodic_operating_point") && !calc.at("periodic_operating_point").is_boolean())
		throw std::invalid_argument("ERROR: computation 'periodic_operating_point' must be true or false.\n");
	if (calc.contains("hss_order") && !(calc.at("hss_order").is_number_integer() && calc.at("hss_order").get<int>() >= 0
		&& calc.at("hss_order").get<int>() <= 2))
		throw std::invalid_argument("ERROR: computation 'hss_order' must be 0, 1 or 2.\n");
	if (calc.contains("hss_order") && calc.value("periodic_linearisation", false) && calc.at("hss_order").get<int>() < 1)
		throw std::invalid_argument("ERROR: computation 'hss_order' must be 1 or 2 with periodic_linearisation.\n");
	if (calc.contains("hss_points") && !(calc.at("hss_points").is_number_integer() && calc.at("hss_points").get<int>() >= 7
		&& calc.at("hss_points").get<int>() % 2 == 1))
		throw std::invalid_argument("ERROR: computation 'hss_points' must be an odd integer >= 7.\n");
	if (calc.contains("yeff_order") && !(calc.at("yeff_order").is_number_integer() && calc.at("yeff_order").get<int>() >= 1
		&& calc.at("yeff_order").get<int>() <= 20)) {
		throw std::invalid_argument("ERROR: computation 'yeff_order' must be an integer from 1 to 20.\n");
	}
	if (calc.contains("quantity")) {
		if (!calc.at("quantity").is_string()) {
			throw std::invalid_argument("ERROR: computation 'quantity' must be a string.\n");
		}
		std::string quantity = calc.at("quantity").get<std::string>();
		std::transform(quantity.begin(), quantity.end(), quantity.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (quantity != "h" && quantity != "zeq") {
			throw std::invalid_argument(
				"ERROR: computation 'quantity' must be 'h' or 'zeq'.\n");
		}
	}
}
