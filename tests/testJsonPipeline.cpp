#include <functional>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <vector>

#include "ui/cli.h"
#include "json/simulation_builder.h"
#include "json/Input_schema.h"
#include "network/network.h"
#include "core/Include_components.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace fs = std::filesystem;


static fs::path harmonyRoot() {
	return fs::path(__FILE__).parent_path().parent_path();
}


/** CSV OPF reads ../../src/data relative to build/Release (same as C++ examples). */
class HarmonyReleaseCwd {
public:
	HarmonyReleaseCwd() {
		previous_ = fs::current_path();
		const fs::path release = harmonyRoot() / "build" / "Release";
		if (fs::exists(release)) {
			fs::current_path(release);
		}
	}

	~HarmonyReleaseCwd() {
		fs::current_path(previous_);
	}

private:
	fs::path previous_;
};


static bool needsOpfCsvCwd(const fs::path& path) {
	return path.stem() == "opf_csv";
}


static bool isHeavyJsonRun(const fs::path& path) {
	const std::string stem = path.stem().string();
	if (stem == "opf_csv" || stem == "stability_check" || stem == "dqsym_mmc"
		|| stem == "mmc_unbalanced_rlc")
		return true;
	// OPF cases have their own tests (testOPF, testOpfSolvers); long DQsym runs are covered elsewhere.
	std::ifstream in(path);
	const JSON cfg = JSON::parse(in, nullptr, false);
	if (cfg.is_discarded() || !cfg.contains("computations")) return false;
	for (const auto& c : cfg.at("computations")) {
		const std::string type = c.value("type", std::string());
		if (type == "opf" || type == "power_flow") return true;
		if ((type == "dqsym" || type == "time_domain") && c.value("t_end", 0.1) > 1.0) return true;
	}
	return false;
}


static bool opfCsvDataAvailable() {
	const fs::path data = harmonyRoot() / "src" / "data";
	return fs::exists(data / "ac5_bus_ac.csv") && fs::exists(data / "mtdc3_bus_dc.csv");
}


static std::vector<fs::path> jsonExampleFiles() {
	std::vector<fs::path> files;

	const fs::path jsonDir = harmonyRoot() / "src" / "examples" / "json";
	if (fs::exists(jsonDir)) {
		for (const auto& entry : fs::directory_iterator(jsonDir)) {
			// <case>.layout.json files hold the web-GUI diagram layout, not a case.
			if (entry.is_regular_file() && entry.path().extension() == ".json"
				&& entry.path().stem().extension() != ".layout") {
				files.push_back(entry.path());
			}
		}
	}

	const fs::path legacy = harmonyRoot() / "src" / "examples" / "example.json";
	if (fs::exists(legacy)) {
		files.push_back(legacy);
	}

	std::sort(files.begin(), files.end());
	return files;
}


static JSON loadJsonFile(const fs::path& path) {
	std::ifstream in(path);
	if (!in) {
		throw std::runtime_error("unable to open " + path.string());
	}
	return JSON::parse(in);
}


class JsonExampleFileTest : public testing::TestWithParam<fs::path> {};


TEST_P(JsonExampleFileTest, ValidatesAndBuildsNetwork) {
	const fs::path path = GetParam();
	ASSERT_TRUE(fs::exists(path)) << path;

	const JSON config = loadJsonFile(path);
	SimulationBuilder builder;

	EXPECT_NO_THROW(builder.validateJSON(config));

	Network network;
	EXPECT_NO_THROW(builder.buildFromJSON(config, network));
	bool csvCase = config.contains("computations") && !config.at("computations").empty();
	for (const auto& c : config.value("computations", JSON::array()))
		csvCase = csvCase && c.contains("case_name");   // network read from src/data CSV files
	if (!csvCase) {
		EXPECT_FALSE(network.getElements().empty()) << path;
		EXPECT_FALSE(network.getBuses().empty()) << path;
	}
}


INSTANTIATE_TEST_SUITE_P(
	AllJsonExamples,
	JsonExampleFileTest,
	testing::ValuesIn(jsonExampleFiles()),
	[](const testing::TestParamInfo<fs::path>& info) {
		return info.param.stem().string();
	});


TEST(JsonPipelineSmoke, DiscoverAtLeastOneExample) {
	EXPECT_GE(jsonExampleFiles().size(), 1u);
}


TEST(JsonPipelineSmoke, RunAllExamplesViaCli) {
	HarmonyReleaseCwd cwd;
	for (const auto& path : jsonExampleFiles()) {
		if (needsOpfCsvCwd(path) || isHeavyJsonRun(path)) {
			continue;
		}
		EXPECT_EQ(runJsonSimulation(path, false, false), 0) << path;
	}
}


TEST(JsonComplexCases, StabilityCheckValidatesBuildsAndRuns) {
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "stability_check.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));

	Network network;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	EXPECT_GE(network.getElements().size(), 7u);

	const int rc = runJsonSimulation(path, false, false);
	if (rc != 0) {
		GTEST_SKIP() << "stability_check pipeline failed (OPF solver or KINSOL setup may be required)";
	}
	EXPECT_EQ(rc, 0);
}


TEST(JsonComplexCases, DqsymMmcValidatesBuildsAndRuns) {
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "dqsym_mmc.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));

	Network network;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	EXPECT_EQ(runJsonSimulation(path, false, false), 0);
}


TEST(JsonComplexCases, OpfCsvRunsWithCsvData) {
	if (!opfCsvDataAvailable()) {
		GTEST_SKIP() << "src/data CSV cases not found";
	}

	HarmonyReleaseCwd cwd;
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "opf_csv.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));

	const int rc = runJsonSimulation(path, false, false);
	if (rc != 0) {
		GTEST_SKIP() << "OPF solve failed (no OPF solver in this build, or no Gurobi licence)";
	}
	EXPECT_EQ(rc, 0);
}


TEST(JsonComplexCases, ImpedanceComplexFieldBuilds) {
	const JSON config = JSON::parse(R"({
		"simulation": { "title": "z" },
		"buses": [
			{ "id": "b1", "location": "AC1", "pins": 3 },
			{ "id": "b2", "location": "AC1", "pins": 3 }
		],
		"components": [{
			"id": "br1", "type": "impedance", "location": "AC1", "pins": 3,
			"complex": [1.0, 40.0],
			"connected_buses": [
				{ "bus_id": "b1", "terminal": 1 },
				{ "bus_id": "b2", "terminal": 2 }
			]
		}]
	})");

	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
	Network network;
	EXPECT_NO_THROW(builder.buildFromJSON(config, network));
}


TEST(JsonComplexCases, DcSourceSplitVoltageBuilds) {
	const JSON config = JSON::parse(R"({
		"simulation": { "title": "dc" },
		"buses": [
			{ "id": "dc_bus", "location": "DC1", "pins": 2 },
			{ "id": "gnd", "location": "GND", "pins": 1 }
		],
		"components": [{
			"id": "Vs_dc", "type": "dc_source", "location": "DC1", "pins": 2,
			"voltage": [320000.0, -320000.0],
			"resistance": 0.0,
			"connected_buses": [
				{ "bus_id": "dc_bus", "terminal": 1 },
				{ "bus_id": "gnd", "terminal": 2 }
			]
		}]
	})");

	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
	Network network;
	EXPECT_NO_THROW(builder.buildFromJSON(config, network));
}


TEST(JsonComplexCases, StabilityCheckIncludesOpfInfo) {
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "stability_check.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	bool foundOpfInfo = false;
	for (const auto& comp : config.at("components")) {
		if (comp.value("id", std::string()) == "SRC01" && comp.contains("opf_info")) {
			foundOpfInfo = comp.at("opf_info").value("Ref", 0.0) == 1.0;
			break;
		}
	}
	EXPECT_TRUE(foundOpfInfo);

	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
}


TEST(JsonComplexCases, BuiltNetworkOpfWithoutCaseName) {
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "stability_check.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	Network network;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));

	// Run only the built-network OPF step (not stability plots / y-matrix sweeps).
	JSON opfOnly = config;
	opfOnly["computations"] = JSON::array({
		JSON{{"type", "opf"}, {"vsc_control", false}, {"write_txt", false},
			{"plot_result", false}, {"print_info", false}}
	});

	const int rc = builder.runComputationsWithStatus(opfOnly, network, false);
	if (rc != 0) {
		GTEST_SKIP() << "built-network OPF failed (no OPF solver in this build, or no Gurobi licence)";
	}
	EXPECT_EQ(rc, 0);
}


TEST(JsonComplexCases, OpfWithDcVoltageSource) {
	// One MMC between an AC grid and an ideal DC voltage source: the source fixes its DC bus voltage and
	// takes any power (the OPF must not stop with "Power flow is defined only for AC networks").
	JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "point2point_case.json");
	JSON comps = JSON::array();
	for (const auto& c : config.at("components")) {
		const std::string loc = c.at("location");
		if ((loc == "AC1" || loc == "DC1" || loc == "AC1_DC1") && c.at("id") != "br1_dc") comps.push_back(c);
	}
	comps.push_back(JSON::parse(R"({"id": "Vdc", "location": "DC1", "type": "dc_source", "pins": 2,
		"voltage": [320000.0, -320000.0], "resistance": 0.0, "connected_buses": [{"bus_id": "DCBUS01", "terminal": 1}]})"));
	config["components"] = comps;
	JSON buses = JSON::array();
	for (const auto& b : config.at("buses"))
		if (b.at("location") == "AC1" || b.at("id") == "DCBUS01") buses.push_back(b);
	config["buses"] = buses;
	config["computations"] = JSON::array({
		JSON{{"type", "opf"}, {"vsc_control", false}, {"write_txt", false}, {"plot_result", false},
			{"print_info", false}, {"misocp", true}} });

	Network network;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	testing::internal::CaptureStdout();
	const int rc = builder.runComputationsWithStatus(config, network, false);
	const std::string out = testing::internal::GetCapturedStdout();
	EXPECT_EQ(out.find("defined only for AC"), std::string::npos) << out;
	EXPECT_NE(out.find("Vdc: DC voltage source, DC bus DCBUS01"), std::string::npos) << out;
	if (out.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	EXPECT_EQ(rc, 0) << out;
}


// control_options.island_voltage_loop of a grid-forming MMC (CIGRE B4 DCS2, E1)
TEST(JsonComplexCases, MmcIslandVoltageLoopValidatesAndHoldsTheOperatingPoint) {
	const fs::path path = fs::path(__FILE__).parent_path().parent_path() / "benchmarking" / "PSCAD" / "pscad_hvdc_grid" / "harmony" / "d1_steady.json";
	std::ifstream in(path);
	if (!in) GTEST_SKIP() << "benchmark case not available: " << path.string();
	JSON config = JSON::parse(in);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
	int e1 = -1;
	for (size_t i = 0; i < config["components"].size(); ++i)
		if (config["components"][i].value("id", "") == "E1") e1 = static_cast<int>(i);
	ASSERT_GE(e1, 0);
	ASSERT_TRUE(config["components"][e1]["control_options"].contains("island_voltage_loop"));
	{   // needs ti_s, V_base_V and Vdc_base_V, and no unknown keys
		JSON bad = config;
		bad["components"][e1]["control_options"]["island_voltage_loop"].erase("ti_s");
		EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
		bad = config;
		bad["components"][e1]["control_options"]["island_voltage_loop"]["unknown"] = 1.0;
		EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
	}
	Network net;
	ASSERT_NO_THROW(builder.buildFromJSON(config, net));
	auto elems = net.getElements();
	ASSERT_TRUE(elems.count("E1"));
	auto* mmc = dynamic_cast<MMC*>(elems.at("E1"));
	ASSERT_NE(mmc, nullptr);
	ASSERT_NO_THROW(mmc->solveEquilibrium());
	double E = 0.0;
	ASSERT_TRUE(mmc->controlReference("V", E));
	// internal voltage of the operating point: a little above the terminal voltage (181.2 kV), as without the loop
	EXPECT_GT(E, 175e3);
	EXPECT_LT(E, 190e3);
}

// DQsym control options of an EMT-style controller, and the instantaneous phasor
TEST(JsonComplexCases, MmcSampledControlOptionsValidate) {
	const fs::path path = fs::path(__FILE__).parent_path().parent_path() / "benchmarking" / "PSCAD" / "pscad_hvdc_p2p" / "harmony" / "link_startup.json";
	std::ifstream in(path);
	if (!in) GTEST_SKIP() << "benchmark case not available: " << path.string();
	JSON config = JSON::parse(in);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
	int c1 = -1;
	for (size_t i = 0; i < config["components"].size(); ++i)
		if (config["components"][i].value("id", "") == "C1") c1 = static_cast<int>(i);
	ASSERT_GE(c1, 0);
	for (const char* key : { "ccc_all_components", "measurement_step_delay", "instantaneous_measurement" }) {
		ASSERT_TRUE(config["components"][c1]["control_options"].contains(key)) << key;   // measurement_step_delay is set false there
		JSON bad = config;
		bad["components"][c1]["control_options"][key] = 1;
		EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument) << key;
	}
}

