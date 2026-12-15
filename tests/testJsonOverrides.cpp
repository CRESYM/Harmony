#include <gtest/gtest.h>

#include <stdexcept>

#include "json/json_overrides.h"
#include "json/json_validator.h"



using nlohmann::json;


static json minimalDoc() {
	return json::parse(R"({
		"simulation": { "title": "t", "frequency_range": { "start": 1, "end": 100, "points": 10 } },
		"parameters": { "R_ohm": 10.0 },
		"buses": [ { "id": "b1", "location": "AC1", "pins": 3 } ],
		"components": [ { "id": "r1", "type": "resistor", "location": "AC1", "pins": 3,
			"values": ["R_ohm"], "connected_bus": { "bus_id": "b1", "terminal": 1 } } ]
	})");
}


TEST(JsonOverrides, SetsExistingParameter) {
	json doc = minimalDoc();
	harmony_json::applyOverride(doc, "R_ohm=12.5");
	EXPECT_DOUBLE_EQ(doc["parameters"]["R_ohm"].get<double>(), 12.5);
}


TEST(JsonOverrides, CreatesParametersObject) {
	json doc = minimalDoc();
	doc.erase("parameters");
	// R_ohm is referenced by r1 ("values": ["R_ohm"]); the test set an unused name before (L_H), now an error
	harmony_json::applyOverride(doc, "R_ohm=0.001");
	ASSERT_TRUE(doc.contains("parameters"));
	EXPECT_DOUBLE_EQ(doc["parameters"]["R_ohm"].get<double>(), 0.001);
}


TEST(JsonOverrides, RejectsUnusedParameterName) {
	json doc = minimalDoc();
	EXPECT_THROW(harmony_json::applyOverride(doc, "R_ohmm=3"), std::invalid_argument);   // typo
	doc.erase("parameters");
	EXPECT_THROW(harmony_json::applyOverride(doc, "L_H=0.001"), std::invalid_argument);
}


TEST(JsonOverrides, PointerSetsNestedField) {
	json doc = minimalDoc();
	harmony_json::applyOverrides(doc, {
		"/simulation/frequency_range/points=400",
		"/components/0/enabled=false",
		"/simulation/title=sweep_1"
	});
	EXPECT_EQ(doc["simulation"]["frequency_range"]["points"].get<int>(), 400);
	EXPECT_FALSE(doc["components"][0]["enabled"].get<bool>());
	EXPECT_EQ(doc["simulation"]["title"].get<std::string>(), "sweep_1");
}


TEST(JsonOverrides, PointerAcceptsJsonValues) {
	json doc = minimalDoc();
	harmony_json::applyOverride(doc, R"(/simulation/frequency_range={"start":0.1,"end":5000,"points":50})");
	EXPECT_DOUBLE_EQ(doc["simulation"]["frequency_range"]["end"].get<double>(), 5000.0);
}


TEST(JsonOverrides, RejectsBadExpressions) {
	json doc = minimalDoc();
	EXPECT_THROW(harmony_json::applyOverride(doc, "R_ohm"), std::invalid_argument);
	EXPECT_THROW(harmony_json::applyOverride(doc, "=3"), std::invalid_argument);
	EXPECT_THROW(harmony_json::applyOverride(doc, "R_ohm="), std::invalid_argument);
	EXPECT_THROW(harmony_json::applyOverride(doc, "R_ohm=abc"), std::invalid_argument);
	EXPECT_THROW(harmony_json::applyOverride(doc, "/components/x/enabled=true"), std::invalid_argument);
}

TEST(JsonOverrides, CsvPrecisionRange) {
	JSON sim = { {"title", "t"}, {"csv_precision", 15} };
	EXPECT_NO_THROW(JsonValidator::validateSimulation(sim));
	sim["csv_precision"] = 0;
	EXPECT_THROW(JsonValidator::validateSimulation(sim), std::invalid_argument);
	sim["csv_precision"] = 12.5;
	EXPECT_THROW(JsonValidator::validateSimulation(sim), std::invalid_argument);
}

TEST(JsonOverrides, MmcControlOptionsValidation) {
	JsonParameterTable params;
	JSON comp = { {"id", "M"}, {"location", "AC1_DC1"}, {"type", "mmc"},
		{"converter", { {"omega_0", 314.159}, {"P_nom", -1e8}, {"Q_nom", 0}, {"theta_nom", 0}, {"V_ac", 1e5},
			{"P_dc", -1e8}, {"V_dc", 2.4e5}, {"L_arm", 0.05}, {"R_arm", 53.5}, {"C_arm", 0.01}, {"N_sm", 50},
			{"L_reactor", 0.06}, {"R_reactor", 0.535}, {"t_delay", 0} }},
		{"control_options", { {"decoupling_frequency", "nominal"}, {"decoupling_reactance_ohm", 45.55},
			{"ccc_decoupling", false}, {"i_ref_max_A", 1000.0}, {"freeze_above_A", 666.66} }} };
	EXPECT_NO_THROW(JsonValidator::validateComponent(comp, 0, params));
	comp["control_options"]["decoupling_frequency"] = "grid";
	EXPECT_THROW(JsonValidator::validateComponent(comp, 0, params), std::invalid_argument);
	comp["control_options"].erase("decoupling_frequency");
	comp["control_options"]["unknown"] = 1;
	EXPECT_THROW(JsonValidator::validateComponent(comp, 0, params), std::invalid_argument);
	comp["control_options"].erase("unknown");
	comp["control_options"]["freeze_above_A"] = -1;
	EXPECT_THROW(JsonValidator::validateComponent(comp, 0, params), std::invalid_argument);
	comp["control_options"]["freeze_above_A"] = 666.66;
	// CIGRE B4 control keys
	comp["control_options"]["outer_voltage_base_V"] = 179629.25;
	comp["control_options"]["measurement_filter_Hz"] = 2000.0;
	comp["control_options"]["measurement_filter_zeta"] = 0.7;
	comp["control_options"]["modulation_gain"] = 1.1134;
	EXPECT_NO_THROW(JsonValidator::validateComponent(comp, 0, params));
	comp["control_options"]["modulation_gain"] = 0.0;
	EXPECT_THROW(JsonValidator::validateComponent(comp, 0, params), std::invalid_argument);
	comp["control_options"]["modulation_gain"] = 1.0;
	comp["control_options"]["third_harmonic"] = 0.15;
	EXPECT_NO_THROW(JsonValidator::validateComponent(comp, 0, params));
	comp["control_options"]["third_harmonic"] = -0.15;
	EXPECT_THROW(JsonValidator::validateComponent(comp, 0, params), std::invalid_argument);
	comp["control_options"]["third_harmonic"] = 0.0;
	comp["control_options"]["measurement_filter_Hz"] = -5.0;
	EXPECT_THROW(JsonValidator::validateComponent(comp, 0, params), std::invalid_argument);
}
