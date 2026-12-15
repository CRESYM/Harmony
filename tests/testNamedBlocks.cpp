#include <gtest/gtest.h>

#include "json/named_blocks.h"
#include "core/Include_components.h"

#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// Named blocks ("plant"/"converter", "controllers", "filters") give the vectors the C++ constructors take;
// numeric vectors are not read from JSON.

namespace {

JsonParameterTable noParams() { return JsonParameterTable(); }

}  // namespace

TEST(NamedBlocks, Wt4ControllersAndFilters) {
	const JSON comp = JSON::parse(R"({
		"id": "WT4", "type": "wt4_plant",
		"controllers": {
			"pll": { "kp": 0.1, "ki": 0.2 },
			"dc_voltage": { "kp": 2, "ki": 40, "ref": 1200 },
			"active_power": { "kp": 0.01, "ki": 0.5 },
			"ac_voltage": false,
			"occ": { "kp": 0.19, "ki": 9.5 },
			"msc": { "kp": 0.19, "ki": 9.5, "ref": [1, 2] },
			"pitch": { "kp": 40, "ki": 4 },
			"decoupling": true
		},
		"filters": {
			"grid_current": { "shape": "high_reject", "f": 360, "zeta": 0.9 },
			"power_meter": { "T": 0.02 },
			"voltage_meter": { "shape": "moving_average", "T": 0.0166667 },
			"dc_voltage": { "shape": "lead_lag", "T": 0.01, "T_lead": 0.005 }
		}
	})");
	const auto c = named_blocks::groupVector(comp, "wt4_plant", "controllers", noParams());
	const std::vector<double> c_ref = {
		1, 0, 0.1, 0.2, 1, 0,
		1, 0, 2, 40, 1, 1200,
		1, 0, 0.01, 0.5, 1, 0,
		0,
		0,
		0,
		1, 0, 0.19, 9.5, 2, 0, 0,
		1, 0, 0.19, 9.5, 2, 1, 2,
		1, 0, 40, 4, 1, 0,
		1,
		0, 0 };   // pll_machine, msc_q (msc_mode 1)
	EXPECT_EQ(c, c_ref);
	const auto f = named_blocks::groupVector(comp, "wt4_plant", "filters", noParams());
	const std::vector<double> f_ref = {
		0, 0, 0,
		1, 0, 0.9, 360, 1,
		1, 0.02, 0, 0, 0,
		1, 0.0166667, 0, 0, 2,
		1, 0.01, 0.005, 0, 3,
		0, 0, 0, 0, 0 };
	EXPECT_EQ(f, f_ref);
}

TEST(NamedBlocks, PlantNeedsTheBaseValues) {
	JSON comp = JSON::parse(R"({ "id": "WT4", "plant": { "Pref": 1e6 } })");
	EXPECT_THROW(named_blocks::groupVector(comp, "wt4_plant", "plant", noParams()), std::invalid_argument);
	JSON plant = JSON::object();
	for (size_t k = 0; k < 33; ++k)
		plant[named_blocks::wt4PlantNames()[k]] = static_cast<double>(k);
	plant["L_ls"] = 7.0;   // optional value: the ones before it are 0
	comp["plant"] = plant;
	const auto v = named_blocks::groupVector(comp, "wt4_plant", "plant", noParams());
	ASSERT_EQ(v.size(), 38u);
	EXPECT_EQ(v[32], 32.0);
	EXPECT_EQ(v[33], 0.0);
	EXPECT_EQ(v[37], 7.0);
}

