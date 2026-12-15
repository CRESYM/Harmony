/**
 * @file MMC_linearisation.cpp
 * @brief MMC equilibrium (seeds, homotopy, continuation), linearisation (A, B, C, D) and admittance.
 */
#include "MMC.h"
#include "Control/Controller/ProportionalIntegral_controller.h"

#include <algorithm>
#include <cmath>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

/**
 * @brief Numerically compute the Jacobian matrices A and B using finite differences.
 * @param x0 Operating point state vector.
 * @param u0 Operating point input vector.
 */
void MMC::computeABCD() {
    if (equilibrium_.size() == 0)
        throw std::runtime_error("[MMC::computeABCD] No equilibrium state available.");
    const Eigen::VectorXd& x0 = equilibrium_;
    const Eigen::Vector3d u0 = (operating_input_.size() >= 3)
        ? Eigen::Vector3d(operating_input_.head(3))
        : makeOperatingInput(
            V_dc, P_dc, controls_.count("dc_voltage") > 0, V_m, theta);

    //// Bind the member function computeStateDerivatives as a lambda

    //// Compute both A = ∂f/∂x and B = ∂f/∂u
    RHSFunc rhs = [this](double t, const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
        return computeStateDerivatives(x, u);
        };

    // Hold anti-windup decisions at the operating point during finite differences.
    AntiWindupLatch aw_latch(*this, equilibrium_, u0);
    auto [A, B] = computeJacobiansScaled(rhs, equilibrium_, u0);   // step per entry: see Differential_equations.h
    A_ = A;
    B_ = B;
    if (!insertion_warned_) {   // the arm references of the operating point (after A and B: no effect on them)
        computeStateDerivatives(equilibrium_, u0);
        warnInsertionIndexOnce(last_vMDelta_d_ref_, last_vMDelta_q_ref_, last_vMSigma_z_ref_,
            "frequency-domain operating point");
    }

    int n = A_.cols();
    C_ = Eigen::MatrixXd::Zero(3,n);

	C_(1, n - 12) = 1; // location of iDelta_d
	C_(2, n - 11) = 1; // location of iDelta_q

    C_(0, n - 10) = 3; // location of iSigma_z

    D_ = Eigen::MatrixXd::Zero(3, 3);
}


void MMC::computeOpenLoopArmRefs(
    double Id, double Iq, double Vdc, double iSigma_z,
    double& vMDelta_d, double& vMDelta_q, double& vMSigma_z) const
{
    const double Leqac = L_arm / 2.0 + L_reactor;
    const double Reqac = R_arm / 2.0 + R_reactor;
    const double w = omega_0;
    const double Vgd = V_m * std::cos(theta);
    const double Vgq = -V_m * std::sin(theta);

    // vMd = Vd + R id + ωL iq, vMq = Vq + R iq − ωL id.
    vMDelta_d = Vgd + Reqac * Id + Leqac * Iq * w;
    vMDelta_q = Vgq + Reqac * Iq - Leqac * Id * w;
    vMSigma_z = Vdc / 2.0 - R_arm * iSigma_z;
}

void MMC::warnUncontrolledOnce()
{
    // Called where the model is used (solveEquilibrium, the DQsym controller step), not in the constructor: the
    // controllers are known only after init_Controller. A DQsym run without a steady-state start never solves the
    // equilibrium, so the time-domain step warns too. Once per device.
    if (uncontrolled_warned_ || controls_.count("occ") || controls_.count("gfm")) return;
    uncontrolled_warned_ = true;
    std::cerr << "[WARN] MMC " << element_symbol << " has no current control (neither occ nor gfm): its AC arm "
              << "voltage is the constant reference V + Z I of the operating point, so the equilibrium does not "
              << "deliver P_nom and Q_nom (the capacitor-voltage ripple and the losses shift it)." << std::endl;
}

void MMC::insertionIndexAt(double vMd, double vMq, double vMz, double& m_peak, double& m_S) const
{
    m_peak = 0.0;
    m_S = 1.0;
    if (!(std::abs(V_dc) > 1.0)) return;
    const double m1 = 2.0 * std::hypot(vMd, vMq) / std::abs(V_dc);
    double k3 = 0.0;
    if (control_options_.third_harmonic != 0.0 && m1 > 0.0) k3 = std::abs(thirdHarmonicModulation(vMd, vMq, V_dc)) / m1;
    m_peak = m1 * thirdHarmonicPeakFactor(k3);
    // the DC modulation as in DQsym: from the zcc reference, else 1 (each arm inserts half of its submodules)
    if (controls_.count("zcc")) m_S = 2.0 * vMz / V_dc;
}