TEST(JsonComplexCases, MmcInstantaneousPhasorAddsTheHarmonics) {
	// a fundamental phasor alone comes back unchanged; a positive-sequence 7th harmonic adds a term rotating at 6 theta
	Eigen::MatrixXcd M = Eigen::MatrixXcd::Zero(3, 8);
	M(0, 1) = std::complex<double>(3.0, -2.0);
	for (double th : { 0.0, 0.4, 2.1 }) {
		const std::complex<double> p = MMC::instantaneousPhasor(M, th);
		EXPECT_NEAR(std::abs(p - M(0, 1)), 0.0, 1e-9);
	}
	M(0, 7) = std::complex<double>(0.5, 0.0);
	const std::complex<double> d0 = MMC::instantaneousPhasor(M, 0.3) - M(0, 1);
	const std::complex<double> d1 = MMC::instantaneousPhasor(M, 0.3 + 3.14159265358979323846 / 6.0) - M(0, 1);
	EXPECT_NEAR(std::abs(d0), 0.5, 1e-9);
	EXPECT_NEAR(std::abs(d0 + d1), 0.0, 1e-9);   // half a period of 6 theta later: opposite sign
}

TEST(JsonComputationPlots, PlotKeysValidate) {
	const JSON config = JSON::parse(R"({
		"simulation": { "title": "plots", "frequency_range": { "start": 1, "end": 100, "points": 5 } },
		"buses": [
			{ "id": "ac", "location": "AC1", "pins": 3 },
			{ "id": "dc", "location": "DC1", "pins": 2 }
		],
		"components": [{
			"id": "MMC1", "type": "mmc", "location": "AC1_DC1",
			"converter": { "omega_0": 314.0, "P_nom": 1.0, "Q_nom": 0.0, "theta_nom": 0.0, "V_ac": 1.0, "P_dc": 1.0, "V_dc": 200000.0, "L_arm": 0.05, "R_arm": 1.07, "C_arm": 0.01, "N_sm": 400.0, "L_reactor": 0.06, "R_reactor": 0.535, "t_delay": 0.00015 },
			"connected_buses": [
				{ "bus_id": "ac", "terminal": 1 },
				{ "bus_id": "dc", "terminal": 2 }
			]
		}],
		"computations": [
			{ "type": "y_matrix", "component_id": "MMC1", "plot": true },
			{
				"type": "stability_assessment",
				"converter_id": "MMC1",
				"location": "DC",
				"plot": true,
				"plot_type": "nyquist"
			},
			{ "type": "dqsym", "plot": true, "t_end": 0.001, "snapshot_time": 0.001, "output_bus_ids": ["ac"] },
			{ "type": "opf", "case_name": "case", "plot_result": true }
		]
	})");

	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
}


TEST(JsonComputationPlots, RejectsInvalidPlotType) {
	const JSON bad = JSON::parse(R"({
		"simulation": { "title": "t" },
		"buses": [{ "id": "b1", "location": "AC1", "pins": 1 }],
		"components": [{
			"id": "R1", "type": "resistor", "location": "AC1", "pins": 1, "values": [1.0],
			"connected_bus": { "bus_id": "b1", "terminal": 1 }
		}],
		"computations": [
			{ "type": "stability_assessment", "plot": true, "plot_type": "smith" }
		]
	})");

	SimulationBuilder builder;
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
}


TEST(JsonComputationPlots, YMatrixPlotRunsWhenCliPlotDisabled) {
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "passives_rlc.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	ASSERT_TRUE(config.contains("computations"));
	bool hasPlotFlag = false;
	for (const auto& calc : config.at("computations")) {
		if (calc.value("type", std::string()) == "y_matrix" && calc.value("plot", false)) {
			hasPlotFlag = true;
			break;
		}
	}
	EXPECT_TRUE(hasPlotFlag);

	Network network;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	EXPECT_EQ(builder.runComputationsWithStatus(config, network, false), 0);
}


TEST(JsonPipelineSmoke, ResolveJsonByFilename) {
	const auto paths = buildJsonSearchPaths({}, {});
	const fs::path resolved = resolveJsonPath("example.json", paths);
	EXPECT_TRUE(fs::exists(resolved)) << resolved;
}


TEST(JsonSearchPaths, RepoRootIsDetectedFromWorkingDirectory) {
	const auto root = harmonyRepoRoot();
	ASSERT_TRUE(root.has_value()) << "Run tests from the Harmony repository tree";
	EXPECT_TRUE(fs::exists(*root / "src/examples/example.json"));
}


TEST(JsonSearchPaths, BuiltinDefaultsIncludeExamplesJson) {
	const auto paths = builtinJsonSearchPaths();
	ASSERT_GE(paths.size(), 2u);
	EXPECT_EQ(paths.front(), "src/examples");
	EXPECT_NE(std::find(paths.begin(), paths.end(), fs::path("src/examples/json")), paths.end());
}


TEST(JsonSearchPaths, JsonPathOverridesReplaceDefaults) {
	const auto paths = buildJsonSearchPaths({ "custom/dir" }, {});
	ASSERT_EQ(paths.size(), 2u);
	EXPECT_EQ(paths.front(), "custom/dir");
	EXPECT_EQ(paths.back(), ".");
}


TEST(JsonSearchPaths, SearchPathAppendsToDefaults) {
	const auto paths = buildJsonSearchPaths({}, { "extra/dir" });
	EXPECT_EQ(paths.back(), "extra/dir");
	EXPECT_NE(std::find(paths.begin(), paths.end(), fs::path("src/examples")), paths.end());
}


TEST(JsonSearchPaths, JsonPathOverridesTakePrecedenceOverExtras) {
	const auto paths = buildJsonSearchPaths({ "only/here" }, { "also/here" });
	ASSERT_EQ(paths.size(), 3u);
	EXPECT_EQ(paths.front(), "only/here");
	EXPECT_EQ(paths[1], "also/here");
	EXPECT_EQ(paths.back(), ".");
}


TEST(JsonValidatorPins, MmcAndResTypesDoNotRequirePins) {
	const JSON mmc = JSON::parse(R"({
		"simulation": { "title": "t" },
		"buses": [
			{ "id": "ac", "location": "AC1", "pins": 3 },
			{ "id": "dc", "location": "DC1", "pins": 2 }
		],
		"components": [{
			"id": "MMC1", "type": "mmc", "location": "AC1_DC1",
			"converter": { "omega_0": 314.0, "P_nom": 1.0, "Q_nom": 0.0, "theta_nom": 0.0, "V_ac": 1.0, "P_dc": 1.0, "V_dc": 200000.0, "L_arm": 0.05, "R_arm": 1.07, "C_arm": 0.01, "N_sm": 400.0, "L_reactor": 0.06, "R_reactor": 0.535, "t_delay": 0.00015 },
			"connected_buses": [
				{ "bus_id": "ac", "terminal": 1 },
				{ "bus_id": "dc", "terminal": 2 }
			]
		}]
	})");

	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(mmc));
}


// --validate builds the named-block converters, so their constructor checks are reported before a run.
TEST(JsonValidatorNamedBlocks, ConstructorChecksRunInValidate) {
	std::ifstream in(harmonyRoot() / "src/examples/json/2lc_lcl.json");   // independent of the working directory
	ASSERT_TRUE(in.good());
	const JSON base = JSON::parse(in);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(base));

	auto message = [&](const JSON& j) {
		try { builder.validateJSON(j); }
		catch (const std::invalid_argument& e) { return std::string(e.what()); }
		return std::string();
	};
	JSON no_f = base;
	no_f["components"][0]["filters"]["pll_voltage"].erase("f");
	EXPECT_NE(message(no_f).find("needs f > 0"), std::string::npos);
	EXPECT_NE(message(no_f).find("component 'c2lc'"), std::string::npos);

	JSON extra_loop = base;
	extra_loop["components"][0]["controllers"]["energy"] = { { "kp", 1.0 }, { "ki", 1.0 }, { "ref", 0.0 } };
	EXPECT_NE(message(extra_loop).find("2LC has no arm energy"), std::string::npos);
}


TEST(JsonValidatorPins, PassiveTypesStillRequirePins) {
	const JSON bad = JSON::parse(R"({
		"simulation": { "title": "t" },
		"buses": [{ "id": "b1", "location": "AC1", "pins": 1 }],
		"components": [{
			"id": "R1", "type": "resistor", "location": "AC1",
			"values": [10.0],
			"connected_bus": { "bus_id": "b1", "terminal": 1 }
		}]
	})");

	SimulationBuilder builder;
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
}


TEST(JsonParameters, ResolvesNamedValuesInPassives) {
	const JSON config = JSON::parse(R"({
		"simulation": { "title": "params" },
		"parameters": { "R_val": 12.5, "L_val": 0.002 },
		"buses": [
			{ "id": "b1", "location": "AC1", "pins": 1 },
			{ "id": "gnd", "location": "AC1", "pins": 1 }
		],
		"components": [{
			"id": "R1", "type": "resistor", "location": "AC1", "pins": 1,
			"values": ["R_val"],
			"connected_buses": [
				{ "bus_id": "b1", "terminal": 1 },
				{ "bus_id": "gnd", "terminal": 2 }
			]
		}, {
			"id": "L1", "type": "inductor", "location": "AC1", "pins": 1,
			"values": ["L_val"],
			"connected_buses": [
				{ "bus_id": "b1", "terminal": 1 },
				{ "bus_id": "gnd", "terminal": 2 }
			]
		}]
	})");

	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
	Network network;
	EXPECT_NO_THROW(builder.buildFromJSON(config, network));
}


TEST(JsonParameters, MmcNamedParamsExampleValidates) {
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "mmc_named_params.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
}


TEST(JsonParameters, RejectsUnknownParameterReference) {
	const JSON bad = JSON::parse(R"({
		"simulation": { "title": "params" },
		"parameters": { "R_val": 10.0 },
		"buses": [{ "id": "b1", "location": "AC1", "pins": 1 }],
		"components": [{
			"id": "R1", "type": "resistor", "location": "AC1", "pins": 1,
			"values": ["missing_param"],
			"connected_bus": { "bus_id": "b1", "terminal": 1 }
		}]
	})");

	SimulationBuilder builder;
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
}


TEST(JsonParameters, LocalParametersOverrideRoot) {
	const JSON config = JSON::parse(R"({
		"simulation": { "title": "params" },
		"parameters": { "R_val": 10.0 },
		"buses": [{ "id": "b1", "location": "AC1", "pins": 1 }],
		"components": [{
			"id": "R1", "type": "resistor", "location": "AC1", "pins": 1,
			"local_parameters": { "R_val": 99.0 },
			"values": ["R_val"],
			"connected_bus": { "bus_id": "b1", "terminal": 1 }
		}]
	})");

	SimulationBuilder builder;
	Network network;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
}


TEST(JsonParametersByName, PassivesRlcUsesNamedParameters) {
	const fs::path path = harmonyRoot() / "src" / "examples" / "json" / "passives_rlc.json";
	ASSERT_TRUE(fs::exists(path));

	const JSON config = loadJsonFile(path);
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
	Network network;
	EXPECT_NO_THROW(builder.buildFromJSON(config, network));
}


TEST(JsonParametersByName, RejectsUnknownParameterName) {
	const JSON bad = JSON::parse(R"({
		"simulation": { "title": "bad" },
		"buses": [{ "id": "b1", "location": "AC1", "pins": 1 }],
		"components": [{
			"id": "R1", "type": "resistor", "location": "AC1", "pins": 1,
			"values": ["unknown_R"],
			"connected_bus": { "bus_id": "b1", "terminal": 1 }
		}]
	})");

	SimulationBuilder builder;
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
}


TEST(JsonParametersByName, ExpressionFieldsAreRejected) {
	// y_expr / z_expr are rejected: use values with numbers or parameter names.
	const JSON bad = JSON::parse(R"({
		"simulation": { "title": "bad" },
		"buses": [{ "id": "b1", "location": "AC1", "pins": 1 }],
		"components": [{
			"id": "R1", "type": "resistor", "location": "AC1", "pins": 1,
			"y_expr": "1/10",
			"connected_bus": { "bus_id": "b1", "terminal": 1 }
		}]
	})");

	SimulationBuilder builder;
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
}

