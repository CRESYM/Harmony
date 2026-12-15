#ifndef GRID_CONVERTER_CORE_H_
#define GRID_CONVERTER_CORE_H_

/**
 * @file GridConverterCore.h
 * @brief Voltage-source converter shared by the 2LC, the PV plant and the type-4 wind turbine (grid side, and
 *        the machine side in the rotor frame).
 *
 * The core holds the AC side of a converter: PLL, outer loops (P with P-f droop, DC voltage, Q, AC voltage),
 * current loop (decoupling, feed-forward, C_f compensation, limits), Padé delay, and the plant: reactor, LCL
 * filter (C_f with series resistance, L_f2), damping branch at the terminal and an algebraic terminal capacitor.
 * The host owns the state vector and places every state group (Layout); it supplies the measurements through a
 * callback, so each device keeps its own measurement chain (filters from Control/Filter), and its DC side.
 *
 * Frame: dq with the q axis leading (v = V e^{j theta}: v_d = V cos theta, v_q = V sin theta), inductor
 * L di/dt = v_a - v_b - R i - j omega L i, capacitor C dv/dt = i - j omega C v. The 2LC (Harmony's mirrored
 * frame, q lagging) maps its inputs and outputs (q -> -q) at its boundary.
 */

#include "Control/Controller/ProportionalIntegral_controller.h"
#include "Control/Filter.h"
#include "Control/Phase_locked_loop.h"
#include "Control/Grid_forming.h"

#include <Eigen/Dense>
#include <complex>
#include <functional>
#include <string>
#include <vector>

