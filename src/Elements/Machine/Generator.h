#ifndef GENERATOR_H
#define GENERATOR_H

/**
 * @file Generator.h
 * @brief Synchronous generator: PSCAD-style dq machine with exciter and governor.
 *
 * Electrical model (per unit on the machine rating, generator convention, rotor dq frame):
 * stator flux transients (psi_d, psi_q), field winding, one d-axis damper and one or two
 * q-axis dampers (6th order electrical), rotor speed and angle; standard parameters
 * (Xd, Xd', Xd'', Xq, [Xq'], Xq'', Td0', Td0'', [Tq0'], Tq0'', Xl, Ra) are converted to the
 * equivalent circuit with the classical relations (as PSCAD's "standard data" entry).
 * No saturation, no zero sequence (positive-sequence injection like the RES plants).
 *
 * Controls (Sg_controls.h, one class as the MMC controllers): exciter "none", "st1a", "sexs" or
 * "ac1a"; governor "none", "tgov1" (steam) or "hygov" (hydro); power system stabiliser "none",
 * "pss1a" or "pss2b".
 *
 * The machine is a nonlinear dq plant (RES_base interface): DQsym integrates it and injects
 * its current, Y(s) = C(sI-A)^{-1}B + D comes from the linearization at the operating point,
 * eigen_analysis / snapshot_time / stability_assessment work as for the PV and WT plants.
 * In the OPF it is a generator row (genAC) like before.
 */

#include "Elements/RES/RES_base.h"
#include "Solver/Helper_Functions/StateSpace_response.h"
#include "Sg_controls.h"

#include <string>
#include <vector>

/// Machine data (per unit on S_rated / V_rated unless noted). Defaults: typical salient-pole
/// (hydro) generator data, one q-axis damper (PSCAD: "No. of Q-axis Damper Windings" = one).
struct SgMachineData {
    double S = 100e6;        ///< rated apparent power (VA)
    double V_ll = 13.8e3;    ///< rated line-to-line RMS voltage (V)
    double f = 50.0;         ///< rated frequency (Hz)
    double Ra = 0.002;       ///< armature resistance
    double Xl = 0.163;       ///< leakage (Potier) reactance
    double Xd = 1.014, Xd_p = 0.314, Xd_pp = 0.280;
    double Xq = 0.770, Xq_p = 0.0, Xq_pp = 0.375;     ///< Xq_p = 0: one q-axis damper
    double Td0_p = 6.55, Td0_pp = 0.039;              ///< open-circuit time constants (s)
    double Tq0_p = 0.0, Tq0_pp = 0.071;
    double H = 3.117;        ///< inertia constant (s)
    double D = 0.0;          ///< mechanical damping (pu torque / pu speed)
};

/// Operating point at the terminal (SI): peak phase voltage, angle, injected P and Q.
struct SgOperatingPoint {
    double Vm = 0.0;      ///< peak phase voltage (V); 0 = rated
    double theta = 0.0;   ///< rad
    double P = 0.0;       ///< W (generated)
    double Q = 0.0;       ///< var (generated)
};

/// Circuit parameters derived from the standard data (per unit, Lad-reciprocal base).
struct SgCircuit {
    double Lad = 0, Laq = 0, Ll = 0;
    double Lfd = 0, Rfd = 0, L1d = 0, R1d = 0;
    double L1q = 0, R1q = 0, L2q = 0, R2q = 0;
    int q_dampers = 1;
};

class Generator : public RES_base {
public:
    Generator(const std::string& symbol, const std::string& location, double V_setpoint,
        const SgMachineData& machine, const SgExciterData& exciter, const SgGovernorData& governor,
        const SgOperatingPoint& op, const SgPssData& pss = SgPssData{});
    /// Legacy constructor (old phasor generator): @p values are ignored, PSCAD default machine
    /// data at rated voltage @p V (LL RMS); used by the OPF examples.
    Generator(const std::string& symbol, const std::string& location, int pins, double V,
        const std::vector<double>& values);
    ~Generator() override = default;

    // OPF row (genAC), as the former Source_base generator.
    void computePowerFlow(std::map<std::string, double>& gen,
        std::map<std::string, double>& globalParams) const override;
    double getVg() const { return v_setpoint_; }
    /// Rated apparent power (VA). The machine data are per unit, so only the current base changes.
    void setRatedPower(double S);
    /// Operating point P (W), Q (var) of the studies run without an OPF (JSON "operating_point"); an OPF or a
    /// power flow replaces it with its result.
    void setDispatch(double P, double Q) { op_.P = P; op_.Q = Q; }

