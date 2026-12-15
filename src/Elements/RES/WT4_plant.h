#ifndef WT4_PLANT_H_
#define WT4_PLANT_H_

/**
 * @file WT4_plant.h
 * @brief Averaged PSCAD type-4 plant. Loops are selected the same way as on PV / MMC.
 *
 * Direct-drive PMSG, pitch, shaft, machine-side converter, DC link, grid-side
 * converter, and the PSCAD AC filter. Port current leaves the plant. Reported
 * Y is the MMC frame (vq = -Vm sin). The shunt capacitor is added as sC on Y
 * because its current depends on dV/dt.
 *
 * plant_params (33, optionally up to 54):
 *   Pref, Qref, Vll_rms, f_Hz, theta, Vdc, Rf, Lf,
 *   Rs, Ls, psi, pole_pairs, omega_m, Cdc, k_ff,
 *   radius, rho, v_wind, v_cutin, v_cutout, pitch_min_deg, pitch_max_deg, J, B,
 *   Cf, Rdamp, Ldamp, Cdamp, f_meas, R_chop, V_chop, i_max_pu, m_max_pu,
 *   [Lq, L_mr, V_msc_max, i_feedback, L_ls, R_kd, L_kd, R_kq, L_kq, T_dc_source,
 *    msc_mode, Cf_m, Rdamp_m, Ldamp_m, Cdamp_m, L_dec_m, pitch_speed_gain, P_aero_max_pu, pitch_rate_deg_s, R_mr,
 *    S_rated_VA]
 * Optional tail (each 0 = as before):
 *   Lq          machine q-axis inductance (salient PMSG; Ls is then the d-axis one), 0 = Ls
 *   L_mr        machine-side converter reactor between the machine terminal and the MSC
 *   V_msc_max   machine-side converter voltage limit [V peak], 0 = m_max_pu * Vm
 *   i_feedback  current of the grid-side current loop and decoupling: 0 converter current,
 *               1 terminal current (includes the filter currents; needs a current filter)
 *   L_ls        stator leakage inductance [H]; with R_kd/L_kd and R_kq/L_kq > 0 it adds damper
 *               windings: magnetising L_md = Ls - L_ls, L_mq = Lq - L_ls, damper leakage L_kd, L_kq [H],
 *               resistances R_kd, R_kq [ohm] (PSCAD PM machine Xls, Xkd, Rkd, Xkq, Rkq)
 *   T_dc_source test mode [s]: > 0 replaces the machine side in the DC link by a source of the
 *               rated DC power, i = P_dc / v_dc through a first-order lag T (PSCAD scan W1d); the
 *               machine states remain but do not act on the DC link
 *   msc_mode    machine-side control: 0 rotor-frame current control (q: power, d: machine voltage);
 *               1 as PSCAD Machin_Side_Ctrl: frame from a stator-voltage PLL (controller pll_machine,
 *               angle error), d: active power (measured at the grid terminal, active_power loop),
 *               q: machine terminal voltage (machine_voltage loop on the machine_voltage_meter filter),
 *               current loops on the stator current (machine_current filter), voltage feed-forward
 *               (machine_voltage, machine_voltage_q filters), decoupling with L_dec_m at the nominal
 *               machine frequency; needs the machine-side filter Cf_m and the reactor L_mr
 *   Cf_m, Rdamp_m, Ldamp_m, Cdamp_m  machine-side filter at the machine terminal (as the grid filter)
 *   L_dec_m     msc_mode 1: inductance of the decoupling terms (0 = L_mr)
 *   pitch_speed_gain  weight k of the speed error in the pitch loop, error = (P / P_rated - 1) + k (w - 1)
 *               (0 or absent = 1; the PSCAD example Type4_WTG uses 0.5). P_rated is the operating-point Pref: a
 *               set-point event on P does not move it (the pitch loop does not follow the P reference).
 *   P_aero_max_pu     limit of the aerodynamic power in pu of P_rated (0 or absent = none; PSCAD example 1.1)
 *   pitch_rate_deg_s  rate limit of the pitch angle (0 or absent = none; PSCAD example 5 deg/s). The angle then
 *               follows the PI output with 1 ms at no more than this rate (one more state).
 *   R_mr        msc_mode 1: series resistance of the machine-side converter, in series with L_mr [ohm] (PSCAD
 *               ConvBridge_Avg Rconv 0.5 mOhm: 4.3 kW at 1 pu). 0 or absent = none.
 *   S_rated_VA  rated apparent power, the base of the current limit i_max_pu (at Vll_rms) and of the over-rating
 *               warning after a power flow. 0 or absent = hypot(Pref, Qref) of the input.
 *
 * filter_params (optional, MMC style): one slot per entry of filter_list, each 0 (off) or
 *   1, T, zeta, f_Hz, shape
 * shape 0 low-pass: f > 0 second order w^2/(s^2 + 2 zeta w s + w^2), f = 0 first order 1/(1 + sT)
 * shape 1 high-reject: (w s + w^2)/(s^2 + 2 zeta w s + w^2) (PSCAD complex-pole type 4), f, zeta > 0
 * shape 2 moving average over the window T (digital RMS meter): trapezoidal sum over a delay line of 48
 *         Pade (2,2) sections (96 states per channel), within 0.002 of the exact average up to 300 Hz
 * shape 3 lead-lag (1 + zeta s)/(1 + T s): the zeta slot holds the lead time constant
 * All have unity DC gain. If no slot is on, f_meas gives the original first-order filters on the
 * grid voltage and currents and the machine voltage and current (backward compatible).
 * omega_m is the speed reference. Speed itself is a state.
 * f_meas is the dq high-reject (low-pass) frequency (0 disables it).
 * R_chop = 0 disables the chopper. The chopper conducts only above V_chop.
 * i_max_pu keeps the q-axis current and reduces d, as in the PSCAD case. Its base is the rating S_rated_VA at Vll_rms
 * (absent: S = hypot(Pref, Qref) of the input); an OPF dispatch does not change it (a dispatch more than 1 % larger warns;
 * the equilibrium fails when the current exceeds the limit).
 * m_max_pu limits the converter voltage magnitude on the peak-phase base.
 * controller_params, in controller_list order, same packing as MMC / PV:
 *   enable, type 0, Kp, Ki, nref, refs...
 * decoupling is only an enable (0 or 1). ac_voltage and reactive_power may both
 * be on: the voltage PI then adds to Qref and the Q PI sets iq. Either one, or
 * neither, is also legal. pll, dc_voltage, active_power, occ, msc and pitch
 * are required. A machine_voltage reference of 0 means 1 pu terminal voltage.
 */

