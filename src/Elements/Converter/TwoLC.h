#ifndef TWOLC_H
#define TWOLC_H

/**
 * @file TwoLC.h
 * @brief Two-level converter (2LC) state-space model.
 *
 * Same control stack as the MMC (PLL, P or Vdc, Q or Vac, output-current loop,
 * Padé delay) on a reactor plant: v_M = m V_dc/2, states i_d and i_q.
 * Pac>0 is AC export. Ports of Y are (i_dc, i_d, i_q) from (V_dc, v_d, v_q), in Harmony's mirrored dq
 * frame (v_q = -V sin theta). The AC side is the shared gsc::GridConverterCore (q-leading frame, as the PV
 * and type-4 plants); the 2LC maps q -> -q at its inputs and outputs.
 *
 * Optional extras (all off by default; the model is then unchanged):
 *  - converter_params[11..16] C_f, L_f2, R_f2, R_damp, L_damp, C_damp: LCL filter (C_f at the node
 *    between the reactor and L_f2) and a damping branch at the terminal, C_damp in series with
 *    (R_damp || L_damp). With the LCL the controls measure at C_f: PLL, feed-forward and voltage loop
 *    use v_Cf, P and Q use v_Cf and the grid-side current; the current loop uses the reactor current.
 *  - controllers "frequency_droop" (P: kp in W per rad/s, ref = frequency offset in rad/s): P-f droop on
 *    the PLL frequency, P_ref - kp (Δω - ref); the operating point holds at Δω = 0 with P_ref = P - kp ref
 *    (set by update_operating_point and the LCL equilibrium); "cf_compensation" (flag): the C_f current
 *    (ω0 C_f J v_ff) is added to the current references.
 *  - controllers "gfm" (kp = P-f droop in rad/s per W, ki = Q-V droop in V per var, ref = [type, T_r,
 *    tau_f, damping, k2, tau_v]): voltage-source grid forming after the EPRI generic model, type 1 droop,
 *    2 VSM, 3 dVOC (gsc::GridConverterCore::Gfm). It needs "ac_voltage" (the PI of the d and q voltage
 *    loops, A per V) and "occ", and excludes the power and DC-voltage loops; "pll" is only the frequency
 *    sensor of the VSM damping. P_ref, Q_ref and V_nom follow from the operating point.
 *  - filter_params, one slot per filter name (pll_voltage, ff_voltage, power_meter, voltage_meter):
 *    0 (off) or 1, T, zeta, f_Hz, shape; shape 0 low-pass (f > 0: second order with zeta, f = 0: first
 *    order with T), shape 4 third-order Butterworth at f. Unity DC gain.
 */

#include "Converter.h"
#include "GridConverterCore.h"
#include "core/Include_control_blocks.h"

class TwoLC : public Converter {
public:
    TwoLC(const std::string& symbol, const std::string& location,
        const std::vector<double>& converter_params);
    TwoLC(const std::string& symbol, const std::string& location,
        const std::vector<double>& converter_params,
        const std::vector<double>& controller_params);
    TwoLC(const std::string& symbol, const std::string& location,
        const std::vector<double>& converter_params,
        const std::vector<double>& controller_params,
        const std::vector<double>& filter_params);

    /// Loops of the 2LC in vector order: the MMC list, then frequency_droop and cf_compensation.
    static const std::vector<std::string>& controllerNames();
    /// Measurement filters in vector order.
    static const std::vector<std::string>& filterNames();
    /// Names of the states, from the state layout (TwoLC::finalize).
    std::vector<std::string> stateLabels() const override;

    ~TwoLC() override = default;

    void solveEquilibrium() override;
    Eigen::MatrixXd computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override;
    void computeABCD() override;
    /// Modulation index m = 2 |v_M| / V_dc of the equilibrium (v_M: peak phase voltage of the converter).
    double modulationIndex() const { return std::abs(V_dc) > 0.0 ? 2.0 * eq_vM_.norm() / std::abs(V_dc) : 0.0; }
    /// [WARN], once per converter, when the equilibrium needs m > 1 (@p where: the context).
    void warnModulationOnce(const char* where);
    bool modulationWarned() const { return modulation_warned_; }
    std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;
    bool supportsPeriodicLinearisation() const override { return true; }
    void printElementValues() override;
    int getNumberOfInternalStates() const override { return number_of_states; }

    /// OPF converter row: rc + jxc = R_reactor + R_f2 + jω (L_reactor + L_f2) (the filter capacitor
    /// and the damping branch are left out; no losses unless in opf_info).
    void computePowerFlow(std::map<std::string, double>& data,
        std::map<std::string, double>& globalParams) const override
    {
        fillOpfConverterRow(data, globalParams, R_reactor + R_f2_, L_reactor + L_f2_);
    }