    void update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) override;
    void solveEquilibrium() override;
    void computeABCD() override;
    std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;
    void printElementValues() override;

    const Eigen::VectorXd& operatingInput() const { return operating_input_; }
    int numberOfStates() const { return layout_.n; }
    std::vector<std::string> stateLabels() const override;

    const SgMachineData& machine() const { return m_; }
    const SgCircuit& circuit() const { return c_; }
    const SgExciterData& exciter() const { return sg_controls_.exciter(); }
    const SgGovernorData& governor() const { return sg_controls_.governor(); }
    const SgPssData& pss() const { return sg_controls_.pss(); }
    const SgControls& controls() const { return sg_controls_; }
    double ratedPower() const { return m_.S; }
    double nominalPeakVoltage() const override { return vbase_; }
    double baseCurrent() const { return ibase_; }
    double baseImpedance() const { return vbase_ / ibase_; }

    /// Field voltage (pu) and mechanical power (pu) at the operating point.
    double fieldVoltage() const { return efd0_; }
    double mechanicalPower() const { return pm0_; }
    double rotorAngle() const { return equilibrium_.size() ? equilibrium_(layout_.delta) : 0.0; }

    /// Operational inductances Ld(s), Lq(s) (pu) of the converted circuit (tests, docs).
    std::complex<double> operationalLd(std::complex<double> s_pu) const;
    std::complex<double> operationalLq(std::complex<double> s_pu) const;

    /// Right-hand side f(x, u); u = [vD, vQ (V peak, network frame), Vref (pu; Efd if no
    /// exciter), Pref (pu; Tm if no governor)]. @p port = injected current (A peak, network frame).
    Eigen::VectorXd evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) const;

protected:
    Eigen::VectorXd resEvaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) override {
        return evaluate(x, u, port);
    }
    double resOmega() const override { return 2.0 * 3.14159265358979323846 * m_.f; }
    void resSetpoint(double& P, double& Q) const override { P = op_.P; Q = op_.Q; }
    // Set-point events: "P" moves the steady-state mechanical power by dP / S_rated through the governor
    // reference (SgControls::referenceStep: tgov1 by dP / S_rated, hygov by R / At of it; the mechanical
    // torque without a governor), "V" the exciter reference (or the field voltage without an exciter) by dV / V_base.
    bool resSetReference(const std::string& quantity, double value) override {
        if (operating_input_.size() != 4) return false;
        // the governor reference is not a power for every governor (hygov: speed reference R * gate)
        if (quantity == "P") { operating_input_(3) += sg_controls_.referenceStep((value - td_p_ref_) / m_.S); td_p_ref_ = value; return true; }
        if (quantity == "V") { operating_input_(2) += (value - td_v_ref_) / vbase_; td_v_ref_ = value; return true; }
        return false;
    }
    bool resReference(const std::string& quantity, double& value) const override {
        if (quantity == "P") { value = td_p_ref_; return true; }
        if (quantity == "V") { value = td_v_ref_; return true; }
        return false;
    }
    double resMinNortonConductance() const override;
public:
    /// DQsym power flow: the machine is a PV bus at its terminal-voltage set-point.
    bool dqInjectionVoltageControl(double& Vm) const override { Vm = op_.Vm * voltageRatio(); return op_.Vm > 0.0; }
protected:

private:
    struct Layout {
        int psid = 0, psiq = 1, psifd = 2, psi1d = 3, psi1q = 4, psi2q = -1;
        int w = 5, delta = 6;
        int n = 7;                         // machine states, then the controls (SgControls::layout)
    };
    void deriveCircuit();
    void buildLayout();
    void validate() const;

    SgMachineData m_;
    SgControls sg_controls_;
    SgOperatingPoint op_;
    SgCircuit c_;
    Layout layout_;
    double v_setpoint_ = 0.0;   ///< LL RMS voltage set-point (V), OPF Vg
    double vbase_ = 0.0, ibase_ = 0.0, wb_ = 0.0;
    Eigen::Matrix3d Md_inv_ = Eigen::Matrix3d::Identity();
    Eigen::Matrix3d Mq_inv_ = Eigen::Matrix3d::Identity();
    double efd0_ = 0.0, pm0_ = 0.0;
    bool rating_from_opf_ = false;   ///< legacy constructor: rating follows the OPF limits (as the JSON builder)
    double td_p_ref_ = 0.0, td_v_ref_ = 0.0;   ///< current set-points (W, V peak phase) of the time-domain run
};

#endif
