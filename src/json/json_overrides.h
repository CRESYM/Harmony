#pragma once

#include <string>
#include <vector>

#include "core/Json.h"

/**
 * @file json_overrides.h
 * @brief Command-line overrides for JSON simulation files (`--set`).
 *
 * Scripting tools (Python, MATLAB, Julia, the web GUI, CI) change a case without
 * editing the file on disk. Two forms are accepted:
 *
 *  - `NAME=VALUE`          sets the root named parameter `parameters.NAME` (number).
 *                          The `parameters` object is created when missing.
 *  - `/json/pointer=VALUE` sets any field addressed by an RFC 6901 JSON pointer,
 *                          e.g. `/simulation/frequency_range/points=400` or
 *                          `/components/2/enabled=false`. VALUE is parsed as JSON;
 *                          if that fails it is stored as a plain string.
 *
 * Overrides are applied in order, before validation, so the usual strict checks
 * still run on the final document.
 */

namespace harmony_json {

/** @brief Apply one override expression to @p doc. Throws std::invalid_argument on bad input. */
void applyOverride(nlohmann::json& doc, const std::string& expression);

/** @brief Apply all overrides in order. */
void applyOverrides(nlohmann::json& doc, const std::vector<std::string>& expressions);

} // namespace harmony_json