#include "RES_base.h"
#include "Elements/Converter/GridConverterCore.h"
#include "Control/Controller/ProportionalIntegral_controller.h"
#include "Solver/Helper_Functions/StateSpace_response.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <complex>

struct WT4plantParameters {
    double Pref = 2.14e6;
    double Qref = 0.0;
    double Vm = 563.382640840131;
    double omega = 314.1592653589793;
    double theta = 0.0;
    double Vdc = 1450.0;
    double Rf = 0.0;
    double Lf = 1.06e-4;
    double Rs = 0.002;
    double Ls = 2.0e-4;
    double psi = 2.988837738062426;
    double pole_pairs = 150.0;
    double omega_m = 1.2566370614359172;
    double Cdc = 0.03;
    double k_ff = 0.0;
    double radius = 50.0;
    double rho = 1.225;
    double v_wind = 11.0;
    double v_cutin = 3.0;
    double v_cutout = 25.0;
    double pitch_min = 0.0;
    double pitch_max = 28.0;
    double J = 1.355171e7;
    double B = 0.0;
    double Cf = 5.974e-3;
    double Rdamp = 0.4212;
    double Ldamp = 5.3e-4;
    double Cdamp = 2.987e-3;
    double f_meas = 360.0;
    double tau_meas = 0.0;
    double R_chop = 1.0;
    double V_chop = 1654.0;
    double i_max_pu = 1.1;
    double m_max_pu = 1.15;
    double Lq = 0.0;           // 0: non-salient, Lq = Ls
    double L_mr = 0.0;         // machine-side reactor
    double V_msc_max = 0.0;    // 0: m_max_pu * Vm
    bool i_feedback = false;   // true: terminal current in the current loop
    double L_ls = 0.0, R_kd = 0.0, L_kd = 0.0, R_kq = 0.0, L_kq = 0.0;
    double T_dc_source = 0.0;
    bool msc_vo = false;                 // msc_mode 1
    double Cf_m = 0.0, Rdamp_m = 0.0, Ldamp_m = 0.0, Cdamp_m = 0.0, L_dec_m = 0.0;
    double pitch_speed_gain = 1.0;   ///< weight of the speed error in the pitch loop (PSCAD example: 0.5)
    double P_aero_max_pu = 0.0;      ///< limit of the aerodynamic power, pu of the rated power (0 = none)
    double pitch_rate = 0.0;         ///< pitch rate limit, deg/s (0 = none; adds one state)
    double R_mr = 0.0;               ///< msc_mode 1: series resistance of the machine-side converter (with L_mr), ohm
    double S_rated = 0.0;            ///< rated apparent power, base of the current limit, VA (0 = hypot of the input Pref, Qref)
    bool damper_m = false;
    double kp_mpll = 0.0, ki_mpll = 0.0;
    bool msc_q = false;                  // controller msc_q: own q-axis gains (msc_mode 1)
    double kp_m_q = 0.0, ki_m_q = 0.0;
    bool damper_kd = false, damper_kq = false;
    double kp_pll = 1.0;
    double ki_pll = 1.0;
    double kp_dc = 1.0;
    double ki_dc = 1.0;
    double kp_p = 1.0;
    double ki_p = 1.0;
    double kp_v = 1.0;
    double ki_v = 1.0;
    double kp_q = 1.0;
    double ki_q = 1.0;
    double kp_mv = 1.0;
    double ki_mv = 1.0;
    double kp_i = 1.0;
    double ki_i = 1.0;
    double kp_m = 1.0;
    double ki_m = 1.0;
    double kp_pitch = 1.0;
    double ki_pitch = 1.0;
    bool ac_voltage = false;
    bool q_loop = false;
    bool machine_voltage = false;
    bool decoupling = true;
    bool damper = false;
    bool measure = false;
};