void MMC::warnInsertionIndexOnce(double vMd, double vMq, double vMz, const char* where)
{
    // An arm inserts between none and all of its submodules: n = 0.5 (m_S -+ m) in [0, 1]. The averaged model
    // itself has no such limit, so an operating point beyond it solves, but no converter can hold it. Once per device.
    if (insertion_warned_) return;
    double m_peak = 0.0, m_S = 1.0;
    insertionIndexAt(vMd, vMq, vMz, m_peak, m_S);
    const double lim = std::min(m_S, 2.0 - m_S);
    if (!std::isfinite(m_peak) || !(m_peak > lim)) return;
    insertion_warned_ = true;
    std::cerr << "[WARN] MMC " << element_symbol << ": the " << where << " needs an AC modulation index of "
              << m_peak << " (peak, 2 |v_M| / V_dc) with a DC modulation m_S = " << m_S << "; above min(m_S, 2 - m_S) = "
              << lim << " the arm insertion indices n = (m_S -+ m) / 2 leave [0, 1]: the arms would have to insert more "
              << "than all of their submodules. The averaged model carries it, a converter cannot; DQsym clips n at 0 "
              << "and 1. Raise V_dc or lower the valve-side AC voltage (V_ac, transformer ratio)." << std::endl;
}

void MMC::setUncontrolledArmRefs()
{
    if (controls_.count("occ") || controls_.count("gfm")) return;
    const double Vgd = V_m * std::cos(theta);
    const double Vgq = -V_m * std::sin(theta);
    const double denom = Vgd * Vgd + Vgq * Vgq;
    if (!(denom >= 1e-6)) return;
    // the current of P, Q at the terminal (P = 1.5 (v_d i_d + v_q i_q), Q = 1.5 (v_d i_q - v_q i_d))
    const double Id = (2.0 / 3.0) * (Vgd * P - Vgq * Q) / denom;
    const double Iq = (2.0 / 3.0) * (Vgq * P + Vgd * Q) / denom;
    computeOpenLoopArmRefs(Id, Iq, V_dc, operatingSigmaZ(), ol_vMDelta_d_ref_, ol_vMDelta_q_ref_, ol_vMSigma_z_ref_);
}

void MMC::initializeDelayStates(
    Eigen::VectorXd& x0, double Vdc,
    double vMDelta_d, double vMDelta_q, double vMSigma_z) const
{
    if (!t_delay) {
        return;
    }

    const int nd = 5 * pade_order;
    const int delay_start = number_of_states - 12 - nd;
    if (delay_start < 0 || delay_start + nd > x0.size()) {
        return;
    }

    const double mDelta_d = -2.0 * vMDelta_d / Vdc;
    const double mDelta_q = -2.0 * vMDelta_q / Vdc;
    const double mSigma_d = 0.0;
    const double mSigma_q = 0.0;
    const double mSigma_z = 2.0 * vMSigma_z / Vdc;
    Eigen::VectorXd m(5);
    m << mDelta_d, mDelta_q, mSigma_d, mSigma_q, mSigma_z;

    Eigen::VectorXd xdelay = -Adelay.colPivHouseholderQr().solve(Bdelay * m);
    x0.segment(delay_start, nd) = xdelay;
}

void MMC::seedPlantStateGuess(
    Eigen::VectorXd& x0, double Id, double Iq, double iSigma_z) const
{
    const int p = number_of_states - 12;
    const double Vgd = V_m * std::cos(theta);
    const double Vgq = -V_m * std::sin(theta);

    x0(p + 0) = Id;
    x0(p + 1) = Iq;
    x0(p + 2) = iSigma_z;
    x0(p + 3) = 0.0;
    x0(p + 4) = 0.0;
    // seed of v_CDelta only (the root does not depend on it): 2 V_m / (sqrt(3) V_dc) per volt of grid voltage, with
    // V_m and V_dc of the present operating point. (Formerly m_1 of the constructor, which an OPF did not refresh;
    // after an OPF the iteration therefore takes a different path to the same root, within the solver tolerance.)
    const double seed_m = (V_m > 0 && V_dc > 0) ? (2.0 * V_m) / (std::sqrt(3.0) * V_dc) : 1.0;
    x0(p + 5) = Vgd * seed_m;
    x0(p + 6) = Vgq * seed_m;
    x0(p + 11) = V_dc;
}

