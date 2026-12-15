#ifndef WT3_PLANT_H_
#define WT3_PLANT_H_

/**
 * @file WT3_plant.h
 * @brief Averaged PSCAD type-3 plant (knowledge-base example, November 2018).
 *
 * One turbine from Type3_Ave_Nov_2018: DFIG with one cage, rotor-side and
 * grid-side converters, DC link, GSC reactor, and the unit transformer.
 * The 100-unit collector, startup sequencer, crowbar and chopper are outside
 * this small-signal model. Port current leaves the plant. Reported Y is the
 * MMC frame (vq = -Vm sin).
 *
 * plant_params (40, 43 with Rconv_ohm, Imag_pu, NLL_pu, 45 with Sconv_VA, control_mode as well, 46 with Rbrk_ohm,
 * 47 with Ptorque_base_W, 48 with Prated_W, 49 with gsc_only, or 50 with gsc_delay_s):
 *   Pref, Qref, Vll_rms, f_Hz, theta, Vdc,
 *   Smachine, Vstator, Vgsc, Rs_pu, Rr_pu, Rc_pu, Xm_pu, Xls_pu, Xlr_pu, Xlc_pu, Xrc_pu,
 *   turns, J, D, speed_pu, slip_max, Cdc, Lgsc, Lrsc,
 *   f_cut, radius, rho, v_wind, v_cutin, v_cutout, pitch_min_deg, pitch_max_deg, rpm_nom,
 *   Xl12, Xl13, Xl23, CuL, i_max_pu, m_max_pu
 * gsc_only (0 or 1): the grid-side converter alone (stator open, rotor-side converter blocked).
 * gsc_delay_s (default 0): delay of the grid-side modulation, Pade order 2 (four more states).
 * Vll_rms is the unit-transformer HV winding (rated voltage; the transformer ratios Vll_rms / Vgsc and
 * Vll_rms / Vstator stay fixed when a power flow moves the operating voltage). Machine reactances are stator pu
 * on Smachine. turns is Ns/Nr. J is PSCAD's J=2H in seconds. f_cut and Lgsc
 * build the average-converter shunt the way the case does with Filter_Calc = 1:
 * Cf = 1/(wc^2 Lgsc), Ldamp = 5 Lgsc, Cdamp = Cf/2, Rdamp = sqrt(Ldamp/Cdamp).
 * Xl12/13/23 and CuL are the transformer pu values on Smachine.
 * Sconv_VA: converter rating, the base of both converters' per unit (0 = slip_max Smachine; the PSCAD example
 * uses Smachine slip_max / (1 - slip_max) = 1.0714 MVA).
 * Rbrk_ohm (default 0): on-resistance of the stator breaker, in series between the transformer's
 * stator winding and the machine terminal (the PSCAD example: breaker3 RON = 1 mOhm). It is part of the plant only;
 * the controls measure the stator voltage at the transformer side of the breaker, as in PSCAD.
 * Prated_W (default 0 = Pref): the rated power, per-unit base of the rotor-side P and Q loops and
 * of the Q reference from the voltage loop (PSCAD: Pbase). Needed at part load: with the base equal to the
 * operating-point Pref the loop gains scale with the operating point.
 * Ptorque_base_W (default 0 = Smachine): the base of the aerodynamic torque in per unit. The PSCAD
 * example passes the torque in per unit of the turbine base (2 MW) to the machine (base 2.5 MVA) unconverted, so its
 * shaft power is 1.25 times the aerodynamic power and its pitch angle is 5.84 deg instead of 1.5 deg; with
 * Ptorque_base_W = 2e6 Harmony has the same operating point of the pitch loop.
 * control_mode 1 (off by default): the controls of Type3_Ave_Nov_2018 (wt3_structure.md):
 *   rotor-side voltage order in per unit of the stator phase peak (0 = the GSC-winding phase peak), slip
 *   feed-forward -(V1 / TRN) dw on the rotor voltage with dw = max(w - 1, 1e-6) and V1 the R-compensated stator
 *   voltage, P reference min(1.2, (w / speed_pu)^3) (MPPT), Cp + 0.01; grid side: PLL on the unfiltered voltage
 *   (the gsc_voltage filter acts on the feed-forward only) and the Q loop on the reactive power at the
 *   transformer side of the AC filter (filter Q included); the rotor-side stator-voltage measurement is compensated
 *   with Rs_pu used as ohms (as in the example; 0.0054 ohm instead of the true 1.75 mOhm).
 * controller_params, in controller_list order, same packing as MMC / PV:
 *   enable, type 0, Kp, Ki, nref, refs...
 * PSCAD integral times are Ki = Kp/Ti. decoupling is only an enable (0 or 1).
 * reactive_power is the rotor q-axis (qmode 0). ac_voltage may replace it
 * (qmode 1). With both, the AC-voltage loop gives the Q reference (per unit of Pref) of the Q loop (PSCAD
 * cascade Vrms -> Qref -> Q -> i_q). pll_gsc, pll_rsc, dc_voltage, gsc_q, gsc, active_power, rsc_d,
 * rsc_q and pitch are required.
 *
 * Both converters are the shared gsc::GridConverterCore, as in the PV plant and the type-4 turbine: the
 * grid-side converter with its PLL, DC-voltage and Q loops, current loop, limits and reactor; the rotor-side
 * converter as control only (P and Q / AC-voltage loops, current loops, limits), because the rotor circuit
 * belongs to the machine. The AC filter, the transformer, the machine and the rotor-side PLL stay here.
 *
 * filter_params (optional, as WT4): one slot per entry of filter_list, each 0 (off) or 1, T, zeta, f_Hz, shape
 * (the shapes of Filter: 0 low-pass, 1 high-reject, 2 moving average, 3 lead-lag). Without any slot on,
 * the filters are the original ones: gsc_voltage and gsc_current second order at 600 Hz, rotor_current second
 * order at 500 Hz (zeta = 1), gsc_reactive_power 0.02 s, dc_voltage 5 ms, modulation_dc off. With at least one
 * slot on, every slot is as given (off = the raw signal).
 *   gsc_voltage         GSC bus voltage (dq, controller frame): PLL input and voltage feed-forward
 *   gsc_current         GSC reactor current (dq): current loop and decoupling
 *   rotor_current       rotor current (dq, rotor-side frame): rotor current loops
 *   gsc_reactive_power  reactive power of the GSC Q loop
 *   dc_voltage          DC voltage of the DC-voltage loop
 *   modulation_dc       on: both converter voltages are scaled by this measured DC voltage over its nominal value
 *   rsc_power           P and Q at the HV terminal of the rotor-side P and Q loops (two channels; PSCAD 0.02 s)
 *   rsc_voltage         terminal voltage magnitude of the AC-voltage loop (PSCAD one-cycle RMS: moving average)
 * rsc_power and rsc_voltage are off unless given (also without other slots).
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

struct WT3plantParameters {
    double Pref = 2.0e6;
    double Qref = 0.0;
    double Vm = 26944.2305;
    double omega = 376.99111843077515;
    double theta = 0.0;
    double Vdc = 1450.0;
    double Smachine = 2.5e6;
    double Vstator = 900.0;
    double Vgsc = 690.0;
    double Rs = 0.0017496;
    double Rr = 0.0019667;
    double Rc = 0.096552;
    double Lm = 0.003867;
    double Lls = 8.594e-5;
    double Llr = 9.453e-5;
    double Llc = 4.297e-5;
    double Lrc = 0.0;
    double turns = 0.391;
    double J = 6.0;
    double D = 0.0001;
    double speed_pu = 1.2;
    double slip_max = 0.3;
    double Cdc = 0.0072;
    double Lgsc = 1.92e-4;
    double Lrsc = 6.31e-4;
    double f_cut = 300.0;
    double radius = 46.0;
    double rho = 1.225;
    double v_wind = 11.0;
    double v_cutin = 3.0;
    double v_cutout = 25.0;
    double pitch_min = 0.0;
    double pitch_max = 25.0;
    double rpm_nom = 12.0;
    double Xl12 = 0.025;
    double Xl13 = 0.013;
    double Xl23 = 0.013;
    double CuL = 0.005;
    double i_max_pu = 1.2;
    double m_max_pu = 1.15;
    double Vhv = 33000.0;
    double n2 = 1.0;
    double n3 = 1.0;
    double Sconv = 0.75e6;
    double Cf = 0.0;
    double Rdamp = 0.0;
    double Ldamp = 0.0;
    double Cdamp = 0.0;
    double R1 = 0.0;
    double R2 = 0.0;
    double R3 = 0.0;
    double L1 = 0.0;
    double L2 = 0.0;
    double L3 = 0.0;
    double Lm_tr = 0.0;
    double Rm_tr = 0.0;
    double Rconv = 5.0e-4;
    int control_mode = 0;
    bool gsc_only = false;    ///< grid-side converter alone (stator open, rotor-side converter blocked)
    double gsc_delay = 0.0;   ///< delay of the grid-side modulation (s), Padé order 2
    double Rbrk = 0.0;
    double Prated = 0.0;         ///< rated power, per-unit base of the P and Q loops (W); 0 = Pref
    double Ptorque_base = 0.0;   ///< base of the aerodynamic torque in per unit (W); 0 = Smachine
    double Rs_pu_raw = 0.0;   ///< Rs_pu as given (control_mode 1 compensation, in ohms as in PSCAD)   ///< stator breaker on-resistance (ohm, stator side), in series with the stator winding
    double kp_pll_g = 500.0;
    double ki_pll_g = 2000.0;
    double kp_pll_r = 200.0;
    double ki_pll_r = 2000.0;
    double kp_dc = 2.0;
    double ki_dc = 200.0;
    double kp_gq = 1.0;
    double ki_gq = 10.0;
    double kp_gi = 2.0;
    double ki_gi = 200.0;
    double kp_p = 2.0;
    double ki_p = 100.0;
    double kp_q = 2.0;
    double ki_q = 40.0;
    double kp_v = 0.5;
    double ki_v = 10.0;
    double kp_rd = 2.0;
    double ki_rd = 80.0;
    double kp_rq = 2.0;
    double ki_rq = 200.0;
    double kp_pitch = 400.0;
    double ki_pitch = 4.0e5;
    bool ac_voltage = false;
    bool q_loop = true;
    bool decoupling = true;
};

/**
 * @class WT3plant
 * @brief PSCAD average type-3 turbine with PV / MMC controller packing.
 * @ingroup res
 */
