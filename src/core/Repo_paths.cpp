/**
 * @file Repo_paths.cpp
 * @brief Locating the Harmony repository from the working directory or the executable.
 */
#include "Repo_paths.h"


namespace {

std::filesystem::path g_executableDir;

bool isHarmonyRepoRoot(const std::filesystem::path& dir) {
	return std::filesystem::exists(dir / "CMakeLists.txt")
		&& std::filesystem::exists(dir / "src/examples/example.json");
}

std::optional<std::filesystem::path> findRepoRootFrom(std::filesystem::path start) {
	if (start.empty()) {
		return std::nullopt;
	}
	try {
		start = std::filesystem::absolute(start);
	}
	catch (const std::filesystem::filesystem_error&) {
		return std::nullopt;
	}
	for (int depth = 0; depth < 10; ++depth) {
		if (isHarmonyRepoRoot(start)) {
			return start;
		}
		const auto parent = start.parent_path();
		if (parent == start) {
			break;
		}
		start = parent;
	}
	return std::nullopt;
}

} // namespace

void initCliPaths(const char* argv0) {
	if (argv0 == nullptr || argv0[0] == '\0') {
		return;
	}
	try {
		g_executableDir = std::filesystem::absolute(std::filesystem::path(argv0)).parent_path();
	}
	catch (const std::filesystem::filesystem_error&) {
		g_executableDir.clear();
	}
}

std::optional<std::filesystem::path> harmonyRepoRoot() {
	if (auto root = findRepoRootFrom(std::filesystem::current_path())) {
		return root;
	}
	if (!g_executableDir.empty()) {
		if (auto root = findRepoRootFrom(g_executableDir)) {
			return root;
		}
	}
	return std::nullopt;
}