/**
 * @brief Solve for the steady-state operating point x using Newton-Raphson.
 */
// Steady state of the measurement filter for a constant model-frame input (u_d, u_q):
// (ωn² − ω_0²) p + 2ζωn Ω p = ωn² u, w = Ω p  (the 50 Hz gain and lag of the abc filter).
Eigen::Vector4d MMC::measurementFilterSteadyState(double ud, double uq) const
{
    const double wn = 2.0 * M_PI * control_options_.measurement_filter_f;
    const double a = wn * wn - omega_0 * omega_0;
    const double b = 2.0 * control_options_.measurement_filter_zeta * wn * omega_0;
    const double det = a * a + b * b;
    const double pd = wn * wn * (a * ud - b * uq) / det;
    const double pq = wn * wn * (b * ud + a * uq) / det;
    Eigen::Vector4d s;
    s << pd, pq, omega_0 * pq, -omega_0 * pd;
    return s;
}

void MMC::seedMeasurementFilters(Eigen::VectorXd& x0, double Id, double Iq) const
{
    if (n_meas_ <= 0) return;
    const int ndelay = t_delay ? 5 * pade_order : 0;
    const int mi = number_of_states - 12 - ndelay - n_meas_;
    x0.segment(mi, 4) = measurementFilterSteadyState(V_m * std::cos(theta), -V_m * std::sin(theta));
    x0.segment(mi + 4, 4) = measurementFilterSteadyState(Id, Iq);
}

void MMC::gfmInternalVoltage(double vMd, double vMq, double Id, double Iq, double& E, double& theta_e) const
{
    double Rv = 0.0, Lv = 0.0;
    const auto it = controls_.find("gfm");
    if (it != controls_.end()) {
        const auto r = it->second->getReference();
        if (r.size() >= 4) { Rv = r[2]; Lv = r[3]; }
    }
    // the same form as the control law: v_M = e - R_v i - w0 L_v (i_q, -i_d)
    const double ed = vMd + Rv * Id + omega_0 * Lv * Iq;
    const double eq = vMq + Rv * Iq - omega_0 * Lv * Id;
    E = std::hypot(ed, eq);
    theta_e = std::atan2(-eq, ed);
}

void MMC::seedSignalFilters(Eigen::VectorXd& x0, double lambda) const
{
    if (controls_.count("gfm")) return;   // GFM keeps its own initialisation
    int k = controls_.count("pll") ? 2 : 0;   // the filters follow the PLL states (see computeStateDerivatives)
    auto put = [&](const char* name, const Eigen::VectorXd& y) {
        auto it = filters.find(name);
        if (it == filters.end()) return;
        Filter fl = it->second;
        fl.base = k;
        if (k + fl.stateCount() > x0.size()) return;
        for (int ch = 0; ch < fl.channels && ch < y.size(); ++ch) fl.init(ch, y(ch), x0);
        k += fl.stateCount();
    };
    put("ac_voltage_dq", Eigen::Vector2d(V_m, 0.0));
    put("active_power", Eigen::VectorXd::Constant(1, P * lambda));
    put("reactive_power", Eigen::VectorXd::Constant(1, Q * lambda));
    put("dc_voltage", Eigen::VectorXd::Constant(1, V_dc));
    put("ac_voltage", Eigen::VectorXd::Constant(1, V_m));
}