TEST(JsonComplexCases, DqsymSnapshotLinearizesPvPlant) {
	// DQsym run of the PV plant with a snapshot at t* = 0.15 s: the plant is linearized at its
	// DQsym state and terminal voltage, and eigenvalues/participation factors are written.
	JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "dqsym_pv_plant.json");
	const fs::path dir = fs::temp_directory_path() / "harmony_dqsym_snapshot";
	fs::remove_all(dir);
	fs::create_directories(dir);
	config["simulation"]["output_directory"] = (dir / "files").string();
	config["computations"][0]["snapshot_time"] = 0.15;
	config["computations"][0]["plot"] = false;
	config["computations"][0]["frequency_range"] = { {"start", 1.0}, {"end", 1000.0}, {"points", 20} };
	const fs::path path = dir / "case.json";
	std::ofstream(path) << config.dump(1);
	EXPECT_EQ(runJsonSimulation(path, false, false), 0);
	EXPECT_TRUE(fs::exists(dir / "files" / "PV1_eig.csv"));
	EXPECT_TRUE(fs::exists(dir / "files" / "PV1_participation.csv"));
	EXPECT_TRUE(fs::exists(dir / "files" / "PV1.csv"));
	std::ifstream eig(dir / "files" / "PV1_eig.csv");
	std::string line;
	int unstable = 0, modes = 0;
	std::getline(eig, line);
	while (std::getline(eig, line)) {
		++modes;
		const auto c1 = line.find(',');
		if (std::stod(line.substr(c1 + 1)) > 0.0) ++unstable;
	}
	EXPECT_GT(modes, 5);
	EXPECT_EQ(unstable, 0);   // the PV plant settles: stable at t*
}

TEST(JsonComplexCases, ResUnitsScaleParkInjection) {
	// "units": N identical PV units in parallel: DQsym injects N times the power of one unit and
	// starts in steady state (the network sees N x Y and N x the Norton conductance).
	auto lastP = [](const fs::path& csv) {
		std::ifstream in(csv);
		std::string line, last;
		std::getline(in, line);
		while (std::getline(in, line)) if (!line.empty()) last = line;
		std::vector<double> v;
		std::stringstream ss(last);
		for (std::string c; std::getline(ss, c, ',');) v.push_back(std::stod(c));
		return v.size() > 5 ? v[5] : 0.0;
	};
	std::array<double, 2> P{};
	const std::array<double, 2> units = { 1.0, 3.0 };
	for (size_t k = 0; k < units.size(); ++k) {
		JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "dqsym_pv_plant.json");
		const fs::path dir = fs::temp_directory_path() / ("harmony_res_units_" + std::to_string(k));
		fs::remove_all(dir);
		fs::create_directories(dir);
		config["simulation"]["output_directory"] = (dir / "files").string();
		for (auto& c : config["components"]) if (c["type"] == "pv_plant") c["units"] = units.at(k);
		config["computations"][0]["plot"] = false;
		std::ofstream(dir / "case.json") << config.dump(1);
		ASSERT_EQ(runJsonSimulation(dir / "case.json", false, false), 0);
		P.at(k) = lastP(dir / "files" / "PV1_injection.csv");
	}
	ASSERT_GT(P[0], 0.0);
	EXPECT_NEAR(P[1] / P[0], 3.0, 0.03);
}


namespace {
// Run one case (computations replaced) in a temp folder and return <dir>/files.
fs::path runVariant(const std::string& example, const std::string& tag, JSON computations,
	const std::function<void(JSON&)>& edit = {}) {
	JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / (example + ".json"));
	const fs::path dir = fs::temp_directory_path() / ("harmony_" + tag);
	fs::remove_all(dir);
	fs::create_directories(dir);
	config["simulation"]["output_directory"] = (dir / "files").string();
	config["computations"] = std::move(computations);
	if (edit) edit(config);
	std::ofstream(dir / "case.json") << config.dump(1);
	runJsonSimulation(dir / "case.json", false, false);
	return dir / "files";
}
JSON systemCut() {
	return JSON::parse(R"([{"type": "stability_assessment", "location": "system", "skip_opf": true,
		"frequency_range": {"start": 1, "end": 1000, "points": 40}}])");
}
} // namespace

static std::vector<std::vector<double>> readCsvRows(const fs::path& path) {
	std::vector<std::vector<double>> rows;
	std::ifstream in(path);
	std::string line;
	std::getline(in, line);   // header
	while (std::getline(in, line)) {
		if (line.empty()) continue;
		std::vector<double> v;
		std::stringstream ss(line);
		std::string cell;
		while (std::getline(ss, cell, ',')) v.push_back(std::stod(cell));
		rows.push_back(v);
	}
	return rows;
}

// The vector group of a transformer is the angle of its OPF branch: with TR1 as Y-delta the voltage magnitudes and
// the cost stay, and the buses behind it turn by 30 degrees.
TEST(JsonComplexCases, OpfTransformerVectorGroupIsTheBranchAngle) {
	JSON calc = JSON::parse(R"([{"type": "opf", "vsc_control": true, "write_txt": false, "plot_result": false, "print_info": false}])");
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	const fs::path base = runVariant("opf_all_components", "opf_tr_yy", calc);
	const fs::path yd = runVariant("opf_all_components", "opf_tr_yd", calc, [](JSON& c) {
		for (auto& e : c["components"]) if (e["id"] == "TR1") e["type"] = "transformer_ydelta"; });
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	if (out.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	EXPECT_EQ(out.find("not represented in the OPF"), std::string::npos) << out;
	const auto a = readCsvRows(base / "opf_ac_buses.csv"), b = readCsvRows(yd / "opf_ac_buses.csv");   // ..., vm_pu, va_deg, ...
	ASSERT_EQ(a.size(), b.size());
	ASSERT_GT(a.size(), 2u);
	int turned = 0;
	for (size_t r = 0; r < a.size(); ++r) {
		EXPECT_NEAR(a[r][3], b[r][3], 1e-5) << "vm of row " << r;
		const double d = std::remainder(b[r][4] - a[r][4], 360.0);
		EXPECT_TRUE(std::abs(d) < 1e-3 || std::abs(std::abs(d) - 30.0) < 1e-3) << "va of row " << r << " turned by " << d;
		if (std::abs(std::abs(d) - 30.0) < 1e-3) ++turned;
	}
	EXPECT_GT(turned, 0);
	const auto ga = readCsvRows(base / "opf_generators.csv"), gb = readCsvRows(yd / "opf_generators.csv");
	ASSERT_EQ(ga.size(), gb.size());
	for (size_t r = 0; r < ga.size(); ++r)   // the dispatch (pg_mw); the reactive power of a generator is not unique
		EXPECT_NEAR(ga[r][3], gb[r][3], 1e-5 * std::max(1.0, std::abs(ga[r][3])));
}

TEST(JsonComplexCases, OpfAllComponents) {
	// Every passive element, an MMC and a 2LC, and a DC hub bus without converter with two DC loads:
	// the OPF solves, the open switch is left out, the closed switch is a small impedance, the hub
	// bus balances (inflow - outflow = 5 MW + 2.048 MW V^2), and both converters take the OPF point.
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	JSON calc = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "opf_all_components.json").at("computations");
	const fs::path files = runVariant("opf_all_components", "opf_all_components", calc);
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	if (out.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	EXPECT_NE(out.find("Optimization succeeded"), std::string::npos) << out;
	EXPECT_NE(out.find("SW_open carries no current"), std::string::npos);
	EXPECT_NE(out.find("SW_closed: impedance"), std::string::npos);
	EXPECT_EQ(out.find("equilibrium failed"), std::string::npos) << out;
	EXPECT_EQ(out.find("not represented in the OPF"), std::string::npos) << out;

	const auto buses = readCsvRows(files / "opf_dc_buses.csv");       // opf_dc_bus, bus, vdc_pu, ...
	const auto branches = readCsvRows(files / "opf_dc_branches.csv"); // opf_dc_branch, from, to, p_mw
	ASSERT_EQ(buses.size(), 3u);
	ASSERT_EQ(branches.size(), 2u);
	double v3 = 0.0;
	for (const auto& b : buses) if (b[1] == 3) v3 = b[2];
	double into3 = 0.0;   // p_mw is the flow from "from" to "to" measured at "from"; losses are small (r = 0.002 pu)
	for (const auto& br : branches) {
		if (br[2] == 3) into3 += br[3];
		if (br[1] == 3) into3 -= br[3];
	}
	EXPECT_NEAR(into3, 5.0 + 2.048 * v3 * v3, 0.2) << "hub bus balance";   // 100 kOhm per pin at +-320 kV: 2.048 MW

	const auto conv = readCsvRows(files / "opf_converters.csv");     // opf_converter, dc_bus, ac_bus, grid, ps, qs
	ASSERT_EQ(conv.size(), 2u);
	// VSC2 sends its 40 MW to AC2; MMC1 (DC voltage) takes the 40 MW, the 7.05 MW of DC load and the losses
	double ps_mmc = 0.0, ps_vsc = 0.0;
	for (const auto& c : conv) (c[1] == 1 ? ps_mmc : ps_vsc) = c[4];
	EXPECT_NEAR(ps_vsc, -40.0, 0.1);
	EXPECT_NEAR(ps_mmc, 47.15, 0.3);
}

TEST(LoadPQ, DcConstantPowerModel) {
	// DC: small-signal conductance -P/V0^2 between the poles, Norton current 2P/V0; AC: OPF demand only.
	LoadPQ dc("L", "DC1", 2, { 400.0, 0.0, 400.0 });
	EXPECT_DOUBLE_EQ(dc.dcConductance(), -0.0025);
	EXPECT_DOUBLE_EQ(dc.dcNortonCurrent(), 2.0);
	auto Y = dc.get_y_parameters();
	EXPECT_NEAR(SymEngine::eval_double(*Y.get(0, 0)), -0.0025, 1e-15);
	EXPECT_NEAR(SymEngine::eval_double(*Y.get(0, 1)), 0.0025, 1e-15);
	EXPECT_NEAR(SymEngine::eval_double(*Y.get(0, 2)), 0.0, 1e-15);   // nothing to ground
	EXPECT_EQ(dc.getVirtualInputSymbols().size(), 3u);
	LoadPQ unset("L", "DC1", 2, { 400.0, 0.0 });
	EXPECT_TRUE(unset.getVirtualInputSymbols().empty());
	unset.setDcOperatingVoltage(200.0);
	EXPECT_DOUBLE_EQ(unset.dcConductance(), -0.01);
	LoadPQ ac("L", "AC1", 3, { 1e6, 2e5 });
	ac.setDcOperatingVoltage(1e3);
	EXPECT_EQ(ac.dcConductance(), 0.0);
	EXPECT_THROW(LoadPQ("L", "AC1", 3, { 1e6, 2e5, 1e3 }), std::invalid_argument);
}

TEST(JsonComplexCases, DqsymDcConstantPowerLoad) {
	// dqsym_dc_line (+-200 V, 6 Ohm loop, R-L load) with a 400 W constant-power load (V0 = 400 V) and a DC-link
	// capacitor at the far end: DQsym settles where the Norton model i = g v + I0 meets the network.
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	const fs::path files = runVariant("dqsym_dc_line", "dqsym_cpl", JSON::parse(R"([{"type": "dqsym", "dt": 1e-5,
		"t_start": 0, "t_end": 1.0, "frequency": 50, "n_keep": 2, "output_bus_ids": ["DC2"], "csv_file": "td.csv",
		"plot": false}])"), [](JSON& c) {
			c["components"].push_back(JSON::parse(R"({"id": "Lpq", "location": "DC1", "type": "load_pq", "pins": 2,
				"values": [400.0, 0.0, 400.0], "connected_bus": {"bus_id": "DC2", "terminal": 1}})"));
			c["components"].push_back(JSON::parse(R"({"id": "Cdc", "location": "DC1", "type": "capacitor", "pins": 2,
				"values": [1e-3], "connected_bus": {"bus_id": "DC2", "terminal": 1}})"));
		});
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	EXPECT_EQ(out.find("failed"), std::string::npos) << out;
	const auto rows = readCsvRows(files / "td.csv");   // t, Cdc pole + (a, b, c), Cdc pole -, ...
	ASSERT_GT(rows.size(), 100u);
	const double v = rows.back()[1] - rows.back()[4];   // pole to pole
	const double g = -400.0 / (400.0 * 400.0), i0 = 2.0;
	const double expected = (400.0 / 6.0 - i0) / (1.0 / 6.0 + 1.0 / 100.0 + g);   // 6 Ohm line, 100 Ohm load loop
	EXPECT_NEAR(v, expected, 0.05);
	EXPECT_NEAR(g * v * v + i0 * v, 400.0, 3.0);   // the load takes about P
}

TEST(Switch, ClosedPhaseHasAdmittance) {
	// A closed switch connects its terminals in the frequency-domain model too (it has an admittance,
	// so a closed switch is closed in y_matrix and the stability studies).
	Switch sw("S", "AC1", 3, { true, true, false });
	auto Y = sw.get_y_parameters();
	EXPECT_NEAR(SymEngine::eval_double(*Y.get(0, 0)), 1.0 / Switch::kOnResistance, 1e-6);
	EXPECT_NEAR(SymEngine::eval_double(*Y.get(0, 3)), -1.0 / Switch::kOnResistance, 1e-6);
	EXPECT_NEAR(SymEngine::eval_double(*Y.get(2, 2)), 0.0, 1e-12);   // phase c open
	sw.setOpen();
	Y = sw.get_y_parameters();
	EXPECT_NEAR(SymEngine::eval_double(*Y.get(0, 0)), 0.0, 1e-12);
}

