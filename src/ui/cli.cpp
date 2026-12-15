/**
 * @file cli.cpp
 * @brief Implementation of the unified Harmony command-line interface.
 */
#include "cli.h"
#include "harmony_banner.h"

#include "examples/example_registry.h"
#include "json/json_overrides.h"
#include "core/Output_paths.h"
#include "json/json_validator.h"
#include "json/simulation_builder.h"
#include "Solver/OPF/Opf_model.h"
#include "Visualization.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

constexpr const char* kHarmonyJsonPathEnv = "HARMONY_JSON_PATH";

void appendUniquePaths(
	std::vector<std::filesystem::path>& dst,
	const std::vector<std::filesystem::path>& src)
{
	for (const auto& path : src) {
		if (std::find(dst.begin(), dst.end(), path) == dst.end()) {
			dst.push_back(path);
		}
	}
}

std::vector<std::filesystem::path> parsePathList(const std::string& value) {
	std::vector<std::filesystem::path> paths;
	std::string token;
	for (const char c : value) {
#ifdef _WIN32
		const bool separator = c == ';';   // ':' is part of a drive letter (D:\cases)
#else
		const bool separator = c == ';' || c == ':';
#endif
		if (separator) {
			if (!token.empty()) {
				paths.emplace_back(token);
				token.clear();
			}
		}
		else {
			token += c;
		}
	}
	if (!token.empty()) {
		paths.emplace_back(token);
	}
	return paths;
}

} // namespace


namespace {

std::vector<std::filesystem::path> repoAnchoredJsonSearchPaths() {
	std::vector<std::filesystem::path> paths;
	if (const auto root = harmonyRepoRoot()) {
		paths.push_back(*root / "src/examples");
		paths.push_back(*root / "src/examples/json");
		paths.push_back(*root / "src/json");
		paths.push_back(*root / "examples");
	}
	return paths;
}

} // namespace


