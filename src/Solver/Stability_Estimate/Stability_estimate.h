#ifndef HARMONY_SOLVER_STABILITYESTIMATE_STABILITY_ESTIMATE_H
#define HARMONY_SOLVER_STABILITYESTIMATE_STABILITY_ESTIMATE_H

/**
 * @file Stability_estimate.h
 * @brief Small-signal stability and impedance analysis for AC/DC areas.
 *
 * Computes multi-port equivalent admittances and MIMO transfer functions for
 * converter-interfaced subnetworks via a unified MNA that stamps both passive
 * grid elements and converter Y-parameters into a single system matrix.
 * Supports Bode and Nyquist plotting and file export over a swept frequency range.
 *
 * Algorithm (Lekic et al., CIGRE Paris 2026, eqs. 10-17):
 *   Step 1  Partition the network into AC grids, DC grids, and converters.
 *   Step 2  Build the multi-port Y-parameters of each passive AC/DC subnetwork
 *           via adjusted MNA (eq. 2 of the paper).
 *   Step 3  For every converter that is NOT the device-under-test, stamp its
 *           full Y-matrix into a unified MNA together with the passive AC grid
 *           it connects to, and solve for the equivalent DC-side admittance
 *           Y_eq,conv (generalised eqs. 10-12).
 *   Step 4  Close the DC grid around the converter under test (eq. 13-14).
 *   Step 5  Form the MIMO transfer function H = Y_n * Z_eq (eqs. 15-17).
 *
 * The implementation is fully dimension-agnostic: all port sizes are read from
 * Bus::getPinNumber(), so 1-pin (DC scalar), 2-pin (dq AC) and 3-pin (abc AC)
 * buses are handled identically.
 */

#include "core/Constants.h"
#include "Solver/Helper_Functions/Symbolic_functions.h"
#include "network/SubNetwork.h"

#include <complex>
#include <functional>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

class Bus;
class DynamicDevice;
class Element;
class Network;
class SubNetwork;
class Converter;

/**
 * @class StabilityEstimate
 * @brief Performs impedance-based MIMO stability assessment of AC/MTDC networks.
 */
class StabilityEstimate {
public:
    StabilityEstimate() = default;
    ~StabilityEstimate() = default;

    /**
     * @brief Populate AC/DC area maps from the network hierarchy.
     * @param net Network whose area decomposition is used.
     */
    void add_areas(Network* net);

    /**
     * @brief Multi-port admittance parameters of a passive subnetwork.
     *
     * Implements adjusted MNA eq. (2): excites each output port in turn with
     * unit voltage (all others shorted) and reads back the resulting currents.
     * Converters connected to the subnetwork are excluded automatically.
     *
     * @param subnet  Subnetwork to analyse.
     * @param frequency  Evaluation frequency in Hz.
     * @return  Y-parameter matrix of size (sum_pins × sum_pins) where sum_pins
     *          is the total number of pins across all output buses.
     *
     * Park A0 follows @ref getParkPerComponent (default true: per element).
     */
    Eigen::MatrixXcd compute_equivalent_admittance_parameters_num(SubNetwork* subnet, double frequency);

    /**
     * @brief Same as the two-argument overload, with an explicit Park mode.
     * @param park_per_component  True: Park each AC stamp. False: assemble
     *        abc Y and apply A0 once to the AC-block port admittance.
     */
    Eigen::MatrixXcd compute_equivalent_admittance_parameters_num(
        SubNetwork* subnet, double frequency, bool park_per_component);

    /**
     * @brief Same as the three-argument overload, with an explicit Yeff flag.
     * @param yeff  True: block Park with C± Schur correction (eq. 18).
     */
    Eigen::MatrixXcd compute_equivalent_admittance_parameters_num(
        SubNetwork* subnet, double frequency, bool park_per_component, bool yeff);

    /** @brief Park A0 per AC element (true, default) or once per AC block (false). */
    void setParkPerComponent(bool flag) { park_per_component_ = flag; }
    bool getParkPerComponent() const { return park_per_component_; }

