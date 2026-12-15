/**
 * @file json_overrides.cpp
 * @brief Implementation of `--set` overrides for JSON simulation files.
 */
#include "json_overrides.h"

#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace harmony_json {

namespace {

nlohmann::json parseValue(const std::string& text) {
	try {
		return nlohmann::json::parse(text);
	}
	catch (const nlohmann::json::parse_error&) {
		return nlohmann::json(text);
	}
}

/// True when a string value anywhere in @p j (not an object key) contains @p name.
bool stringUses(const nlohmann::json& j, const std::string& name) {
	if (j.is_string()) return j.get<std::string>().find(name) != std::string::npos;
	if (j.is_structured())
		for (const auto& item : j)
			if (stringUses(item, name)) return true;
	return false;
}

} // namespace


void applyOverride(nlohmann::json& doc, const std::string& expression) {
	const auto eq = expression.find('=');
	if (eq == std::string::npos || eq == 0) {
		throw std::invalid_argument(
			"ERROR: --set expects NAME=VALUE or /json/pointer=VALUE, got '" + expression + "'.\n");
	}
	const std::string key = expression.substr(0, eq);
	const std::string valueText = expression.substr(eq + 1);
	if (valueText.empty()) {
		throw std::invalid_argument("ERROR: --set '" + key + "' has an empty value.\n");
	}
	if (!doc.is_object()) {
		throw std::invalid_argument("ERROR: --set requires a JSON object document.\n");
	}

	const nlohmann::json value = parseValue(valueText);

	if (key.front() == '/') {
		try {
			doc[nlohmann::json::json_pointer(key)] = value;
		}
		catch (const nlohmann::json::exception& ex) {
			throw std::invalid_argument(
				"ERROR: --set pointer '" + key + "' is invalid: " + ex.what() + "\n");
		}
		return;
	}

	if (!value.is_number()) {
		throw std::invalid_argument(
			"ERROR: --set parameter '" + key + "' must be numeric, got '" + valueText + "'.\n");
	}
	if (!doc.contains("parameters")) {
		doc["parameters"] = nlohmann::json::object();
	}
	if (!doc.at("parameters").is_object()) {
		throw std::invalid_argument("ERROR: 'parameters' must be an object to use --set.\n");
	}
	// A name that is neither a root parameter nor used in any string of the case (a reference or an
	// expression) changes nothing: a typo was accepted silently.
	if (!doc.at("parameters").contains(key) && !stringUses(doc, key)) {
		throw std::invalid_argument(
			"ERROR: --set parameter '" + key + "' is not a root parameter and is not used in the case.\n");
	}
	doc["parameters"][key] = value;
}


void applyOverrides(nlohmann::json& doc, const std::vector<std::string>& expressions) {
	for (const auto& expression : expressions) {
		applyOverride(doc, expression);
	}
}

} // namespace harmony_json