class WT3plant : public RES_base {
    friend class PowerFlow;
public:
    WT3plant(const std::string& symbol, const std::string& location,
        const std::vector<double>& plant_params,
        const std::vector<double>& controller_params,
        const std::vector<double>& filter_params = {});

    const std::vector<std::string> controller_list = {
        "pll_gsc", "pll_rsc", "dc_voltage", "gsc_q", "gsc",
        "active_power", "reactive_power", "ac_voltage", "rsc_d", "rsc_q",
        "pitch", "decoupling"
    };
    const std::vector<std::string> filter_list = {
        "gsc_voltage", "gsc_current", "rotor_current", "gsc_reactive_power", "dc_voltage", "modulation_dc",
        "rsc_power", "rsc_voltage"
    };

    const WT3plantParameters& parameters() const { return p_; }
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
    // Q: the Q reference. P: scales the P reference of the rotor-side P loop by P / Pref (with
    // control_mode 1 the MPPT output, as the PSCAD test multiplies x_Pref_pu); the operating-point Pref stays the base.
    bool resSetReference(const std::string& quantity, double value) override {
        if (quantity == "Q") { p_.Qref = value; return true; }
        if (quantity == "P" && std::abs(p_.Pref) > 1.0) {
            p_scale_ = value / p_.Pref;
            return true;
        }
        return false;
    }
    bool resReference(const std::string& quantity, double& value) const override {
        if (quantity == "Q") { value = p_.Qref; return true; }
        if (quantity == "P" && std::abs(p_.Pref) > 1.0) { value = p_scale_ * p_.Pref; return true; }
        return false;
    }

private:
    struct Layout {
        int i1d = 0, i1q = 1, i2d = 2, i2q = 3;
        int isd = 4, isq = 5, ird = 6, irq = 7, icd = 8, icq = 9;
        int imd = 10, imq = 11;
        int xi_pll_g = 20, theta_g = 21, xi_pll_r = 22, theta_r = 23;
        int xi_dc = 24, xi_gq = 25, xi_gid = 26, xi_giq = 27;
        int xi_p = 28, xi_q = -1, xi_v = -1, xi_rd = 29, xi_rq = 30;
        int xi_pitch = 31, omega = 32, v_dc = 33;
        int i_gd = 48, i_gq = 49, v_fd = 50, v_fq = 51;
        int i_dd = 52, i_dq = 53, v_cd = 54, v_cq = 55;
        int delay = -1;   ///< Padé delay of the grid-side modulation (gsc_delay)
        int n = 49;
    };