void MMC::solveEquilibrium() {
    operating_input_.resize(0);
    const int n = number_of_states;
    const bool has_occ = controls_.count("occ") > 0;
    const bool has_gfm = controls_.count("gfm") > 0;

    Eigen::VectorXd x0 = 0.01 * Eigen::VectorXd::Ones(n);
    const double Vgd = V_m * std::cos(theta);
    const double Vgq = -V_m * std::sin(theta);
    const double denom = Vgd * Vgd + Vgq * Vgq;

    if (denom < 1e-6) {
        throw std::runtime_error("Voltage magnitude too small for dq transformation.");
    }

    const double Id = (2.0 / 3.0) * (Vgd * P - Vgq * Q) / denom;
    const double Iq = (2.0 / 3.0) * (Vgq * P + Vgd * Q) / denom;
    const double iSigma_z = (std::abs(V_dc) > 1e-3) ? P_dc / (3.0 * V_dc) : 0.0;

    if (controls_.count("pll") && n >= 2) {
        x0(1) = theta;
    }

    seedPlantStateGuess(x0, Id, Iq, iSigma_z);
    seedMeasurementFilters(x0, Id, Iq);
    seedSignalFilters(x0, 1.0);

    // GFM: do not seed arm capacitor voltages to the open-loop phasor map.
    // That seed makes scheduled Id look like an equilibrium and hides the
    // capacitor–modulation voltage drop that MATLAB's ODE settles through.
    if (has_gfm) {
        const int p = number_of_states - 12;
        x0(p + 5) = 0.0;  // vCDelta_d
        x0(p + 6) = 0.0;  // vCDelta_q
        x0(p + 7) = 0.0;  // vCDelta_Zd
        x0(p + 8) = 0.0;  // vCDelta_Zq
        x0(p + 9) = 0.0;  // vCSigma_d
        x0(p + 10) = 0.0; // vCSigma_q
        x0(p + 11) = V_dc; // vCSigma_z
    }

    const Eigen::Vector3d u = makeOperatingInput(
        V_dc, P_dc, controls_.count("dc_voltage") > 0, V_m, theta);
    if (controls_.count("dc_voltage")) {
        // At equilibrium e=0 so i_d^{Δ*} = −ξ ⇒ ξ = −Id.
        x0(vdc_index) = -Id;
    }

    double vMDelta_d = 0.0;
    double vMDelta_q = 0.0;
    double vMSigma_z = V_dc / 2.0;
    computeOpenLoopArmRefs(Id, Iq, V_dc, iSigma_z, vMDelta_d, vMDelta_q, vMSigma_z);
    ol_vMDelta_d_ref_ = vMDelta_d;
    ol_vMDelta_q_ref_ = vMDelta_q;
    ol_vMSigma_z_ref_ = vMSigma_z;
    if (has_gfm) {
        double th_e = 0.0;
        gfmInternalVoltage(vMDelta_d, vMDelta_q, Id, Iq, gfm_E_ref_, th_e);
        if (gfm_index_ >= 0) {
            x0(gfm_index_) = th_e;
            x0(gfm_index_ + 1) = P;
            x0(gfm_index_ + 2) = gfm_E_ref_;   // E is the unknown of the equilibrium solve
        }
    }
    initializeDelayStates(x0, V_dc, vMDelta_d, vMDelta_q, vMSigma_z);
    equilibrium_guess_ = x0;

    RHSFunc rhs = [this](double t, const Eigen::VectorXd& x, const Eigen::VectorXd& u_in) {
        return computeStateDerivatives(x, u_in);
    };

    // Typical state sizes for the solver's scaling: 1 (volts, amperes, integrators) except for the Pade delay
    // states, which are small by construction (x_k ~ t_delay^k m / c_k for a modulation index m of order 1). Their
    // typical size is 1 / max_i |A_delay(i, k)| (t_delay^2 / 12 and t_delay / 6 for the second order). With the
    // floor 1 instead, every plant equation got the scale |C_delay| x 1 ~ 12 / t_delay, and KINSOL's residual
    // test was loosened by about that factor (C5, 10 us: 48 kW power imbalance left in the equilibrium).
    Eigen::VectorXd x_typ = Eigen::VectorXd::Ones(n);
    if (t_delay && Adelay.rows() == 5 * pade_order) {
        const int nd = 5 * pade_order;
        const int ds = n - 12 - nd;
        for (int k = 0; k < nd && ds >= 0; ++k) {
            const double a = Adelay.col(k).cwiseAbs().maxCoeff();
            if (std::isfinite(a) && a > 1.0) x_typ(ds + k) = 1.0 / a;
        }
    }
    auto solveEq = [&](const Eigen::VectorXd& xs, const Eigen::VectorXd& us) -> Eigen::VectorXd {
        return findEquilibriumRobust(rhs, xs, us, nullptr, x_typ);
    };

    // An MMC without current control: its AC arm-voltage reference is the constant V + Z I of the operating point
    // (the same model in the equilibrium, the linearisation and DQsym); nothing makes it deliver P_nom and Q_nom.
    warnUncontrolledOnce();
    // Loop references are the controllers' own (JSON "ref"): the equilibrium is solved for them. P_nom, Q_nom, V_ac,
    // V_dc and P_dc seed the solve; a reference that differs from them is reported (update_operating_point, called
    // after the OPF, sets both).
    // Tolerance 0.1 % of the quantity's scale (the converter's power for P and Q): operating points measured in a
    // reference simulation differ from rounded references by far less and are not reported.
    if (!reference_warned_) {
        const double S_scale = std::max({ 1.0, std::abs(P), std::abs(Q), std::abs(P_dc) });
        auto refDiffers = [&](const char* name, double expected, const char* what, double scale) {
            const auto it = controls_.find(name);
            if (it == controls_.end()) return;
            const std::vector<double> r = it->second->getReference();
            if (r.empty() || !(std::abs(r[0] - expected) > 1e-3 * std::max({ 1e-9, scale, std::abs(expected) }))) return;
            reference_warned_ = true;
            std::cerr << "[WARN] MMC " << element_symbol << ": the " << name << " reference " << r[0] << " differs from the "
                      << "operating point (" << what << " = " << expected << "); the equilibrium is solved with the reference."
                      << std::endl;
        };
        if (controls_.count("dc_voltage")) refDiffers("dc_voltage", V_dc, "V_dc", std::abs(V_dc));
        else refDiffers("active_power", P + (control_options_.dc_droop > 0.0
            ? control_options_.dc_droop * (dcDroopRef() - V_dc) : 0.0), "P_nom", S_scale);
        if (controls_.count("reactive_power")) refDiffers("reactive_power", Q, "Q_nom", S_scale);
        else refDiffers("ac_voltage", V_m, "V_ac", std::abs(V_m));
        if (!controls_.count("energy")) refDiffers("zcc", iSigma_z, "P_dc / (3 V_dc)",
            S_scale / (3.0 * std::max(std::abs(V_dc), 1.0)));
    }

    auto refreshOpenLoopRefs = [&](double Id_l, double Iq_l, double iSigma_z_l) {
        computeOpenLoopArmRefs(Id_l, Iq_l, V_dc, iSigma_z_l,
            vMDelta_d, vMDelta_q, vMSigma_z);
        ol_vMDelta_d_ref_ = vMDelta_d;
        ol_vMDelta_q_ref_ = vMDelta_q;
        ol_vMSigma_z_ref_ = vMSigma_z;
        if (has_gfm) {
            double th_e = 0.0;
            gfmInternalVoltage(vMDelta_d, vMDelta_q, Id_l, Iq_l, gfm_E_ref_, th_e);
            if (gfm_index_ >= 0) {
                x0(gfm_index_) = th_e;
                x0(gfm_index_ + 1) = P;
                x0(gfm_index_ + 2) = gfm_E_ref_;
            }
        }
        initializeDelayStates(x0, V_dc, vMDelta_d, vMDelta_q, vMSigma_z);
    };

    // Power homotopy: solves at 20, 40 ... 100 % of P, Q, P_dc. Returns the last converged state and sets
    // reached_full when the 100 % step converged; a state of a lower step is a starting guess only, never the
    // equilibrium.
    auto homotopySolve = [&](bool open_loop, bool& reached_full) -> Eigen::VectorXd {
        const bool saved_ol = open_loop_modulation_;
        reached_full = false;
        double lambda_reached = 0.0;
        open_loop_modulation_ = open_loop;

        const double saved_P = P;
        const double saved_Q = Q;
        const double saved_Pdc = P_dc;

        bool solved = false;
        Eigen::VectorXd x_work = x0;
        for (double lambda : {0.2, 0.4, 0.6, 0.8, 1.0}) {
            x0 = x_work;
            P = saved_P * lambda;
            Q = saved_Q * lambda;
            P_dc = saved_Pdc * lambda;

            seedPlantStateGuess(x0, Id * lambda, Iq * lambda, iSigma_z * lambda);
            seedMeasurementFilters(x0, Id * lambda, Iq * lambda);
            seedSignalFilters(x0, lambda);
            if (has_gfm && !open_loop) {
                const int p = number_of_states - 12;
                x0(p + 5) = 0.0;
                x0(p + 6) = 0.0;
                x0(p + 7) = 0.0;
                x0(p + 8) = 0.0;
                x0(p + 9) = 0.0;
                x0(p + 10) = 0.0;
                x0(p + 11) = V_dc;
            }
            refreshOpenLoopRefs(Id * lambda, Iq * lambda, iSigma_z * lambda);
            equilibrium_guess_ = x0;

            try {
                x_work = solveEq(x0, u);
                solved = true;
                lambda_reached = lambda;
                if (lambda >= 1.0) reached_full = true;
            }
            catch (const std::exception&) {
                if (lambda >= 1.0) {
                    break;
                }
            }
        }
        if (solved && !reached_full)
            std::cerr << "[MMC::solveEquilibrium] " << element_symbol << ": power homotopy converged up to "
                      << 100.0 * lambda_reached << " % of the operating point only" << std::endl;

        P = saved_P;
        Q = saved_Q;
        P_dc = saved_Pdc;
        open_loop_modulation_ = saved_ol;

        if (!solved) {
            throw std::runtime_error(
                "[MMC::solveEquilibrium] Open-loop homotopy failed to converge.");
        }
        return x_work;
    };

    // The closed-loop equations are the model in every case. Without occ and gfm they hold the open-loop AC
    // arm-voltage reference (computeStateDerivatives), but unlike the open-loop path (a homotopy start only) they keep
    // the PLL, filters, energy, zcc and ccc and the DC insertion of the model (m_Sigma,z = 1 without zcc), so the
    // linearisation and DQsym see the same equations as the solve.
    open_loop_modulation_ = false;
    struct VdcEqGuard {
        bool& flag;
        explicit VdcEqGuard(bool& f, bool on) : flag(f) { flag = on; }
        ~VdcEqGuard() { flag = false; }
    };
    VdcEqGuard vdc_eq_guard(vdc_eq_idc_residual_, controls_.count("dc_voltage") > 0);
    VdcEqGuard aw_eq_guard(aw_equilibrium_, true);   // outer integrators active while solving
    if (has_gfm) {
        // GFM Watt-based droop gains are ~1e-8; use power-normalized residuals for
        // the nonlinear solve, and never accept open-loop modulation as the answer
        // (that path ignores E∠θ and forces scheduled Id = 2P/3V).
        gfm_scale_eq_residual_ = true; gfm_solve_E_ = true;
        open_loop_modulation_ = false;
        try {
            try {
                equilibrium_ = solveEq(x0, u);
            }
            catch (const std::exception&) {
                // Ramp power with GFM closed-loop (not algebraic open-loop feedforward); the result (also of a
                // lower power step) is the starting point of the full-power solve below, which must converge.
                bool reached_full = false;
                equilibrium_ = homotopySolve(false, reached_full);
                x0 = equilibrium_;
                if (gfm_index_ >= 0) x0(gfm_index_ + 1) = P;   // the third slot keeps E from the ramp
                equilibrium_ = solveEq(x0, u);
            }
            if (gfm_index_ >= 0) {   // store E, and put Q_f = Q back as the state
                gfm_E_ref_ = equilibrium_(gfm_index_ + 2);
                equilibrium_(gfm_index_ + 2) = Q;
                if (control_options_.hasIslandLoop()) {
                    // Island AC-voltage loop at rest: the meter at the measured magnitude (its
                    // reference), the integral part where E = (V_dc,base / 2) (ff V_dc / V_dc,base + I) is E_op
                    Eigen::VectorXd xe = equilibrium_;
                    xe(gfm_index_ + 2) = gfm_E_ref_;
                    (void)computeStateDerivatives(xe, u);
                    isl_E_op_ = gfm_E_ref_;
                    isl_vm_ref_ = isl_vmag_last_;
                    equilibrium_(gfm_index_ + 1) = isl_vm_ref_;
                    equilibrium_(gfm_index_ + 2) = gfm_E_ref_ / (0.5 * control_options_.isl_vdc_base)
                        - control_options_.isl_ff * V_dc / control_options_.isl_vdc_base;
                }
            }
            gfm_scale_eq_residual_ = false; gfm_solve_E_ = false;
            open_loop_modulation_ = false;
            return;
        }
        catch (const std::exception& ex) {
            gfm_scale_eq_residual_ = false; gfm_solve_E_ = false;
            open_loop_modulation_ = false;
            throw std::runtime_error(
                std::string("[MMC::solveEquilibrium] GFM closed-loop equilibrium failed: ")
                + ex.what());
        }
    }
    const Eigen::Matrix<double, 6, 1> target = (Eigen::Matrix<double, 6, 1>() << V_m, theta, P, Q, V_dc, P_dc).finished();
    // the stored equilibrium is the one of eq_op_ only while nobody replaced it (setEquilibriumState: a DQsym state)
    const bool havePrevious = eq_op_valid_ && equilibrium_.size() == n && equilibrium_.allFinite()
        && eq_state_solved_.size() == n && (equilibrium_ - eq_state_solved_).cwiseAbs().maxCoeff() == 0.0;
    // The stored equilibrium is still an equilibrium of the current equations (the same operating point and
    // references): keep it, without a new solve (which would only reproduce it). Tested on the residual itself,
    // relative to the residual at the seeds.
    if (havePrevious && (target - eq_op_).cwiseAbs().maxCoeff() <= 1e-12 * std::max(1.0, target.cwiseAbs().maxCoeff())) {
        const double rEq = computeStateDerivatives(equilibrium_, u).cwiseAbs().maxCoeff();
        const double rSeed = computeStateDerivatives(x0, u).cwiseAbs().maxCoeff();
        if (std::isfinite(rEq) && rEq <= 1e-9 * rSeed) {
            open_loop_modulation_ = false;
            return;
        }
    }
    // Continuation from the stored equilibrium (fallback when the solve from the seeds fails): the operating point
    // is moved from that equilibrium's point to the new one in steps, each solved from the one before. Only a
    // fallback: from a different start the closed-loop equations can converge to a different equilibrium.
    auto continueFromPrevious = [&]() -> bool {
        if (!havePrevious) return false;
        const Eigen::Matrix<double, 6, 1> from = eq_op_;
        Eigen::VectorXd xc = equilibrium_;
        bool ok = true;
        for (const double s : { 0.25, 0.5, 0.75, 1.0 }) {
            const Eigen::Matrix<double, 6, 1> op = from + s * (target - from);
            update_operating_point(op(0), op(1), op(2), op(3), op(4), op(5));
            const Eigen::Vector3d us = makeOperatingInput(op(4), op(5), controls_.count("dc_voltage") > 0, op(0), op(1));
            try { xc = solveEq(xc, us); }
            catch (const std::exception&) { ok = false; break; }
        }
        update_operating_point(target(0), target(1), target(2), target(3), target(4), target(5));
        if (!ok) return false;
        equilibrium_ = xc;
        eq_op_ = target;
        eq_state_solved_ = equilibrium_;
        return true;
    };
    try {
        equilibrium_ = solveEq(x0, u);
        eq_op_ = (Eigen::Matrix<double, 6, 1>() << V_m, theta, P, Q, V_dc, P_dc).finished();
        eq_op_valid_ = true;
        eq_state_solved_ = equilibrium_;
        open_loop_modulation_ = false;
        return;
    }
    catch (const std::exception&) {
        if (continueFromPrevious()) {
            open_loop_modulation_ = false;
            return;
        }
        // Continuation in the output-current-controller gain: the equilibrium does not depend on Kp (the error is
        // zero at rest, the state is the integral part), but a large Kp makes the Newton solve from the seeds
        // fail. Solve at Kp/16 and Kp/4 first; the last step solves the equations with the real Kp.
        if (has_occ) {
            if (auto* occ_pi = dynamic_cast<ProportionalIntegralController*>(controls_["occ"].get())) {
                const std::vector<double> saved = occ_pi->getParameters();
                Eigen::VectorXd xc = x0;
                bool ok = true;
                for (const double s : { 1.0 / 16.0, 0.25, 1.0 }) {
                    std::vector<double> p = saved;
                    p[0] = saved[0] * s;
                    occ_pi->setParameters(p);
                    try { xc = solveEq(xc, u); }
                    catch (const std::exception&) { ok = false; break; }
                }
                occ_pi->setParameters(saved);
                if (ok) {
                    equilibrium_ = xc;
                    eq_op_ = target;
                    eq_op_valid_ = true;
                    eq_state_solved_ = equilibrium_;
                    open_loop_modulation_ = false;
                    return;
                }
            }
        }
        // A configuration without an equilibrium: zcc without the energy loop fixes the DC current (P_dc) and the
        // AC current loop fixes P (active_power loop without the DC droop, or a fixed occ d reference); nothing is
        // left to supply the converter losses, so the arm energy drifts. Reported as such when the solve fails.
        const bool lossesUncovered = has_occ && controls_.count("zcc") && !controls_.count("energy")
            && !controls_.count("dc_voltage") && !(controls_.count("active_power") && control_options_.dc_droop > 0.0)
            && !directDcDroop();
        auto throwLossesUncovered = [&]() {
            open_loop_modulation_ = false;
            throw std::runtime_error(std::string("[MMC::solveEquilibrium] ") + element_symbol
                + ": no equilibrium: the zcc loop without the energy loop fixes the DC current and the AC current "
                "loop fixes the active power (" + (controls_.count("active_power") ? "active_power loop" : "fixed occ d reference")
                + "), so nothing is left to cover the converter losses and the arm energy drifts. Add the 'energy' "
                "loop, or free one of the two references (e.g. dc_voltage control instead of active_power, or "
                "control_options.dc_droop_W_per_V).");
        };
        // Closed-loop failed: ramp power with algebraic modulation feedforward.
        bool reached_full = false;
        try {
            equilibrium_ = homotopySolve(true, reached_full);
        }
        catch (const std::exception&) {
            if (lossesUncovered) throwLossesUncovered();
            open_loop_modulation_ = false;
            throw std::runtime_error(
                "[MMC::solveEquilibrium] All solver strategies failed (open-loop homotopy included).");
        }

        {
            // The open-loop state (of the full or of a lower power step) is the starting point of the closed-loop
            // solve. A failed solve throws: the open-loop state is not an equilibrium of the closed-loop equations,
            // and computeABCD must not linearise them there. (Also without current control: the open-loop path
            // pins the controller states and has another DC insertion, so its state is a start only.)
            open_loop_modulation_ = false;
            x0 = equilibrium_;
            try {
                equilibrium_ = solveEq(x0, u);
            }
            catch (const std::exception& ex) {
                if (lossesUncovered) throwLossesUncovered();
                throw std::runtime_error(std::string("[MMC::solveEquilibrium] ") + element_symbol
                    + ": no closed-loop equilibrium at the operating point (the open-loop power homotopy reached "
                    + (reached_full ? "full power" : "only part of the power") + "; closed-loop solve: " + ex.what()
                    + "). Operating point: |V| = " + std::to_string(V_m) + " V, angle " + std::to_string(theta)
                    + " rad, P = " + std::to_string(P) + " W, Q = " + std::to_string(Q) + " var, V_dc = " + std::to_string(V_dc)
                    + " V, P_dc = " + std::to_string(P_dc) + " W; check it against the converter rating and limits.");
            }
        }
        eq_op_ = (Eigen::Matrix<double, 6, 1>() << V_m, theta, P, Q, V_dc, P_dc).finished();
        eq_op_valid_ = true;
        eq_state_solved_ = equilibrium_;
        open_loop_modulation_ = false;
    }
}