    /**
     * @brief Use Yeff (paper eq. 18) on the assembled AC-block abc Y.
     *
     * When true, Park is applied once per AC block (same as
     * @ref setParkPerComponent false) and the C± Schur correction is included.
     */
    void setYeff(bool flag) { yeff_ = flag; }
    /**
     * @brief Open-loop right-half-plane pole count for the exact generalized Nyquist count:
     *        number of eigenvalues with Re > 0 over all devices (each driven by ideal terminal voltages).
     *        @p details lists them (e.g. "MMC1: 1"). A negative count means unknown.
     */
    void setOpenLoopRhp(int count, std::vector<std::string> details = {}) { open_loop_rhp_ = count; open_loop_details_ = std::move(details); }
    /**
     * @brief Open-loop RHP poles of the devices in @p devices only, from the per-device @p details of
     *        setOpenLoopRhp ("ID: n"; "ID (bands -K..K): n" replaces the entry "ID: m" of the same device).
     * @return the sum, or -1 if the details do not add up to @p total (then the caller keeps @p total).
     */
    static int openLoopRhpOfDevices(const std::vector<std::string>& details, int total,
                                    const std::vector<std::string>& devices);
    /// Devices whose stamps the last general cut assembled (the connected components of the cut), sorted.
    const std::vector<std::string>& cutDevices() const { return cut_devices_; }
    /**
     * @brief Operating point of the study, written to <stem>_nyquist.json ("operating_point") and printed.
     * @param source     e.g. "opf", "power_flow", "power_flow at the OPF dispatch", "parameters".
     * @param vscControl 1 / 0: vsc_control of the OPF that gave the point; -1: no OPF.
     * @param note       free text (e.g. a fallback that was taken).
     * @param failed     true: no valid operating point (the OPF or the power flow failed); a stability scan
     *                   reports the value as not evaluated.
     */
    void setOperatingPointInfo(const std::string& source, int vscControl = -1, const std::string& note = "", bool failed = false) {
        op_source_ = source; op_vsc_control_ = vscControl; op_note_ = note; op_failed_ = failed;
    }
    bool getYeff() const { return yeff_; }
    /// Yeff with the zero sequence open at the ports (true, default: no zero-sequence current, as at a converter;
    /// exact against current-injection scans) or grounded (false: zero-sequence voltage held at zero).
    /// With periodic linearisation every band follows it (band 0 is then the block A0 of the open/grounded abc Y).
    /// The plain block A0 (yeff false, no periodic linearisation) and the per-component dq stamps ignore it.
    void setYeffZeroSequenceOpen(bool flag) { yeff_zero_open_ = flag; }
    bool getYeffZeroSequenceOpen() const { return yeff_zero_open_; }
    /// Harmonic order N of Yeff (sidebands w -+ 2k wo, k = 1 .. N). Default 1. For a passive (LTI abc) grid the
    /// bands beyond the first cancel exactly in the Schur complement: every N gives the order-1 result.
    void setYeffOrder(int order) { yeff_order_ = std::max(1, order); }
    int getYeffOrder() const { return yeff_order_; }
    /// Devices linearised about their periodic operating point (a DynamicDevice with hasPeriodicLinearisation():
    /// MMC, 2LC, the plants): the device stamp at w is the harmonic transfer function over the bands w + 2k wo,
    /// |k| <= order, with the sidebands closed by the grid (blocks A0, C-+ of the device's AC area) and the DC
    /// area, reduced onto band 0. Off by default. The device must be the only one of its AC area and of its DC area.
    /// Band 0 of every AC area is then the block A0 of the assembled abc Y (park_per_component is not used) with the
    /// zero-sequence condition of yeff_zero_sequence, as the sidebands. @p order >= 1 when @p flag is set.
    void setPeriodicLinearisation(bool flag, int order = 1) {
        if (flag && order < 1)
            throw std::invalid_argument("periodic_linearisation needs hss_order >= 1 (got " + std::to_string(order) + ").");
        periodic_linearisation_ = flag; hss_order_ = std::max(1, order);
    }
    bool getPeriodicLinearisation() const { return periodic_linearisation_; }

