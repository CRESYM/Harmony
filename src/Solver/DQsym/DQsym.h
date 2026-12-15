#ifndef HARMONY_SOLVER_DQSYM_DQSYM_H
#define HARMONY_SOLVER_DQSYM_DQSYM_H

/**
 * @file DQsym.h
 * @brief Dynamic phasor (DQsym) time-domain solver with switch handling.
 *
 * Discretizes the network state-space model in the phasor domain and
 * advances it step-by-step using the DSSS (Discrete-time State-Space
 * Solver) algorithm, supporting breaker state changes during simulation.
 */

#include <functional>
#include <set>
#include "core/Constants.h"
#include "network/Bus.h"
#include "Solver/Helper_Functions/Helper_Functions.h"

class Network; class SubNetwork; class Element;

/**
 * @brief Persistent state for the DSSS phasor-domain integrator.
 *
 * Holds the current switch-modified discrete-time matrices and the
 * previous-step state/switch vectors used to detect topology changes.
 */
struct DSSState {
    Eigen::MatrixXcd Ads, Bds, Cds, Dds;
    /// Phasor-domain base matrices (converted once; switch-modified copies live in Ads..Dds).
    Eigen::MatrixXcd A0, B0, C0, D0;
    Eigen::MatrixXcd x_old;
    Eigen::MatrixXcd x_buf, y_buf;
    /// Output of the state before this step's advance with this step's input: y(t_k) = Cd w(k) + Dd u(k),
    /// the consistent bilinear output at the time of the step (used for the exported values).
    Eigen::MatrixXcd y_pre;
    /// Compute y_pre in DSSS (in the main step only the stored steps need it).
    bool want_pre = true;
    Eigen::VectorXi  swVec, swVecOld;
    Eigen::VectorXcd yswitch;
    Eigen::VectorXcd expVec;
    Eigen::SparseMatrix<std::complex<double>> Ads_sp, Bds_sp, Cds_sp, Dds_sp;
    int  nStates = 0, nInputs = 0, nOutputs = 0, nSwitches = 0;
    int  expT = 0;
    double expDt = 0.0, expF0 = 0.0;
    bool initialized = false;
    bool hasPhasorBase = false;
    bool initSteadyPending = false;   ///< set x_old to the periodic steady state at the first call
    /// States set after the zero / steady-state start (row, value in harmonic column 0),
    /// e.g. pre-charged MMC submodule capacitors.
    std::vector<std::pair<int, std::complex<double>>> presetDc;
    /// The preset rows are set alone and every other state starts at zero (a cold start with
    /// an uncharged DC network, DQsymConfig::mmcStartRamp), instead of the DC fixed point with the DC lines charged.
    bool presetOnly = false;
    /// The network matrices changed (timed breaker): rebuild the phasor base and the
    /// switch-modified matrices at the next step, keeping the state.
    bool matricesChanged = false;
    /// State rows (physical outputs) set to zero in that mapping: the inductor currents of an impedance that a
    /// timed breaker opens (the breaker interrupts its current). Cleared after use.
    std::vector<int> zeroOnSwitch;
    /// x_old holds physical states (a resumed run, Config::resumeX), not the bilinear state w: DSSS maps it at
    /// its first step, w = Cd^-1 (x - Dd u).
    bool resumePhysical = false;
    /// Called once after the start solve with (set(row, physical value), y, u): lets the
    /// caller finish the DC-side start from the solved bus voltages.
    std::function<void(const std::function<void(int, double)>&, const Eigen::MatrixXcd&, const Eigen::MatrixXcd&)> postInit;
    bool useSparseA = false, useSparseB = false, useSparseC = false, useSparseD = false;
    /// Per physical state (the first outputs), the largest coefficient with which it enters a node voltage: the
    /// sparse copies keep the entries that matter at that scale (refreshSparse). Empty: every state counts as 1.
    Eigen::VectorXd outputScale;
    /// Incremented whenever Ads..Dds change (refreshSparse): caches of products with them check it.
    int version = 0;
};

/**
 * @brief Simulation configuration for a DQsym run.
 */