namespace gsc {

/// Rotation into the controller frame of angle theta: c = e^{-j theta} x.
inline Eigen::Vector2d toControl(double theta, const Eigen::Vector2d& x) {
    const double c = std::cos(theta), s = std::sin(theta);
    return { c * x(0) + s * x(1), -s * x(0) + c * x(1) };
}
/// Rotation back to the grid frame: x = e^{j theta} c.
inline Eigen::Vector2d toGrid(double theta, const Eigen::Vector2d& c_) {
    const double c = std::cos(theta), s = std::sin(theta);
    return { c * c_(0) - s * c_(1), s * c_(0) + c * c_(1) };
}
/// Magnitude limit of a dq vector (0 = none).
void limitDisc(double& d, double& q, double limit);
/// PSCAD ILimPriority = 0: keep i_q within the limit, then give i_d what remains (0 = none).
void limitPriority(double& d, double& q, double limit);
/// The other priority: keep i_d within the limit, then give i_q what remains (0 = none).
void limitPriorityD(double& d, double& q, double limit);


class GridConverterCore {
public:
    /// AC plant. All values SI; 0 = absent.
    struct Plant {
        double omega = 0.0;          ///< nominal angular frequency of the passive elements
        double L1 = 0.0, R1 = 0.0;   ///< converter reactor
        double Cf = 0.0, Rc = 0.0;   ///< filter capacitor and its series resistance
        double L2 = 0.0, R2 = 0.0;   ///< grid-side inductor (with C_f: LCL)
        double Rd = 0.0, Ld = 0.0, Cd = 0.0;   ///< damping branch at the terminal: C_d + (R_d || L_d)
        double Ct = 0.0;             ///< terminal capacitor modelled algebraically (j omega C_t v); s C_t v is the host's
        /// Control only: the host owns the circuit the converter feeds (the rotor of a DFIG). The converter
        /// current comes from setExternalCurrent, no plant derivative is written and L1 may be 0.
        bool external = false;
    };
    /// Indices of the state groups in the host's vector (-1 = absent). Two-vectors are (d, q).
    struct Layout {
        int i1 = -1, vc = -1, i2 = -1, vcd = -1, ild = -1;   ///< plant
        int xi_pll = -1, theta = -1;                         ///< PLL integrator and angle
        int xi_d = -1, xi_q = -1, xi_vac = -1;               ///< outer loops
        int xi_occ = -1;                                     ///< current loop (d, q)
        /// Voltage-source GFM (Control::gfm): filtered P and Q, VSM frequency deviation, dVOC voltage, q-axis
        /// voltage integrator (the d axis uses xi_vac) and the angle of the PLL used as frequency sensor
        /// (theta is then the GFM angle).
        int gfm_p = -1, gfm_q = -1, gfm_w = -1, gfm_e = -1, xi_vq = -1, theta_pll = -1;
        int delay = -1;                                      ///< Padé delay states (2 * order)
    };
    /// Hold: fixed reference (id_hold / iq_hold); Follow: the reference is the measured loop current (no loop).
    enum class DLoop { Hold, Follow, Power, DcVoltage };
    enum class QLoop { Hold, Follow, Power, AcVoltage, PowerAndVoltage };
    /**
     * Voltage-source grid forming after the EPRI generic model (3002021403), types 1 droop, 2 VSM, 3 dVOC.
     * The controller frame turns with the GFM angle (Layout::theta); no PLL synchronises it.
     *   P_f, Q_f: first-order lags T_r of the measured P and Q.
     *   droop: d theta/dt = k_f (P_ref - P_f),                     E = V_nom + k_v (Q_ref - Q_f)
     *   VSM:   tau_f d(dw)/dt = -dw + k_f (P_ref - P_f) + k_d dw_pll,  d theta/dt = dw,  E as droop
     *   dVOC:  d theta/dt = k_f (P_ref - P_f) / e^2,  tau_v dE/dt = k_v (Q_ref - Q_f) / e + k2 (1 - e^2) E,
     *          e = E / V_nom
     * Voltage loops (Control::vac, the same PI on both axes): i_ref = PI((E, 0) - v), v = Measured::v_ff;
     * with cf_compensation the C_f current is added. The current loop is unchanged.
     * P_ref, Q_ref and V_nom are the operating-point values (the references follow from the equilibrium).
     */
    /// Grid-forming law (Control/Grid_forming.h).
    using Gfm = GridFormingLaw;
    /// Control structure; the controllers are the host's (references and events stay with it).
    struct Control {
        Gfm gfm;
        Controller* pll = nullptr;
        Controller* d = nullptr;        ///< active_power or dc_voltage
        Controller* q = nullptr;        ///< reactive_power
        Controller* vac = nullptr;      ///< ac_voltage
        Controller* occ = nullptr;
        DLoop dloop = DLoop::Hold;
        QLoop qloop = QLoop::Hold;
        double id_hold = 0.0, iq_hold = 0.0;   ///< current references without the loop (controller frame)
        double q_base = 0.0;                    ///< PowerAndVoltage: Q reference before the voltage loop's share
        double vac_gain = 1.0;                  ///< PowerAndVoltage: gain from the voltage-loop output to the Q reference
        double k_pf = 0.0, w_pf = 0.0;          ///< P-f droop on the PLL frequency [W per rad/s], offset [rad/s]
        /// AcVoltage: Q-V droop inside the voltage error [V per var]: the loop regulates V_ac - k_vq (q_base - Q)
        /// to its reference (EPRI GFM wtype 0: Verr = Vref - |V| + (Qref - Q)/dv).
        double k_vq = 0.0;
        bool cf_compensation = false;           ///< add j omega0 C_f v_ff to the current references
        bool decoupling = true;
        bool decoupling_pll = true;              ///< decoupling at omega0 + PLL deviation (false: omega0)
        double L_dec = 0.0;                      ///< decoupling inductance (0 = L1)
        double k_ff = 1.0;                       ///< voltage feed-forward gain
        double i_limit = 0.0, v_limit = 0.0;     ///< current-reference and converter-voltage limits (0 = none)
        bool limit_d_first = false;              ///< current limit keeps i_d and reduces i_q (default: keeps i_q)
        double t_delay = 0.0;                    ///< Padé delay of the modulation (0 = none)
        int pade_order = 2;
        /// PLL centre frequency and decoupling frequency (0 = the plant frequency). The PLL angle integrates
        /// omega_nom + PLL deviation - plant frequency, so a frame that turns at another speed (the rotor frame
        /// of a machine-side converter, see setFrameSpeed) is followed by the PLL.
        double omega_nom = 0.0;
    };
    /// Raw signals for the host's measurement chain (grid frame and controller frame).
    struct Signals {
        double theta = 0.0;
        Eigen::Vector2d v_t, v_cf;      ///< terminal and C_f-node voltage (grid frame); v_cf = v_t without C_f
        Eigen::Vector2d i1, i2, i_port; ///< reactor, grid-side (= i1 without L_f2) and terminal current (grid frame)
        Eigen::Vector2d v_t_c, v_cf_c, i1_c, i2_c, i_port_c;   ///< the same in the controller frame
    };
    /// Measured quantities the loops use.
    struct Measured {
        double v_pll_q = 0.0;              ///< q voltage of the PLL (controller frame; GFM with Layout::theta_pll: the PLL's own frame)
        Eigen::Vector2d v_ff{ 0.0, 0.0 };  ///< feed-forward voltage (controller frame)
        Eigen::Vector2d i_loop{ 0.0, 0.0 };///< current-loop feedback (controller frame)
        double P = 0.0, Q = 0.0;           ///< powers of the outer loops (Q = 1.5 (v_q i_d - v_d i_q))
        double V_ac = 0.0;                 ///< voltage of the AC-voltage loop
        double V_dc = 0.0;                 ///< DC voltage of the DC-voltage loop
        double k_mod = 1.0;                ///< modulation scaling (measured / nominal DC voltage)
    };
    using MeasureFn = std::function<Measured(const Signals&)>;
    struct Result {
        Eigen::Vector2d i_port;     ///< terminal current leaving the converter (grid frame)
        Eigen::Vector2d v_conv;     ///< converter voltage after the delay (grid frame)
        double p_conv = 0.0;        ///< converter power 1.5 v_conv . i1 (into the AC side)
        double dw = 0.0;            ///< PLL frequency deviation
        Eigen::Vector2d i_ref{ 0.0, 0.0 };   ///< current references (controller frame)
        Measured meas;
        Signals sig;
    };