    void readPlant(const std::vector<double>& plant_params);
    void initController(const std::vector<double>& controller_params);
    void buildLayout();
    void resStateNames(std::vector<std::string>& names) const override;
    int resStateCount() const override { return layout_.n; }
    /// Grid-side converter on the shared core: PLL, DC-voltage and Q loops, current loop with decoupling,
    /// feed-forward and limits, and the reactor. Signals are in the controller's per unit (GSC winding base).
    void configureCore();
    void readFilters(const std::vector<double>& filter_params);
    void validate() const;
    Eigen::VectorXd evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port);
    Eigen::VectorXd initialState() const;

    WT3plantParameters p_;
    double vm_nominal_ = 0.0;
    enum FilterId { F_GV = 0, F_GI, F_RI, F_QG, F_DC, F_MOD, F_RP, F_RV, F_COUNT };
    double p_scale_ = 1.0;   ///< P-reference scale of a set-point event (1 = the operating point)
    // Resistance of the controls' stator-voltage compensation, v_ctrl = v_pin - ctrlRs() i_s. The controls measure
    // the stator voltage at the transformer side of the stator breaker (v_pin + Rbrk i_s). control_mode 1: PSCAD
    // compensates with Rs_pu used as ohms (wt3_structure.md §3.2); otherwise with the stator resistance Rs.
    double ctrlRs() const { return (p_.control_mode == 1 ? p_.Rs_pu_raw : p_.Rs) - p_.Rbrk; }
    // Per-unit base of the aerodynamic torque. Physically Smachine (the machine's base). The PSCAD example gives the
    // machine the torque in per unit of the turbine base Pbase (2 MW) without converting to the machine base
    // (2.5 MVA): Ptorque_base_W = Pbase reproduces that (the pitch angle of its operating point follows from it).
    // Per-unit base of the rotor-side P and Q loops (and of the Q reference that the voltage loop gives). Without
    // Prated_W it is the operating-point Pref, which is right only when the turbine runs at its rated power.
    double powerBase() const { return p_.Prated > 0.0 ? p_.Prated : (std::abs(p_.Pref) > 1.0 ? p_.Pref : 1.0); }
    double torqueBase() const { return p_.Ptorque_base > 0.0 ? p_.Ptorque_base : p_.Smachine; }
    double cpOffset() const { return p_.control_mode == 1 ? 0.01 : 0.0; }
    double rotorVoltageBase() const;   ///< per-unit base of the rotor voltage order [V peak]
    Filter filt_[F_COUNT];        // measurement filters (states at filt_[id].base)
    bool modular_ = false;             // some filter_params slot is on
    gsc::GridConverterCore core_;      // grid-side converter
    gsc::GridConverterCore rsc_core_;  // rotor-side converter (control only: the rotor circuit is the machine's)
    std::unique_ptr<ProportionalIntegralController> rsc_occ_;
    double pitch_deg_ = 0.0;
    Layout layout_;
};

#endif