TEST(NamedBlocks, Errors) {
	// unknown loop name
	EXPECT_THROW(named_blocks::groupVector(JSON::parse(R"({ "id": "M", "controllers": { "pl": { "kp": 1, "ki": 1 } } })"),
		"mmc", "controllers", noParams()), std::invalid_argument);
	// the numeric vectors are rejected, alone or next to the named blocks, with the conversion hint
	for (const char* doc : { R"({ "id": "M", "controllers": {}, "controller_params": [0] })",
			R"({ "id": "M", "converter_params": [1, 2, 3] })", R"({ "id": "W", "plant_params": [1], "filter_params": [0] })" }) {
		try {
			named_blocks::groupVector(JSON::parse(doc), "mmc", "controllers", noParams());
			ADD_FAILURE() << "accepted " << doc;
		} catch (const std::invalid_argument& e) {
			EXPECT_NE(std::string(e.what()).find("convert_named_blocks.py"), std::string::npos) << e.what();
		}
	}
	// wrong number of references
	EXPECT_THROW(named_blocks::groupVector(JSON::parse(R"({ "id": "M", "controllers": { "occ": { "kp": 1, "ki": 1, "ref": 3 } } })"),
		"mmc", "controllers", noParams()), std::invalid_argument);
	// 2LC filters: low_pass or butterworth3 only; frequency_droop is a P block
	EXPECT_THROW(named_blocks::groupVector(JSON::parse(R"({ "id": "C", "filters": { "ff_voltage": { "shape": "lead_lag", "T": 1 } } })"),
		"2lc", "filters", noParams()), std::invalid_argument);
	const auto bw = named_blocks::groupVector(JSON::parse(R"({ "id": "C", "filters": { "ff_voltage": { "shape": "butterworth3", "f": 120 } } })"),
		"2lc", "filters", noParams());
	const std::vector<double> bw_ref = { 0, 1, 0, 0, 120, 4, 0, 0 };
	EXPECT_EQ(bw, bw_ref);
	EXPECT_THROW(named_blocks::groupVector(JSON::parse(R"({ "id": "C", "controllers": { "frequency_droop": { "kp": 1, "ki": 1 } } })"),
		"2lc", "controllers", noParams()), std::invalid_argument);
	EXPECT_THROW(named_blocks::groupVector(JSON::parse(R"({ "id": "C", "controllers": { "voltage_droop": { "kp": 1, "ki": 1 } } })"),
		"2lc", "controllers", noParams()), std::invalid_argument);
	const auto vd = named_blocks::groupVector(JSON::parse(R"({ "id": "C", "controllers": { "voltage_droop": { "type": "P", "kp": 1e-4, "ref": 0 } } })"),
		"2lc", "controllers", noParams());
	EXPECT_EQ(std::vector<double>(vd.end() - 5, vd.end()), (std::vector<double>{ 1, 1, 1e-4, 1, 0 }));
	const auto fd = named_blocks::groupVector(JSON::parse(R"({ "id": "C", "controllers": { "frequency_droop": { "type": "P", "kp": 5 }, "cf_compensation": true } })"),
		"2lc", "controllers", noParams());
	ASSERT_EQ(fd.size(), 11u + 7u);   // ..., frequency_droop (5), cf_compensation (1), voltage_droop off (1)
	EXPECT_EQ(std::vector<double>(fd.end() - 7, fd.end()), (std::vector<double>{ 1, 1, 5, 1, 0, 1, 0 }));
	// P loop has no ki
	const auto p = named_blocks::groupVector(JSON::parse(R"({ "id": "M", "controllers": { "droop": { "type": "P", "kp": 20 } } })"),
		"mmc", "controllers", noParams());
	const std::vector<double> p_ref = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 20, 1, 0, 0 };
	EXPECT_EQ(p, p_ref);
}

// The lists in named_blocks follow the classes.
TEST(NamedBlocks, ListsMatchTheClasses) {
	const std::vector<double> plant = {
		2.14e6, 0.0, 690.0, 50.0, 0.0, 1200.0, 0.0, 0.000106, 0.002, 0.0002, 2.988837738062426, 150.0,
		1.2566370614359172, 0.03, 0.0, 50.0, 1.225, 11.0, 4.0, 25.0, 0.0, 28.0, 1.355171e7, 0.0,
		0.005974, 0.4212, 0.00053, 0.002987, 360.0, 1.0, 1440.0, 1.5, 1.15 };
	const std::vector<double> ctrl = {
		1, 0, 0.0533, 0.355, 1, 0, 1, 0, 2.0, 40.0, 1, 1200.0, 1, 0, 0.01, 0.5, 1, 2.14e6,
		1, 0, 2.0e4, 5.0e4, 1, 0, 1, 0, 1.0e-4, 0.02, 1, 0, 1, 0, 20.0, 200.0, 1, 0,
		1, 0, 0.19044, 9.522, 2, 0, 0, 1, 0, 0.19044, 9.522, 2, 0, 0, 1, 0, 40.0, 4.0, 1, 0, 1 };
	WT4plant wt("W", "AC1", plant, ctrl);
	EXPECT_EQ(wt.controller_list, named_blocks::wt4ControllerNames());
	EXPECT_EQ(wt.filter_list, named_blocks::wt4FilterNames());
	// PV and WT3: the lists are members of the classes; compare with the declarations
	const std::vector<std::string> pv = { "pll", "dc_voltage", "boost_power", "boost_voltage", "reactive_power", "occ", "decoupling" };
	const std::vector<std::string> wt3 = { "pll_gsc", "pll_rsc", "dc_voltage", "gsc_q", "gsc", "active_power",
		"reactive_power", "ac_voltage", "rsc_d", "rsc_q", "pitch", "decoupling" };
	EXPECT_EQ(named_blocks::pvControllerNames(), pv);
	EXPECT_EQ(named_blocks::twoLcControllerNames(), TwoLC::controllerNames());
	EXPECT_EQ(named_blocks::twoLcFilterNames(), TwoLC::filterNames());
	EXPECT_EQ(named_blocks::wt3ControllerNames(), wt3);
}