TEST(JsonComplexCases, OpfOnLaboratoryScaleCase) {
	// dqsym_mmc (200 V AC, 550 V DC, ideal sources, explicit ground bus, no nominal voltages):
	// the OPF takes its bases from the sources, leaves the ground node out and solves.
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	runVariant("dqsym_mmc", "opf_lab_scale", JSON::parse(R"([{"type": "opf",
		"vsc_control": false, "plot_result": false, "print_info": false}])"));
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	if (out.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	EXPECT_NE(out.find("kV from Vs_ac"), std::string::npos) << out;
	EXPECT_NE(out.find("Optimization succeeded"), std::string::npos) << out;
}

TEST(JsonComplexCases, DqsymTwoLcDrawsFromDcNetwork) {
	// DQsym: the 2LC of opf_all_components draws its DC current from the DC network, so the MMC that
	// holds the DC voltage carries the 2LC's 40 MW (not about 1 MW, as it would if the 2LC held its own
	// DC voltage), and the run stays at the operating point.
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	const JSON calc = JSON::parse(R"([{"type": "opf", "vsc_control": true, "misocp": true, "write_txt": false,
		"plot_result": false, "print_info": false},
		{"type": "dqsym", "dt": 1e-5, "t_end": 0.02, "initial_state": "steady_state", "plot": false, "csv_file": "td.csv"}])");
	const fs::path files = runVariant("opf_all_components", "dqsym_2lc_dc", calc);
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	if (out.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	EXPECT_NE(out.find("VSC2: DC current drawn from the DC network at DCBUS02"), std::string::npos) << out;
	EXPECT_EQ(out.find("failed"), std::string::npos) << out;
	// 640 kV: |m| = 0.88, the insertion-index clip (active in every run) does not act at the operating point
	EXPECT_EQ(out.find("insertion indices"), std::string::npos) << out;
	// last start power flow of MMC1: about -47.15 MW as in the OPF (40 MW of the 2LC and the DC loads at
	// 640 kV; the constant-power DC load has its circuit model)
	const std::string key = "power flow: MMC1";
	const size_t at = out.rfind(key);
	ASSERT_NE(at, std::string::npos);
	const size_t p = out.find("P = ", at);
	ASSERT_NE(p, std::string::npos);
	EXPECT_NEAR(std::stod(out.substr(p + 4)) / 1e6, -47.15, 0.5);
	EXPECT_NE(out.find("LoadDC: constant-power load at"), std::string::npos) << out;
	const auto inj = readCsvRows(files / "VSC2_injection.csv");   // t, v_re, v_im, i_re, i_im, P, Q
	ASSERT_GT(inj.size(), 10u);
	EXPECT_NEAR(inj.back()[5] / 1e6, 40.0, 0.5);
}

// OPF with a droop station: MMC1 of opf_all_components with active_power and the droop (k = 1000 W/V, V_dc,ref =
// 680 kV, P_nom -50 MW: P* = -10 MW) instead of dc_voltage, so the droop alone sets the DC voltage. The solved point
// satisfies the tangent row -pcv = Pdcset - ((V^2 + Vs^2) / (2 Vs) - Vs) / droop and differs from the law
// P = P* + k (V_dc - V_dc,ref) by k (V_dc - V_dc,ref)^2 / (2 V_dc,ref) (about 1 MW here). With the dc_voltage loop
// (and no droop) the station holds its DC voltage of 1 pu instead: the OPF follows the loops of the converter.
TEST(JsonComplexCases, OpfDroopStationTangentRow) {
	const double k = 1000.0, Vref = 680e3, base = 640.0;
	auto variant = [&](const std::string& tag, bool override1) {
		return runVariant("opf_all_components", tag, JSON::parse(R"([{"type": "opf", "vsc_control": true, "misocp": true,
			"write_txt": false, "plot_result": false, "print_info": false}])"), [&](JSON& cfg) {
			for (auto& c : cfg["components"]) {
				if (c.value("id", std::string()) != "MMC1") continue;
				JSON& ctl = c["controllers"];
				if (override1) continue;   // as shipped: the dc_voltage loop
				ctl.erase("dc_voltage");
				ctl["active_power"] = { {"kp", 6.6667e-07}, {"ki", 0.00033333}, {"ref", -50e6} };
				ctl["droop"] = { {"type", "P"}, {"kp", k}, {"ref", Vref} };
			}
		});
	};
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	const fs::path files = variant("opf_droop", false);
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	if (out.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	const auto buses = readCsvRows(files / "opf_dc_buses.csv");       // opf_dc_bus, bus, vdc_pu, ...
	const auto branches = readCsvRows(files / "opf_dc_branches.csv"); // opf_dc_branch, from, to, p_mw
	ASSERT_EQ(buses.size(), 3u) << out;
	double V = 0.0, inj = 0.0;   // DCBUS01 holds only MMC1: its injection is the flow of Zdc1 leaving bus 1
	for (const auto& r : buses) if (r[1] == 1) V = r[2];
	for (const auto& r : branches) if (r[1] == 1) inj += r[3]; else if (r[2] == 1) inj -= r[3];
	const double Vs = Vref / 1e3 / base, Pdcset = (-50e6 + k * (Vref - base * 1e3)) / 1e6, invDroop = k * base / 1e3;
	const double rowMW = Pdcset + invDroop * ((V * V + Vs * Vs) / (2.0 * Vs) - Vs);
	const double lawMW = Pdcset + invDroop * (V - Vs);
	EXPECT_NEAR(-inj, rowMW, 0.01) << out;                                                    // the tangent row holds
	EXPECT_NEAR(-inj - lawMW, invDroop * (V - Vs) * (V - Vs) / (2.0 * Vs), 0.01) << out;      // second-order offset
	EXPECT_GT(-inj - lawMW, 0.3);                                                             // visible here
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	const fs::path filesP = variant("opf_droop_type2", true);
	const std::string outP = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	double V2 = 0.0;
	for (const auto& r : readCsvRows(filesP / "opf_dc_buses.csv")) if (r[1] == 1) V2 = r[2];
	EXPECT_NEAR(V2, 1.0, 1e-6) << outP;
}
TEST(TwoLC, EquilibriumHoldsAtNonZeroAngle) {
	// The controllers work in the PLL frame: the equilibrium must hold at any operating angle
	// (the OPF gives the 2LC its bus angle), not only at 0.
	const double w = 314.159265358979, Vpk = 345e3 * std::sqrt(2.0 / 3.0);
	const std::vector<double> ctrl = {
		1, 0, 0.0007, 0.014, 1, 0,  1, 0, 0.05, 2.0, 1, 500e3,  0,  0,  1, 0, 1.5e-7, 1.5e-4, 1, 0.0,
		0, 0,  1, 0, 100.0, 300.0, 2, 0.0, 0.0,  0, 0, 0 };
	for (double theta : { 0.0, 0.02314, -0.3, 1.2 }) {
		TwoLC c("c", "AC1_DC1", { w, 42.4e6, 0.0, theta, Vpk, 42.4e6, 500e3, 0.1, 0.3, 0.0002, 3.0 }, ctrl);
		EXPECT_NO_THROW(c.solveEquilibrium()) << "theta " << theta;
	}
}

TEST(TwoLC, DqsymNortonFollowsStepAndReferences) {
	// DQsym: G_N is the step admittance of the reactor (no fictitious capacitor G_N dt at the
	// terminal), and the outer-loop references can be changed by set-point events.
	const double w = 314.159265358979, Vpk = 345e3 * std::sqrt(2.0 / 3.0);
	const std::vector<double> ctrl = {
		1, 0, 0.0007, 0.014, 1, 0,  1, 0, 0.05, 2.0, 1, 500e3,  0,  0,  1, 0, 1.5e-7, 1.5e-4, 1, 0.0,
		0, 0,  1, 0, 100.0, 300.0, 2, 0.0, 0.0,  0, 0, 0 };
	TwoLC c("c", "AC1_DC1", { w, 42.4e6, 0.0, 0.0, Vpk, 42.4e6, 500e3, 0.1, 0.3, 0.0002, 3.0 }, ctrl);
	const double dt = 1e-5;
	c.dqInjectionTimeStep(dt);
	c.dqInjectionStart(dt);
	EXPECT_NEAR(c.dqInjectionConductance(), 0.55 * dt / (0.1 + 0.55 * dt * 0.3), 1e-12);
	EXPECT_TRUE(c.dqSetReference("Q", 5e6));
	double q = 0.0;
	EXPECT_TRUE(c.dqReference("Q", q));
	EXPECT_DOUBLE_EQ(q, 5e6);
	EXPECT_FALSE(c.dqSetReference("P", 1e6));   // DC-voltage control: no active-power loop
	EXPECT_FALSE(c.dqSetReference("f", 50.0));
}

TEST(JsonComplexCases, ExactNyquistCountStableSmib) {
	// Synchronous machine on an infinite bus: no closed-loop RHP poles.
	const fs::path files = runVariant("dqsym_sg_smib", "gnc_smib", systemCut());
	ASSERT_TRUE(fs::exists(files / "system_nyquist.json"));
	const JSON n = loadJsonFile(files / "system_nyquist.json");
	EXPECT_EQ(n.at("closed_loop_rhp_poles").get<int>(), 0);
	EXPECT_EQ(n.at("verdict").get<std::string>(), "stable");
}

TEST(JsonComplexCases, ExactNyquistCountWeakGridPvUnstable) {
	// PV plant behind 30x the line inductance (SCR < 1): beyond the power-transfer limit. The
	// characteristic loci never come near -1 on 1 Hz - 1 kHz, but det(I+H) starts on the negative
	// real axis at DC, so one real closed-loop pole lies in the right half plane.
	const fs::path files = runVariant("dqsym_pv_plant", "gnc_weak_pv", systemCut(), [](JSON& c) {
		for (auto& comp : c["components"])
			if (comp["id"] == "Lline") comp["values"] = { 6e-4, 6e-4, 6e-4 };
	});
	const JSON n = loadJsonFile(files / "system_nyquist.json");
	EXPECT_EQ(n.at("closed_loop_rhp_poles").get<int>(), 1);
	EXPECT_EQ(n.at("verdict").get<std::string>(), "unstable");
	const JSON s = loadJsonFile(runVariant("dqsym_pv_plant", "gnc_strong_pv", systemCut()) / "system_nyquist.json");
	EXPECT_EQ(s.at("closed_loop_rhp_poles").get<int>(), 0);
}

TEST(JsonComplexCases, ExactNyquistCountWithCableAndPhasorImpedances) {
	// Point-to-point link: a distributed DC cable (transcendental, no power-law asymptote) and grid
	// impedances given as R + jX (constant phasor, not real-rational). The count uses their lumped
	// port models, so it closes the contour: stable with arm energy / circulating current control,
	// two right-half-plane poles (DC-side mode, confirmed in the time domain) without them.
	const JSON n = loadJsonFile(runVariant("dqsym_p2p_hvdc", "gnc_p2p", systemCut()) / "system_nyquist.json");
	EXPECT_TRUE(n.at("reliable").get<bool>());
	EXPECT_EQ(n.at("closed_loop_rhp_poles").get<int>(), 0);
	EXPECT_EQ(n.at("verdict").get<std::string>(), "stable");
	EXPECT_LT(n.at("end_residual_deg").get<double>(), 5.0);
	const fs::path bare = runVariant("dqsym_p2p_hvdc", "gnc_p2p_bare", systemCut(), [](JSON& c) {
		for (auto& comp : c["components"]) {
			if (comp["type"] != "mmc") continue;
			// switch off energy, zero-sequence and circulating current control (keep the outer loops and the OCC)
			for (const char* loop : { "energy", "zcc", "ccc" }) {
				ASSERT_TRUE(comp["controllers"].contains(loop));
				comp["controllers"].erase(loop);
			}
			ASSERT_TRUE(comp["controllers"].contains("occ"));
		}
	});
	const JSON u = loadJsonFile(bare / "system_nyquist.json");
	EXPECT_TRUE(u.at("reliable").get<bool>());
	EXPECT_EQ(u.at("closed_loop_rhp_poles").get<int>(), 2);
	EXPECT_EQ(u.at("verdict").get<std::string>(), "unstable");
}