    /// Terminal currents i_d, i_q of the equilibrium and the DC current per phase.
    void equilibriumCurrents(double& id, double& iq, double& isz) const override {
        id = iq = isz = 0.0;
        const int n = static_cast<int>(equilibrium_.size());
        if (n < 2) return;
        id = eq_out_(0);   // model (mirrored) frame
        iq = eq_out_(1);
        const double i1d = equilibrium_(n - 2), i1q = equilibrium_(n - 1);
        if (std::abs(V_dc) > 1e-6) isz = 1.5 * (eq_vM_(0) * i1d + eq_vM_(1) * i1q) / (3.0 * V_dc);
    }

    /// Operating point from the OPF: AC voltage and angle, P, Q, DC voltage and power; the
    /// references of the outer loops follow it.
    void update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) override;

    // ---- DQsym: nonlinear dq model injecting its AC current at terminal 1 (as the RES plants).
    // With a DC network at terminal 2 the DC current i_dc is drawn from it (zero-sequence, harmonic-0
    // virtual input) and the measured DC voltage drives the model; alone on its DC bus the DC voltage
    // is held at its operating point.
    bool hasDqInjection() const override { return true; }
    void dqInjectionCoupleDc(bool on) override { td_dc_coupled_ = on; }
    bool dqInjectionDcCoupled() const override { return td_dc_coupled_; }
    void dqInjectionSetDcVoltage(double vdc) override { if (std::isfinite(vdc) && std::abs(vdc) > 1e-6) td_vdc_ = vdc; }
    double dqInjectionDcCurrent() const override { return td_idc_; }
    int getNumberOfPlantStates() const override { return 0; }
    std::vector<RCP<const Basic>> getVirtualInputSymbols() const override;
    void writeMNAmatrix(SymEngine::DenseMatrix& m, std::unordered_map<Bus*, int>& idx, int loc,
        std::map<Element*, std::vector<RCP<const Basic>>>& syms) override;
    void simulateInputStep(const std::vector<Eigen::MatrixXcd>& states, int nKeep,
        std::vector<Eigen::MatrixXcd>& out) const override;
    void dqInjectionStart(double dt) override;
    void dqInjectionTimeStep(double dt) override { td_gn_dt_ = dt; }
    void dqInjectionStep(double dt, std::complex<double> v_pos) override;
    std::complex<double> dqInjectionVoltage() const override;
    double dqInjectionConductance() const override { return td_gn_; }
    double dqInjectionOmega() const override { return omega_0; }
    std::complex<double> dqTerminalCurrent() const override { return td_port_; }
    bool dqInjectionSetpoint(double& Pset, double& Qset) const override { Pset = P; Qset = Q; return true; }
    void dqInjectionSetOperatingPoint(std::complex<double> V) override;
    void dqInjectionSetOperatingPointPQ(std::complex<double> V, std::complex<double> S) override;
    Eigen::VectorXd dqSnapshotState() const override { return td_x_; }
    Eigen::VectorXd dqSnapshotInput() const override {
        return Eigen::Vector3d(td_dc_coupled_ ? td_vdc_ : V_dc, td_v_.real(), -td_v_.imag());
    }
    bool dqLinearizeAt(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override;
    /// Set-point events of a DQsym run: "P", "Q" (W, var) and "V" (peak phase). PLL-based control: the
    /// outer-loop references ("P" is the power at the nominal frequency: the P-f droop term -kp ref is added);
    /// voltage-source GFM: P_ref, Q_ref and V_nom of the grid-forming law.
    bool dqSetReference(const std::string& quantity, double value) override {
        if (gfm_.type != 0) {
            gsc::GridConverterCore::Gfm& g = core_.control().gfm;
            if (quantity == "P") g.p_ref = value;
            else if (quantity == "Q") g.q_ref = value;
            else if (quantity == "V") g.v_nom = value;
            else return false;
            return true;
        }
        const char* loop = quantity == "P" ? "active_power" : quantity == "Q" ? "reactive_power"
            : quantity == "V" ? "ac_voltage" : nullptr;
        if (!loop || !controls_.count(loop)) return false;
        controls_[loop]->setReference({ quantity == "P" ? value - k_pf_ * w_pf_ : value });
        return true;
    }
    bool dqReference(const std::string& quantity, double& value) const override {
        if (gfm_.type != 0) {
            const gsc::GridConverterCore::Gfm& g = core_.control().gfm;
            if (quantity == "P") value = g.p_ref;
            else if (quantity == "Q") value = g.q_ref;
            else if (quantity == "V") value = g.v_nom;
            else return false;
            return true;
        }
        const char* loop = quantity == "P" ? "active_power" : quantity == "Q" ? "reactive_power"
            : quantity == "V" ? "ac_voltage" : nullptr;
        if (!loop || !controls_.count(loop)) return false;
        const auto r = controls_.at(loop)->getReference();
        if (r.empty()) return false;
        value = quantity == "P" ? r[0] + k_pf_ * w_pf_ : r[0];
        return true;
    }

private:
    struct Evaluation {
        Eigen::VectorXd F;
        Eigen::Vector3d y;
    };

    void initController(const std::vector<double>& controller_params);
    Evaluation evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u);
    Eigen::Vector3d operatingInput() const;
    // Linearisation about a periodic operating point (Dynamic_device_hss.cpp): inputs (V_dc, v_d, v_q) and
    // outputs in the conventions of compute_y_parameters.
    Eigen::VectorXd hssMeanInput() const override;
    void hssAddRipple(Eigen::VectorXd& u, double vd, double vq) const override { u(1) += vd; u(2) += vq; }
    void hssAddDcRipple(Eigen::VectorXd& u, double vdc) const override { u(0) += vdc; }
    Eigen::VectorXd hssOutput(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override { return evaluate(x, u).y; }
    Eigen::VectorXd hssDerivative(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override { return evaluate(x, u).F; }
    Linearisation hssLinearise(const Eigen::VectorXd& x, const Eigen::VectorXd& u, bool outputs) override;
    double hssOmega() const override { return omega_0; }

    // ---- extras (all off by default)
    double C_f_ = 0.0, L_f2_ = 0.0, R_f2_ = 0.0;   // LCL: C_f at the reactor side of L_f2
    double R_d_ = 0.0, L_d_ = 0.0, C_d_ = 0.0;     // damping branch at the terminal: C_d + (R_d || L_d)
    bool cf_comp_ = false;                         // C_f current added to the current references
    double k_pf_ = 0.0, w_pf_ = 0.0;               // P-f droop [W per rad/s] and frequency offset [rad/s]
    double k_vq_ = 0.0, q_vq_ = 0.0;               // Q-V droop in the AC-voltage loop [V per var] and its Q reference [var]
    gsc::GridConverterCore::Gfm gfm_;              // voltage-source GFM (controllers "gfm"; type 0 = off)
    enum { F_PLL = 0, F_FF, F_PQ, F_VM, F_N };
    Filter filt_[F_N];
    gsc::GridConverterCore core_;                  // PLL, loops, delay and plant (q-leading frame)
    Eigen::Vector2d eq_out_ = Eigen::Vector2d::Zero();   // terminal current of the equilibrium (model frame)
    bool hasLCL() const { return L_f2_ > 0.0; }
    bool hasDamp() const { return R_d_ > 0.0 || L_d_ > 0.0; }
    bool hasExtras() const { return hasLCL() || hasDamp(); }
    bool anyFilter() const { for (const auto& f : filt_) if (f.on) return true; return false; }
    void readFilters(const std::vector<double>& filter_params);
    /// State layout (controls, delay, LCL and damping, filters, reactor current last) and the core.
    void finalize();
    gsc::GridConverterCore::Measured measure(const gsc::GridConverterCore::Signals& s, double vdc,
        const Eigen::VectorXd& x, Eigen::VectorXd* F) const;

    int number_of_states = 2;
    // DQsym injection state. Phasors: v = v_d - j v_q, i = i_d - j i_q (the model's dq frame is the
    // mirror of the DQsym phasor, see operatingInput()).
    Eigen::VectorXd td_x_;
    std::complex<double> td_i_{ 0.0, 0.0 }, td_v_{ 0.0, 0.0 }, td_port_{ 0.0, 0.0 };
    double td_gn_ = 0.0, td_dt_ = -1.0, td_gn_dt_ = 0.0;
    bool td_dc_coupled_ = false;
    double td_vdc_ = 0.0, td_idc_ = 0.0, td_gdc_ = 0.0;
    Eigen::PartialPivLU<Eigen::MatrixXd> td_lu_;
    void tdNorton();
    void tdUpdateInjection(const Eigen::VectorXd& x);
    double last_vMd_ = 0.0;   // converter voltage of the latest evaluate (q-leading frame)
    double last_vMq_ = 0.0;
    Eigen::Vector2d eq_vM_ = Eigen::Vector2d::Zero();   // converter voltage of the equilibrium (q-leading frame)
    bool modulation_warned_ = false;                    // the [WARN] for a modulation index above 1, once
    // references the LCL equilibrium set (active_power, reactive_power, ac_voltage), for the overwrite warning
    bool ref_set_[3] = { false, false, false };
    double ref_value_[3] = { 0.0, 0.0, 0.0 };
    /// Throws when the converter was built without control loops (constructor with converter_params only).
    void requireControls() const;
};

#endif
