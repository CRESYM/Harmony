#ifndef HARMONY_CORE_REPO_PATHS_H
#define HARMONY_CORE_REPO_PATHS_H

/**
 * @file Repo_paths.h
 * @brief Locating the Harmony repository (bundled data, examples) from the working directory or the executable.
 */

#include <filesystem>
#include <optional>

/// Remember the directory of the running executable (argv[0]) as a second place to look for the repository.
void initCliPaths(const char* argv0);

/// The repository root: the first directory upwards from the working directory, then from the executable's
/// directory, that holds CMakeLists.txt and src/examples/example.json.
std::optional<std::filesystem::path> harmonyRepoRoot();

#endif // HARMONY_CORE_REPO_PATHS_H