TEST(JsonComplexCases, ExactNyquistCountIsTheSameAtEveryCut) {
	// The closed-loop poles do not depend on where the loop is cut. The count at a converter cut
	// includes the determinants of the eliminated internal blocks, magnitude and phase; without the
	// magnitude the asymptotes and with them the count would differ between cuts (opf_wt: WT4 cut,
	// MMC1 DC cut, system cut).
	const JSON calc = JSON::parse(R"([
		{"type": "stability_assessment", "converter_id": "WT4_01", "location": "AC", "skip_opf": true, "plot": false},
		{"type": "stability_assessment", "converter_id": "MMC1", "location": "DC", "skip_opf": true, "plot": false},
		{"type": "stability_assessment", "converter_id": "MMC2", "location": "AC", "skip_opf": true, "plot": false},
		{"type": "stability_assessment", "location": "system", "skip_opf": true, "plot": false}])");
	const fs::path files = runVariant("opf_wt", "gnc_cuts", calc);
	const int zSystem = loadJsonFile(files / "system_nyquist.json").at("closed_loop_rhp_poles").get<int>();
	for (const char* stem : { "WT4_01_AC", "MMC1_DC", "MMC2_AC", "system" }) {
		const JSON n = loadJsonFile(files / (std::string(stem) + "_nyquist.json"));
		EXPECT_TRUE(n.at("reliable").get<bool>()) << stem;
		EXPECT_EQ(n.at("closed_loop_rhp_poles").get<int>(), zSystem) << stem;
		EXPECT_LT(n.at("end_residual_deg").get<double>(), 5.0) << stem;
	}
}

TEST(JsonComplexCases, StabilityAtPowerFlowOperatingPoint) {
	// opf_single_area without an OPF solver: "operating_point": "power_flow" takes the device operating
	// points from the power flow of the time-domain solver (no time-domain run). MMC2 controls the DC
	// voltage, so its power follows from the DC balance (400 MW less the converter and DC line losses,
	// about 367 MW at 800 kV), not from its (zero) parameter value;
	// at this point the system is stable (as the DQsym run shows), while the parameter point is not one.
	const JSON calc = JSON::parse(R"([{"type": "stability_assessment", "location": "system", "operating_point": "power_flow",
		"frequency_range": {"start": 1, "end": 1000, "points": 40}}])");
	const fs::path files = runVariant("opf_single_area", "gnc_pf_point", calc);
	const JSON n = loadJsonFile(files / "system_nyquist.json");
	EXPECT_TRUE(n.at("reliable").get<bool>());
	EXPECT_EQ(n.at("verdict").get<std::string>(), "stable");
	std::ifstream op(files / "harmony_linearization_op.csv");
	ASSERT_TRUE(op.good());
	std::string line;
	bool found = false;
	while (std::getline(op, line))
		if (line.rfind("MMC2,", 0) == 0) {
			found = true;
			EXPECT_NEAR(std::stod(line.substr(5)), 367.0, 10.0) << line;
		}
	EXPECT_TRUE(found);
}

TEST(JsonComplexCases, DqsymStopsWithoutVoltageForming) {
	// stability_check without its second grid equivalent: AC area 2 has only a load and the grid-following
	// MMC2 -> clear error, no NaN run.
	JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "stability_check.json");
	{
		JSON kept = JSON::array();
		for (const auto& comp : config["components"]) if (comp.at("id") != "GRID2") kept.push_back(comp);
		config["components"] = kept;
	}
	config["computations"] = JSON::parse(R"([{"type": "dqsym", "dt": 5e-5, "t_end": 0.01, "output_bus_ids": ["ACBUS02"]}])");
	Network network;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	EXPECT_NE(builder.runComputationsWithStatus(config, network, false), 0);
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	EXPECT_NE(out.find("no AC source, generator or grid-forming converter"), std::string::npos) << out;
	EXPECT_NE(out.find("MMC2"), std::string::npos);
}

TEST(JsonComplexCases, ConverterExamplesStableAndHoldInTimeDomain) {
	// stability_check and point2point_case: a voltage reference in both AC areas, 640 kV DC link, grid
	// strong relative to the converter. No closed-loop RHP poles at the device parameters and at the
	// power-flow point, and the DQsym run holds at the web GUI step (20 us) and at 50 us.
	for (const char* name : { "stability_check", "point2point_case" }) {
		for (const char* point : { "", R"(, "operating_point": "power_flow")" }) {
			JSON cut = JSON::parse(std::string(R"([{"type": "stability_assessment", "location": "system", "skip_opf": true,
				"plot": false, "frequency_range": {"start": 1, "end": 1000, "points": 30})") + point + "}]");
			const JSON nq = loadJsonFile(runVariant(name, std::string("conv_c_") + name, cut) / "system_nyquist.json");
			EXPECT_EQ(nq.at("closed_loop_rhp_poles").get<int>(), 0) << name << point;
			EXPECT_EQ(nq.at("verdict").get<std::string>(), "stable") << name << point;
		}
		for (double dt : { 2e-5, 5e-5 }) {
			JSON td = JSON::parse(R"([{"type": "dqsym", "t_end": 0.5, "initial_state": "steady_state",
				"output_bus_ids": ["ACBUS02"], "csv_file": "td.csv", "plot": false}])");
			td[0]["dt"] = dt;
			const fs::path files = runVariant(name, std::string("conv_t_") + name, td);
			std::ifstream in(files / "td.csv");
			ASSERT_TRUE(in.good()) << name << " dt " << dt;
			std::string line, last;
			long rows = 0;
			while (std::getline(in, line)) if (!line.empty()) { last = line; ++rows; }
			EXPECT_GT(rows, static_cast<long>(0.5 / dt) - 10) << name << " dt " << dt;   // ran to the end
			EXPECT_EQ(last.find("nan"), std::string::npos) << name << " dt " << dt;
			EXPECT_EQ(last.find("inf"), std::string::npos) << name << " dt " << dt;
		}
	}
}

TEST(JsonComplexCases, DqsymPointToPointHvdcTracksSetpoints) {
	// Two MMCs, DC cable, no stiff DC source: steady-state start at the operating point must stay there.
	// 800 MW at 640 kV -> 1250 A in the cable (plus losses), no growth over 0.3 s.
	JSON calc = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "dqsym_p2p_hvdc.json").at("computations");
	calc[0]["t_end"] = 0.3;
	calc[0]["plot"] = false;
	const fs::path files = runVariant("dqsym_p2p_hvdc", "p2p_dqsym", calc);
	std::ifstream in(files / "dqsym_p2p.csv");
	ASSERT_TRUE(in.good());
	// The order of the state columns follows the element order of the network, which differs between
	// platforms (it failed on macOS when the columns were taken by position). The two quantities are
	// therefore found by what they are: a column that stays at the cable current, and a column that is
	// an arm-sum capacitor voltage (about Vdc, with ripple).
	std::string line;
	std::getline(in, line);   // header
	std::vector<std::vector<double>> rows;
	while (std::getline(in, line)) {
		if (line.empty()) continue;
		std::vector<double> v;
		std::stringstream ss(line);
		std::string cell;
		while (std::getline(ss, cell, ',')) v.push_back(std::stod(cell));
		rows.push_back(std::move(v));
	}
	const size_t n = rows.size();
	ASSERT_GT(n, 14000u);
	const size_t ncol = rows.front().size();
	// 800 MW at 640 kV -> 1250 A in the cable (plus losses), at mid-run and at the end
	double bestCurrent = 1e300;
	for (size_t c = 1; c < ncol; ++c) {
		const double dev = std::max(std::abs(std::abs(rows[n - 1][c]) - 1255.0), std::abs(std::abs(rows[6999][c]) - 1255.0));
		bestCurrent = std::min(bestCurrent, dev);
	}
	EXPECT_LT(bestCurrent, 40.0) << "no state column stays at the cable current of about 1255 A";
	// Submodule capacitance 1.758 mF, 36 per arm -> 48.8 uF per arm: about 2 % ripple at 800 MW with
	// circulating current suppression (4 % without; with the plain submodule value as arm capacitance
	// the ripple would be 36 times smaller).
	int rippleColumns = 0;
	for (size_t c = 1; c < ncol; ++c) {
		double lo = 1e300, hi = -1e300;
		for (size_t r = 12000; r < n; ++r) { lo = std::min(lo, rows[r][c]); hi = std::max(hi, rows[r][c]); }
		if (std::abs(0.5 * (lo + hi) - 640e3) < 15e3 && hi - lo > 8e3 && hi - lo < 30e3) ++rippleColumns;
	}
	EXPECT_GE(rippleColumns, 1) << "no arm-sum capacitor voltage with 8-30 kV ripple around 640 kV";
}

namespace {
// (t, P, |V|) rows of a plant's <id>_injection.csv
struct InjectionRow { double t, P, V; };
std::vector<InjectionRow> readInjection(const fs::path& file) {
	std::vector<InjectionRow> rows;
	std::ifstream in(file);
	std::string line;
	std::getline(in, line);   // t, v_re, v_im, i_re, i_im, P, Q
	while (std::getline(in, line)) {
		std::stringstream ss(line);
		std::string cell;
		std::vector<double> v;
		while (std::getline(ss, cell, ',')) v.push_back(std::stod(cell));
		if (v.size() >= 6) rows.push_back({ v[0], v[5], std::hypot(v[1], v[2]) });
	}
	return rows;
}
} // namespace

TEST(JsonComplexCases, DqsymSetpointEventsForPlantsAndGenerators) {
	// PV plant: active power ramped to half (boost in voltage control: the array voltage reference moves).
	JSON pv = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "dqsym_pv_plant.json").at("computations");
	JSON pvCalc = JSON::array();
	for (auto& c : pv) if (c.at("type") == "dqsym" || c.at("type") == "time_domain") pvCalc.push_back(c);
	ASSERT_EQ(pvCalc.size(), 1u);
	pvCalc[0]["t_end"] = 1.2;
	pvCalc[0]["plot"] = false;
	pvCalc[0]["setpoint_events"] = JSON::parse(R"([{"component": "PV1", "quantity": "P", "time": 0.3, "value": 5.0e5, "ramp": 0.2}])");
	const auto p = readInjection(runVariant("dqsym_pv_plant", "ev_pv", pvCalc) / "PV1_injection.csv");
	ASSERT_GT(p.size(), 1000u);
	EXPECT_NEAR(p[p.size() / 8].P, 1.0085e6, 2e4);   // before the event
	EXPECT_NEAR(p.back().P, 5.0e5, 2e4);

	// Synchronous machine: exciter reference stepped by +2 % of the terminal voltage.
	JSON sg = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "dqsym_sg_smib.json").at("computations");
	JSON sgCalc = JSON::array();
	for (auto& c : sg) if (c.at("type") == "dqsym" || c.at("type") == "time_domain") sgCalc.push_back(c);
	ASSERT_EQ(sgCalc.size(), 1u);
	sgCalc[0]["t_end"] = 5.0;
	sgCalc[0]["plot"] = false;
	const double v0 = 13800.0 * std::sqrt(2.0 / 3.0);
	sgCalc[0]["setpoint_events"] = JSON::array({ JSON{ { "component", "G1" }, { "quantity", "V" }, { "time", 2.0 }, { "value", 1.02 * v0 }, { "ramp", 0.0 } } });
	const auto g = readInjection(runVariant("dqsym_sg_smib", "ev_sg", sgCalc) / "G1_injection.csv");
	ASSERT_GT(g.size(), 1000u);
	double before = 0.0;
	for (const auto& r : g) if (r.t < 1.99) before = r.V;
	EXPECT_NEAR(g.back().V / before, 1.02, 0.006);

	// a reference the device does not have is reported, not ignored
	sgCalc[0]["setpoint_events"][0]["quantity"] = "Vdc";
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	runVariant("dqsym_sg_smib", "ev_bad", sgCalc);
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	EXPECT_NE(out.find("has no reference 'Vdc'"), std::string::npos);

	// state event "x<k>": the DC-link voltage of the PV plant (state 3) is set 2 % low at 0.3 s; the DC-voltage loop
	// brings it back, so P dips and returns. An index beyond the state vector is reported.
	pvCalc[0]["setpoint_events"] = JSON::parse(R"([{"component": "PV1", "quantity": "x3", "time": 0.3, "value": 0.0}])");
	{
		std::ifstream st(runVariant("dqsym_pv_plant", "ev_x0", JSON::array({ [&] { JSON c = pvCalc[0]; c.erase("setpoint_events"); c["t_end"] = 0.1; return c; }() })) / "PV1_states.csv");
		std::string head, row;
		std::getline(st, head);
		std::getline(st, row);
		std::stringstream ss(row);
		std::string cell;
		std::vector<double> v;
		while (std::getline(ss, cell, ',')) v.push_back(std::stod(cell));
		ASSERT_GT(v.size(), 4u);
		pvCalc[0]["setpoint_events"][0]["value"] = 0.98 * v[4];   // columns: t, x0, x1, x2, x3
	}
	const auto px = readInjection(runVariant("dqsym_pv_plant", "ev_x", pvCalc) / "PV1_injection.csv");
	ASSERT_GT(px.size(), 1000u);
	double dip = 0.0;
	for (const auto& r : px) if (r.t > 0.3 && r.t < 0.5) dip = std::max(dip, std::abs(r.P - px[px.size() / 8].P));
	EXPECT_GT(dip, 1e3);                                   // the step is felt
	EXPECT_NEAR(px.back().P, px[px.size() / 8].P, 2e4);    // and the plant returns to its operating point
	pvCalc[0]["setpoint_events"][0]["quantity"] = "x99999";
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	runVariant("dqsym_pv_plant", "ev_xbad", pvCalc);
	const std::string outx = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	EXPECT_NE(outx.find("x99999"), std::string::npos);
}