struct Config {
    double dt = 0.0, t_start = 0.0, t_end = 0.0;
    double f = 0.0, omega = 0.0;
    int nKeep = 1;
    Eigen::VectorXd swOnRes, swOffRes;
    Eigen::VectorXi swType;
    std::function<Eigen::VectorXi(int step, double t)> breakerFunction;
    /// Timed breakers ("switch_events"): at `time` the impedance `component` is closed or
    /// opened (open: R = 10^6 |Z| with the same L or C; the current of its inductors is interrupted at the
    /// opening). Before its first event an element is in the opposite state.
    struct SwitchEvent { std::string component; double time = 0.0; bool closed = true; };
    std::vector<SwitchEvent> switchEvents;
    std::vector<Bus*> outputBuses;
    /// When non-empty (nx × nKeep, or a stored network output whose first nx rows are the states), resume DSSS
    /// from these physical phasor states (DQsymResult::xHist) instead of zeros.
    Eigen::MatrixXcd resumeX;
    /// Start the network from the periodic steady state of the inputs at t_start
    /// (instead of zero states). Recommended with RES plants (they start at their operating point).
    bool initSteadyState = false;
    /// RES plants: take the terminal voltage of the operating point from a power flow on the
    /// DQsym network (P, Q = plant set-points) instead of the plant parameters.
    bool resOperatingPointFromPowerFlow = true;
    /// Cut-off (Hz) of the second-order (critically damped) measurement filter on the AC and
    /// DC terminal voltages that the MMC controllers read from the network (buses without a source).
    /// 0 (default) = no filter: the voltage feed-forward loop is solved exactly each step (as in the dq model).
    /// > 0: filtered measurements as in a real control (e.g. 1000, the DQsym Simulink P2P example).
    double mmcMeasurementFilterHz = 0.0;
    /// MMC arm voltages rise linearly from zero over this time at the start (s); 0 = off.
    /// For a cold start as an averaged EMT model makes it (arm sources with a ramp-up time), with initSteadyState off.
    double mmcStartRamp = 0.0;
    /// MMC PLLs held (nominal frequency, angle 0) until this time after the start (s); 0 = off.
    double mmcPllRelease = 0.0;
    /// Sum capacitor voltage per arm at a cold start (V); 0 = the station's rated V_dc.
    /// PSCAD CIGRE B4 models start every arm at SumVc0 = 400 kV.
    double mmcPrechargeVoltage = 0.0;
    int couplingOrder = 2;   ///< plant-network coupling: 1 = explicit (source of the last plant step), 2 = implicit (default)
    /// Half-step predictor on the MMC states used by the modulation products and the
    /// controllers (second-order accurate explicit coupling). Off = first order.
    bool mmcPredictor = true;
    /// Set-point events ("setpoint_events"): at @p time the reference @p quantity ("P", "Q",
    /// "Vdc") of MMC @p component moves to @p value, linearly over @p ramp seconds (0 = step).
    /// Filled by run() (steady-state start): AC power of each DC-voltage-controlling MMC from the solved
    /// DC side (converter and DC line losses), used when the start power flow is repeated.
    std::map<std::string, double> dcHolderPower;
    /// Same pass: solved DC terminal voltage of each power-controlled MMC (its DC current is P_dc / V).
    std::map<std::string, double> dcTerminalVoltage;
    int dcBalancePass = 0;
    /// Only solve the start power flow and set the devices' operating points (MMCs, RES
    /// plants, generators), then return without a time-domain run. Used by the frequency-domain
    /// studies with "operating_point": "power_flow".
    bool operatingPointOnly = false;
    /// Step (s) of the stored results ("output_step"); 0 = every step, limited to 200000 points.
    double outputStep = 0.0;
    /// Named signals written to a CSV during the run ("signals_file"; empty = off), one row per
    /// stored step: the voltages of signalBuses (3-pin bus: <id>_a, _b, _c; DC bus: <id>_p, _n; 1 pin: <id>)
    /// and the states of signalElements (inductor current, capacitor voltage: <id>_a, _b, _c, or
    /// <id>_s1_a ... for an element with several state groups; one column <id> or <id>_s1 ... for a DC or
    /// single-phase element). Rows reach the file as the run advances.
    std::string signalsFile;
    std::vector<std::pair<std::string, Bus*>> signalBuses;
    std::vector<std::string> signalElements;
    /// False = the network history is not kept in memory (state groups for "csv_file" and the plot,
    /// phasor states for continuing from t*). The run then needs little memory; the converter, plant and
    /// signal files and the snapshot linearisation work as usual. Default true.
    bool storeHistory = true;
    /// Set by run(): sub-steps chosen for a weak grid (voltage feed-forward loop gain close to 1).
    int weakGridSubsteps = 0;
    /// value: target (hasValue false: the reference before the event, e.g. its operating value); from: start value
    /// (hasFrom false: the reference before the event); ramp: linear over ramp s; tau: first-order lag instead.
    struct SetpointEvent { std::string component, quantity; double time = 0.0, value = 0.0, ramp = 0.0, from = 0.0, tau = 0.0;
                           bool hasValue = true, hasFrom = false; };
    std::vector<SetpointEvent> setpointEvents;
};