    /// Periodic operating point of a converter or a plant with its grid (solvePeriodicOperatingPoint).
    struct PeriodicOperatingPoint {
        std::complex<double> Ud, Uq, Udc;          ///< 100 Hz phasors of the terminal voltage (d, q) and of the DC voltage, V
        std::complex<double> Id, Iq, Idc;          ///< 100 Hz phasors of the port currents (conventions of compute_y_parameters), A
        Eigen::Vector2d V0, I0;                    ///< mean terminal voltage and AC current (d, q)
        std::complex<double> source_scale;         ///< factor on the AC sources of the area that carries the mean current
        double v_neg = 0.0, i_neg = 0.0;           ///< negative-sequence fundamental (peak) of the terminal voltage and current
        double v_3rd = 0.0;                        ///< positive-sequence third harmonic (peak) of the terminal voltage
        int iterations = 0, orbit_iterations = 0;  ///< fixed-point iterations; Newton iterations of the last orbit
        double step = 0.0;                         ///< last step of the fixed point, relative to the mean voltage
        double residual = 0.0;                     ///< current mismatch at the terminal, relative to the mean current
    };
    /// The 100 Hz component of a device's terminal voltage from its grid, instead of a given periodic input
    /// (a converter, or a plant: then without the DC side).
    /// Unknowns: the 100 Hz phasors of v_d, v_q (and of v_dc) and a complex factor on the AC sources of the area.
    /// Equations at the converter's bus: the grid's abc network at w0 and 3 w0 in the dq frame (blocks A0, C-+ at
    /// 0 and 2 w0, the sources as their current at the bus) against the mean and the 100 Hz current of the
    /// converter's periodic orbit (harmonic balance, @p points instants); the DC area at 2 w0 against the 100 Hz
    /// DC current. The mean terminal voltage is the converter's operating point; the factor on the sources makes
    /// the grid carry its mean current (1 when the sources and the operating point agree). Fixed-point iteration
    /// with the converter's admittance at 2 w0 as the first Jacobian, updated by Broyden's rule. Leaves the
    /// converter with that periodic input and orbit. The converter must be the only device of its areas.
    PeriodicOperatingPoint solvePeriodicOperatingPoint(DynamicDevice* device, int points = 17);

    /**
     * @brief Quantity written by writeFileTF.
     * "h" is Yn Zeq. "zeq" is the grid impedance Zeq = Yeq^{-1}.
     */
    void setQuantity(const std::string& quantity) { quantity_ = quantity; }
    const std::string& getQuantity() const { return quantity_; }

    /**
     * @brief MIMO transfer function at a single frequency.
     *
     * Cuts the network at @p location of @p converter_name and returns
     * H(jω) = Y_n(jω) · Z_eq(jω).
     *
     * The cut side determines which port is excited:
     *   - DC location → H is (p_dc × p_dc) where p_dc = DC bus pin count.
     *   - AC location → H is (p_ac × p_ac) where p_ac = AC bus pin count.
     *
     * All other converters are eliminated into the DC closing admittance via the
     * unified AC+converter MNA (eqs. 10-12 generalised to arbitrary pin counts).
     *
     * @param converter_name  Name of the converter element.
     * @param location  Bus name or area prefix identifying the cut side.
     * @param frequency  Evaluation frequency in Hz.
     * @return  Complex transfer function matrix H(jω).
     */
    Eigen::MatrixXcd compute_transfer_function(std::string converter_name, std::string location, double frequency);

    /**
     * @brief Driving-point impedance at the converter cut: Zin = (Yn + Yeq)^{-1}.
     *
     * Same partition as compute_transfer_function (H = Yn · Yeq^{-1}). On the
     * AC side this is the 2×2 dq impedance seen at the converter PCC, including
     * the converter with the DC grid closed around the other terminals.
     */
    Eigen::MatrixXcd compute_driving_point_impedance(std::string converter_name, std::string location, double frequency);