TEST(NamedBlocks, PvPlantForms) {
	JSON plant = JSON::object();
	for (size_t k = 0; k < 22; ++k)
		plant[named_blocks::pvPlantNames()[k]] = static_cast<double>(k + 1);
	JSON comp = { {"id", "PV"}, {"plant", plant} };
	EXPECT_EQ(named_blocks::groupVector(comp, "pv_plant", "plant", noParams()).size(), 22u);
	comp["plant"]["Rsr"] = 0.1;   // Rsh defaults to 0
	auto v = named_blocks::groupVector(comp, "pv_plant", "plant", noParams());
	ASSERT_EQ(v.size(), 24u);
	EXPECT_EQ(v[22], 0.1);
	EXPECT_EQ(v[23], 0.0);
	comp["plant"]["modules_series"] = 18;   // resistances and module data together
	EXPECT_THROW(named_blocks::groupVector(comp, "pv_plant", "plant", noParams()), std::invalid_argument);
	comp["plant"].erase("Rsr");
	const std::vector<double> ds = { 18, 300, 54, 32.9, 8.21, 26.3, 7.61, 0.05, -0.29, 45, 800, 30.7, 25 };
	for (size_t k = 0; k < ds.size(); ++k)
		comp["plant"][named_blocks::pvDatasheetNames()[k]] = ds[k];
	v = named_blocks::groupVector(comp, "pv_plant", "plant", noParams());
	ASSERT_EQ(v.size(), 35u);   // G optional
	EXPECT_EQ(std::vector<double>(v.begin() + 22, v.end()), ds);
	comp["plant"]["G"] = 1000;
	EXPECT_EQ(named_blocks::groupVector(comp, "pv_plant", "plant", noParams()).back(), 1000.0);
	comp["plant"].erase("cells");   // module data incomplete
	EXPECT_THROW(named_blocks::groupVector(comp, "pv_plant", "plant", noParams()), std::invalid_argument);
	comp["plant"]["Pref"] = "P0";   // a value may be a parameter name
	comp["plant"]["cells"] = 54;
	JsonParameterTable params;
	params.mergeFromObject(JSON{ {"P0", 2e6} }, "test");
	EXPECT_EQ(named_blocks::groupVector(comp, "pv_plant", "plant", params)[0], 2e6);
	EXPECT_THROW(named_blocks::groupVector(JSON{ {"id", "PV"}, {"filters", JSON::object()} }, "pv_plant", "filters", noParams()),
		std::invalid_argument);
}

TEST(NamedBlocks, Wt3PlantAndControllers) {
	JSON plant = JSON::object();
	for (size_t k = 0; k < 40; ++k)
		plant[named_blocks::wt3PlantNames()[k]] = static_cast<double>(k + 1);
	JSON comp = { {"id", "WT3"}, {"plant", plant} };
	EXPECT_EQ(named_blocks::groupVector(comp, "wt3_plant", "plant", noParams()).size(), 40u);
	comp["plant"]["Rconv_ohm"] = 0.01;   // all three extras or none
	EXPECT_THROW(named_blocks::groupVector(comp, "wt3_plant", "plant", noParams()), std::invalid_argument);
	comp["plant"]["Imag_pu"] = 0.02;
	comp["plant"]["NLL_pu"] = 0.03;
	const auto v = named_blocks::groupVector(comp, "wt3_plant", "plant", noParams());
	ASSERT_EQ(v.size(), 43u);
	EXPECT_EQ(v[42], 0.03);
	comp["controllers"] = JSON::parse(R"({ "gsc": { "kp": 1, "ki": 2, "ref": [3, 4] }, "pitch": { "type": "P", "kp": 5 },
		"decoupling": true })");
	const std::vector<double> c_ref = { 0, 0, 0, 0, 1, 0, 1, 2, 2, 3, 4, 0, 0, 0, 0, 0, 1, 1, 5, 1, 0, 1 };
	EXPECT_EQ(named_blocks::groupVector(comp, "wt3_plant", "controllers", noParams()), c_ref);
}

