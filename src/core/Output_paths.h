#pragma once

#include <filesystem>
#include <iosfwd>
#include <string>

/**
 * @file Output_paths.h
 * @brief Where Harmony writes its result files.
 *
 * All solvers write CSV/text output through @ref harmony_output::file, so the
 * output folder can be chosen per run: from `simulation.output_directory` in a
 * JSON case (set by ComputationRunner), from `Harmony --output-dir <dir>`, or
 * programmatically. The default is `./files`, relative to the working directory,
 * which keeps the behaviour of earlier versions.
 */

namespace harmony_output {

/** @brief Default output folder (`./files`). */
const std::filesystem::path& defaultDirectory();

/** @brief Current output folder. */
const std::filesystem::path& directory();

/** @brief Set the output folder (created on first write). Empty resets to the default. */
void setDirectory(const std::filesystem::path& dir);

/** @brief Create the output folder if needed and return `<directory>/<name>` as a string. */
std::string file(const std::string& name);

/** @brief Significant digits of numbers in result CSV files (0 = stream default, 6). */
int csvPrecision();

/** @brief Set the CSV precision (`simulation.csv_precision`, 1..17; 0 restores the default). */
void setCsvPrecision(int digits);

/** @brief Apply the CSV precision to a result stream; returns the stream. */
std::ostream& applyCsvPrecision(std::ostream& os);

} // namespace harmony_output