    /**
     * @brief Write transfer function data to a CSV file over a frequency sweep.
     */
    void writeFileTF(std::string converter_name, std::string location,
                     double start_frequency, double end_frequency, int number_of_points);

    /**
     * @brief Write driving-point Zin to <output directory>/{converter}_{location}_Zin.csv.
     */
    void writeFileZin(std::string converter_name, std::string location,
                      double start_frequency, double end_frequency, int number_of_points);

    /**
     * @brief Write H (or Zeq, see setQuantity) and, optionally, Zin in one sweep.
     *
     * Same files as writeFileTF + writeFileZin, but each frequency is cut once,
     * which halves the work for stability_assessment.
     */
    void writeFilesTFandZin(std::string converter_name, std::string location,
                            double start_frequency, double end_frequency, int number_of_points,
                            bool write_zin = true);

    /**
     * @brief Bode plot of the transfer function over a frequency sweep.
     */
    void bodeplotTF(std::string converter_name, std::string location,
                    double start_frequency, double end_frequency, int number_of_points);

    /**
     * @brief Nyquist plot of the transfer function over a frequency sweep.
     */
    void nyquistplotTF(std::string converter_name, std::string location,
                       double start_frequency, double end_frequency, int number_of_points);

    /** @brief Print a summary of identified AC/DC areas and converters. */
    void print_summary() const;

    /// One port of a (multi-location) cut: device id and "AC", "DC" or "ALL" (every port).
    struct CutPort { std::string device; std::string port; };
    /// Cut list used when a cut function is called with location "cuts".
    void setCuts(const std::vector<CutPort>& cuts) { cuts_ = cuts; }
    /// Ports of the last H / Zin (one label per row, e.g. "MMC1:DC", "MMC1:AC:d"), for CSV headers.
    const std::vector<std::string>& cutPortLabels() const { return cut_labels_; }
    /// CSV stem of a cut: "<id>_<location>", or just @p converter_name for "cuts" / "system".
    static std::string cutStem(const std::string& converter_name, const std::string& location);

    std::unordered_map<std::string, SubNetwork*>& get_ac_grids() { return ac_grids; }
    std::unordered_map<std::string, SubNetwork*>& get_dc_grids() { return dc_grids; }

private:
    std::vector<std::string> ac_grid_names;
    std::vector<std::string> dc_grid_names;

    std::unordered_map<std::string, SubNetwork*> ac_grids;
    std::unordered_map<std::string, SubNetwork*> dc_grids;
    std::unordered_map<std::string, Element*>    converters;

    /**
     * @brief Compute the equivalent DC-side admittance of one converter by
     *        stamping the converter Y-matrix into the passive AC-grid MNA.
     *
     * Generalises eqs. (10)-(12) of Lekic et al. to arbitrary port sizes:
     *   Y_eq,conv = Y_dc + B · (Y_eq,AC − Y_dq)^{-1} · A
     * where B, A, Y_dq, Y_dc are the appropriate sub-blocks of the converter
     * 3-terminal Y-matrix, and Y_eq,AC is the multi-port passive AC admittance.
     *
     * @param conv       Converter element.
     * @param ac_subnet  AC subnetwork the converter connects to.
     * @param frequency  Evaluation frequency in Hz.
     * @return  Equivalent DC-side admittance matrix (p_dc × p_dc).
     */
    Eigen::MatrixXcd computeConverterDcAdmittance(Converter* conv,
                                            SubNetwork* ac_subnet,
                                            double frequency);

    /**
     * @brief Closing impedance seen at @p bus_name of the DC subnetwork when
     *        all other ports are terminated with @p Y_closing.
     *
     * Implements eqs. (13)-(14): partitions the DC Y-parameter matrix around
     * the input port and applies the Schur complement
     *   Y_eq = Y11 − Y12 (Y_closing + Y22)^{-1} Y21.
     *
     * @param sub         DC subnetwork.
     * @param bus_name    Name of the input (main-converter) DC bus.
     * @param Y_param     Multi-port DC admittance matrix.
     * @param Y_closing   Block-diagonal closing admittance from other converters.
     * @return  Equivalent closing admittance matrix (p × p).
     */
    Eigen::MatrixXcd compute_closing_admittance(SubNetwork* sub, std::string& bus_name,
                                         Eigen::MatrixXcd& Y_param, Eigen::MatrixXcd& Y_closing);

