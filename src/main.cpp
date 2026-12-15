/**
 * @file main.cpp
 * @brief Unified Harmony entry point: C++ examples and JSON simulations.
 */
#include "ui/cli.h"

#include <filesystem>
#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


int main(int argc, char* argv[]) {
	if (argc > 0) {
		initCliPaths(argv[0]);
	}

	const CliOptions opts = parseCli(argc, argv);

	switch (opts.mode) {
	case CliOptions::Mode::Help:
		printCliHelp();
		// --help / -h and no arguments: success; help shown after an unknown or incomplete argument: failure
		return (opts.target.empty() && argc == 1) || opts.target == "--help" ? EXIT_SUCCESS : EXIT_FAILURE;

	case CliOptions::Mode::ListCpp:
		listCppExamples();
		return EXIT_SUCCESS;

	case CliOptions::Mode::ListJson:
		listJsonFiles(opts.searchPaths);
		return EXIT_SUCCESS;

	case CliOptions::Mode::Cpp:
		return runCppExample(opts.target, opts.plot, opts.verbose);

	case CliOptions::Mode::Json: {
		const auto path = resolveJsonPath(opts.target, opts.searchPaths);
		if (!std::filesystem::exists(path)) {
			printJsonNotFoundHelp(opts.target, opts.searchPaths);
			return EXIT_FAILURE;
		}
		return runJsonSimulation(path, opts.verbose, opts.plot, true, opts.overrides);
	}

	case CliOptions::Mode::StateNames: {
		const auto path = resolveJsonPath(opts.target, opts.searchPaths);
		if (!std::filesystem::exists(path)) {
			printJsonNotFoundHelp(opts.target, opts.searchPaths);
			return EXIT_FAILURE;
		}
		return printStateNames(path, opts.overrides);
	}

	case CliOptions::Mode::Validate: {
		const auto path = resolveJsonPath(opts.target, opts.searchPaths);
		if (!std::filesystem::exists(path)) {
			printJsonNotFoundHelp(opts.target, opts.searchPaths);
			return EXIT_FAILURE;
		}
		std::string error;
		if (!validateJsonFile(path, opts.overrides, error)) {
			std::cerr << "INVALID: " << path.generic_string() << "\n" << error << "\n";
			return EXIT_FAILURE;
		}
		std::cout << "OK: " << path.generic_string() << "\n";
		return EXIT_SUCCESS;
	}

	default:
		printCliHelp();
		return EXIT_FAILURE;
	}
}