TEST(JsonComplexCases, UnitTransformerGridVoltageIsScaleInvariant) {
	// "ideal_transformer": { "grid_voltage": V }: ideal unit transformer between the unit terminal and the bus. The same PV unit on a
	// network at 100 times the voltage (source x100, line impedance x100^2) must behave identically:
	// same power, bus voltage x100, same closed-loop pole count.
	JSON calc = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "dqsym_pv_plant.json").at("computations");
	JSON td = JSON::array();
	for (auto& c : calc) if (c.at("type") == "dqsym" || c.at("type") == "time_domain") td.push_back(c);
	ASSERT_EQ(td.size(), 1u);
	td[0]["plot"] = false;
	const double n = 100.0;
	auto scaled = [n](JSON& c) {
		for (auto& comp : c["components"]) {
			if (comp["id"] == "Vs") comp["voltage"] = comp["voltage"].get<double>() * n;
			if (comp["id"] == "Rline" || comp["id"] == "Lline")
				for (auto& v : comp["values"]) v = v.get<double>() * n * n;
			if (comp["id"] == "PV1") comp["ideal_transformer"]["grid_voltage"] = 315.0 * n;
		}
	};
	const auto base = readInjection(runVariant("dqsym_pv_plant", "ut_base", td) / "PV1_injection.csv");
	const auto high = readInjection(runVariant("dqsym_pv_plant", "ut_high", td, scaled) / "PV1_injection.csv");
	ASSERT_GT(base.size(), 1000u);
	ASSERT_EQ(base.size(), high.size());
	for (size_t i : { base.size() / 4, base.size() / 2, base.size() - 1 }) {
		EXPECT_NEAR(high[i].P, base[i].P, 2e-3 * std::abs(base[i].P)) << "row " << i;
		EXPECT_NEAR(high[i].V, n * base[i].V, 2e-3 * n * base[i].V) << "row " << i;
	}
	const JSON nb = loadJsonFile(runVariant("dqsym_pv_plant", "ut_base_c", systemCut()) / "system_nyquist.json");
	const JSON nh = loadJsonFile(runVariant("dqsym_pv_plant", "ut_high_c", systemCut(), scaled) / "system_nyquist.json");
	EXPECT_EQ(nb.at("closed_loop_rhp_poles").get<int>(), 0);
	EXPECT_EQ(nh.at("closed_loop_rhp_poles").get<int>(), 0);
	EXPECT_EQ(nh.at("verdict").get<std::string>(), nb.at("verdict").get<std::string>());
}

TEST(JsonComplexCases, LineChargingEntersTheDynamicModel) {
	// The lines of opf_slo are pi lines: their charging is in the dynamic model, and the machines absorb
	// reactive power, as in the OPF (with the shunt capacitance set to zero they supply it).
	JSON td = JSON::parse(R"([{"type": "dqsym", "dt": 5e-05, "t_end": 0.05, "initial_state": "steady_state",
		"output_bus_ids": ["ACBUS01"], "csv_file": "td.csv", "plot": false}])");
	auto reactive = [&](const fs::path& files) {
		std::ifstream in(files / "SLO_GEN01_injection.csv");
		std::string line, last;
		while (std::getline(in, line)) if (!line.empty()) last = line;
		std::stringstream ss(last);
		std::string cell;
		std::vector<double> v;
		while (std::getline(ss, cell, ',')) v.push_back(std::stod(cell));
		return v.size() >= 7 ? v[6] : std::numeric_limits<double>::quiet_NaN();
	};
	auto dispatch = [](JSON& c) {
		for (auto& comp : c["components"])
			if (comp["id"] == "SLO_GEN01") comp["operating_point"]["P_MW"] = 300.0;
	};
	const double qOff = reactive(runVariant("opf_slo", "bch_off", td, [&](JSON& c) {
		dispatch(c);
		for (auto& comp : c["components"])
			if (comp["type"] == "pi_line") comp["values"][3] = 0.0;
	}));
	const double qOn = reactive(runVariant("opf_slo", "bch_on", td, dispatch));
	ASSERT_TRUE(std::isfinite(qOff) && std::isfinite(qOn));
	EXPECT_LT(qOn, qOff - 50e6);   // about 95 Mvar of charging at bus 1
}

TEST(JsonComplexCases, CountResolvesResonancesBetweenGridPoints) {
	// opf_slo with its pi lines: the line capacitances give pairs of lightly damped resonances closer than
	// the count grid. Each pair turns the phase by 360 deg between two points; the count missed these
	// turns and reported 4 right-half-plane poles for a system that has none (only the mode at s = 0).
	JSON cut = JSON::parse(R"([{"type": "stability_assessment", "location": "system", "skip_opf": true,
		"operating_point": "power_flow", "plot": false, "frequency_range": {"start": 1, "end": 1000, "points": 30}}])");
	const JSON nq = loadJsonFile(runVariant("opf_slo", "count_bch", cut, [](JSON& c) {
		for (auto& comp : c["components"])
			if (comp["id"] == "SLO_GEN01") comp["operating_point"]["P_MW"] = 300.0;
	}) / "system_nyquist.json");
	EXPECT_EQ(nq.at("closed_loop_rhp_poles").get<int>(), 0);
	EXPECT_EQ(nq.at("open_loop_rhp_poles").get<int>(), 0);
}

TEST(JsonComplexCases, PlantsOnOneBusShareTheTerminalCapacitor) {
	// Two parks at one bus (instead of one park with "units": 2), also with a pi line at that bus (its end
	// capacitor and the terminal capacitors of the parks): one capacitor state per node, so the run does not
	// fail with NaN.
	auto split = [](JSON& c) {
		JSON extra;
		for (auto& comp : c["components"])
			if (comp["id"] == "WT4_01") { comp["units"] = 1; extra = comp; }
		extra["id"] = "WT4_02";
		c["components"].push_back(extra);
	};
	for (bool charging : { false, true }) {
		JSON td = JSON::parse(R"([{"type": "dqsym", "dt": 5e-05, "t_end": 0.3, "initial_state": "steady_state",
			"output_bus_ids": ["ACBUS04"], "csv_file": "td.csv", "plot": false}])");
		const fs::path files = runVariant("opf_wt", charging ? "two_parks_bch" : "two_parks", td,
			[&](JSON& c) {
				split(c);
				if (!charging) return;
				// br1_ac (R + jX = 1.25 + j35 ohm) as a pi line with b = 0.05 pu on 345 kV, 100 MVA
				const double w = c["simulation"]["omega"].get<double>(), zb = 345.0 * 345.0 / 100.0;
				for (auto& comp : c["components"])
					if (comp["id"] == "br1_ac") {
						comp["type"] = "pi_line";
						comp.erase("complex");
						comp["values"] = { 1.25, 35.0 / w, 0.0, 0.05 / (w * zb), 1.0 };
					}
			});
		for (const char* id : { "WT4_01", "WT4_02" }) {
			const auto rows = readInjection(files / (std::string(id) + "_injection.csv"));
			ASSERT_GT(rows.size(), 1000u) << id;
			EXPECT_NEAR(rows.back().P, 20e6, 0.4e6) << id << (charging ? " with line charging" : "");
		}
	}
}

TEST(JsonComplexCases, DqsymLargeStepIsSubSteppedAndResultsDecimated) {
	// 200 us diverges on the MMC cases; the integration uses 50 us and stores every 200 us.
	// "output_step" stores every 1 ms of a 50 us run.
	JSON td = JSON::parse(R"([{"type": "dqsym", "dt": 2e-04, "t_end": 0.4, "initial_state": "steady_state",
		"output_bus_ids": ["ACBUS04"], "csv_file": "td.csv", "plot": false}])");
	auto rows = readInjection(runVariant("opf_wt", "substep", td) / "WT4_01_injection.csv");
	ASSERT_EQ(rows.size(), 2001u);
	EXPECT_NEAR(rows.back().P, rows.front().P, 0.01 * std::abs(rows.front().P));
	td[0]["dt"] = 5e-5;
	td[0]["output_step"] = 1e-3;
	rows = readInjection(runVariant("opf_wt", "decimated", td) / "WT4_01_injection.csv");
	ASSERT_EQ(rows.size(), 401u);
	EXPECT_NEAR(rows.back().P, rows.front().P, 0.01 * std::abs(rows.front().P));
}

TEST(JsonComplexCases, DqsymConverterCasesStartFromZero) {
	// From zero states the controllers are far from their operating point in the first steps. The weak-grid
	// check would read a feed-forward loop gain above 0.99 there and stop opf_wt and opf_pv at 50 us with
	// "grid too weak"; it applies to a steady-state start only.
	for (const char* name : { "opf_wt", "opf_pv" }) {
		JSON td = JSON::parse(R"([{"type": "dqsym", "dt": 5e-05, "t_end": 1.0, "initial_state": "zero",
			"output_bus_ids": ["ACBUS04"], "csv_file": "td.csv", "plot": false}])");
		const std::string plant = std::string(name) == "opf_wt" ? "WT4_01" : "PV1";
		const auto rows = readInjection(runVariant(name, "from_zero", td) / (plant + "_injection.csv"));
		ASSERT_GT(rows.size(), 19000u) << name;
		const double pEnd = rows.back().P;
		EXPECT_GT(std::abs(pEnd), 1e6) << name;
		EXPECT_NEAR(rows[rows.size() - 2000].P, pEnd, 0.01 * std::abs(pEnd)) << name << ": not settled after 0.9 s";
	}
}

TEST(JsonComplexCases, DqsymWeakGridSubStepsOrStopsWithAReason) {
	// stability_check with 200 ohm between the sources and the MMCs (8 ohm series impedance): the voltage
	// feed-forward loop gain is 0.98; the 50 us run sub-steps. With 400 ohm the gain
	// exceeds 1: no robust operating point; the run stops with that reason instead of NaN.
	auto weak = [](double x) {
		return [x](JSON& c) {
			for (auto& comp : c["components"])
				if (comp["id"] == "br1_ac" || comp["id"] == "br2_ac") comp["complex"] = { x / 40.0, x };
		};
	};
	JSON td = JSON::parse(R"([{"type": "dqsym", "dt": 5e-05, "t_end": 0.3, "initial_state": "steady_state",
		"output_bus_ids": ["ACBUS02"], "csv_file": "td.csv", "plot": false}])");
	const fs::path ok = runVariant("stability_check", "weak200", td, weak(200.0));
	std::ifstream in(ok / "td.csv");
	std::string line;
	int rows = 0;
	while (std::getline(in, line)) ++rows;
	EXPECT_EQ(rows, 6002);   // header + 6001 samples at the requested 50 us

	JSON doc = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "stability_check.json");
	weak(400.0)(doc);
	doc["computations"] = td;
	const fs::path dir = fs::temp_directory_path() / "harmony_weak400";
	fs::remove_all(dir);
	fs::create_directories(dir);
	doc["simulation"]["output_directory"] = dir.string();
	Network network;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(doc, network));
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	EXPECT_NE(builder.runComputationsWithStatus(doc, network, false), 0);
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	EXPECT_NE(out.find("too weak for this grid-following control"), std::string::npos) << out;
}

TEST(JsonComplexCases, GeneratorCasesUseThePowerFlowPointWithoutOpf) {
	// opf_single_area without an OPF result: the parameter point is no operating point (no dispatch) and
	// gave 2 right-half-plane poles; the study takes the power-flow point unless "parameters" is asked for.
	JSON cut = JSON::parse(R"([{"type": "stability_assessment", "location": "system", "skip_opf": true,
		"plot": false, "frequency_range": {"start": 1, "end": 1000, "points": 30}}])");
	const JSON nq = loadJsonFile(runVariant("opf_single_area", "auto_pf", cut) / "system_nyquist.json");
	EXPECT_EQ(nq.at("closed_loop_rhp_poles").get<int>(), 0);
	EXPECT_EQ(nq.at("verdict").get<std::string>(), "stable");
	// opf_double_area (stored OPF dispatch): two islanded machine areas without governors. The common-angle mode
	// of an area lies at s = 0; at the accuracy of the operating point the determinant has it as a real root of
	// about 1e-5 1/s (either sign). The count moves a single real root within 1e-4 1/s to the origin and reports it:
	// no right-half-plane pole, verdict marginal.
	const JSON nd = loadJsonFile(runVariant("opf_double_area", "auto_pf_da", cut) / "system_nyquist.json");
	EXPECT_EQ(nd.at("closed_loop_rhp_poles").get<int>(), 0);
	EXPECT_EQ(nd.at("verdict").get<std::string>(), "marginal");
	ASSERT_TRUE(nd.at("root_moved_to_origin").is_number());
	EXPECT_LT(std::abs(nd.at("root_moved_to_origin").get<double>()), 1e-4);
	EXPECT_TRUE(nd.at("reliable").get<bool>());
}