    /**
     * @brief Converter-side Yn and grid-side Yeq at the named cut.
     * @return false if the converter or area cannot be resolved.
     */
    bool compute_cut_admittances(std::string converter_name, std::string location, double frequency,
                                 Eigen::MatrixXcd& Yn, Eigen::MatrixXcd& Yeq);

    /**
     * @brief General multi-location cut (any meshed AC/DC system, any number of devices).
     *
     * Every passive AC/DC area is a multi-port admittance over its device buses; every device
     * stamps its full admittance in load convention (current into the device): converters
     * [[Y_dc, B], [-A, -Y_dq]] (the AC block of the converter model is in generator convention),
     * RES / synchronous generators -Y_dq. The listed device ports are torn from their buses; the
     * device side (all components that contain a torn device terminal) is reduced to the torn
     * terminals (Yn), the network side to the buses (Yeq). Exact whenever the cut separates the
     * system; otherwise the error names the bypass and asks for more cut ports.
     */
    bool compute_general_cut(const std::vector<CutPort>& cuts, double frequency,
                             Eigen::MatrixXcd& Yn, Eigen::MatrixXcd& Yeq);
    std::vector<CutPort> cuts_;
    std::vector<std::string> cut_labels_;
    std::vector<std::string> cut_devices_;   ///< devices of the last general cut (set by the main thread only)
    bool cut_devices_valid_ = false;          ///< false: legacy cut path, cutDevices() unknown
public:
    /// Characteristic (eigenvalue) loci of H(jw) on the frequency range of a
    /// study, the distance of every locus to -1, margins and the mode shape at the closest approach.
    struct LociData {
        std::vector<double> f;                                   ///< frequencies (Hz)
        std::vector<std::vector<std::complex<double>>> lambda;   ///< lambda[k][i]: locus i at f[k] (continuous in i)
        std::vector<double> minDist;                             ///< min_i |1 + lambda_i| at f[k]
        int kMin = -1, iMin = -1;                                ///< closest approach to -1
        double minDistance = std::numeric_limits<double>::infinity();
        double gainMargin = std::numeric_limits<double>::quiet_NaN();      ///< 1/|Re| at the worst phase crossover
        double phaseMarginDeg = std::numeric_limits<double>::quiet_NaN();  ///< worst over the gain crossovers
        int crossingsLeft = 0;                                   ///< crossings of the real axis left of -1
        std::vector<std::pair<std::string, double>> modeShape;   ///< device, participation (sum 1) at the closest approach
        std::vector<double> gridF, gridPhaseDeg, gridLog10Det;   ///< curve of the exact count (if computed)
        std::string countSummary;                                ///< "Z = 0: stable" etc. of the exact count (if computed)
        // critical closed-loop mode s = sigma + j 2 pi f near the closest approach (estimateMode), NaN if not found
        double modeFrequencyHz = std::numeric_limits<double>::quiet_NaN();
        double modeSigma = std::numeric_limits<double>::quiet_NaN();   ///< real part (1/s)
        double modeZeta = std::numeric_limits<double>::quiet_NaN();    ///< damping ratio -sigma / |s|
        std::string criticalBasis = "closest approach to -1";          ///< which mode the critical_mode_* fields are
        std::string criticalNote;                                      ///< e.g. why no critical mode is named
        std::string criticalDevice;                                    ///< largest participation in the critical mode
        /// One closed-loop mode per significant dip of a locus: local minimum of |1 + lambda_i| below 1 inside
        /// the range (at most kMaxModes, the deepest first); estimated as the critical mode (estimateMode).
        struct Mode {
            int k = -1, locus = -1;                                    ///< grid index and locus of the dip
            double distance = std::numeric_limits<double>::quiet_NaN();     ///< |1 + lambda| at the dip
            double frequencyHz = std::numeric_limits<double>::quiet_NaN();  ///< estimate, NaN if not found
            double sigma = std::numeric_limits<double>::quiet_NaN();
            double zeta = std::numeric_limits<double>::quiet_NaN();
            bool rough = false;    ///< estimate with a fit residual between 1 % and 5 % (ModeEstimate::rough)
            double fitResidual = std::numeric_limits<double>::quiet_NaN();
            std::vector<std::pair<std::string, double>> shape;         ///< participation per device at the dip
        };
        static constexpr int kMaxModes = 10;
        std::vector<Mode> modes;   ///< after the estimate: without duplicates, ascending frequency
        int leastDamped = -1;      ///< index into modes of the smallest estimated damping ratio, -1 if none
    };
    /// Closed-loop mode near jw* from samples of an analytic function g(jw) on the
    /// imaginary axis (det(I + H)). A local Pade [2/1] fit around w* is continued into the complex
    /// plane and its zero closest to jw* is taken; the window follows the zero until it converges.
    struct ModeEstimate {
        bool ok = false;
        double frequencyHz = 0.0, sigma = 0.0, zeta = 0.0;
        double fitResidual = 0.0;   ///< relative residual of the last local fit
        /// not ok, but a zero was found with a fit residual between 1 % and 5 %: frequencyHz, sigma, zeta hold
        /// that rough estimate (used only to name an unstable mode when no estimate passes the 1 % limit)
        bool rough = false;
    };
    static ModeEstimate estimateMode(const std::function<bool(double, std::complex<double>&)>& g, double fStarHz);
    /// Loci of the last study of this cut (stem as in the file names), empty if none.
    const LociData* lociOf(const std::string& stem) const {
        const auto it = loci_.find(stem);
        return it == loci_.end() ? nullptr : &it->second;
    }
    /// Loci of a sequence of H matrices with port labels (also used by the plots).
    static LociData computeLoci(const std::vector<double>& f, const std::vector<Eigen::MatrixXcd>& H,
                                const std::vector<std::string>& portLabels);
private:
    /// plots of cuts with more ports use the network view (more than one dq port: the n^2 entries of
    /// H say little about stability, and their legend did not fit the plot)
    static constexpr int kNetworkViewPorts = 2;
    mutable std::map<std::string, LociData> loci_;   // the count (a const writer) adds its curve
    void writeLoci(const std::string& stem, const LociData& d) const;
    void networkView(const std::string& converter_name, const std::string& location,
                     double start_frequency, double end_frequency, int number_of_points);
    // Exact generalized Nyquist count
    int open_loop_rhp_ = -1;
    std::vector<std::string> open_loop_details_;
    size_t count_slope_budget_ = 0;  ///< exact count: magnitude-slope refinement stopped at this many points (0: not reached)
    bool count_open_cut_ = false;    ///< exact count: nothing is connected on the network side of the cut
    long count_nonfinite_ = 0;       ///< exact count: linear solves whose matrix was non-finite (replaced by 1e-12 I)
    std::string op_source_;          ///< operating point of the study (setOperatingPointInfo), empty: not given
    int op_vsc_control_ = -1;
    std::string op_note_;
    bool op_failed_ = false;
    // (the arg / log |det| of the eliminated nodal blocks of the last general cut are per thread, in the .cpp)
    void writeNyquistCount(const std::string& stem, const std::vector<double>& f,
        const std::vector<double>& argClosed, const std::vector<double>& logAbsClosed,
        const std::vector<double>& argIH, const std::vector<double>& logAbsIH, bool exactNodal) const;

    bool park_per_component_ = true;
    bool yeff_ = false;
    bool yeff_zero_open_ = true;
    int yeff_order_ = 1;
    bool periodic_linearisation_ = false;
    int hss_order_ = 1;
    std::string quantity_ = "h";
};

#endif // HARMONY_SOLVER_STABILITYESTIMATE_STABILITY_ESTIMATE_H
