#ifndef HARMONY_UI_CLI_H
#define HARMONY_UI_CLI_H

#include "core/Repo_paths.h"
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/**
 * @file cli.h
 * @brief Command-line interface for the unified Harmony executable.
 */

struct CliOptions {
	enum class Mode {
		Help,
		ListCpp,
		ListJson,
		Cpp,
		Json,
		Validate,
		StateNames
	};

	Mode mode = Mode::Help;
	std::string target;
	bool plot = true;
	bool verbose = false;
	/** @brief From `--set NAME=VALUE` / `--set /json/pointer=VALUE` (applied in order). */
	std::vector<std::string> overrides;
	/** @brief From `--json-path` (replaces defaults when non-empty). */
	std::vector<std::filesystem::path> jsonPathOverrides;
	/** @brief From `--search-path` (appended after defaults). */
	std::vector<std::filesystem::path> extraSearchPaths;
	/** @brief Effective search list built in @ref parseCli. */
	std::vector<std::filesystem::path> searchPaths;
};

using ExampleFn = std::function<void(bool plotting_enabled)>;



/** @brief Parse argc/argv into @ref CliOptions. */
CliOptions parseCli(int argc, char* argv[]);

/** @brief Print usage text to stdout. */
void printCliHelp();

/** @brief List registered C++ examples. */
void listCppExamples();

/** @brief Registered C++ example names (sorted). */
std::vector<std::string> cppExampleNames();

/** @brief List JSON files found under configured search paths. */
void listJsonFiles(const std::vector<std::filesystem::path>& searchPaths);

/** @brief Discover `.json` files under @p searchPaths (sorted, unique). */
std::vector<std::filesystem::path> discoverJsonFiles(
	const std::vector<std::filesystem::path>& searchPaths);

/** @brief Parse and schema-validate a JSON simulation file. */
bool validateJsonFile(const std::filesystem::path& jsonPath, std::string& errorOut);

/**
 * @brief Parse, apply `--set` overrides, and schema-validate a JSON simulation file.
 * @param overrides Expressions from `--set` (see json/json_overrides.h).
 */
bool validateJsonFile(
	const std::filesystem::path& jsonPath,
	const std::vector<std::string>& overrides,
	std::string& errorOut);

/** @brief Run a named C++ example. @return 0 on success, non-zero on failure.
 *  @param waitForPlotClose When true (CLI default), block until the plot window closes.
 */
int runCppExample(
	const std::string& name,
	bool plot,
	bool verbose,
	bool waitForPlotClose = true);

/**
 * @brief Run a JSON simulation file. @return 0 on success, non-zero on failure.
 * @param waitForPlotClose When true (CLI default), block until the plot window closes.
 */
/** @brief Build the network of a JSON file and print the DQsym plant state names as JSON
 * ({"<id>": ["x0 name", ...]}); used by the web GUI's state-event editor. @return 0 on success. */
int printStateNames(const std::filesystem::path& jsonPath, const std::vector<std::string>& overrides = {});

int runJsonSimulation(
	const std::filesystem::path& jsonPath,
	bool verbose,
	bool plot = true,
	bool waitForPlotClose = true,
	const std::vector<std::string>& overrides = {});

/** @brief Built-in JSON search directories (used when env/CLI overrides are unset). */
std::vector<std::filesystem::path> builtinJsonSearchPaths();

/** @brief Paths from `HARMONY_JSON_PATH`, or empty if the variable is unset. */
std::vector<std::filesystem::path> jsonSearchPathsFromEnvironment();

/**
 * @brief Build the effective JSON search path list for one invocation.
 * @param jsonPathOverrides If non-empty, replaces defaults (`--json-path`).
 * @param extraSearchPaths Appended after defaults (`--search-path`).
 */
std::vector<std::filesystem::path> buildJsonSearchPaths(
	const std::vector<std::filesystem::path>& jsonPathOverrides,
	const std::vector<std::filesystem::path>& extraSearchPaths);

/** @brief Resolve a JSON path (absolute, relative, or filename in search paths). */
std::filesystem::path resolveJsonPath(
	const std::string& input,
	const std::vector<std::filesystem::path>& searchPaths);

/** @brief Print why a JSON file was not found (search paths, repo root, env). */
void printJsonNotFoundHelp(
	const std::string& input,
	const std::vector<std::filesystem::path>& searchPaths);

#endif // HARMONY_UI_CLI_H