/**
 * @brief Compute the numerical admittance (Y) parameters for the MMC.
 * @param omega Angular frequency (rad/s).
 * @return Eigen::MatrixXcd Admittance matrix.
 */
std::vector<std::vector<complex<double>>> MMC::compute_y_parameters(double frequency) {
    // s: Laplace variable (jω)
	double omega_num = 2.0 * M_PI * frequency;
	std::complex<double> s_num = std::complex<double>(0, omega_num);
    const int n = A_.rows();
    if (n == 0) {
        std::vector<std::vector<complex<double>>> Y_zero(Y_matrix.nrows(),
            std::vector<complex<double>>(Y_matrix.ncols(), {0.0, 0.0}));
        return Y_zero;
    }
    // C (sI - A)^-1 B + D via modal form / LU solve (no explicit inverse).
    const Eigen::MatrixXcd Y = ss_response_.evaluate(A_, B_, C_, D_, s_num);

    // Port currents: AC iΔ exits the converter (generator); DC 3·iΣz enters
    // (load). Do not negate AC diagonals here. u0 is always Vdc (true Y).

    std::vector<std::vector<complex<double>>> Y_val_exact(Y_matrix.nrows());
    for (int i = 0; i < Y_matrix.nrows(); ++i) {
        Y_val_exact[i].resize(Y_matrix.ncols());
        for (int j = 0; j < Y_matrix.ncols(); ++j) {
            Y_val_exact[i][j] = std::complex<double>(Y(i, j).real(), Y(i, j).imag());
        }
	}

    return Y_val_exact;
}