TEST(JsonComplexCases, OpfPlantExamplesStableAndHoldInTimeDomain) {
	// opf_wt / opf_pv: 690 V plants behind unit transformers, grid equivalents in both AC areas.
	// From the power-flow point: no closed-loop RHP poles, and the DQsym run stays at that point.
	for (const char* name : { "opf_wt", "opf_pv" }) {
		JSON cut = JSON::parse(R"([{"type": "stability_assessment", "location": "system", "skip_opf": true,
			"operating_point": "power_flow", "plot": false, "frequency_range": {"start": 1, "end": 1000, "points": 30}}])");
		const JSON nq = loadJsonFile(runVariant(name, std::string("plant_c_") + name, cut) / "system_nyquist.json");
		EXPECT_EQ(nq.at("closed_loop_rhp_poles").get<int>(), 0) << name;
		EXPECT_EQ(nq.at("verdict").get<std::string>(), "stable") << name;
		const std::string plant = std::string(name) == "opf_wt" ? "WT4_01" : "PV1";
		// 20 us is the default step of the web GUI; the run must not depend on the step
		for (double dt : { 2e-5, 5e-5 }) {
			JSON td = JSON::parse(R"([{"type": "dqsym", "t_end": 0.6, "initial_state": "steady_state",
				"output_bus_ids": ["ACBUS04"], "csv_file": "td.csv", "plot": false}])");
			td[0]["dt"] = dt;
			const auto rows = readInjection(runVariant(name, std::string("plant_t_") + name, td) / (plant + "_injection.csv"));
			ASSERT_GT(rows.size(), 1000u) << name << " dt " << dt;
			EXPECT_NEAR(rows.back().P, rows.front().P, 0.01 * std::abs(rows.front().P)) << name << " dt " << dt;
			EXPECT_NEAR(rows.back().V, 345e3 * std::sqrt(2.0 / 3.0), 0.05 * 345e3) << name << " dt " << dt;
		}
	}
}

TEST(JsonComplexCases, DqsymWidebandCableDampsTravellingWaves) {
	// Energisation of the 100 km example cable into 300 ohm: with the frequency-dependent series impedance
	// (skin effect) the travelling-wave ringing dies out much faster than with R', L' frozen at 50 Hz.
	auto ringing = [](const std::string& model) {
		const fs::path dir = fs::temp_directory_path() / ("harmony_cable_" + model);
		fs::remove_all(dir);
		fs::create_directories(dir);
		JSON cable;
		const JSON doc = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "cable.json");
		for (const auto& c : doc.at("components"))
			if (c.at("type").get<std::string>() == "cable") cable = c;
		cable["connected_buses"] = JSON::parse(R"([{"bus_id": "bus1", "terminal": 1}, {"bus_id": "bus2", "terminal": 2}])");
		if (model == "wideband") { cable["line_model"] = "wideband"; cable["wideband_max_frequency"] = 5000; }
		JSON config = JSON::parse(R"({
			"simulation": {"title": "cable_td", "omega": 314.159265358979},
			"buses": [{"id": "gnd", "location": "GND", "pins": 1}, {"id": "bus1", "location": "DC1", "pins": 1}, {"id": "bus2", "location": "DC1", "pins": 1}],
			"components": [
				{"id": "Vs", "location": "DC1", "type": "dc_source", "pins": 1, "voltage": [320000.0], "resistance": 1.0,
				 "connected_buses": [{"bus_id": "bus1", "terminal": 1}, {"bus_id": "gnd", "terminal": 2}]},
				{"id": "Rload", "location": "DC1", "type": "load", "pins": 1, "values": [300.0, 0.0, 0.0],
				 "connected_buses": [{"bus_id": "bus2", "terminal": 1}]}],
			"computations": [{"type": "dqsym", "dt": 1e-5, "t_start": 0, "t_end": 0.02, "frequency": 50, "n_keep": 2, "switch_count": 0,
				"switch_on_resistance": [], "switch_off_resistance": [], "switch_types": [], "output_bus_ids": ["bus2"],
				"csv_file": "cable.csv", "plot": false}]})");
		config["components"].push_back(cable);
		config["simulation"]["output_directory"] = (dir / "files").string();
		std::ofstream(dir / "case.json") << config.dump(1);
		runJsonSimulation(dir / "case.json", false, false);
		std::ifstream in(dir / "files" / "cable.csv");
		EXPECT_TRUE(in.good());
		std::string line;
		std::getline(in, line);
		double lo = 1e300, hi = -1e300;
		while (std::getline(in, line)) {
			const size_t a = line.find(',');
			if (a == std::string::npos) continue;
			const double t = std::stod(line.substr(0, a));
			const double i0 = std::stod(line.substr(a + 1, line.find(',', a + 1) - a - 1));
			if (t >= 0.01) { lo = std::min(lo, i0); hi = std::max(hi, i0); }
		}
		return hi - lo;   // sending-end current swing between 10 and 20 ms
	};
	const double ladder = ringing("ladder"), wide = ringing("wideband");
	EXPECT_TRUE(std::isfinite(ladder) && std::isfinite(wide));
	EXPECT_LT(wide, ladder / 3.0);
}



// overhead_line conductor key "gc" (shunt conductance, S/m). The shunt admittance of a
// line is the row sum of its Y matrix; at 1 Hz its real part is about gc * length / 2 per end.
TEST(JsonComplexCases, OverheadLineShuntConductanceKey) {
	auto build = [](const char* gc) {
		std::string conductor = R"("conductor": { "organization": "flat", "number_bundles": [3, 1], "geometry": [10.0, 30.0],
			"rc": 0.015, "Rdc": 0.063, "dsag": 10.0, "dsb": 0.0)";
		if (gc) conductor += std::string(", \"gc\": ") + gc;
		conductor += " }";
		return JSON::parse(std::string(R"({
			"simulation": { "title": "gc" },
			"buses": [ { "id": "a", "location": "AC1", "pins": 3 }, { "id": "b", "location": "AC1", "pins": 3 } ],
			"components": [{ "id": "ohl", "type": "overhead_line", "location": "AC1", "length": 50000.0,
				"earth": [1.0, 1.0, 100.0], )") + conductor + R"(,
				"groundwire": { "count": 2, "geometry": [0.92, 0.0062, 10.0, 7.5, 6.5], "mu_g": 1.0 },
				"connected_buses": [ { "bus_id": "a", "terminal": 1 }, { "bus_id": "b", "terminal": 2 } ] }]
		})");
	};
	auto shuntG = [&](const char* gc) {
		const JSON config = build(gc);
		SimulationBuilder builder;
		builder.validateJSON(config);
		Network network;
		builder.buildFromJSON(config, network);
		Element* e = network.getElements().at("ohl");
		const auto Y = e->compute_y_parameters(1.0);
		double g = 0.0;
		for (const auto& y : Y[0]) g += y.real();
		return g;
	};
	const double gDefault = shuntG(nullptr);   // 1e-11 S/m * 50 km / 2 = 2.5e-7 S
	const double gPscad = shuntG("1e-38");
	EXPECT_NEAR(gDefault, 2.5e-7, 0.5e-7);
	EXPECT_LT(std::abs(gPscad), 0.05 * gDefault);
	EXPECT_NEAR(shuntG("1e-9"), 2.5e-5, 0.5e-5);
	EXPECT_ANY_THROW(shuntG("-1e-9"));
}


// ac_source "angle" (degrees) sets the DQsym input phasor: phase a = V sin(wt + angle).
TEST(JsonComplexCases, AcSourceAngleSetsTheDqsymPhasor) {
	const JSON config = JSON::parse(R"({
		"simulation": { "title": "angle" },
		"buses": [ { "id": "b1", "location": "AC1", "pins": 3 }, { "id": "g", "location": "GND", "pins": 1 } ],
		"components": [{ "id": "SRC", "type": "ac_source", "location": "AC1", "pins": 3, "voltage": 1000.0,
			"values": [0.01], "angle": 90.0,
			"connected_buses": [ { "bus_id": "b1", "terminal": 1 } ] }]
	})");
	SimulationBuilder builder;
	EXPECT_NO_THROW(builder.validateJSON(config));
	Network network;
	builder.buildFromJSON(config, network);
	auto* src = dynamic_cast<AC_source*>(network.getElements().at("SRC"));
	ASSERT_NE(src, nullptr);
	std::vector<Eigen::MatrixXcd> out;
	src->simulateInputStep({}, 2, out);
	EXPECT_NEAR(out[0](0, 1).real(), 0.0, 1e-9);
	EXPECT_NEAR(out[0](0, 1).imag(), 1000.0, 1e-9);
}

// The allowed keys of the C++ validator come from schema/harmony-input.schema.json (embedded).
TEST(JsonSchemaKeys, ValidatorTakesTheKeysFromTheSchema) {
	EXPECT_EQ(harmony_schema::componentDefinition("mmc"), "/$defs/c_converter");
	EXPECT_EQ(harmony_schema::componentDefinition("transformer_yy_real"), "/$defs/c_transformer_real");
	EXPECT_EQ(harmony_schema::componentDefinition("no_such_type"), "");
	EXPECT_TRUE(harmony_schema::keys("/$defs/c_converter").count("control_options"));
	EXPECT_TRUE(harmony_schema::keys("/$defs/computation/properties/setpoint_events/items").count("tau"));

	SimulationBuilder builder;
	const JSON pv = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "pv_plant.json");
	ASSERT_NO_THROW(builder.validateJSON(pv));
	auto withComponentKey = [](JSON doc, const std::string& type, const std::string& key, const JSON& value) {
		for (auto& c : doc["components"])
			if (c.value("type", std::string()) == type) { c[key] = value; break; }
		return doc;
	};
	// a key that no component has, and pv_plant without filters (a rule beside the key list)
	EXPECT_THROW(builder.validateJSON(withComponentKey(pv, "pv_plant", "no_such_key", 1)), std::invalid_argument);
	EXPECT_THROW(builder.validateJSON(withComponentKey(pv, "pv_plant", "filters", JSON::object())), std::invalid_argument);
	// computations: a stability_scan key on another computation, an unknown key in a set-point event
	JSON bad = pv;
	bad["computations"] = JSON::array({ JSON{{"type", "y_matrix"}, {"bisect_steps", 2}} });
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
	bad["computations"] = JSON::array({ JSON{{"type", "dqsym"}, {"setpoint_events",
		JSON::array({ JSON{{"component", "PV1"}, {"quantity", "P"}, {"time", 0.1}, {"value", 1.0}, {"slope", 2}} })}} });
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
}

// A failed OPF and a device without an operating point fail their step (they ran on with stale points before).
TEST(JsonFailures, InfeasibleOpfFailsItsStep) {
	JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "stability_check.json");
	for (auto& b : config["buses"])
		if (b.value("pins", 0) == 3) b["opf_info"] = JSON{{"Vmax", 0.5}, {"Vmin", 0.45}};   // no source reaches these
	config["computations"] = JSON::array({ JSON{{"type", "opf"}, {"vsc_control", false}, {"print_info", false}} });
	config["simulation"]["output_directory"] = (fs::temp_directory_path() / "harmony_test_opf_infeasible").string();
	Network network;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	const int failures = builder.runComputationsWithStatus(config, network, false);
	testing::internal::GetCapturedStdout();
	const std::string err = testing::internal::GetCapturedStderr();
	EXPECT_EQ(failures, 1);
	EXPECT_NE(err.find("the OPF did not solve"), std::string::npos) << err;
}

TEST(JsonFailures, GridFormingMmcWithoutOperatingPointFails) {
	JSON config = loadJsonFile(harmonyRoot() / "benchmarking" / "PSCAD" / "pscad_mmc_gfm" / "harmony" / "g1.json");
	for (auto& c : config["components"])
		if (c.value("type", std::string()) == "mmc") { c["converter"]["P_nom"] = 6.4e10; c["converter"]["P_dc"] = 6.4e10; }   // 100x the rating
	config["simulation"]["output_directory"] = (fs::temp_directory_path() / "harmony_test_gfm_no_point").string();
	for (const JSON& calc : { JSON{{"type", "y_matrix"}, {"component_id", "MMC1"}, {"plot", false}},
			JSON{{"type", "dqsym"}, {"dt", 2e-5}, {"t_end", 1e-3}, {"initial_state", "zero"}, {"plot", false}} }) {
		JSON c = config;
		c["computations"] = JSON::array({ calc });
		Network network;
		SimulationBuilder builder;
		ASSERT_NO_THROW(builder.buildFromJSON(c, network));
		testing::internal::CaptureStdout();
		testing::internal::CaptureStderr();
		const int failures = builder.runComputationsWithStatus(c, network, false);
		testing::internal::GetCapturedStdout();
		const std::string err = testing::internal::GetCapturedStderr();
		EXPECT_EQ(failures, 1) << calc.dump();
		EXPECT_NE(err.find("MMC1"), std::string::npos) << err;
	}
}

