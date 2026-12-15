#ifndef HARMONY_UI_VISUALIZATION_H
#define HARMONY_UI_VISUALIZATION_H

/**
 * @file Visualization.h
 * @brief Interactive ImGui/ImPlot visualization for solver results.
 *
 * Provides a shared GUI window with built-in Bode, Nyquist, eigenvalue,
 * participation-factor, and abc waveform plots, plus OPF network rendering
 * and an extension API for custom plot tabs.
 */

#include <Eigen/Dense>
#include "Solver/OPF/Opf_pair_table.h"

#include <complex>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

struct GLFWwindow;

/**
 * @brief Closes the visualization window and stops the GUI thread.
 */
void visualization_stop();

/**
 * @brief Use the host ImGui/GLFW context (HarmonyUI) instead of a background window.
 *
 * Call before any simulation runs. Prevents a second GLFW/ImGui context that can
 * crash with ImGui focus-scope errors.
 */
void visualization_set_embedded_mode(bool enabled);

/** @brief Returns whether plot tabs are registered. */
bool visualization_has_tabs();

/** @brief Remove all registered plot tabs (e.g. before a new run). */
void visualization_clear_tabs();

/** @brief Draw plot tabs inside the current ImGui window (embedded / HarmonyUI mode). */
void visualization_draw_embedded(const char* tabBarId = "HarmonyPlotTabs");

/** @brief Capture a pending PNG save after ImGui::Render() on @p window. */
void visualization_process_pending_save(GLFWwindow* window);

/**
 * @brief Returns whether the visualization window is currently open.
 * @return True if the GUI is running.
 */
bool visualization_is_running();

/**
 * @brief Blocks until the user closes the visualization window.
 *
 * Call at the end of main() to keep the process alive while the GUI is open.
 */
void visualization_wait();

/**
 * @brief Schedules a PNG capture of the named tab on the next rendered frame.
 * @param tab_title Title of the tab to capture (saved as "<tab_title>.png").
 */
void visualization_save_tab(
	const std::string& tab_title,
	const std::filesystem::path& output_dir = {});

/** @brief Titles of tabs currently registered in the visualization window. */
std::vector<std::string> visualization_tab_titles();

/**
 * @brief Registers a custom ImGui/ImPlot draw callback as a new tab.
 *
 * The GUI thread is auto-started on the first call. @p fn is invoked every
 * frame while the tab is active.
 *
 * @param title Tab title shown in the tab bar.
 * @param fn Draw callback executed each frame.
 */
void add_plot_tab(const std::string& title, std::function<void()> fn);

/**
 * @brief Opens a Bode magnitude/phase plot in the visualization window.
 * @param freq Frequency axis (Hz).
 * @param mag_dB Magnitude in dB, one vector per trace.
 * @param phase_deg Phase in degrees, one vector per trace.
 * @param labels Trace legend labels.
 * @param title Plot window title.
 */
extern void bode_plot_implot(
    const std::vector<double>& freq,
    const std::vector<std::vector<double>>& mag_dB,
    const std::vector<std::vector<double>>& phase_deg,
    const std::vector<std::string>& labels,
    const std::string& title);

/**
 * @brief Opens a Nyquist plot in the visualization window.
 * @param H_data Complex frequency response, one vector per trace.
 * @param labels Trace legend labels.
 * @param title Plot window title.
 */
extern void nyquist_plot_implot(
    const std::vector<std::vector<std::complex<double>>>& H_data,
    const std::vector<std::string>& labels,
    const std::string& title);

/// Data of the network view of a stability cut (see network_loci_plot_implot).
struct NetworkLociPlotData {
    std::vector<double> f;                                   ///< frequencies (Hz)
    std::vector<std::vector<std::complex<double>>> lambda;   ///< lambda[k][i]: characteristic locus i at f[k]
    std::vector<double> minDist;                             ///< min_i |1 + lambda_i| at f[k]
    int kMin = -1, iMin = -1;                                ///< closest approach to -1
    double minDistance = 0.0;
    std::vector<double> gridF, gridPhaseDeg;                 ///< curve of the exact Nyquist count (may be empty)
    std::vector<std::pair<std::string, double>> modeShape;   ///< device, participation (sum 1), largest first
    std::string summary;                                     ///< one line above the plots
    double modeHz = 0.0, modeZetaPct = 0.0;                  ///< critical mode (NaN if not estimated)
};

/**
 * @brief Network view of a cut with many ports: characteristic loci around -1 (closest locus in red),
 * the mode shape at the closest approach, min |1 + lambda| over frequency and the curve of the exact count.
 */