/**
 * @brief Time-domain results produced by a DQsym simulation.
 */
struct DQsymResult {
    std::vector<double> time;
    Eigen::MatrixXi brkHistory;
    std::vector<Eigen::MatrixXd> DSSabcHist;
    /// Packed MMC x at each time (n_states × N), keyed by converter name.
    std::map<std::string, Eigen::MatrixXd> stateHist;
    /// Terminal u = (Vdc, Vgd, Vgq) at each time (3 × N), keyed by converter name.
    std::map<std::string, Eigen::MatrixXd> inputHist;
    /// The names in stateHist that are MMCs (the others are plants with their own state layout).
    std::set<std::string> mmcNames;
    /// Full DSSS output y (nx × nKeep) at each step; used to resume from t*.
    std::vector<Eigen::MatrixXcd> xHist;
    /// RES current injectors: (Re V, Im V, Re I, Im I) of the pos.-seq. fundamental (4 × N);
    /// I is the plant terminal current (generator convention) used in that step.
    std::map<std::string, Eigen::MatrixXd> injectionHist;
    Config cfg;
};

/**
 * @class DQsym
 * @brief Orchestrates phasor-domain dynamic simulation of an AC/DC network.
 *
 * Initializes area/subnetwork metadata from a Network, builds discrete-time
 * state-space matrices, and runs the DSSS integrator with optional breaker
 * switching. Results can be exported to CSV or plotted interactively.
 */
class DQsym {
public:
    /** @brief Default constructor. */
    DQsym() = default;

    /**
     * @brief Loads network topology and area metadata for simulation.
     * @param net Pointer to the network to simulate.
     */
    void initialize(Network* net);

    /**
     * @brief Runs the full DQsym time-domain simulation.
     * @param cfg Simulation parameters (time range, step size, breakers, outputs).
     * @return Time histories of states, breaker positions, and abc waveforms.
     */
    /// Runs the simulation; the result is kept (getResult()) and returned by reference.
    const DQsymResult& run(Config& cfg);
    /// One run with the step of @p cfg (run() repeats it with a smaller step after an early divergence).
    const DQsymResult& runImpl(Config& cfg);
    double lastStepTime_ = 0.0;

    /** @brief Resets internal DSSS state so a fresh run can be started. */
    void reset() { dssState_ = DSSState{}; hasRun_ = false; }

    /**
     * @brief Writes simulation results to a CSV file.
     * @param filename Output file path.
     */
    void exportCSV(const std::string& filename) const;

    /**
     * @brief For each RES plant write files/<id>_injection.csv with
     *        t, v_re, v_im, i_re, i_im, P, Q (positive-sequence fundamental phasors).
     */
    void exportInjectionCSV() const;
    /// One CSV per MMC with its terminal quantities (t, Vdc, vd, vq, id, iq, idc, P, Q) in the
    /// converter's own dq frame; P, Q delivered to the AC side, idc = 3 iSigma_z.
    void exportConverterCSV() const;
    /// One CSV per plant that is not an MMC (PV, wind, 2LC, generator, ...) with its packed
    /// dq state x and input u at each stored step: t, x0..x(n-1), u0..u(m-1), in the element's own layout.
    void exportPlantStatesCSV() const;

    /** @brief Opens an interactive plot of the most recent simulation results. */
    void plot() const;

