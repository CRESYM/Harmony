#pragma once

/**
 * @file named_blocks.h
 * @brief Named-block JSON form of the MMC and WT4 plant (like the synchronous generator).
 *
 * The JSON form of the converters and plants, like the synchronous generator ("machine", "exciter", ...):
 *   mmc, 2lc:                         "converter" { name: value }, "controllers" { loop: { type, kp, ki, ref } },
 *                                     "filters" { name: { T, zeta, f } } (mmc only)
 *   wt4_plant, pv_plant, wt3_plant:   "plant" { name: value }, "controllers" { loop: { kp, ki, ref } },
 *                                     "filters" { name: { shape, T, zeta, f } } (wt4_plant only)
 * The builder turns them into the vectors the C++ classes take. Unknown names and missing required values
 * are errors. The numeric vectors (converter_params, plant_params, controller_params, filter_params) are not
 * read from JSON any more; tools/convert_named_blocks.py converts an old case.
 */

#include <string>
#include <vector>

#include "json_parameters.h"

namespace named_blocks {

/** Names of the WT4 plant vector, in order (the first 33 are required). */
const std::vector<std::string>& wt4PlantNames();
/** Names of the MMC converter vector, in order (the first 14 are required). */
const std::vector<std::string>& mmcConverterNames();
/** Names of the 2LC converter vector, in order (the first 10 are required). */
const std::vector<std::string>& twoLcConverterNames();
const std::vector<std::string>& twoLcControllerNames();
const std::vector<std::string>& twoLcFilterNames();
/** PV: the 22 base values, then Rsr, Rsh (optional pair). */
const std::vector<std::string>& pvPlantNames();
/** PV Source 2 module data (all but G required when any is given). */
const std::vector<std::string>& pvDatasheetNames();
/** WT3: 40 values, then Rconv_ohm, Imag_pu, NLL_pu (all three or none). */
const std::vector<std::string>& wt3PlantNames();
const std::vector<std::string>& pvControllerNames();
const std::vector<std::string>& wt3ControllerNames();
const std::vector<std::string>& wt4ControllerNames();
const std::vector<std::string>& wt4FilterNames();
const std::vector<std::string>& wt3FilterNames();
const std::vector<std::string>& mmcControllerNames();
const std::vector<std::string>& mmcFilterNames();

/** True when the component uses the named form for any group. */
bool usesNamedForm(const JSON& comp, const std::string& type);

/** True when the component still has a numeric-vector key (no longer read). */
bool hasVectorForm(const JSON& comp);
/** The error text for a component with numeric vectors. */
std::string vectorFormMessage(const JSON& comp);

/**
 * Vector for one group from its named block (empty when the block is absent).
 * group: "converter" (mmc, 2lc) or "plant" (wt4_plant, pv_plant, wt3_plant), "controllers", "filters".
 * Throws when the component has a numeric vector, or on unknown or missing names.
 */
std::vector<double> groupVector(const JSON& comp, const std::string& type, const std::string& group,
	const JsonParameterTable& params);

/** True when the component gives the group's block. */
bool hasGroup(const JSON& comp, const std::string& type, const std::string& group);

}  // namespace named_blocks
