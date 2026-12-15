/**
 * @file testExamplePairing.cpp
 * @brief Every JSON example has a C++ twin with the same name and vice versa.
 */
#include <gtest/gtest.h>
#include <filesystem>
#include <set>
#include <string>
#include "examples/example_registry.h"


namespace fs = std::filesystem;

namespace {
fs::path jsonDir() { return fs::path(__FILE__).parent_path().parent_path() / "src" / "examples" / "json"; }

/** C++-only demos of APIs that have no JSON computation (math helpers, plotting, figures). */
const std::set<std::string>& cppOnly() {
	static const std::set<std::string> names = {
	"dqsym_math_operations", "pll_test", "visuals", "certificate_figures",
	"dqsym_simple_mmc",       // its JSON twin is dqsym_mmc.json (registered as both names)
	"dqsym_dsss2", "dqsym_rlc", "dqsym_mmc_controlled", "mmc_gfm",   // hand-built DQsym/GFM matrices
	"admittance_parameters", "pv_ydq_compare" };
	return names;
}
}

TEST(ExamplePairing, EveryJsonExampleHasCppTwin) {
	const auto registry = harmonyCppExampleRegistry();
	ASSERT_TRUE(fs::exists(jsonDir()));
	for (const auto& e : fs::directory_iterator(jsonDir())) {
		if (e.path().extension() != ".json") continue;
		if (e.path().stem().extension() == ".layout") continue;   // GUI diagram layout
		const std::string stem = e.path().stem().string();
		EXPECT_TRUE(registry.count(stem)) << stem << ".json has no --cpp " << stem;
	}
}

TEST(ExamplePairing, EveryCppExampleHasJsonTwin) {
	for (const auto& [name, fn] : harmonyCppExampleRegistry()) {
		if (cppOnly().count(name)) continue;
		EXPECT_TRUE(fs::exists(jsonDir() / (name + ".json"))) << "--cpp " << name << " has no json/" << name << ".json";
	}
}