namespace {

std::string normalizeExampleName(std::string name) {
	std::transform(name.begin(), name.end(), name.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	if (name.rfind("example_", 0) == 0) {
		name.erase(0, 8);
	}
	return name;
}

} // namespace


std::vector<std::filesystem::path> builtinJsonSearchPaths() {
	return {
		"src/examples",
		"src/examples/json",
		"src/json",
		"examples",
		"."
	};
}


std::vector<std::filesystem::path> jsonSearchPathsFromEnvironment() {
	if (const char* env = std::getenv(kHarmonyJsonPathEnv)) {
		const std::string value(env);
		if (!value.empty()) {
			return parsePathList(value);
		}
	}
	return {};
}


std::vector<std::filesystem::path> buildJsonSearchPaths(
	const std::vector<std::filesystem::path>& jsonPathOverrides,
	const std::vector<std::filesystem::path>& extraSearchPaths)
{
	std::vector<std::filesystem::path> paths;
	if (!jsonPathOverrides.empty()) {
		paths = jsonPathOverrides;
	}
	else {
		const auto fromEnv = jsonSearchPathsFromEnvironment();
		if (!fromEnv.empty()) {
			paths = fromEnv;
		}
		else {
			appendUniquePaths(paths, repoAnchoredJsonSearchPaths());
			appendUniquePaths(paths, builtinJsonSearchPaths());
		}
	}

	appendUniquePaths(paths, extraSearchPaths);

	if (std::find(paths.begin(), paths.end(), std::filesystem::path(".")) == paths.end()) {
		paths.push_back(".");
	}
	return paths;
}


CliOptions parseCli(int argc, char* argv[]) {
	CliOptions opts;

	for (int i = 1; i < argc; ++i) {
		const std::string arg = argv[i];

		if (arg == "--help" || arg == "-h") {
			opts.mode = CliOptions::Mode::Help;
			opts.target = "--help";   // asked for: exit code 0 (main.cpp); help after a bad argument exits 1
			return opts;
		}
		if (arg == "--list-cpp") {
			opts.mode = CliOptions::Mode::ListCpp;
			opts.searchPaths = buildJsonSearchPaths(opts.jsonPathOverrides, opts.extraSearchPaths);
			return opts;
		}
		if (arg == "--list-json") {
			opts.mode = CliOptions::Mode::ListJson;
			opts.searchPaths = buildJsonSearchPaths(opts.jsonPathOverrides, opts.extraSearchPaths);
			return opts;
		}
		if (arg == "--no-plot") {
			opts.plot = false;
			continue;
		}
		if (arg == "--verbose" || arg == "-v") {
			opts.verbose = true;
			continue;
		}
		if (arg == "--json-path" && i + 1 < argc) {
			opts.jsonPathOverrides.emplace_back(argv[++i]);
			continue;
		}
		if (arg == "--search-path" && i + 1 < argc) {
			opts.extraSearchPaths.emplace_back(argv[++i]);
			continue;
		}
		if (arg == "--cpp" && i + 1 < argc) {
			opts.mode = CliOptions::Mode::Cpp;
			opts.target = argv[++i];
			continue;
		}
		if (arg == "--json" && i + 1 < argc) {
			opts.mode = CliOptions::Mode::Json;
			opts.target = argv[++i];
			continue;
		}
		if (arg == "--state-names" && i + 1 < argc) {
			opts.mode = CliOptions::Mode::StateNames;
			opts.target = argv[++i];
			continue;
		}
		if (arg == "--validate" && i + 1 < argc) {
			opts.mode = CliOptions::Mode::Validate;
			opts.target = argv[++i];
			continue;
		}
		if (arg == "--set" && i + 1 < argc) {
			opts.overrides.emplace_back(argv[++i]);
			continue;
		}
		if (arg == "--output-dir" && i + 1 < argc) {
			// Same as --set /simulation/output_directory="<dir>".
			// The --cpp examples write through harmony_output::file as well: set the folder for them too.
			harmony_output::setDirectory(argv[i + 1]);
			opts.overrides.emplace_back("/simulation/output_directory=" + nlohmann::json(argv[++i]).dump());
			continue;
		}

		if (arg == "--opf-solver" && i + 1 < argc) {
			// Default OPF solver of this run (JSON and --cpp); "solver" of a computation and simulation.opf_solver win.
			try {
				opf::setDefaultSolver(argv[++i]);
			}
			catch (const std::exception& e) {
				std::cerr << e.what() << "\n";
				opts.mode = CliOptions::Mode::Help;
				opts.target = "invalid";
				return opts;
			}
			continue;
		}
		if (arg == "--list-solvers") {
			const auto names = opf::availableSolvers();
			std::cout << "OPF solvers in this build:";
			for (const auto& n : names) std::cout << ' ' << n;
			if (names.empty()) std::cout << " none";
			std::cout << "\n";
			// Gurobi is loaded at run time: say where it was found, or why not
			std::string where;
			if (opf::gurobiLibraryFound(&where)) std::cout << "Gurobi library: " << where << "\n";
			else std::cout << "Gurobi: " << where << "\n";
			std::cout << "Default (automatic choice): ipopt, then gurobi, clarabel, scip (mixed-integer: gurobi, clarabel, scip)\n";
			std::exit(EXIT_SUCCESS);
		}
		if (arg == "--csv-precision" && i + 1 < argc) {
			// Significant digits in result CSVs for this run (JSON and --cpp); simulation.csv_precision wins.
			harmony_output::setCsvPrecision(std::atoi(argv[++i]));
			continue;
		}

		std::cerr << "Unknown or incomplete argument: " << arg << "\n";
		opts.mode = CliOptions::Mode::Help;
		return opts;
	}

	if (opts.mode == CliOptions::Mode::Help && argc == 1) {
		opts.mode = CliOptions::Mode::Help;
	}

	opts.searchPaths = buildJsonSearchPaths(opts.jsonPathOverrides, opts.extraSearchPaths);
	return opts;
}


void printCliHelp() {
	printHarmonyBanner(std::cout);
	std::cout <<
		"Harmony - hybrid AC/DC power-system framework\n\n"
		"HarmonyUI - graphical launcher with example picker, optional plots, and PNG export.\n"
		"  Run HarmonyUI from your build output (developer CLI below is unchanged).\n\n"
		"Usage:\n"
		"  Harmony --cpp <example>     Run a C++ example program\n"
		"  Harmony --json <file>       Run a JSON simulation file\n"
		"  Harmony --validate <file>   Check a JSON file without running it (exit code 0 = valid)\n"
		"  Harmony --state-names <file> Print the plant state names (x0, x1, ...) of a JSON case as JSON\n\n"
		"Options:\n"
		"  --set NAME=VALUE            Override root parameter NAME (repeatable)\n"
		"  --set /json/pointer=VALUE   Override any field, e.g. /simulation/frequency_range/points=400\n"
		"  --output-dir <dir>          Write result files to <dir> (default: simulation.output_directory, ./files)\n"
		"  --csv-precision <n>         Significant digits in result CSVs (1-17, default 6)\n"
		"  --opf-solver <name>         OPF solver: gurobi, clarabel, scip, ipopt or auto (default auto)\n"
		"  --list-solvers              List the OPF solvers of this build\n"
		"  --json-path <dir>           Replace default JSON search dirs (repeatable)\n"
		"  --search-path <dir>         Append JSON search directory (repeatable)\n"
		"  --list-cpp                  List available C++ examples\n"
		"  --list-json                 List JSON files in search paths\n"
		"  --no-plot                   Disable GUI plots (C++ examples and JSON computations)\n"
		"  --verbose, -v               Verbose output\n"
		"  --help, -h                  Show this help\n\n"
		"Default JSON search paths (when HARMONY_JSON_PATH is unset):\n"
		"  src/examples, src/examples/json, src/json, examples, .\n\n"
		"Override defaults for all runs:\n"
		"  set HARMONY_JSON_PATH=D:\\cases;D:\\other   (Windows)\n"
		"  export HARMONY_JSON_PATH=/cases:/other         (Linux/macOS)\n\n"
		"Examples:\n"
		"  Harmony --cpp stability_check\n"
		"  Harmony --json example.json\n"
		"  Harmony --json-path D:\\cases --json my_case.json\n"
		"  Harmony --json src/examples/example.json --verbose\n"
		"  Harmony --json passives_rlc.json --set R_ohm=12 --no-plot\n"
		"  Harmony --validate my_case.json\n";
}


void listCppExamples() {
	const auto names = cppExampleNames();
	std::cout << "Available C++ examples (" << names.size() << "):\n";
	for (const auto& name : names) {
		std::cout << "  " << name << "\n";
	}
}


std::vector<std::string> cppExampleNames() {
	const auto registry = harmonyCppExampleRegistry();
	std::vector<std::string> names;
	names.reserve(registry.size());
	for (const auto& [name, fn] : registry) {
		(void)fn;
		names.push_back(name);
	}
	std::sort(names.begin(), names.end());
	return names;
}


std::vector<std::filesystem::path> discoverJsonFiles(
	const std::vector<std::filesystem::path>& searchPaths)
{
	std::vector<std::filesystem::path> files;
	for (const auto& dir : searchPaths) {
		if (!std::filesystem::is_directory(dir)) {
			continue;
		}
		for (const auto& entry : std::filesystem::directory_iterator(dir)) {
			if (!entry.is_regular_file() || entry.path().extension() != ".json"
				|| entry.path().stem().extension() == ".layout") {   // web-GUI diagram layouts
				continue;
			}
			const auto absolute = std::filesystem::absolute(entry.path());
			if (std::find(files.begin(), files.end(), absolute) == files.end()) {
				files.push_back(absolute);
			}
		}
	}
	std::sort(files.begin(), files.end());
	return files;
}


bool validateJsonFile(const std::filesystem::path& jsonPath, std::string& errorOut) {
	return validateJsonFile(jsonPath, {}, errorOut);
}


bool validateJsonFile(
	const std::filesystem::path& jsonPath,
	const std::vector<std::string>& overrides,
	std::string& errorOut)
{
	errorOut.clear();
	if (!std::filesystem::exists(jsonPath)) {
		errorOut = "File not found: " + jsonPath.generic_string();
		return false;
	}

	std::ifstream stream(jsonPath);
	if (!stream) {
		errorOut = "Unable to open: " + jsonPath.generic_string();
		return false;
	}

	JSON config;
	try {
		config = JSON::parse(stream);
	}
	catch (const JSON::parse_error& ex) {
		errorOut = std::string("JSON parse error at byte ") + std::to_string(ex.byte) + ": " + ex.what();
		return false;
	}

	try {
		harmony_json::applyOverrides(config, overrides);
		JsonValidator::validateRoot(config);
	}
	catch (const std::exception& ex) {
		errorOut = ex.what();
		return false;
	}

	return true;
}


void listJsonFiles(const std::vector<std::filesystem::path>& searchPaths) {
	std::cout << "JSON files in search paths";
	if (const auto root = harmonyRepoRoot()) {
		std::cout << " (repo root: " << root->generic_string() << ")";
	}
	std::cout << ":\n";

	bool found = false;
	for (const auto& dir : searchPaths) {
		if (!std::filesystem::is_directory(dir)) {
			std::cout << "  [skip, not a directory] " << dir.generic_string() << "\n";
			continue;
		}
		for (const auto& entry : std::filesystem::directory_iterator(dir)) {
			if (!entry.is_regular_file()) {
				continue;
			}
			if (entry.path().extension() == ".json" && entry.path().stem().extension() != ".layout") {
				std::cout << "  " << entry.path().generic_string() << "\n";
				found = true;
			}
		}
	}
	if (!found) {
		std::cout << "  (none found)\n";
		std::cout << "Directories checked:\n";
		for (const auto& dir : searchPaths) {
			std::cout << "  " << std::filesystem::absolute(dir).generic_string() << "\n";
		}
		if (std::getenv(kHarmonyJsonPathEnv)) {
			std::cout << "Note: HARMONY_JSON_PATH is set and replaces built-in defaults.\n";
		}
		std::cout << "Use --json-path, --search-path, a full file path, or run from the repository root.\n";
	}
}


std::filesystem::path resolveJsonPath(
	const std::string& input,
	const std::vector<std::filesystem::path>& searchPaths)
{
	const std::filesystem::path direct(input);
	if (std::filesystem::exists(direct)) {
		return std::filesystem::absolute(direct);
	}

	if (const auto root = harmonyRepoRoot()) {
		const std::filesystem::path fromRoot = *root / direct;
		if (std::filesystem::exists(fromRoot)) {
			return std::filesystem::absolute(fromRoot);
		}
	}

	const std::filesystem::path filename = direct.filename();
	for (const auto& dir : searchPaths) {
		const std::filesystem::path candidate = dir / input;
		if (std::filesystem::exists(candidate)) {
			return std::filesystem::absolute(candidate);
		}
		if (!filename.empty() && filename != direct) {
			const std::filesystem::path byName = dir / filename;
			if (std::filesystem::exists(byName)) {
				return std::filesystem::absolute(byName);
			}
		}
	}

	return direct;
}


void printJsonNotFoundHelp(
	const std::string& input,
	const std::vector<std::filesystem::path>& searchPaths)
{
	std::cerr << "JSON file not found: " << input << "\n";

	if (const auto root = harmonyRepoRoot()) {
		std::cerr << "Repository root: " << root->generic_string() << "\n";
	}
	else {
		std::cerr << "Repository root: (not detected - run from the Harmony repo or use a full path)\n";
	}

	std::cerr << "Current directory: "
		<< std::filesystem::absolute(std::filesystem::path(".")).generic_string() << "\n";

	if (std::getenv(kHarmonyJsonPathEnv)) {
		std::cerr << "HARMONY_JSON_PATH=" << std::getenv(kHarmonyJsonPathEnv) << "\n";
	}

	std::cerr << "Search paths:\n";
	for (const auto& dir : searchPaths) {
		std::cerr << "  " << std::filesystem::absolute(dir).generic_string() << "\n";
	}

	std::cerr <<
		"Tips:\n"
		"  Harmony --list-json\n"
		"  Harmony --json src/examples/example.json\n"
		"  Harmony --json-path <dir> --json <file>\n"
		"  Set Working Directory to the repository root in Visual Studio\n";
}


int runCppExample(
	const std::string& name,
	const bool plot,
	const bool verbose,
	const bool waitForPlotClose)
{
	const auto registry = harmonyCppExampleRegistry();
	const std::string key = normalizeExampleName(name);
	const auto it = registry.find(key);
	if (it == registry.end()) {
		std::cerr << "Unknown C++ example '" << name << "'. Use --list-cpp.\n";
		return EXIT_FAILURE;
	}

	if (verbose) {
		std::cout << "Running C++ example: " << key << " (plot=" << (plot ? "on" : "off") << ")\n";
	}

	try {
		it->second(plot);
	}
	catch (const std::exception& e) {
		std::cerr << "Example failed: " << e.what() << "\n";
		return EXIT_FAILURE;
	}

	// Keep ImPlot window open until the user closes it (CLI default).
	// No-op in HarmonyUI embedded mode (no standalone GUI thread).
	if (plot && waitForPlotClose && visualization_is_running()) {
		std::cout << "Close the Harmony Visualization window to exit.\n";
		visualization_wait();
	}

	return EXIT_SUCCESS;
}


int printStateNames(const std::filesystem::path& jsonPath, const std::vector<std::string>& overrides)
{
	std::ifstream stream(jsonPath);
	if (!stream) { std::cerr << "Unable to open: " << jsonPath << "\n"; return EXIT_FAILURE; }
	JSON config;
	try {
		config = JSON::parse(stream);
		harmony_json::applyOverrides(config, overrides);
	}
	catch (const std::exception& e) { std::cerr << e.what() << "\n"; return EXIT_FAILURE; }
	Network network;
	SimulationBuilder builder;
	std::streambuf* old = std::cout.rdbuf();
	std::ostringstream sink;
	std::cout.rdbuf(sink.rdbuf());   // the builder's progress lines would break the JSON
	try { builder.buildFromJSON(config, network); }
	catch (const std::exception& e) { std::cout.rdbuf(old); std::cerr << e.what() << "\n"; return EXIT_FAILURE; }
	std::cout.rdbuf(old);
	nlohmann::json out = nlohmann::json::object();
	for (const auto& [name, elem] : network.getElements()) {
		if (!elem) continue;
		const auto names = elem->dqStateNames();
		if (!names.empty()) out[name] = names;
	}
	std::cout << out.dump() << "\n";
	return EXIT_SUCCESS;
}

int runJsonSimulation(
	const std::filesystem::path& jsonPath,
	const bool verbose,
	const bool plot,
	const bool waitForPlotClose,
	const std::vector<std::string>& overrides)
{
	if (!std::filesystem::exists(jsonPath)) {
		std::cerr << "Input file not found: " << jsonPath << "\n";
		return EXIT_FAILURE;
	}

	if (verbose) {
		std::cout << "Using JSON file: " << jsonPath
			<< " (plot=" << (plot ? "on" : "off") << ")\n";
	}

	std::ifstream stream(jsonPath);
	if (!stream) {
		std::cerr << "Unable to open: " << jsonPath << "\n";
		return EXIT_FAILURE;
	}

	JSON config;
	try {
		config = JSON::parse(stream);
	}
	catch (const JSON::parse_error& ex) {
		std::cerr << "JSON parse error at byte " << ex.byte << ": " << ex.what() << "\n";
		return EXIT_FAILURE;
	}

	try {
		harmony_json::applyOverrides(config, overrides);
	}
	catch (const std::exception& e) {
		std::cerr << e.what() << "\n";
		return EXIT_FAILURE;
	}
	if (verbose && !overrides.empty()) {
		std::cout << "Applied " << overrides.size() << " --set override(s).\n";
	}

	static std::unique_ptr<Network> retained;
	retained = std::make_unique<Network>();
	Network& network = *retained;
	SimulationBuilder builder;
	try {
		builder.buildFromJSON(config, network);
	}
	catch (const std::exception& e) {
		std::cerr << e.what() << "\n";
		return EXIT_FAILURE;
	}

	if (verbose) {
		std::cout << "\n--- Built network ---\n";
	}
	network.printConnections();
	network.printElements();

	try {
		const int failures = builder.runComputationsWithStatus(config, network, plot);
		if (failures > 0) {
			std::cerr << failures << " computation step(s) failed.\n";
			return EXIT_FAILURE;
		}
	}
	catch (const std::exception& e) {
		std::cerr << "Computation failed: " << e.what() << "\n";
		return EXIT_FAILURE;
	}

	if (verbose) {
		std::cout << "\nSimulation finished.\n";
	}

	if (plot && waitForPlotClose && visualization_is_running()) {
		std::cout << "Close the Harmony Visualization window to exit.\n";
		visualization_wait();
	}

	return EXIT_SUCCESS;
}
