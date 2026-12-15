#ifndef HARMONY_ELEMENTS_CONVERTER_MMC_H
#define HARMONY_ELEMENTS_CONVERTER_MMC_H

/**
 * @file MMC.h
 * @brief Modular Multilevel Converter (MMC) state-space and MNA model.
 */

#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include "Converter.h"
#include "core/Include_control_blocks.h"

// Forward declarations
class Controller;
class Filter;

/**
 * @class MMC
 * @brief Modular Multilevel Converter with arm dynamics and control loops.
 * @ingroup converter
 *
 * PowerImpedance frame: vd = Vm cos θ, vq = −Vm sin θ.
 * Pac = 3/2 (vd id + vq iq),  Qac = 3/2 (vd iq − vq id),  Pdc = 3 vdc iΣz.
 * Signs: Pac>0 AC export, Qac>0 ⇒ iq>0 at vq=0, Pdc>0 DC import.
 * OPF (MatACDC): P_G=Pac, Q_G=Qac in MW; solver uses pn=−P_G, qs=−Q_G;
 * make_OPF writes back Pac=−ps, Qac=−qs, Pdc=−pn.
 */
class MMC : public Converter {
public:
    /**
     * @brief Construct an MMC from individual scalar parameters.
     * @param symbol Element identifier.
     * @param location Network area string encoding AC and DC areas.
     * @param omega Nominal angular frequency (rad/s).
     * @param activePower Active power setpoint (W).
     * @param reactivePower Reactive power setpoint (VAR).
     * @param angle AC voltage angle (rad).
     * @param acVoltage AC voltage amplitude (V).
     * @param Pdc DC power (W).
     * @param dcVoltage DC bus voltage (V).
     * @param armInductance Arm inductance (H).
     * @param armResistance Arm resistance (Ω).
     * @param armCapacitance Submodule capacitance (F).
     * @param numSubmodules Number of submodules per arm.
     * @param reactorInductance Phase reactor inductance (H).
     * @param reactorResistance Phase reactor resistance (Ω).
     * @param timeDelay Control time delay (s).
     */
    MMC(const std::string& symbol, const std::string& location,
        double omega, double activePower, double reactivePower,
        double angle, double acVoltage, double Pdc, double dcVoltage,
        double armInductance, double armResistance, double armCapacitance,
        int numSubmodules, double reactorInductance, double reactorResistance,
        double timeDelay);

    /**
     * @brief Construct an MMC from a converter parameter vector.
     * @param symbol Element identifier.
     * @param location Network area string encoding AC and DC areas.
     * @param converter_params Packed converter parameters from init_MMC.
     */
    MMC(const std::string& symbol, const std::string& location, const std::vector<double>& converter_params);

    /**
     * @brief Construct an MMC with converter and controller parameters.
     * @param symbol Element identifier.
     * @param location Network area string encoding AC and DC areas.
     * @param converter_params Packed converter parameters.
     * @param controller_params Controller gain and setpoint parameters.
     */
    MMC(const std::string& symbol, const std::string& location, const std::vector<double>& converter_params, const std::vector<double>& controller_params);

    /**
     * @brief Construct an MMC with converter, controller, and filter parameters.
     * @param symbol Element identifier.
     * @param location Network area string encoding AC and DC areas.
     * @param converter_params Packed converter parameters.
     * @param controller_params Controller gain and setpoint parameters.
     * @param filter_params Filter time-constant and gain parameters.
     */
    MMC(const std::string& symbol, const std::string& location, const std::vector<double>& converter_params,
        const std::vector<double>& controller_params, const std::vector<double>& filter_params);

