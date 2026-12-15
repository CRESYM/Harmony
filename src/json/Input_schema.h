#pragma once
/**
 * @file Input_schema.h
 * @brief The JSON input schema (schema/harmony-input.schema.json), embedded at build time.
 *
 * The schema is the single list of the keys of every object of a case: the Python package and the web GUI
 * validate against it, and JsonValidator takes its allowed keys from here. Value checks that depend on several
 * keys, on the parameters or on the models stay in the C++ validator.
 */
#include <set>
#include <string>

#include "core/Json.h"

namespace harmony_schema {

/// The parsed schema document.
const nlohmann::json& document();

/// Property names of the schema object at a JSON pointer ("" = the root, "/$defs/simulation",
/// "/$defs/c_converter/properties/control_options", ".../items"). Throws if there is no such object.
std::set<std::string> keys(const std::string& pointer);

/// Pointer of the component definition for a component type ("mmc" -> "/$defs/c_converter"), from the
/// "type" enum or const of the c_* definitions. Empty when the type is unknown.
std::string componentDefinition(const std::string& type);

} // namespace harmony_schema