    void configure(const Plant& plant, const Layout& layout, const Control& control);
    const Plant& plant() const { return pl_; }
    const Layout& layout() const { return lo_; }
    Control& control() { return ct_; }
    /// Speed of the dq frame (the plant frequency); a machine-side converter in the rotor frame sets it to the
    /// electrical rotor speed before every evaluate and steady.
    void setFrameSpeed(double omega) { pl_.omega = omega; }
    /// Plant::external: the converter current (grid frame) for the next signals / evaluate.
    void setExternalCurrent(const Eigen::Vector2d& i) { i_ext_ = i; }
    const Control& control() const { return ct_; }
    int delayStates() const { return ct_.t_delay != 0.0 ? 2 * ct_.pade_order : 0; }

    /// Raw signals of a state (no derivatives).
    Signals signals(const Eigen::VectorXd& x, const Eigen::Vector2d& v_t) const;
    /// Writes the derivatives of the core's states into F; v_dc scales the delayed modulation. The references
    /// stored in the controllers are left as they were (the loops use their own references internally).
    Result evaluate(const Eigen::VectorXd& x, const Eigen::Vector2d& v_t, double v_dc, Eigen::VectorXd& F,
        const MeasureFn& measure);

    /// Steady state of the passive plant for a terminal voltage and terminal current (grid frame).
    struct Steady {
        Eigen::Vector2d v_t, i_port, i_pre;   ///< i_pre: current into the terminal node from L_f2 (or the reactor)
        Eigen::Vector2d i1, vc, i2, v_cf, vcd, ild, v_conv;
        double p_conv = 0.0;
    };
    Steady steady(const Eigen::Vector2d& v_t, const Eigen::Vector2d& i_port) const;
    /// Passive states, PLL angle, current loop and delay at a steady state with the given measurements
    /// (outer loops are set by initOuter). v_dc scales the modulation of the delay.
    void initialise(const Steady& s, double theta, const Measured& m, double v_dc, Eigen::VectorXd& x) const;
    /// Outer-loop integrators for current references (controller frame) at the steady state.
    void initOuter(const Eigen::Vector2d& i_ref, const Measured& m, Eigen::VectorXd& x) const;
    /// Current references that make the loop hold the steady current (controller frame), i.e. i_loop less
    /// the C_f compensation.
    Eigen::Vector2d referencesFor(const Measured& m) const;

private:
    Plant pl_;
    Layout lo_;
    Control ct_;
    Eigen::MatrixXd Ad_, Bd_, Cd_, Dd_;   // Padé delay
    Eigen::Vector2d i_ext_{ 0.0, 0.0 };
    Eigen::Vector2d feed(const Measured& m, double omega_c) const;
    double nominal() const { return ct_.omega_nom > 0.0 ? ct_.omega_nom : pl_.omega; }
};

}  // namespace gsc

#endif