    void update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) override;

    /** @brief True when GFM outer-loop states are enabled. */
    bool hasGfm() const { return gfm_index_ >= 0 && controls_.count("gfm") > 0; }
    // DQsym DC-side start (which MMC holds the DC voltage, operating DC current per phase)
    bool controlsDcVoltage() const { return controls_.count("dc_voltage") > 0; }
    /// P–V_dc droop through control_options.dc_droop_W_per_V or its alias, the 'droop' controller (which is not
    /// kept in controls_): the station sets the DC voltage together with the others.
    bool hasDcDroop() const { return control_options_.dc_droop > 0.0; }
    /// The droop without the active_power loop (direct droop): the d-axis current reference follows the law
    /// P* + k (V_dc - V_dc,ref) itself, i_d,ref = (2/3) P_law / V_m, with no power controller in between. Needs occ
    /// and pll (the reference is in the PLL frame, where v_d = V_m at the operating point).
    bool directDcDroop() const {
        return control_options_.dc_droop > 0.0 && !controls_.count("active_power") && !controls_.count("dc_voltage")
            && !controls_.count("gfm") && controls_.count("occ") && controls_.count("pll");
    }
    bool hasZeroSequenceCurrentControl() const { return controls_.count("zcc") > 0; }
    double armResistance() const { return R_arm; }
    /// AC-side series impedance between the internal voltage v_M,Delta and the AC terminal.
    std::complex<double> acSeriesImpedance(double omega) const { return { R_arm / 2.0 + R_reactor, omega * (L_arm / 2.0 + L_reactor) }; }
    double operatingSigmaZ() const {
        return std::abs(V_dc) > 1e-3 ? P_dc / (3.0 * V_dc) : 0.0;
    }

    /** @brief Return current GFM droops (Kdroop_P, Kdroop_Q). */
    std::pair<double, double> getGfmDroops() const;

    /** @brief Set GFM droops (Kdroop_P, Kdroop_Q); no-op if GFM disabled. */
    void setGfmDroops(double Kdroop_P, double Kdroop_Q);

    // Destructor — control blocks are freed by Converter base class
    ~MMC() override = default;
       
    
    // Equilibrium point calculation
    virtual void solveEquilibrium() override;
    virtual Eigen::MatrixXd computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override;

    /**
     * @brief Optional control behaviour (JSON "control_options"). Defaults reproduce the original model.
     *
     * - Decoupling of the AC current controller (OCC): frequency ω_C = ω_0 + Δω_PLL (default, Neptune
     *   eq. 61) or ω_0, and the decoupling reactance (default ω·L_eq; set it to include e.g. a transformer
     *   reactance that the controller compensates but the averaged plant does not contain).
     * - Circulating-current controller (CCC) decoupling 2ω·L_arm on/off (same frequency choice).
     * - Outer-loop current-reference limits with anti-windup: per-axis limits on i_d^{Δ*}, i_q^{Δ*},
     *   a vector-magnitude limit, conditional integration (integrator stops while its output is limited)
     *   and an optional freeze of both outer integrators while the requested current exceeds a level
     *   (PSCAD VSC control style). The decisions are evaluated live in time-domain runs, ignored in the
     *   equilibrium solve, and held at their operating-point values for linearisation.
     */
    struct ControlOptions {
        bool decoupling_at_pll_frequency = true;  ///< OCC/CCC decoupling at ω_0 + Δω (true) or ω_0
        double decoupling_reactance = -1.0;       ///< OCC decoupling reactance at ω_0 [Ω]; < 0: ω_0·L_eq
        bool ccc_decoupling = true;               ///< 2ω·L_arm decoupling in the CCC
        double id_ref_max = 0.0;                  ///< |i_d^{Δ*}| limit [A] (0 = none)
        double iq_ref_max = 0.0;                  ///< |i_q^{Δ*}| limit [A] (0 = none)
        double i_ref_max = 0.0;                   ///< |i^{Δ*}| vector limit [A] (0 = none)
        double freeze_above = 0.0;                ///< freeze outer integrators while |i^{Δ*}| > this [A] (0 = off)
        // CIGRE B4 VSCControl1 ILimPriority 1: with i_ref_max, d priority instead of the
        // proportional scaling: |i_d*| <= i_ref_max, |i_q*| <= sqrt(i_ref_max^2 - i_d*^2).
        bool i_ref_d_priority = false;
        // CIGRE B4 VSCControl1 (hardlimit 0..1.5 on |v_ref| / Edc_pu): > 0 limits the magnitude of
        // the AC modulation (2 |v_M| / V_dc,meas) to this value before the arm clamp; 0 = off. Not reached at an
        // operating point (|m| about 1); it bounds the reference while the measured DC voltage is low (cold start).
        double modulation_max = 0.0;
        // CIGRE B4 VSCControl1 (PI_AntiWindUp of the current loops, vd1max/vq1max 1.1 pu): > 0
        // limits the PI part of each AC current-loop output (before feed-forward and decoupling) to +- this [V], and
        // its integrator stops while it is limited (conditional integration); 0 = off.
        double occ_pi_max = 0.0;
        // VSC_MMC_Lib:PI_AntiWindUp: > 0 replaces the conditional integration of occ_pi_max by
        // PSCAD's back-calculation, integrator input e + g (y - u) with y the limited and u the unlimited PI part,
        // g = Kaw / Z_base [S]; the integral part is also limited to +- occ_pi_max (the block's YHi / YLo).
        double occ_aw_gain = 0.0;
        // VSC_MMC_Lib:PI_AntiWindUp on the outer loops of VSCControl1: outer_aw_kaw > 0 gives the
        // outer PIs (P or V_dc on the d axis, Q on the q axis) PSCAD's law: each PI output is limited to its own
        // limit (outer_pi_max / outer_q_pi_max, in A at the base voltage; B4: 1.1 and 0.5 pu), its integrator takes
        // e + Kaw (y - u) in per unit (y limited, u unlimited output) and is limited to the same range. The later
        // current-reference limit then does not stop the outer integrators. outer_i_base: the current base [A].
        double outer_aw_kaw = 0.0, outer_pi_max = 0.0, outer_q_pi_max = 0.0, outer_i_base = 0.0;
        bool outerBackCalc() const { return outer_aw_kaw > 0.0 && outer_i_base > 0.0 && outer_voltage_base > 0.0; }
        // CIGRE B4 (tvekta HiLimit 1.2 / LoLimit 0.8): > 0 limits the PLL frequency deviation to
        // +- this times the nominal frequency (the integrator is not limited, as in tvekta); 0 = off.
        double pll_dw_max = 0.0;
        // CIGRE B4 MMC_PWM (n = 0.5 (1 -+ (Vref + Vz)), Vref = |v1ref| / Edc_pu - Ref_3): true
        // divides the circulating-current output and the third harmonic by the operating-point DC voltage instead
        // of the measured one; only the fundamental follows the measured DC voltage, as in PSCAD. false (default):
        // all modulation indices are normalised with the measured DC voltage.
        bool ccc_h3_on_base = false;
        // DQsym only, off by default: what a controller in an EMT program does with sampled,
        // instantaneous signals (PSCAD B4 stations; evidence in benchmarking/PSCAD/pscad_hvdc_p2p).
        // ccc_all_components: the proportional gain of the circulating-current control acts on every
        //   circulating-current component that is not zero sequence (the controller works on the instantaneous arm
        //   currents; only its integral part is selective to the negative-sequence second harmonic).
        // measurement_step_delay: the measured AC voltage, AC current and DC voltage reach the controller one solver
        //   step late and the measurement filters are integrated with the trapezoidal rule (EMTDC: the controls of a
        //   step use the network solution of the previous step). Set dt to the EMT program's step.
        // instantaneous_measurement (default on): the controller measures the instantaneous quantity in its frame,
        //   the fundamental plus the harmonics the run keeps (n_keep) and the negative sequence (a 2 w ripple), as a
        //   controller on sampled signals does; off: the positive-sequence fundamental phasor alone, which hides the
        //   negative sequence from the current loop (the station then has its arm impedance in the negative sequence).
        bool ccc_all_components = false;
        bool measurement_step_delay = false;
        bool instantaneous_measurement = true;
        // dqsym_modulation_delay (DQsym only, default off; needs t_delay != 0): the DQsym modulation is built from the
        //   output of the Pade delay of the dq model (same states, same C, D, same signals: the five indices m_Delta d/q,
        //   m_Sigma d/q, m_Sigma z after the division by the DC voltage; the third harmonic from the delayed
        //   fundamental) instead of the undelayed references. Off: the delay states are integrated but not used.
        bool dqsym_modulation_delay = false;
        // CIGRE B4 controls (all off by default):
        double outer_voltage_base = 0.0;          ///< > 0: P and Q loop outputs scaled by V_base/|V_f| (id_ref = PI_P/|V|) [V]
        double measurement_filter_f = 0.0;        ///< > 0: second-order low-pass on the measured AC voltage and current, applied
                                                  ///< in abc (rotating-frame equivalent), corner frequency [Hz]
        double measurement_filter_zeta = 0.7;     ///< damping of the measurement filter
        double modulation_gain = 1.0;             ///< gain between the AC current-controller output and the arm voltage reference
        double third_harmonic = 0.0;              ///< > 0: zero-sequence third harmonic subtracted from the arm voltage reference,
                                                  ///< amplitude = this factor times |v_ref|, in phase with the fundamental peak
        // CIGRE B4 DCS2: P-V_dc droop on the active-power loop, off by default.
        double dc_droop = 0.0;                    ///< > 0: the P loop regulates P_ref - dc_droop (V_dc,ref - V_dc) [W/V] (machine sign)
        double dc_droop_ref = 0.0;                ///< V_dc,ref of the droop [V]; 0 = the operating-point V_dc
        // DQsym only. false (default): the zero-sequence part of the arm EMF does not drive the AC
        // network, as with the converter transformer's delta or ungrounded-star valve winding (CIGRE B4, PSCAD) and as
        // in the dq model (i_Delta has no zero sequence). true: it does (valve side grounded through the network).
        bool ac_zero_sequence = false;
        // CIGRE B4 VSCControl1, off by default: DC-voltage limiter of a power-controlled station.
        // Outside [low, high] (pu of V_base) the power reference moves by gain * S_base * (excess), in the direction
        // that brings the DC voltage back; zero inside the band (no effect at an operating point inside it).
        double dc_vlim_gain = 0.0, dc_vlim_low = 0.95, dc_vlim_high = 1.05, dc_vlim_S = 0.0, dc_vlim_V = 0.0;
        double p_ref_max = 0.0;                   ///< > 0: |P reference| after the droop and the limiter is limited to this [W]
        // CIGRE B4 VSCControl1 idmode 2, off by default: AC-voltage loop of an islanded
        // (grid-forming, V/f) station. E = (V_dc,base / 2) (ff V_dc / V_dc,base + PI), PI on gain (V_ref - V_m) / V_base
        // with output and integral limited to +-limit and back-calculation (PI_AntiWindUp, Kaw 1); V_m is the voltage
        // magnitude behind the series impedance (r, x) from the converter terminal, after a first-order rms meter.
        // V_ref is the operating-point value of V_m. Needs gfm with zero droop gains.
        double isl_kp = 0.0, isl_ti = 0.0, isl_gain = 1.0, isl_limit = 0.5, isl_meter_T = 0.02;
        double isl_v_base = 0.0, isl_vdc_base = 0.0, isl_ff = 0.5, isl_r = 0.0, isl_x = 0.0;
        bool hasIslandLoop() const { return isl_ti > 0.0 && isl_v_base > 0.0 && isl_vdc_base > 0.0; }
        bool hasCurrentLimits() const { return id_ref_max > 0.0 || iq_ref_max > 0.0 || i_ref_max > 0.0 || freeze_above > 0.0; }
    };
    /// The measurement filter adds 8 controller states (voltage and current, 4 each) before the delay.
    void setControlOptions(const ControlOptions& given) {
        ControlOptions options = given;
        if (droop_alias_k_ > 0.0) {   // the 'droop' controller is this droop: the same values, or left to it
            if (options.dc_droop > 0.0 && options.dc_droop != droop_alias_k_)
                throw std::invalid_argument("MMC " + element_symbol + ": the 'droop' controller (kp " + std::to_string(droop_alias_k_)
                    + " W/V) and control_options.dc_droop_W_per_V (" + std::to_string(options.dc_droop) + ") are the same "
                    "P-V_dc droop with different gains; give it once.");
            if (options.dc_droop_ref > 0.0 && droop_alias_ref_ > 0.0 && options.dc_droop_ref != droop_alias_ref_)
                throw std::invalid_argument("MMC " + element_symbol + ": the 'droop' controller (ref " + std::to_string(droop_alias_ref_)
                    + " V) and control_options.dc_droop_ref_V (" + std::to_string(options.dc_droop_ref) + ") give different "
                    "V_dc references for the same droop; give it once.");
            options.dc_droop = droop_alias_k_;
            if (!(options.dc_droop_ref > 0.0)) options.dc_droop_ref = droop_alias_ref_;
        }
        const int n_new = (options.measurement_filter_f > 0.0 && !controls_.count("gfm")) ? 8 : 0;   // GFL only
        if (n_new != n_meas_) {   // the state vector changes: the old equilibrium no longer fits
            number_of_states += n_new - n_meas_;
            n_meas_ = n_new;
            equilibrium_.resize(0);
        }
        control_options_ = options;
        applyDcDroopReference();
    }
    /// With the P-V_dc droop, the active-power reference that keeps the operating point
    /// (P_ref = P + k (V_dc,ref - V_dc)); the set-point events of DQsym change this reference.
    void applyDcDroopReference() {
        if (control_options_.dc_droop > 0.0 && controls_.count("active_power"))
            controls_["active_power"]->setReference({ P + control_options_.dc_droop * (dcDroopRef() - V_dc) });
        if (directDcDroop()) droop_direct_pref_ = P + control_options_.dc_droop * (dcDroopRef() - V_dc);
    }
    double dcDroopRef() const { return control_options_.dc_droop_ref > 0.0 ? control_options_.dc_droop_ref : V_dc; }
    int measurementFilterStates() const { return n_meas_; }
    const ControlOptions& controlOptions() const { return control_options_; }
    /// Third-harmonic zero-sequence reference in the 3w frame, from the fundamental reference (d, q):
    /// -k |v| cos(3(wt - phi)) with phi the angle of the reference, so (Zd, Zq) = -k |v| (cos 3phi, sin 3phi).
    void thirdHarmonicReference(double vd, double vq, double& vZd, double& vZq) const {
        const double k = control_options_.third_harmonic;
        const double m2 = vd * vd + vq * vq;
        if (k == 0.0 || m2 < 1e-12) return;
        vZd = -k * (vd * vd * vd - 3.0 * vd * vq * vq) / m2;
        vZq = -k * (3.0 * vd * vd * vq - vq * vq * vq) / m2;
    }
    /// DQsym: zero-sequence third-harmonic modulation (row 2, column 3 of the Delta modulation), from the
    /// fundamental reference (d, q) of the model frame. The model pair (m_Zd, m_Zq) = -2 (vZd, vZq) / V_dc maps to
    /// the DQsym phasor as the third-harmonic state does (minus the conjugate): (2 / V_dc) (vZd - j vZq).
    std::complex<double> thirdHarmonicModulation(double vd, double vq, double Vdc) const {
        double vZd = 0.0, vZq = 0.0;
        thirdHarmonicReference(vd, vq, vZd, vZq);
        return std::complex<double>(2.0 * vZd / Vdc, -2.0 * vZq / Vdc);
    }
    /// Peak of cos(x) - k3 cos(3x) relative to the fundamental amplitude (k3 = third harmonic / fundamental).
    static double thirdHarmonicPeakFactor(double k3) {
        if (!(k3 > 0.0)) return 1.0;
        const double c2 = (1.0 + 3.0 * k3) / (12.0 * k3);
        return c2 >= 1.0 ? 1.0 - k3 : std::sqrt(c2) * (1.0 + 3.0 * k3) - 4.0 * k3 * std::pow(c2, 1.5);
    }
    /// Peak arm insertion need of an operating point: the peak of the AC modulation (fundamental with the third
    /// harmonic) 2 |v_M,Delta| / V_dc and the DC modulation m_S; the arms stay within [0, 1] while the peak is at
    /// most min(m_S, 2 - m_S). The [WARN] when they do not is printed once per converter (@p where: the context).
    void insertionIndexAt(double vMd, double vMq, double vMz, double& m_peak, double& m_S) const;
    void warnInsertionIndexOnce(double vMd, double vMq, double vMz, const char* where);
    bool insertionIndexWarned() const { return insertion_warned_; }
    /// Anti-windup state at the last evaluation (true = integrator held).
    bool outerIntegratorHeld(int axis) const { return axis == 0 ? aw_hold_d_ : aw_hold_q_; }
    virtual void computeABCD() override;
	// Y-parameter computation
    std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;

    // --- Linearisation about a periodic operating point (Dynamic_device_hss.cpp; hooks in MMC_hss.cpp) --------
    bool supportsPeriodicLinearisation() const override { return true; }

    // Override to print MMC-specific parameters
    virtual void printElementValues() override;

    /// The P-V_dc droop (the 'droop' controller or control_options.dc_droop_W_per_V, with active_power) for the OPF:
    /// P* is the active-power reference that keeps the operating point (applyDcDroopReference).
    bool opfDcDroop(double& k, double& Pstar, double& Vref) const override {
        if (!(control_options_.dc_droop > 0.0) || !(controls_.count("active_power") || directDcDroop())) return false;
        k = control_options_.dc_droop;
        Vref = dcDroopRef();
        Pstar = P + k * (Vref - V_dc);
        return true;
    }
    void computePowerFlow(std::map<std::string, double>& data,
        std::map<std::string, double>& globalParams) const override
    {
        // OPF converter equivalent of the MMC plant: rc + jxc = R_eq + jω L_eq, L_eq = L_arm/2 + L_reactor.
        fillOpfConverterRow(data, globalParams, R_eq, L_eq);
    }

    // State-space model manipulation - generic MNA stamping 
    void writeMNAmatrix(SymEngine::DenseMatrix&, std::unordered_map<Bus*, int>&, int,
        std::map<Element*, std::vector<RCP<const Basic>>>&) override;

    std::vector<RCP<const Basic>> getVirtualInputSymbols() const override;

    void simulateInputStep(
        const std::vector<Eigen::MatrixXcd>& states, int nKeep,
        std::vector<Eigen::MatrixXcd>& out) const override;

    int getNumberOfInternalStates() const override { return number_of_states; }
    /// Names of the states, in the order of computeStateDerivatives.
    std::vector<std::string> stateLabels() const override;

    // === BEGIN DQsym: expose plant-only state count ===
    int getNumberOfPlantStates() const override {
        /*std::cout << "[MMC::getNumberOfPlantStates] returning " << n_plant_states_ << "\n"; */
        return n_plant_states_; }
    // === END DQsym: expose plant-only state count ===

    // === BEGIN DQsym closed-loop control (public interface) ===
    /// @param Vdc_terminal Measured DC terminal voltage (pole to pole) for the DC-voltage
    ///        controller; NaN = estimate from the sum capacitor voltage (stiff DC source).
    void stepControllers(double dt,
        const std::vector<Eigen::MatrixXcd>& states,
        const Eigen::Vector2d& Vg_dq,
        double Vdc_terminal = std::numeric_limits<double>::quiet_NaN());

    /** @brief DQsym steady-state start: controller integrators at the equilibrium of the dq
     *  model and the modulation at the operating-point arm voltages, so the network steady-state
     *  solve sees the operating emf. @return false (zero start kept) if no equilibrium is found. */
    bool dqsymStartAtOperatingPoint(int nKeep);
    /// Controller references for set-point events in a time-domain run. @p quantity is
    /// "P", "Q" or "Vdc"; returns false when the MMC has no such controller.
    bool setControlReference(const std::string& quantity, double value);
    bool controlReference(const std::string& quantity, double& value) const;
    bool dqSetReference(const std::string& quantity, double value) override { return setControlReference(quantity, value); }
    /// DQsym: positive-sequence fundamental-frame phasor of the instantaneous abc value of a harmonic matrix at angle theta
    /// (the fundamental phasor plus the harmonics as a controller on instantaneous signals sees them).
    static std::complex<double> instantaneousPhasor(const Eigen::MatrixXcd& M, double theta);
    bool wantsInstantaneousMeasurement() const { return control_options_.instantaneous_measurement; }
    void setInstantaneousMeasurement(const Eigen::MatrixXcd* busVoltage, double theta) {
        meas_theta_ = theta; meas_inst_ = true;
        meas_harm_v_ = (busVoltage && busVoltage->rows() == 3 && busVoltage->cols() > 1) ? instantaneousPhasor(*busVoltage, theta) - (*busVoltage)(0, 1) : std::complex<double>(0.0, 0.0);
    }
    bool dqReference(const std::string& quantity, double& value) const override { return controlReference(quantity, value); }
    /// DQsym: the PLL is held (frame at the nominal frequency, angle 0) until this time after the
    /// start (PSCAD tvekta release time TREL); 0 = off.
    void setDqsymPllRelease(double seconds) { dqsym_pll_release_ = seconds; }
    /// Internal AC voltage (positive-sequence fundamental phasor of v_M,Delta) the controllers
    /// would produce for this grid voltage, without advancing them (for the implicit voltage feed-forward).
    std::complex<double> dqsymPreviewEmf(double dt, const std::vector<Eigen::MatrixXcd>& states,
        const Eigen::Vector2d& Vg_dq, double Vdc_terminal);
    /// Internal AC voltage with the present modulation.
    std::complex<double> dqsymEmf(const std::vector<Eigen::MatrixXcd>& states) const;
    bool dqsymHoldsFirstStep() const { return dqsym_hold_first_step_; }
    /// Present Delta modulation (sequence x harmonic), after the insertion-index clip.
    const Eigen::MatrixXcd& dqsymModulationDelta() const { return mD_dqsym_; }
    /// Operating-point grid voltage as a DQsym phasor (Re, Im) = V_m (cos theta, sin theta); the dq model
    /// uses its conjugate (v_q = -V_m sin theta).
    Eigen::Vector2d operatingGridVoltageDq() const { return { V_m * std::cos(theta), V_m * std::sin(theta) }; }

    /** @brief Inverse of fillPlantFromHarmonics for the ripple quantities. Writes the fundamental of
     *  i_Delta and v_CDelta, the second harmonic of i_Sigma and v_CSigma and the zero-sequence third harmonic
     *  of v_CDelta of the dq equilibrium into the DQsym harmonic groups (the DC entries are left to the DC-side
     *  start). Without it a steady-state start has the capacitor-voltage ripple at zero and the run begins
     *  with a transient of about 0.15 s. @p seedDcCurrent = false leaves i_Sigma,z to the DC-side start (the
     *  station that holds the DC voltage: its DC current follows from the DC balance, not from P_dc).
     *  @return false if there is no equilibrium or the groups do not fit. */
    bool seedHarmonicsFromEquilibrium(std::vector<Eigen::MatrixXcd>& states, bool seedDcCurrent = true) const;
    /// DC part of the ripple product in the sum-voltage balance at the equilibrium,
    /// V_dc - 2 R_arm i_Sigma,z - v_CSigma,z (zero without an equilibrium).
    double equilibriumRippleDcOffset() const {
        if (equilibrium_.size() != number_of_states || number_of_states < 12 || !equilibrium_.allFinite()) return 0.0;
        const int ip = number_of_states - 12;
        return V_dc - 2.0 * R_arm * equilibrium_(ip + 2) - equilibrium_(ip + 11);
    }
    /** @brief Write the 12 plant slots of @p x from DQsym harmonic groups (shared with stepControllers). */
    void fillPlantFromHarmonics(Eigen::VectorXd& x,
        const std::vector<Eigen::MatrixXcd>& states) const;
    // === END DQsym closed-loop control ===

    // === BEGIN DQsym closed-loop control (members) ===
    Eigen::VectorXd x_ctrl_dqsym_;          // persistent controller integrator states
    double dqsym_delay_dt_ = -1.0;          // step for which the exact delay-state discretization below was formed
    Eigen::MatrixXd dqsym_delay_phi_, dqsym_delay_gam_;
    Eigen::MatrixXcd mD_dqsym_;             // current Δ-modulation (set by stepControllers)
    Eigen::MatrixXcd mS_dqsym_;             // current Σ-modulation
    bool dqsym_initialized_ = false;        // first-call init flag
    double dqsym_elapsed_ = 0.0;            // time since the DQsym start (s), for the arm-voltage start ramp
    double dqsym_start_ramp_ = 0.0;         // arm voltages rise linearly from 0 over this time at the start (0 = off)