/**
 * @class WT4plant
 * @brief PSCAD-style type-4 plant with the turbine equations and PV / MMC loops.
 * @ingroup res
 */
class WT4plant : public RES_base {
    friend class PowerFlow;
public:
    WT4plant(const std::string& symbol, const std::string& location,
        const std::vector<double>& plant_params,
        const std::vector<double>& controller_params,
        const std::vector<double>& filter_params = {});

    /** Measurement filters, in the order of filter_params. */
    const std::vector<std::string> filter_list = {
        "pll_voltage", "ff_voltage_d", "ff_voltage_q", "grid_current", "power_meter",
        "voltage_meter", "dc_voltage", "modulation_dc", "machine_voltage", "machine_current",
        "machine_voltage_q", "machine_voltage_meter"
    };

    const std::vector<std::string> controller_list = {
        "pll", "dc_voltage", "active_power", "ac_voltage", "reactive_power",
        "machine_voltage", "occ", "msc", "pitch", "decoupling", "pll_machine", "msc_q"
    };

    const WT4plantParameters& parameters() const { return p_; }
    double ratedPower() const { return p_.Pref; }
    double nominalPeakVoltage() const override { return vm_nominal_; }
    double pitchDegrees() const { return pitch_deg_; }
    void update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) override;
    int numberOfStates() const { return layout_.n; }

    void solveEquilibrium() override;
    Eigen::MatrixXd computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u);
    void computeABCD() override;
    std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;


    void printElementValues() override;

protected:
    Eigen::VectorXd resEvaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) override {
        return evaluate(x, u, port);
    }
    double resOmega() const override { return p_.omega; }
    void resSetpoint(double& P, double& Q) const override { P = p_.Pref; Q = p_.Qref; }
    double pitchPowerBase() const { return pitch_power_base_ != 0.0 ? pitch_power_base_ : p_.Pref; }
    double pitch_power_base_ = 0.0;   ///< Pref before the first P set-point event (0 = no event yet)
    // the controllers read Pref / Qref in every evaluation
    bool resSetReference(const std::string& quantity, double value) override {
        if (quantity == "P") {
            if (pitch_power_base_ == 0.0) pitch_power_base_ = p_.Pref;   // the pitch loop keeps the rated power
            p_.Pref = value;
            return true;
        }
        if (quantity == "Q") { p_.Qref = value; return true; }
        return false;
    }
    bool resReference(const std::string& quantity, double& value) const override {
        if (quantity == "P") { value = p_.Pref; return true; }
        if (quantity == "Q") { value = p_.Qref; return true; }
        return false;
    }
    double resTerminalCapacitance() const override { return p_.Cf; }