// WT3: the measurement filters as a list. Giving the original filters by name reproduces the default model;
// modulation_dc adds one state and changes the admittance.
TEST(NamedBlocks, Wt3Filters) {
	JSON comp = { {"id", "WT3"} };
	comp["filters"] = JSON::parse(R"({ "gsc_voltage": { "f": 600, "zeta": 1 }, "gsc_current": { "f": 600, "zeta": 1 },
		"rotor_current": { "f": 500, "zeta": 1 }, "gsc_reactive_power": { "T": 0.02 }, "dc_voltage": { "T": 0.005 } })");
	const std::vector<double> named = named_blocks::groupVector(comp, "wt3_plant", "filters", noParams());
	ASSERT_EQ(named.size(), 28u);   // five slots on (5 values each), modulation_dc, rsc_power, rsc_voltage off (1 each)
	comp["filters"]["unknown"] = JSON::parse(R"({ "T": 1 })");
	EXPECT_THROW(named_blocks::groupVector(comp, "wt3_plant", "filters", noParams()), std::invalid_argument);

	const std::vector<double> plant_params = {
		2.0e6, 0.0, 33000.0, 60.0, 0.0, 1450.0,
		2.5e6, 900.0, 690.0,
		0.0054, 0.00607, 0.298, 4.5, 0.10, 0.11, 0.05, 0.02,
		0.391, 6.0, 0.0001, 1.2, 0.3, 7200.0e-6, 192.0e-6, 631.0e-6,
		300.0, 46.0, 1.225, 11.0, 3.0, 25.0, 0.0, 25.0, 12.0,
		0.025, 0.013, 0.013, 0.005, 1.2, 1.15
	};
	// pll_gsc, pll_rsc, dc_voltage, gsc_q, gsc, active_power, reactive_power,
	// ac_voltage, rsc_d, rsc_q, pitch, decoupling.
	// Ki = Kp/Ti from the PSCAD pages. ac_voltage is off (qmode = 0).
	const std::vector<double> controller_params = {
		1, 0, 500.0, 2000.0, 1, 0,
		1, 0, 200.0, 2000.0, 1, 0,
		1, 0, 2.0, 200.0, 1, 1,
		1, 0, 1.0, 10.0, 1, 0,
		1, 0, 2.0, 200.0, 2, 0, 0,
		1, 0, 2.0, 100.0, 1, 1,
		1, 0, 2.0, 40.0, 1, 0,
		0,
		1, 0, 2.0, 80.0, 1, 0,
		1, 0, 2.0, 200.0, 1, 0,
		1, 0, 400.0, 400000.0, 1, 0,
		1
	};
	auto admittance = [&](const std::vector<double>& filters, int& states) {
		WT3plant wt("WT3", "AC1", plant_params, controller_params, filters);
		wt.solveEquilibrium();
		wt.computeABCD();
		states = wt.numberOfStates();
		return wt.compute_y_parameters(40.0);
	};
	int n0 = 0, n1 = 0, n2 = 0;
	const auto y0 = admittance({}, n0);
	const auto y1 = admittance(named, n1);
	EXPECT_EQ(n0, n1);
	for (int i = 0; i < 2; ++i)
		for (int j = 0; j < 2; ++j)
			EXPECT_NEAR(std::abs(y0[i][j] - y1[i][j]), 0.0, 1e-9 * std::abs(y0[0][0]));
	std::vector<double> mod = named;
	mod[25] = 1.0;                            // modulation_dc (after the five slots): 1, T, zeta, f, shape
	mod.insert(mod.begin() + 26, { 0.005, 0.0, 0.0, 0.0 });
	const auto y2 = admittance(mod, n2);
	EXPECT_EQ(n2, n0 + 1);
	EXPECT_GT(std::abs(y2[0][0] - y0[0][0]), 1e-6 * std::abs(y0[0][0]));
	EXPECT_THROW(admittance({ 1, 0.0, 0.0, 0.0, 0 }, n2), std::invalid_argument);   // first order needs T > 0
}