    /**
     * @brief Linearize every MMC at the nearest stored time and run harmonic analysis.
     *
     * Applies the packed snapshot (x, u) via setEquilibriumState, then computeABCD.
     * With @p plotResults, opens eigenvalue, participation, and Bode/Nyquist tabs.
     * Always prints stability/eigenvalues and writes transfer-function CSV when possible.
     *
     * @param t Snapshot time in seconds (nearest stored sample).
     * @param plotResults When true, register ImPlot tabs.
     * @param fStart Bode/Nyquist start frequency (Hz).
     * @param fEnd Bode/Nyquist end frequency (Hz).
     * @param fPoints Number of frequency samples.
     */
    void analyzeAtTime(double t, bool plotResults = true,
        double fStart = 0.1, double fEnd = 10000.0, int fPoints = 500) const;

    /**
     * @brief Store externally computed results so plot()/exportCSV() can be used.
     *
     * Used by low-level DSSS examples that build abc histories outside run().
     */
    void setResult(DQsymResult result);

    /**
     * @brief Returns the result of the last completed simulation.
     * @return Const reference to stored DQsymResult.
     */
    const DQsymResult& getResult() const;

    /**
     * @brief Returns whether at least one simulation has completed.
     * @return True after run() succeeds at least once.
     */
    bool hasRun() const { return hasRun_; }

    /**
     * @brief Advances the discrete-time phasor-domain state-space system one step at a time.
     *
     * Rebuilds switch-modified matrices only when the breaker configuration changes.
     * Converts A,B,C,D to the phasor domain once and caches them on @p st.
     * Uses sparse Ads*x when the discrete matrices are large and sparse enough.
     * Operates directly on the supplied @p st, updating it in place.
     *
     * @param st Persistent DSSS state (matrices, previous x, switch vectors).
     * @param Ad Discrete-time state matrix.
     * @param Bd Discrete-time input matrix.
     * @param Cd Discrete-time output matrix.
     * @param Dd Discrete-time feed-through matrix.
     * @param swOnRes ON-resistance for each switch.
     * @param swOffRes OFF-resistance for each switch.
     * @param swType Switch type identifier per element pin.
     * @param brkVec Current breaker (open/closed) state vector.
     * @param u Input matrix over the simulation horizon (n_inputs × T).
     * @param xo Initial state vector.
     * @param dt Time step (default 2e-5 s).
     * @param f0 Fundamental frequency in Hz (default 50 Hz).
     * @return Output matrix (n_outputs × T).
     */
    Eigen::MatrixXcd DSSS(DSSState&, const Eigen::MatrixXcd&, const Eigen::MatrixXcd&,
        const Eigen::MatrixXcd&, const Eigen::MatrixXcd&,
        const Eigen::VectorXd&, const Eigen::VectorXd&, const Eigen::VectorXi&, const Eigen::VectorXi&,
        const Eigen::MatrixXcd&, const Eigen::VectorXcd&, double dt = 2e-5, double f0 = 50.0);

    /**
     * @brief Builds switch-modified discrete-time matrices for the current breaker state.
     * @param Ad Base discrete-time state matrix (phasor domain).
     * @param Bd Base discrete-time input matrix (phasor domain).
     * @param Cd Base discrete-time output matrix (phasor domain).
     * @param Dd Base discrete-time feed-through matrix (phasor domain).
     * @param swVec Current switch state vector.
     * @param swVecOld Previous switch state vector.
     * @param swOnRes ON-resistances for switches.
     * @param swOffRes OFF-resistances for switches.
     * @param Ads Output: modified state matrix.
     * @param Bds Output: modified input matrix.
     * @param Cds Output: modified output matrix.
     * @param Dds Output: modified feed-through matrix.
     */
    void buildMatricesForState(const Eigen::MatrixXcd&, const Eigen::MatrixXcd&,
        const Eigen::MatrixXcd&, const Eigen::MatrixXcd&,
        const Eigen::VectorXi&, const Eigen::VectorXi&, const Eigen::VectorXd&, const Eigen::VectorXd&,
        Eigen::MatrixXcd&, Eigen::MatrixXcd&, Eigen::MatrixXcd&, Eigen::MatrixXcd&);

private:
    DSSState dssState_;
    bool hasRun_ = false;
    DQsymResult result_;
    Network* net_ = nullptr;
    std::vector<std::string> ac_grid_names, dc_grid_names;
    std::unordered_map<std::string, SubNetwork*> ac_grids, dc_grids;
    std::unordered_map<std::string, Element*> converters;
};

#endif // HARMONY_SOLVER_DQSYM_DQSYM_H