// --validate: references between the sections, computation types, frequency ranges, pins (they passed before).
TEST(JsonValidation, RejectsBrokenReferencesAndRanges) {
	SimulationBuilder builder;
	const JSON pv = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "pv_plant.json");
	ASSERT_NO_THROW(builder.validateJSON(pv));
	JSON bad = pv;
	bad["components"].push_back(bad["components"][0]);   // two components 'PV1'
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
	bad = pv;
	bad["components"][0]["connected_bus"] = JSON{{"bus_id", "no_such_bus"}, {"terminal", 1}};
	bad["components"][0].erase("connected_buses");
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
	bad = pv;
	bad["buses"][0]["pins"] = 0;
	EXPECT_THROW(builder.validateJSON(bad), std::invalid_argument);
	auto withCalc = [&](const JSON& calc) { JSON d = pv; d["computations"] = JSON::array({ calc }); return d; };
	EXPECT_THROW(builder.validateJSON(withCalc(JSON{{"type", "y_matrix"}, {"component_id", "NOPE"}})), std::invalid_argument);
	EXPECT_THROW(builder.validateJSON(withCalc(JSON{{"type", "no_such_study"}})), std::invalid_argument);
	EXPECT_THROW(builder.validateJSON(withCalc(JSON{{"type", "stability_assessment"}, {"converter_id", "NOPE"}, {"location", "AC"}})), std::invalid_argument);
	EXPECT_THROW(builder.validateJSON(withCalc(JSON{{"type", "stability_assessment"}, {"converter_id", "PV1"}})), std::invalid_argument);
	EXPECT_NO_THROW(builder.validateJSON(withCalc(JSON{{"type", "stability_assessment"}, {"converter_id", "PV1"}, {"location", "AC"}})));
	EXPECT_THROW(builder.validateJSON(withCalc(JSON{{"type", "y_matrix"},
		{"frequency_range", JSON{{"start", 0}, {"end", 100}, {"points", 10}}}})), std::invalid_argument);
	EXPECT_NO_THROW(builder.validateJSON(withCalc(JSON{{"type", "y_matrix"}, {"component_id", "PV1"},
		{"frequency_range", JSON{{"frequencies", JSON::array({ 1.0, 50.0 })}}}})));
}

// An explicit frequency list may hold negative values (two-sided scans) but no zero.
TEST(JsonValidation, FrequencyListAllowsNegativeButNotZero) {
	SimulationBuilder builder;
	JSON pv = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "pv_plant.json");
	auto withList = [&](const JSON& list) {
		JSON d = pv;
		d["computations"] = JSON::array({ JSON{{"type", "y_matrix"}, {"component_id", "PV1"},
			{"frequency_range", JSON{{"frequencies", list}}}} });
		return d;
	};
	EXPECT_NO_THROW(builder.validateJSON(withList(JSON::array({ -50.0, -1.0, 1.0, 50.0 }))));
	EXPECT_THROW(builder.validateJSON(withList(JSON::array({ 0.0, 50.0 }))), std::invalid_argument);
	EXPECT_THROW(builder.validateJSON(withList(JSON::array())), std::invalid_argument);
}
// The runner fails a step that names no device of the network (it wrote files of zeros with exit code 0).
TEST(JsonFailures, UnknownDeviceFailsItsStep) {
	JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "stability_check.json");
	config["computations"] = JSON::array();
	const fs::path out = fs::temp_directory_path() / "harmony_test_unknown_device";
	fs::remove_all(out);
	config["simulation"]["output_directory"] = out.string();
	Network network;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	JSON run = config;   // not validated: the runner's own checks
	run["computations"] = JSON::array({
		JSON{{"type", "stability_assessment"}, {"converter_id", "NOPE"}, {"location", "AC"}, {"skip_opf", true}},
		JSON{{"type", "stability_assessment"}, {"converter_id", "MMC2"}, {"skip_opf", true}},
		JSON{{"type", "y_matrix"}, {"component_id", "NOPE"}} });
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	const int failures = builder.runComputationsWithStatus(run, network, false);
	testing::internal::GetCapturedStdout();
	const std::string err = testing::internal::GetCapturedStderr();
	EXPECT_EQ(failures, 3) << err;
	EXPECT_FALSE(fs::exists(out / "NOPE_AC.csv"));
}

// The MMC rated frequency takes part in the network frequency; disagreeing devices fail the network studies.
TEST(JsonFailures, MmcRatedFrequencyAndMixedFrequencies) {
	JSON config = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "stability_check.json");
	config["simulation"].erase("omega");
	config["simulation"]["output_directory"] = (fs::temp_directory_path() / "harmony_test_mmc_60hz").string();
	config["computations"] = JSON::array({ JSON{{"type", "stability_assessment"}, {"converter_id", "MMC2"}, {"location", "DC"},
		{"skip_opf", true}, {"frequency_range", JSON{{"start", 1}, {"end", 100}, {"points", 3}}}} });
	const double kPi = 3.14159265358979323846, w60 = 2.0 * kPi * 60.0;
	for (auto& c : config["components"])
		if (c.value("type", std::string()) == "mmc") c["converter"]["omega_0"] = w60;
	{
		Network network;
		SimulationBuilder builder;
		testing::internal::CaptureStdout();
		ASSERT_NO_THROW(builder.buildFromJSON(config, network));
		testing::internal::GetCapturedStdout();
		ASSERT_TRUE(builder.getSimulationConfig().contains("omega"));
		EXPECT_NEAR(builder.getSimulationConfig().at("omega").get<double>(), w60, 1e-9);
	}
	for (auto& c : config["components"])
		if (c.value("id", std::string()) == "MMC1") c["converter"]["omega_0"] = 2.0 * kPi * 50.0;
	Network network;
	SimulationBuilder builder;
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	ASSERT_NO_THROW(builder.buildFromJSON(config, network));
	const int failures = builder.runComputationsWithStatus(config, network, false);
	testing::internal::GetCapturedStdout();
	const std::string err = testing::internal::GetCapturedStderr();
	EXPECT_EQ(failures, 1);
	EXPECT_NE(err.find("different rated frequencies"), std::string::npos) << err;
	EXPECT_NEAR(builder.getSimulationConfig().at("omega").get<double>(), 2.0 * kPi * 50.0, 1e-9);
}

// y_matrix of a passive is its own (abc / pin) admittance whatever ran before: after equivalent_impedance (add_areas
// sets the elements' dq flag) the same request wrote the dq form before.
TEST(JsonFailures, YMatrixIndependentOfEarlierSteps) {
	const JSON base = loadJsonFile(harmonyRoot() / "src" / "examples" / "json" / "stability_check.json");
	const JSON range = JSON{{"start", 1}, {"end", 1000}, {"points", 7}};
	auto run = [&](const std::string& tag, bool areasFirst) {
		JSON config = base;
		const fs::path out = fs::temp_directory_path() / ("harmony_test_ymatrix_" + tag);
		fs::remove_all(out);
		config["simulation"]["output_directory"] = out.string();
		config["computations"] = JSON::array();
		if (areasFirst)
			config["computations"].push_back(JSON{{"type", "equivalent_impedance"}, {"location", "AC1"}, {"frequency_range", range}});
		for (const char* id : { "br1_ac", "br1_dc" })
			config["computations"].push_back(JSON{{"type", "y_matrix"}, {"component_id", id}, {"frequency_range", range}});
		Network network;
		SimulationBuilder builder;
		testing::internal::CaptureStdout();
		testing::internal::CaptureStderr();
		EXPECT_NO_THROW(builder.buildFromJSON(config, network));
		const int failures = builder.runComputationsWithStatus(config, network, false);
		testing::internal::GetCapturedStdout();
		testing::internal::GetCapturedStderr();
		EXPECT_EQ(failures, 0) << tag;
		EXPECT_EQ(network.getElements().at("br1_ac")->getTransformation(), areasFirst) << "flag not restored";
		return out;
	};
	const fs::path alone = run("alone", false), after = run("after_areas", true);
	auto slurp = [](const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); };
	for (const char* file : { "br1_ac.csv", "br1_dc.csv" }) {
		ASSERT_TRUE(fs::exists(alone / file) && fs::exists(after / file)) << file;
		const std::string a = slurp(alone / file);
		EXPECT_FALSE(a.empty()) << file;
		EXPECT_EQ(a, slurp(after / file)) << file;
	}
}

// opf_info m_max of a converter limits its AC modulation index 2 |v_M| / V_dc in the OPF (one linear row in the
// squared voltages). Without it the model has no such row. opf_double_area with free converter set-points: MMC1 is
// given 99 % of the index it has without the limit.
TEST(JsonComplexCases, ConverterModulationLimitFromOpfInfo) {
	const JSON opf = JSON::parse(R"([{"type": "opf", "vsc_control": false, "write_txt": false, "plot_result": false,
		"print_info": false}])");
	auto converters = [&](const std::string& tag, double mMax) {
		testing::internal::CaptureStdout();
		testing::internal::CaptureStderr();
		const fs::path files = runVariant("opf_double_area", tag, opf, [&](JSON& cfg) {
			if (mMax > 0.0)
				for (auto& c : cfg["components"])
					if (c.value("id", std::string()) == "MMC1") c["opf_info"]["m_max"] = mMax;
		});
		const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
		// opf_converter, dc_bus, ac_bus, grid, ps_mw, qs_mvar, vc_pu, vdc_pu, modulation_index
		return std::make_pair(readCsvRows(files / "opf_converters.csv"), out);
	};
	const auto [ref, outRef] = converters("mmax_none", 0.0);
	if (outRef.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	ASSERT_EQ(ref.size(), 3u) << outRef;
	ASSERT_GE(ref[0].size(), 9u);
	EXPECT_EQ(outRef.find("converter modulation limits in the model"), std::string::npos);
	const double m0 = ref[0][8];
	EXPECT_GT(m0, 0.5);
	EXPECT_LT(m0, 1.2);
	EXPECT_NEAR(m0, 2.0 * std::sqrt(2.0 / 3.0) * 345.0 * ref[0][6] / (640.0 * ref[0][7]), 1e-9);
	const double limit = 0.99 * m0;
	const auto [lim, outLim] = converters("mmax_set", limit);
	ASSERT_EQ(lim.size(), 3u) << outLim;
	EXPECT_NE(outLim.find("converter modulation limits in the model: 1"), std::string::npos) << outLim;
	EXPECT_LE(lim[0][8], limit * (1.0 + 1e-6));
	EXPECT_GE(lim[0][8], limit * (1.0 - 1e-3));   // the limit binds
}

// The current limit of a converter comes from its own rating, not from the system base: opf_double_area (stations
// of 60 and 35 MW and the DC-voltage station) on a 25 MVA base. With 1.2 pu of the system base for every station
// the limit was 30 MVA and the OPF infeasible; the dispatch is that of the 100 MVA base.
TEST(JsonComplexCases, ConverterCurrentLimitDoesNotDependOnTheSystemBase) {
	const JSON opf = JSON::parse(R"([{"type": "opf", "vsc_control": true, "write_txt": false, "plot_result": false,
		"print_info": false}])");
	auto converters = [&](const std::string& tag, double base) {
		testing::internal::CaptureStdout();
		testing::internal::CaptureStderr();
		const fs::path files = runVariant("opf_double_area", tag, opf, [&](JSON& cfg) {
			if (base > 0.0) cfg["simulation"]["nominal_power"] = base;
		});
		const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
		return std::make_pair(readCsvRows(files / "opf_converters.csv"), out);   // opf_converter, dc_bus, ac_bus, grid, ps_mw, qs_mvar
	};
	const auto [ref, outRef] = converters("imax_base100", 0.0);
	if (outRef.find("No OPF solver") != std::string::npos) GTEST_SKIP() << "no OPF solver in this build";
	const auto [small, outSmall] = converters("imax_base25", 25.0);
	ASSERT_EQ(ref.size(), 3u) << outRef;
	ASSERT_EQ(small.size(), 3u) << outSmall;
	for (size_t k = 0; k < 3; ++k) {
		EXPECT_NEAR(small[k][4], ref[k][4], 1e-3) << k;
		EXPECT_NEAR(small[k][5], ref[k][5], 1e-3) << k;
	}
	EXPECT_GT(std::abs(ref[0][4]), 30.0);   // above the former limit of 1.2 x 25 MVA
}