public:
    /// DQsym: the arm voltages rise linearly from zero over `seconds` at the start of the run (0 = off).
    void setDqsymStartRamp(double seconds) { dqsym_start_ramp_ = seconds; }
private:
    bool dqsym_hold_first_step_ = false;    // keep the operating-point modulation for the first step
    bool dqsym_bumpless_pending_ = false;   // align the inner-loop integrators with the start modulation
    Eigen::Vector3d dqsym_start_refs_ = Eigen::Vector3d::Zero();   // v_MDelta,d, v_MDelta,q, v_MSigma,z at the start (model frame)
    mutable Eigen::MatrixXcd dq_prod_a_, dq_prod_b_;  // dq_multiply scratch (simulateInputStep)

    // Modulation references exposed by computeStateDerivatives (side-channel output).
    // Written every call; read only by stepControllers.
    mutable double last_vMDelta_d_ref_ = 0.0;
    mutable double last_vMDelta_q_ref_ = 0.0;
    mutable double last_vMSigma_d_ref_ = 0.0;
    mutable double last_vMSigma_q_ref_ = 0.0;
    mutable double last_vMSigma_z_ref_ = 0.0;
    // Delayed modulation indices of the last evaluation (model frame, after the Pade delay, the arm-loop input):
    // m_Delta d, m_Delta q, m_Delta Zd, m_Delta Zq, m_Sigma d, m_Sigma q, m_Sigma z. Valid only with t_delay != 0.
    Eigen::Matrix<double, 7, 1> last_m_delayed_ = Eigen::Matrix<double, 7, 1>::Zero();
    bool last_m_delayed_valid_ = false;
    // === END DQsym closed-loop control ===