private:
    struct Layout {
        int i_sd = 0;
        int i_sq = 1;
        int xi_p = 2;
        int xi_mv = -1;
        int xi_msd = 3;
        int xi_msq = 4;
        int omega_m = 5;
        int xi_pitch = 6;
        int v_dc = 7;
        int xi_v = 8;
        int xi_vac = -1;
        int xi_q = -1;
        int xi_id = 9;
        int xi_iq = 10;
        int xi_pll = 11;
        int theta = 12;
        int i_gd = 13;
        int i_gq = 14;
        int i_dd = -1;
        int i_dq = -1;
        int v_cd = -1;
        int v_cq = -1;
        int v_fd = -1;
        int v_fq = -1;
        int il_fd = -1;
        int il_fq = -1;
        int ip_fd = -1;
        int ip_fq = -1;
        int vm_fd = -1;
        int vm_fq = -1;
        int im_fd = -1;
        int im_fq = -1;
        int vc_fd = -1;    // f_meas mode, i_feedback: filtered grid-frame voltage for the capacitor current
        int vc_fq = -1;
        int i_kd = -1;     // machine damper-winding currents
        int i_kq = -1;
        int i_src = -1;
        int beta = -1;
        int phi_m = -1;    // msc_mode 1: PLL angle relative to the rotor d axis, PLL integrator
        int xi_mpll = -1;
        int v_td = -1;     // machine terminal voltage (filter capacitor), reactor current, filter damper
        int v_tq = -1;
        int i_rd = -1;
        int i_rq = -1;
        int i_mdd = -1;
        int i_mdq = -1;
        int v_mcd = -1;
        int v_mcq = -1;
        int n = 0;
    };

    void readPlant(const std::vector<double>& plant_params);
    void initController(const std::vector<double>& controller_params);
    void buildLayout();
    void resStateNames(std::vector<std::string>& names) const override;
    int resStateCount() const override { return layout_.n; }
    /// Grid-side converter on the shared core (PLL, DC-voltage and Q / AC-voltage loops, current loop with
    /// the PSCAD limits, filter inductor, damping branch and the algebraic filter capacitor).
    void configureCore();
    void validate() const;
    double currentLimit() const;
    double voltageLimit() const;
    double machineVoltageLimit() const;
    // filter_params: named measurement filters
    enum FilterId { F_PLL = 0, F_FFD, F_FFQ, F_IG, F_PQ, F_VM, F_DC, F_MOD, F_MV, F_MI, F_MVQ, F_VMM, F_COUNT };
    /// shapes 0 low-pass, 1 high-reject, 2 moving average, 3 lead-lag (the shared Filter)
    using MeasFilter = Filter;
    MeasFilter filt_[F_COUNT];
    bool modular_ = false;          // some filter_params slot is on
    void readFilters(const std::vector<double>& filter_params);
    void filterDeriv(int id, int ch, const Eigen::VectorXd& x, double u, Eigen::VectorXd& F) const;
    double filterOut(int id, int ch, const Eigen::VectorXd& x, double u) const;
    double filterRate(int id, int ch, const Eigen::VectorXd& F) const;
    void filterInit(int id, int ch, double u, Eigen::VectorXd& state) const;
    Eigen::VectorXd evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port);

    WT4plantParameters p_;
    gsc::GridConverterCore core_;       // grid-side converter
    gsc::GridConverterCore msc_core_;   // msc_mode 1: machine-side converter (rotor frame)
    std::unique_ptr<ProportionalIntegralController> msc_occ_;
    double vm_nominal_ = 0.0;
    double s_rated_ = 1.0;
    double iq_hold_ = 0.0;
    double pitch_deg_ = 0.0;
    double p_dc_source_ = 0.0;   // T_dc_source: DC power of the source (= machine power at the equilibrium)
    Layout layout_;
};

#endif
