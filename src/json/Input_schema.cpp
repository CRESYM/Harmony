/**
 * @file Input_schema.cpp
 * @brief Access to the embedded JSON input schema (see Input_schema.h and cmake/embed_schema.cmake).
 */
#include "Input_schema.h"

#include <cstddef>
#include <map>
#include <stdexcept>

namespace harmony_schema {

extern const unsigned char kSchemaData[];
extern const std::size_t kSchemaSize;

const nlohmann::json& document() {
	static const nlohmann::json doc = nlohmann::json::parse(
		std::string(reinterpret_cast<const char*>(kSchemaData), kSchemaSize));
	return doc;
}

std::set<std::string> keys(const std::string& pointer) {
	const nlohmann::json& doc = document();
	const nlohmann::json::json_pointer ptr(pointer);
	if (!doc.contains(ptr) || !doc.at(ptr).is_object())
		throw std::logic_error("input schema: no object at '" + pointer + "'");
	const nlohmann::json& node = doc.at(ptr);
	std::set<std::string> out;
	if (node.contains("properties"))
		for (const auto& [k, v] : node.at("properties").items()) {
			(void)v;
			out.insert(k);
		}
	return out;
}

std::string componentDefinition(const std::string& type) {
	static const std::map<std::string, std::string> byType = [] {
		std::map<std::string, std::string> m;
		for (const auto& [name, def] : document().at("$defs").items()) {
			if (name.rfind("c_", 0) != 0 || !def.contains("properties") || !def.at("properties").contains("type")) continue;
			const nlohmann::json& t = def.at("properties").at("type");
			if (t.contains("const") && t.at("const").is_string()) m[t.at("const").get<std::string>()] = "/$defs/" + name;
			if (t.contains("enum"))
				for (const auto& v : t.at("enum"))
					if (v.is_string()) m[v.get<std::string>()] = "/$defs/" + name;
		}
		return m;
	}();
	const auto it = byType.find(type);
	return it == byType.end() ? std::string() : it->second;
}

} // namespace harmony_schema