public:
    /// DQsym: the Delta modulation (sequence x harmonic) and the Sigma modulation of the last controller step (after
    /// the delay with control_options.dqsym_modulation_delay, the limits and the insertion-index clip).
    const Eigen::MatrixXcd& dqsymModulationSigma() const { return mS_dqsym_; }
    /// The delayed indices of the last evaluation of the state equations (see last_m_delayed_); false without delay.
    bool lastDelayedModulation(Eigen::Matrix<double, 7, 1>& m) const { m = last_m_delayed_; return last_m_delayed_valid_; }
private:



    map_basic_basic getParameterSubstitutions() const override;

private:
    double L_arm;    // Arm inductance [H]
    double R_arm;    // Arm resistance
    double C_arm;    // Capacitance per submodule [F]
    int N;           // Number of submodules per arm

    // Helper values
    double L_eq = 0.0, R_eq = 0.0, m_1 = 1.0;    
    
	// State variables
    int number_of_states = 12;
	int vdc_index = 0; // Index of the DC-voltage PI integrator when dc_voltage is enabled
	/// GFM internal voltage e = v_M + (R_v + j w0 L_v) i for the operating current, so that the
	/// equilibrium delivers P_nom and Q_nom (the virtual-impedance drop is included).
	void gfmInternalVoltage(double vMd, double vMq, double Id, double Iq, double& E, double& theta_e) const;
	int gfm_index_ = -1; // Start index of GFM states (theta, Pac_f, Qac_f); -1 if disabled
	double gfm_E_ref_ = 0.0; // GFM internal voltage magnitude reference
	// Island AC-voltage loop (control_options.island_voltage_loop)
	double isl_E_op_ = 0.0;      // internal voltage at the operating point (the E set-point is a ramp factor on it)
	double isl_vm_ref_ = 0.0;    // reference of the measured voltage magnitude (its operating-point value) [V]
	double isl_vmag_last_ = 0.0; // measured magnitude at the last evaluation [V]
	double dqsym_pll_release_ = 0.0;   // DQsym: PLL angle set to the measured voltage angle until this time (s)
	// tvekta prediction during the snap (the PSCAD integrator runs before TREL)
	double pll_snap_theta_next_ = 0.0;   // predicted angle thetaNext of the next step (model frame, rad)
	double last_vdc_filtered_ = std::numeric_limits<double>::quiet_NaN();   // dc_voltage filter output (DQsym modulation)
	double pll_meas_d_ = 0.0, pll_meas_q_ = 0.0;   // measured (filtered) voltage the PLL saw at the last evaluation
	int pll_row_ = -1;                 // row of the PLL integrator in the controller states (set by computeStateDerivatives)
	/// When true, GFM residuals use power-normalized form for KINSOL conditioning.
	bool gfm_scale_eq_residual_ = false;
	/// True only inside the GFM equilibrium solve: the third GFM slot then holds the internal voltage E
	/// (unknown, condition Q = Q_nom) instead of the state Q_f.
	bool gfm_solve_E_ = false;
	/// When true (equilibrium solve only), replace the Vdc-integrator residual
	/// Ki(v*−v) with P_dc/V_dc − 3 i^Σ_z. With V_dc as a port, v=v* so the
	/// dynamic residual is identically zero and does not pin ξ or i_d.
	bool vdc_eq_idc_residual_ = false;

	ControlOptions control_options_;
	int n_meas_ = 0;   ///< measurement-filter states (8 when on), placed just before the delay states
	/// Steady state of the measurement filter for input (d, q) in the model frame.
	Eigen::Vector4d measurementFilterSteadyState(double ud, double uq) const;
	void seedMeasurementFilters(Eigen::VectorXd& x0, double Id, double Iq) const;
	/// Steady-state seeds for the signal filters (ac_voltage_dq, P, Q, V_dc, |V|); a dc_voltage filter started near
	/// zero would divide the modulation by ~0 V and the closed-loop solve would fail.
	void seedSignalFilters(Eigen::VectorXd& x0, double lambda) const;
	/// Equilibrium solve: outer integrators always active (limits still clip the references).
	bool aw_equilibrium_ = false;
	std::vector<int> pi_rows_;   // state rows of the PI integrators (controller_reset)
	std::complex<double> meas_harm_v_ = 0.0;   // DQsym: harmonic part of the instantaneous bus voltage (fundamental frame)
	double meas_theta_ = 0.0;
	bool meas_inst_ = false;
	Eigen::Vector4d meas_prev_u_ = Eigen::Vector4d::Zero();   // DQsym: inputs of the measurement filters at the last step
	bool meas_prev_valid_ = false;
	Eigen::Vector4d meas_delay_u_ = Eigen::Vector4d::Zero();
	bool meas_delay_valid_ = false;
	Eigen::Vector4d meas_delay2_u_ = Eigen::Vector4d::Zero();
	bool meas_delay2_valid_ = false;
	double vdc_delay_ = 0.0;
	bool vdc_delay_valid_ = false;
	double dqsym_ramp_ = 1.0;               // arm-voltage ramp factor of a cold start (mmc_start_ramp)
	/// Linearisation: anti-windup decisions held at the operating-point values.
	bool aw_latched_ = false;
	bool aw_hold_d_ = false, aw_hold_q_ = false;
	void applyCurrentLimits(Eigen::VectorXd& F, int d_index, int q_index, bool d_is_residual);
	/// Input u = (V_dc, v_gd, v_gq) of the operating point (mirrored dq frame: v_gq = -V_m sin theta).
	static Eigen::Vector3d makeOperatingInput(double V_dc, double P_dc, bool dc_voltage_control, double V_m, double theta);
	/// The 12 arm-averaged plant equations, written to F(i ... i+11) (one frame for all inputs).
	void armStateDerivatives(const std::array<double, 7>& m, double Vd, double Vq, double id, double iq,
		double isz, double isd, double isq, double vCDelta_d, double vCDelta_q, double vCDelta_Zd, double vCDelta_Zq,
		double vCSigma_d, double vCSigma_q, double vCSigma_z, double vdcArm, double w, double Req, double Leq,
		Eigen::VectorXd& F, int& i) const;
	/// Outer P or Q loop with the PSCAD PI_AntiWindUp output limit; writes the integrator derivative into @p dx.
	double outerLoopStep(const std::string& name, double xi, double meas, double lim, double k_aw, double& dx);
	/// Holds the anti-windup decisions at the operating point while a Jacobian is formed.
	struct AntiWindupLatch {
		AntiWindupLatch(MMC& mmc, const Eigen::VectorXd& x0, const Eigen::VectorXd& u0);
		~AntiWindupLatch();
		MMC& mmc_;
	};
	friend struct AntiWindupLatch;

    // Periodic operating point (MMC_hss.cpp)
    Eigen::VectorXd hssMeanInput() const override;
    void hssAddRipple(Eigen::VectorXd& u, double vd, double vq) const override;
    void hssAddDcRipple(Eigen::VectorXd& u, double vdc) const override { u(0) += vdc; }
    Eigen::VectorXd hssOutput(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override;
    Eigen::VectorXd hssDerivative(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override;
    Linearisation hssLinearise(const Eigen::VectorXd& x, const Eigen::VectorXd& u, bool outputs) override;
    double hssOmega() const override { return omega_0; }
    std::shared_ptr<void> hssGuard(const Eigen::VectorXd& u0) override;

    // === BEGIN plant state count (captured at construction, before non-plant states added) ===
    int n_plant_states_ = 12;   // will be overwritten in constructor with actual value
    // === END plant state count ===

    // Operating point (V_m, theta, P, Q, V_dc, P_dc) of equilibrium_; the next solveEquilibrium continues from it.
    Eigen::Matrix<double, 6, 1> eq_op_ = Eigen::Matrix<double, 6, 1>::Zero();
    bool eq_op_valid_ = false;
    Eigen::VectorXd eq_state_solved_;   // the state solveEquilibrium returned for eq_op_

    // Open-loop arm-voltage references V + Z I of the operating point: the start of the power homotopy, and the
    // model of an MMC without current control (neither occ nor gfm), whose AC arm-voltage reference is this
    // constant in the grid frame in the equilibrium, the linearisation and DQsym alike.
    bool open_loop_modulation_ = false;
    double ol_vMDelta_d_ref_ = 0.0;
    double ol_vMDelta_q_ref_ = 0.0;
    double ol_vMSigma_z_ref_ = 0.0;
    Eigen::VectorXd equilibrium_guess_;
    bool uncontrolled_warned_ = false;   // the [WARN] for an MMC without current control is printed once
    bool reference_warned_ = false;      // the [WARN] for references that differ from the operating point, once
    bool insertion_warned_ = false;      // the [WARN] for an operating point with insertion indices outside [0, 1], once
    double droop_direct_pref_ = 0.0;     // direct droop: P* that keeps the operating point [W] (applyDcDroopReference)
    double droop_alias_k_ = 0.0;         // 'droop' controller: P-V_dc droop gain [W/V] (alias of control_options.dc_droop)
    double droop_alias_ref_ = 0.0;       // 'droop' controller: V_dc,ref [V] (0 = the operating-point V_dc)

    /// No occ and no gfm: sets the open-loop references from the operating point (V_m, theta, P, Q, V_dc, P_dc).
    void setUncontrolledArmRefs();
    /// No occ and no gfm: the one-time [WARN] that the station does not deliver P_nom and Q_nom.
    void warnUncontrolledOnce();
    void computeOpenLoopArmRefs(
        double Id, double Iq, double Vdc, double iSigma_z,
        double& vMDelta_d, double& vMDelta_q, double& vMSigma_z) const;
    void initializeDelayStates(
        Eigen::VectorXd& x0, double Vdc,
        double vMDelta_d, double vMDelta_q, double vMSigma_z) const;
    void seedPlantStateGuess(
        Eigen::VectorXd& x0, double Id, double Iq, double iSigma_z) const;

    void init_Controller(const std::vector<double>& converter_params);
    void init_Filter(const std::vector<double>& converter_params);
    
};

#endif // HARMONY_ELEMENTS_CONVERTER_MMC_H