extern void network_loci_plot_implot(const NetworkLociPlotData& d, const std::string& title);

/// Data of a stability scan (see stability_scan_plot_implot).
struct StabilityScanPlotData {
    std::string variable, unit, criterion, summary;
    double threshold = 0.0;
    bool boundaryFound = false;
    double boundary = 0.0, boundaryUnacceptable = 0.0;
    std::vector<double> x, minDistance, modeZetaPct;   ///< evaluated points, in the order of the variable
    std::vector<int> Z;
    std::vector<bool> acceptable;
};

/** @brief Stability scan: damping of the critical mode, distance to -1 and Z over the scan variable. */
extern void stability_scan_plot_implot(const StabilityScanPlotData& d, const std::string& title);

/**
 * @brief Plots eigenvalues in the complex plane.
 * @param eigvals List of eigenvalues.
 * @param title Plot window title.
 */
extern void plot_eigenvalues_implot(
    const std::vector<std::complex<double>>& eigvals,
    const std::string& title);

/**
 * @brief Plots participation factor heatmap (states vs modes).
 * @param P Participation factor matrix [state][mode].
 * @param state_labels Row labels (state names).
 * @param mode_labels Column labels (mode indices/names).
 * @param title Plot window title.
 */
extern void plot_participation_factors_implot(
    const std::vector<std::vector<double>>& P,
    const std::vector<std::string>& state_labels,
    const std::vector<std::string>& mode_labels,
    const std::string& title);

/**
 * @brief Plots multiple abc waveform groups on shared axes.
 * @param t Time axis (s).
 * @param Xabc_groups One 3?N matrix per signal group.
 * @param title Plot window title.
 * @param on_analyze Optional callback when the user clicks Analyze at the selected time.
 * @param on_continue Optional callback to extend the time-domain run from t*.
 */
extern void plot_abc_groups_implot(
    const std::vector<double>& t,
    const std::vector<Eigen::MatrixXd>& Xabc_groups,
    const std::string& title,
    std::function<void(double t_sel)> on_analyze = nullptr,
    std::function<void(double t_sel, double extra_t)> on_continue = nullptr);

/**
 * @brief Container for all OPF topology and solution data needed by viz_opf().
 */
struct OPFVisualData {

    Eigen::MatrixXd bus_entire_ac;
    Eigen::MatrixXd branch_entire_ac;
    Eigen::MatrixXd gen_entire_ac;
    std::vector<Eigen::MatrixXd> res_ac;

    Eigen::MatrixXd bus_dc;
    Eigen::MatrixXd branch_dc;
    Eigen::MatrixXd conv_dc;

    Eigen::VectorXd vn2_dc_k;
    Eigen::VectorXd ps_dc_k;
    Eigen::VectorXd qs_dc_k;
    Eigen::VectorXd v2c_dc_k;   ///< squared voltage at the converter node (behind transformer and reactor), pu
    opf::PairTable<double> pij_dc_k;   ///< DC flow per bus pair with a branch

    std::vector<int> nbuses_ac;
    std::vector<int> ngens_ac;

    std::vector<Eigen::VectorXd> vn2_ac_k;
    std::vector<Eigen::VectorXd> theta_ac_k;   ///< bus voltage angles (rad), per AC grid
    std::vector<Eigen::VectorXd> pgen_ac_k;
    std::vector<Eigen::VectorXd> qgen_ac_k;
    std::vector<Eigen::VectorXd> pres_ac_k;
    std::vector<Eigen::VectorXd> qres_ac_k;

    std::vector<opf::PairTable<double>> pij_ac_k;   ///< AC flows per bus pair with a branch
    std::vector<opf::PairTable<double>> qij_ac_k;

    int    nconvs_dc;
    int    nbuses_dc;
    int    ngrids;

    double baseMVA_ac;
    double baseMW_dc;
    double pol_dc;
};

/**
 * @brief Registers an "AC/DC OPF" network diagram tab in the visualization window.
 *
 * Returns immediately; the window stays open until the user closes it or
 * visualization_stop() / visualization_wait() is called.
 *
 * @param data OPF topology and solved bus/branch quantities.
 */
void viz_opf(const OPFVisualData& data);

/**
 * @brief Write the OPF solution as CSV tables in the output folder (used by the web GUI and scripts):
 *        opf_ac_buses.csv, opf_ac_branches.csv, opf_generators.csv, opf_dc_buses.csv,
 *        opf_dc_branches.csv, opf_converters.csv (MW, MVAr, p.u., degrees).
 */
void write_opf_results_csv(const OPFVisualData& data);

#endif // _VISUALIZATION_H_
