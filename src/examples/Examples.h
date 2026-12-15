#ifndef HARMONY_EXAMPLES_H
#define HARMONY_EXAMPLES_H

#include <string>
#include <utility>
#include <vector>

/**
 * @file Examples.h
 * @brief Declarations for runnable demonstration programs.
 * @ingroup examples
 *
 * Enable one function via the CLI (`Harmony --cpp <name>`) or register it in
 * `src/examples/example_registry.cpp`.
 * Most functions accept @p plotting_enabled to suppress GUI output in CI.
 */

/** @brief Single-area hybrid AC–DC optimal power flow case. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_single_area(bool plotting_enabled = true);

/** @brief OPF case driven by CSV network data. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_csv(bool plotting_enabled = true);

/** @brief AC-only OPF from bundled CSV case data. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_ac(bool plotting_enabled = true);

/** @brief SLO9 AC OPF assembled from Harmony components. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_SLO(bool plotting_enabled = true);
extern void example_IEEE14_cgmes(bool plotting_enabled = true);
extern void example_IEEE118(bool plotting_enabled = true);
extern void example_IEEE14_hvdc_cgmes(bool plotting_enabled = true);

/** @brief Double-area hybrid OPF demonstration. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_double_area(bool plotting_enabled = true);
extern void example_OPF_all_components(bool plotting_enabled = true);

/** @brief Variant OPF case from CSV data. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_csv_1(bool plotting_enabled = true);

/** @brief IEEE 9-bus (MATPOWER case9) AC OPF. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_ieee9(bool plotting_enabled = true);

/** @brief IEEE 9-bus with two point-to-point HVDC links. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_ieee9_hvdc(bool plotting_enabled = true);

/** @brief IEEE 39-bus New England AC OPF. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_ieee39(bool plotting_enabled = true);

/** @brief IEEE 39-bus with a 10-terminal HVDC grid (pglib case39_10). @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_ieee39_hvdc(bool plotting_enabled = true);

/** @brief IEEE RTS zones joined by an HVDC grid (pglib case24_7). @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_rts24_hvdc(bool plotting_enabled = true);

/** @brief OPF study including a PV plant. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_PV(bool plotting_enabled = true);

/** @brief OPF study including a wind-turbine plant. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OPF_WT(bool plotting_enabled = true);

/** @brief Validate core dynamic-phasor (DQsym) math operations. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_DQsym_math_operations(bool plotting_enabled = true);

/** @brief DQsym switching / DSSS demonstration. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_DQsym_DSSS2(bool plotting_enabled = true);

/** @brief Simple RLC circuit in the DQsym framework. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_DQsym_RLC(bool plotting_enabled = true);

/** @brief Simplified MMC model in the DQsym solver. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_DQsym_Simple_MMC(bool plotting_enabled = true);

/** @brief Controlled MMC model in the DQsym solver. @ingroup examples */
extern void example_DQsym_MMC_controlled(bool plotting_enabled = true);

/** @brief Build state-space (A, B, C, D) matrices for an RLC network. @ingroup examples */
extern void example_state_space();

/** @brief Generator element demonstration. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_generator(bool plotting_enabled = true);

/** @brief MMC equilibrium, ABCD, Y-matrix, and eigenvalue study. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_MMC(bool plotting_enabled = true);

/** @brief GFM MMC control mode with StabilityEstimate reuse. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_MMC_gfm(bool plotting_enabled = true);

/** @brief Paper-style device certificate figures (passivity/phase/gate/(P,Q)/local-vs-H). @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_certificate_figures(bool plotting_enabled = true);

/** @brief Averaged type-4 plant with PV / MMC loop selection. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_WT4_plant(bool plotting_enabled = true);
extern void example_WT4_plant_pscad(bool plotting_enabled = true);
extern void example_2LC(bool plotting_enabled = true);
extern void example_2LC_LCL(bool plotting_enabled = true);

/** @brief Averaged PSCAD type-3 plant. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_WT3_plant(bool plotting_enabled = true);

/** @brief Photovoltaic plant model demonstration. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_PV_plant(bool plotting_enabled = true);

/** @brief Write MMC-frame Ydq(f) for Zhao, the ODE, and the PSCAD transfer-function model. */
extern void example_PV_ydq_compare(bool plotting_enabled = true);

/** @brief Overhead transmission line geometry and Y-parameter sweep. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_OHL(bool plotting_enabled = true);

/** @brief Underground cable layers and Y-parameter sweep. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_cable(bool plotting_enabled = true);

/** @brief Transformer topologies and Y-parameters. @ingroup examples */
extern void example_transformer();

/** @brief Instantiate basic element types via constructors. @ingroup examples */
extern void example_constructors();

/** @brief Plotting and visualization utilities. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_visuals(bool plotting_enabled = true);

/** @brief Full AC–DC hybrid stability study. @param plotting_enabled Enable result plots. @ingroup examples */
extern void example_stability_check(bool plotting_enabled = true);

/** @brief Equivalent admittance parameter utilities. @ingroup examples */
extern void example_admittance_parameters();

/** @brief Point-to-point HVDC-style OPF case. @ingroup examples */
extern void example_point2point_case();

/** @brief PLL controller test using ProportionalIntegralController. @ingroup examples */
extern void example_PLL_test();

/** @name C++ twins of JSON-first examples (example_json_counterparts.cpp) */
///@{
extern void example_passives_rlc(bool plotting_enabled = true);
extern void example_mmc_named_params(bool plotting_enabled = true);
extern void example_mmc_unbalanced_rlc(bool plotting_enabled = true);
extern void example_dqsym_transformer_load(bool plotting_enabled = true);
extern void example_dqsym_line_load(bool plotting_enabled = true);
extern void example_dqsym_dc_line(bool plotting_enabled = true);
extern void example_dqsym_cable_wideband(bool plotting_enabled = true);
extern void example_dqsym_pv_plant(bool plotting_enabled = true);
extern void example_dqsym_sg_smib(bool plotting_enabled = true);
/** @brief GFL-GFM interaction: maximum share of grid-following generation (stability scan). */
extern void example_gfl_gfm_share(bool plotting_enabled = true);
/** @brief PSS tuning on a single machine infinite bus (stability scan of the PSS gain). */
extern void example_sg_pss_tuning(bool plotting_enabled = true);
extern void example_dqsym_p2p_hvdc(bool plotting_enabled = true);

/** @brief One stability cut of an example: a device port (location AC / DC / device), the whole
 *  system (location "system"), or several ports at once (@p ports, written to <name>.csv). */
struct ExampleCut {
	std::string device;
	std::string location;
	std::string plot = "bode";
	std::vector<std::pair<std::string, std::string>> ports = {};
	std::string name = "";
};
class Network;
/** @brief Linearize every device and write H / Zin for each cut (mirrors the JSON stability_assessment). */
void runExampleStability(Network& net, const std::vector<ExampleCut>& cuts,
	double f_start = 1.0, double f_end = 1000.0, int points = 200, bool plotting_enabled = false);
///@}

#endif
