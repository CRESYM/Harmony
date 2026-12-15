/**
 * @file MMC_dynamics.cpp
 * @brief MMC state equations: controllers, current limits and the arm-averaged plant.
 */
#include "MMC.h"
#include "Control/Controller/ProportionalIntegral_controller.h"

#include <algorithm>
#include <cmath>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

/**
 * @brief One outer loop (P or Q) with the PSCAD PI_AntiWindUp output limit: limit @p lim (0 = none), back-calculation
 * gain @p k_aw when control_options.outer_aw_kaw is set; writes the integrator derivative into @p dx.
 * @return The (limited) controller output.
 */
double MMC::outerLoopStep(const std::string& name, double xi, double meas, double lim, double k_aw, double& dx)
{
    Controller* c = controls_.at(name).get();
    auto* pi = dynamic_cast<ProportionalIntegralController*>(c);
    if (!pi) {   // a P controller: the output limit only
        const Eigen::VectorXd sv = c->define_equations(xi, meas, 0);
        dx = sv(0);
        return lim > 0.0 && control_options_.outerBackCalc() ? std::clamp(sv(1), -lim, lim) : sv(1);
    }
    ProportionalIntegralController::Saturation sat;
    if (control_options_.outerBackCalc() && lim > 0.0) {
        sat.limit = lim;
        sat.windup = ProportionalIntegralController::Saturation::Windup::BackCalculation;
        sat.k_aw = k_aw;
        sat.hold_integral = true;
    }
    pi->setSaturation(sat);
    const auto st = pi->step(0, xi, meas, 0.0, !aw_equilibrium_);
    dx = st.dx;
    return st.y;
}

/**
 * @brief Compute the state derivatives for the MMC system.
 * @param x State vector.
 * @param u Input vector.
 * @return MatrixXd State derivatives vector.
 *
 * @details
 * The state vector ordering is described at the top of this file.
 * Controller, filter, PLL, and delay states are prepended to the main MMC states.
 */
MatrixXd MMC::computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
    // --- Precompute constants for MMC model ---
    const double Leqac = L_arm / 2.0 + L_reactor;
    const double Reqac = R_arm / 2.0 + R_reactor;
    Eigen::VectorXd F = Eigen::VectorXd::Zero(number_of_states);

    // Extract state variables from the end of the state vector (grid dq frame).
    int i = number_of_states - 12;
    const double iDelta_d_g = x(i), iDelta_q_g = x(i + 1), iSigma_z = x(i + 2);
    const double iSigma_d_g = x(i + 3), iSigma_q_g = x(i + 4);
    double vCDelta_d = x(i + 5), vCDelta_q = x(i + 6), vCDelta_Zd = x(i + 7), vCDelta_Zq = x(i + 8);
    double vCSigma_d = x(i + 9), vCSigma_q = x(i + 10), vCSigma_z = x(i + 11);

    // Port voltages/currents stay in the grid frame for the plant; controllers may
    // use PLL-rotated copies.
    double Vdc = u(0);
    const double Vgd_g = u(1);
    const double Vgq_g = u(2);
    double Vgd = Vgd_g;
    double Vgq = Vgq_g;
    double iDelta_d = iDelta_d_g, iDelta_q = iDelta_q_g;
    double iSigma_d = iSigma_d_g, iSigma_q = iSigma_q_g;
    double Pac = 1.5 * (Vgd_g * iDelta_d_g + Vgq_g * iDelta_q_g);
    // Q = 1.5(Vd iq − Vq id); with Vq≈0, Vd>0: +Q ⇒ +iq.
    double Qac = 1.5 * (Vgd_g * iDelta_q_g - Vgq_g * iDelta_d_g);
    double Vac_mag = std::sqrt(Vgd_g * Vgd_g + Vgq_g * Vgq_g);

    // Extract control reference voltages (user must assign these before this call)
    double vMDelta_d_ref = 0, vMDelta_q_ref = 0, vMDelta_Zd_ref = 0, vMDelta_Zq_ref = 0;
    double vMSigma_d_ref = 0, vMSigma_q_ref = 0, vMSigma_z_ref = Vdc / 2;

    // Preallocate and reuse Eigen vectors
    Eigen::VectorXd state_variables;
    Eigen::Vector2d x1, u1, c1;

    // Precompute transformation matrices only if PLL is present.
    // Neptune (56): ω_C = Δω + ω_0 for OCC/CCC decoupling. Plant DEs stay at ω_0.
    Eigen::Matrix2d T_theta = Eigen::Matrix2d::Identity();
    Eigen::Matrix2d I_theta = Eigen::Matrix2d::Identity();
    Eigen::Matrix2d T_2theta = Eigen::Matrix2d::Identity();
    Eigen::Matrix2d I_2theta = Eigen::Matrix2d::Identity();
    double omega_c = omega_0;

    i = 0;
    const int plant_base = number_of_states - 12;
    const int ndelay = t_delay ? 5 * pade_order : 0;
    const int delay_start = plant_base - ndelay;

    if (open_loop_modulation_) {
        if (equilibrium_guess_.size() != number_of_states) {
            throw std::runtime_error("Open-loop equilibrium requires a pinned state guess.");
        }

        for (int k = 0; k < delay_start; ++k) {
            F(k) = x(k) - equilibrium_guess_(k);
        }

        const double theta_c = theta;
        const double cos_theta = std::cos(theta_c);
        const double sin_theta = std::sin(theta_c);
        T_theta << cos_theta, -sin_theta, sin_theta, cos_theta;
        I_theta << cos_theta, sin_theta, -sin_theta, cos_theta;
        const double cos_2theta = std::cos(-2 * theta_c);
        const double sin_2theta = std::sin(-2 * theta_c);
        T_2theta << cos_2theta, -sin_2theta, sin_2theta, cos_2theta;
        I_2theta << cos_2theta, sin_2theta, -sin_2theta, cos_2theta;

        Eigen::Vector2d Vg = T_theta * Eigen::Vector2d(u[1], u[2]);
        Vgd = Vg(0);
        Vgq = Vg(1);

        Eigen::Vector2d i_delta_vec = T_theta * Eigen::Vector2d(iDelta_d, iDelta_q);
        Eigen::Vector2d i_sigma_vec = T_2theta * Eigen::Vector2d(iSigma_d, iSigma_q);
        iDelta_d = i_delta_vec(0);
        iDelta_q = i_delta_vec(1);
        iSigma_d = i_sigma_vec(0);
        iSigma_q = i_sigma_vec(1);

        vMDelta_d_ref = ol_vMDelta_d_ref_;
        vMDelta_q_ref = ol_vMDelta_q_ref_;
        vMSigma_z_ref = ol_vMSigma_z_ref_;

        last_vMDelta_d_ref_ = vMDelta_d_ref;
        last_vMDelta_q_ref_ = vMDelta_q_ref;
        last_vMSigma_d_ref_ = vMSigma_d_ref;
        last_vMSigma_q_ref_ = vMSigma_q_ref;
        last_vMSigma_z_ref_ = vMSigma_z_ref;

        if (std::abs(Vdc) < 1e-9)   // clear message instead of NaN
            throw std::runtime_error("MMC '" + element_symbol + "' without controllers sees 0 V on its DC terminal "
                "(its modulation indices are normalised by the DC voltage). In DQsym the DC grid needs a dc_source "
                "or a DC-voltage-controlled MMC (controller_params).");
        thirdHarmonicReference(vMDelta_d_ref, vMDelta_q_ref, vMDelta_Zd_ref, vMDelta_Zq_ref);   // off by default
        Eigen::VectorXd m_input(7);
        m_input << -2 * vMDelta_d_ref / Vdc, -2 * vMDelta_q_ref / Vdc, -2 * vMDelta_Zd_ref / Vdc, -2 * vMDelta_Zq_ref / Vdc,
            2 * vMSigma_d_ref / Vdc, 2 * vMSigma_q_ref / Vdc, 2 * vMSigma_z_ref / Vdc;

        double mDelta_d = m_input(0);
        double mDelta_q = m_input(1);
        double mDelta_Zd = m_input(2);
        double mDelta_Zq = m_input(3);
        double mSigma_d = m_input(4);
        double mSigma_q = m_input(5);
        double mSigma_z = m_input(6);

        i = delay_start;
        if (t_delay) {
            Eigen::VectorXd m(5);
            m << mDelta_d, mDelta_q, mSigma_d, mSigma_q, mSigma_z;
            Eigen::VectorXd xdelay = x.segment(i, ndelay);
            F.segment(i, ndelay) = Adelay * xdelay + Bdelay * m;
            Eigen::VectorXd mdelay = Cdelay * xdelay + Ddelay * m;
            i += ndelay;
            mDelta_d = mdelay(0);
            mDelta_q = mdelay(1);
            mSigma_d = mdelay(2);
            mSigma_q = mdelay(3);
            mSigma_z = mdelay(4);
            // the third harmonic follows the delayed fundamental (see the closed-loop path)
            if (control_options_.third_harmonic != 0.0) {
                mDelta_Zd = 0.0; mDelta_Zq = 0.0;
                thirdHarmonicReference(mDelta_d, mDelta_q, mDelta_Zd, mDelta_Zq);
            }
            last_m_delayed_ << mDelta_d, mDelta_q, mDelta_Zd, mDelta_Zq, mSigma_d, mSigma_q, mSigma_z;
            last_m_delayed_valid_ = true;
        }
        else last_m_delayed_valid_ = false;

        // the arm loop sees the DC terminal voltage u(0), as in the closed-loop path (not a filtered measurement)
        armStateDerivatives({ mDelta_d, mDelta_q, mDelta_Zd, mDelta_Zq, mSigma_d, mSigma_q, mSigma_z },
            Vgd, Vgq, iDelta_d, iDelta_q, iSigma_z, iSigma_d, iSigma_q,
            vCDelta_d, vCDelta_q, vCDelta_Zd, vCDelta_Zq, vCSigma_d, vCSigma_q, vCSigma_z,
            u(0), omega_0, Reqac, Leqac, F, i);

        for (int j = 0; j < F.size(); ++j) {
            if (std::isnan(F(j)) || std::isinf(F(j))) {
                throw std::runtime_error("MMC '" + element_symbol + "': state derivative contains NaN or Inf (state " + std::to_string(j) + " of " + std::to_string(F.size()) + ", Vdc = " + std::to_string(u(0)) + " V, Vg = " + std::to_string(u(1)) + ", " + std::to_string(u(2)) + " V, |x| = " + std::to_string(x.norm()) + ").");
            }
        }
        return F;
    }

    // control_options.measurement_filter_f: second-order low-pass on the measured AC voltage and
    // current as PSCAD applies it to the abc signals, written in the rotating frame (D(y) = dy/dt + Ωy,
    // Ωy = ω_0 (y_q, -y_d)); 4 states per signal, just before the delay states. The plant keeps the
    // unfiltered quantities; PLL, feed-forward, P, Q, |V| and the current feedback use the filtered ones.
    double Vmd = Vgd_g, Vmq = Vgq_g, Imd = iDelta_d_g, Imq = iDelta_q_g;
    if (n_meas_ > 0 && !controls_.count("gfm")) {
        const int mi = delay_start - n_meas_;
        const double wn = 2.0 * M_PI * control_options_.measurement_filter_f;
        const double zf = control_options_.measurement_filter_zeta;
        auto filt = [&](int k, double ud, double uq, double& yd, double& yq) {
            const double pd = x(k), pq = x(k + 1), wd = x(k + 2), wq = x(k + 3);
            F(k) = wd - omega_0 * pq;
            F(k + 1) = wq + omega_0 * pd;
            F(k + 2) = wn * wn * (ud - pd) - 2.0 * zf * wn * wd - omega_0 * wq;
            F(k + 3) = wn * wn * (uq - pq) - 2.0 * zf * wn * wq + omega_0 * wd;
            yd = pd; yq = pq;
        };
        filt(mi, Vgd_g, Vgq_g, Vmd, Vmq);
        filt(mi + 4, iDelta_d_g, iDelta_q_g, Imd, Imq);
        Pac = 1.5 * (Vmd * Imd + Vmq * Imq);
        Qac = 1.5 * (Vmd * Imq - Vmq * Imd);
        Vac_mag = std::sqrt(Vmd * Vmd + Vmq * Vmq);
        Vgd = Vmd;
        Vgq = Vmq;
    }

    pi_rows_.clear();   // rows of the PI integrators, for controller_reset
    if (controls_.count("pll")) {
        double theta_c = x(i + 1);
        // Before the PLL release time of a DQsym cold start the angle is the measured voltage
        // angle of this step (PSCAD tvekta with TREL: theta = phi, then the controls of the same step use it).
        // The PSCAD PLL (tvekta) takes the valve-side voltage after the second-order measurement
        // filter (TVEKA1_EXE(V1a, V1b, V1c, ...)), so the angle is that of the filtered measurement.
        if (dqsym_pll_release_ > 0.0 && dqsym_initialized_ && dqsym_elapsed_ < dqsym_pll_release_
            && std::hypot(Vmd, Vmq) > 1e-9)
            theta_c = std::atan2(-Vmq, Vmd);
        const double cos_theta = std::cos(theta_c);
        const double sin_theta = std::sin(theta_c);
        T_theta << cos_theta, -sin_theta, sin_theta, cos_theta;
        I_theta << cos_theta, sin_theta, -sin_theta, cos_theta;

        const double cos_2theta = std::cos(-2 * theta_c);
        const double sin_2theta = std::sin(-2 * theta_c);
        T_2theta << cos_2theta, -sin_2theta, sin_2theta, cos_2theta;
        I_2theta << cos_2theta, sin_2theta, -sin_2theta, cos_2theta;

        Eigen::Vector2d Vg = T_theta * Eigen::Vector2d(Vmd, Vmq);   // measured (filtered) voltage
        Vgd = Vg(0);
        Vgq = Vg(1);

        // vq = −V sin and T = [[cos, −sin], [sin, cos]]. A frame that is ahead
        // makes vq positive, so the PI measurement is +vq.
        // Frequency limit pll_dw_max (per unit of omega_0, the tvekta limits).
        const auto pll = PhaseLockedLoop(controls_["pll"].get(), control_options_.pll_dw_max * omega_0).step(x(i), Vgq);
        pll_row_ = i;
        pll_meas_d_ = Vmd;
        pll_meas_q_ = Vmq;

        F(i) = pll.dxi;
        F(i + 1) = pll.dw;   // dθ/dt = Δω (rad/s)
        omega_c = omega_0 + pll.dw;
        i += 2;
    }

    const bool has_gfm = controls_.count("gfm") > 0;
    double gfm_vMDelta_d = 0.0;
    double gfm_vMDelta_q = 0.0;
    if (has_gfm) {
        if (gfm_index_ < 0) {
            throw std::runtime_error("GFM enabled but gfm_index_ is unset.");
        }
        // GFM forms E∠θ in the grid dq frame (unlike PLL, no measurement-frame rotation).
        const double theta_gfm = x(gfm_index_);
        const double Pac_f = x(gfm_index_ + 1);
        const double Qac_f = x(gfm_index_ + 2);

        Pac = 1.5 * (Vgd_g * iDelta_d_g + Vgq_g * iDelta_q_g);
        Qac = 1.5 * (Vgd_g * iDelta_q_g - Vgq_g * iDelta_d_g);

        const auto* gfm = controls_.at("gfm").get();
        const double Kdroop_P = gfm->getParameters()[0];
        const double Kdroop_Q = gfm->getParameters()[1];
        const auto gfm_refs = gfm->getReference();
        const double Tf_P = std::max(gfm_refs[0], 1e-6);
        const double Tf_Q = std::max(gfm_refs[1], 1e-6);
        const double Rvirt = gfm_refs[2];
        const double Lvirt = gfm_refs[3];
        const double Pac_ref = P;
        const double Qac_ref = Q;
        // During the equilibrium solve the third GFM unknown is the internal voltage E, with the
        // condition Q = Q_ref, so the operating point delivers P_nom and Q_nom. (E cannot be taken from the open-loop
        // arm reference: with direct modulation the arm voltage differs from its reference by the capacitor-voltage
        // ripple, which shifts Q by tens of Mvar.) After the solve E is stored and the state is Q_f = Q.
        const double E_ref = gfm_solve_E_ ? x(gfm_index_ + 2)
            : (gfm_E_ref_ > 0.0) ? gfm_E_ref_ : std::hypot(ol_vMDelta_d_ref_, ol_vMDelta_q_ref_);

        // Voltage magnitude behind the series impedance (island AC-voltage loop). The model
        // frame is the conjugate of the phasor frame: v = vd - j vq, i = id - j iq.
        const ControlOptions& co_isl = control_options_;
        const bool isl_on = co_isl.hasIslandLoop();
        if (isl_on) {
            const std::complex<double> vt(Vgd_g, -Vgq_g), it(iDelta_d_g, -iDelta_q_g);
            isl_vmag_last_ = std::abs(vt - std::complex<double>(co_isl.isl_r, co_isl.isl_x) * it);
        }
        if (gfm_scale_eq_residual_) {
            // Equivalent zeros to the dynamic equations, but O(1) residuals for KINSOL.
            const double S = std::max(std::abs(Pac_ref), 1.0e6);
            F(gfm_index_) = (Pac_f - Pac_ref) / S;
            F(gfm_index_ + 1) = (Pac - Pac_f) / S;
            F(gfm_index_ + 2) = (Qac - Qac_ref) / S;
        } else if (isl_on) {
            // slots: +1 the rms meter V_m [V], +2 the PI's integral part [pu]; the angle is free-running
            const double Vm = x(gfm_index_ + 1), I = x(gfm_index_ + 2);
            const double e = co_isl.isl_gain * (isl_vm_ref_ - Vm) / co_isl.isl_v_base;
            const double uu = co_isl.isl_kp * e + I, yy = std::clamp(uu, -co_isl.isl_limit, co_isl.isl_limit);
            F(gfm_index_) = 0.0;
            F(gfm_index_ + 1) = (isl_vmag_last_ - Vm) / co_isl.isl_meter_T;
            F(gfm_index_ + 2) = (e + (yy - uu)) / co_isl.isl_ti;
            if ((I >= co_isl.isl_limit && F(gfm_index_ + 2) > 0.0) || (I <= -co_isl.isl_limit && F(gfm_index_ + 2) < 0.0))
                F(gfm_index_ + 2) = 0.0;
        } else {
            F(gfm_index_) = Kdroop_P * (Pac_f - Pac_ref);
            F(gfm_index_ + 1) = (Pac - Pac_f) / Tf_P;
            F(gfm_index_ + 2) = (Qac - Qac_f) / Tf_Q;
        }

        double Vgfm = gfm_solve_E_ ? E_ref : E_ref + Kdroop_Q * (Qac_f - Qac_ref);
        if (isl_on && !gfm_solve_E_ && isl_E_op_ > 0.0) {
            // PSCAD: vd_isl = ramp (0.5 Edc_pu + PI), then the arm reference on half the DC base. The E set-point
            // (events "V") acts as the ramp factor on the operating-point voltage.
            const double e = co_isl.isl_gain * (isl_vm_ref_ - x(gfm_index_ + 1)) / co_isl.isl_v_base;
            const double yy = std::clamp(co_isl.isl_kp * e + x(gfm_index_ + 2), -co_isl.isl_limit, co_isl.isl_limit);
            const double ramp = gfm_E_ref_ / isl_E_op_;
            Vgfm = ramp * 0.5 * co_isl.isl_vdc_base * (co_isl.isl_ff * Vdc / co_isl.isl_vdc_base + yy);
        }
        const double e_d = Vgfm * std::cos(theta_gfm);
        const double e_q = -Vgfm * std::sin(theta_gfm);
        gfm_vMDelta_d = e_d - Rvirt * iDelta_d_g - omega_0 * Lvirt * iDelta_q_g;
        gfm_vMDelta_q = e_q - Rvirt * iDelta_q_g + omega_0 * Lvirt * iDelta_d_g;
    }

    // Rotate currents into the control frame for GFL controllers only. Plant states
    // remain in the grid frame (see di*/dvC* below).
    if (!has_gfm) {
        Eigen::Vector2d i_delta_vec = T_theta * Eigen::Vector2d(Imd, Imq);   // measured (filtered) current
        Eigen::Vector2d i_sigma_vec = T_2theta * Eigen::Vector2d(iSigma_d_g, iSigma_q_g);
        iDelta_d = i_delta_vec(0);
        iDelta_q = i_delta_vec(1);
        iSigma_d = i_sigma_vec(0);
        iSigma_q = i_sigma_vec(1);
    }

    // Measurement filters of the control signals, after the PLL states, in the order: ac_voltage_dq (d and q),
    // active_power, reactive_power, dc_voltage, ac_voltage.
    auto filterSignals = [&](const char* name, std::initializer_list<double*> signals) {
        const auto it = filters.find(name);
        if (it == filters.end()) return;
        Filter& fl = it->second;
        fl.base = i;
        int ch = 0;
        for (double* s : signals) { *s = fl.apply(ch, x, *s, F); ++ch; }
        i += fl.stateCount();
    };
    filterSignals("ac_voltage_dq", { &Vgd, &Vgq });
    filterSignals("active_power", { &Pac });
    filterSignals("reactive_power", { &Qac });
    filterSignals("dc_voltage", { &Vdc });
    // The measured DC voltage normalises the modulation and the DC current reference below.
    // At a start from a de-energised DC side it is zero (and its filter state too): keep the divisor at 10 % of the
    // rated DC voltage, as the DQsym modulation does. No effect at an operating point.
    const double Vdc_lim_meas = Vdc;   // before the divisor guard (used by the DC-voltage limiter)
    last_vdc_filtered_ = filters.count("dc_voltage") ? Vdc : std::numeric_limits<double>::quiet_NaN();   // for DQsym
    if (V_dc > 0.0 && std::abs(Vdc) < 0.1 * V_dc) Vdc = (Vdc < 0.0 ? -0.1 : 0.1) * V_dc;
    filterSignals("ac_voltage", { &Vac_mag });

    // Outer control loops (cache existence)
    bool has_active_power_ctrl = controls_.count("active_power");
    bool has_dc_voltage_ctrl = controls_.count("dc_voltage");
    const int outer_d_index = i;   // row of the d-axis outer integrator (for anti-windup)
    bool has_occ = controls_.count("occ");
    
    if (has_active_power_ctrl) {
        // P-V_dc droop, P_set = P_ref - k (V_dc,ref - V_dc) with V_dc after the dc_voltage filter
        double Pac_loop = control_options_.dc_droop > 0.0
            ? Pac + control_options_.dc_droop * (dcDroopRef() - Vdc) : Pac;
        // P-reference limit (PSCAD VSCControl1 hardlimit after the droop sum); the loop regulates
        // P_ref,eff - P with P_ref,eff = clamp(P_ref - droop): written as a shift of the measurement.
        const bool has_vlim = control_options_.dc_vlim_gain > 0.0 && control_options_.dc_vlim_S > 0.0
            && control_options_.dc_vlim_V > 0.0;
        if (control_options_.p_ref_max > 0.0) {
            const auto refs = controls_["active_power"]->getReference();
            const double Pref = refs.empty() ? 0.0 : refs[0];
            double Peff = Pref - (Pac_loop - Pac);
            if (control_options_.p_ref_max > 0.0) Peff = std::clamp(Peff, -control_options_.p_ref_max, control_options_.p_ref_max);
            Pac_loop = Pac + (Pref - Peff);
        }
        pi_rows_.push_back(i);
        // PSCAD PI_AntiWindUp on the P loop: output limit outer_pi_max, back-calculation outer_aw_kaw
        double iDelta_d_ref = outerLoopStep("active_power", x(i), Pac_loop, control_options_.outer_pi_max,
            control_options_.outer_aw_kaw * 1.5 * control_options_.outer_voltage_base, F(i));
        // DC-voltage limiter, PSCAD VSCControl1: KVdcLim x (excess of edc beyond the band) is
        // subtracted from the P-PI output (a power reference in pu, before the division by |v|), so it acts
        // proportionally and is not integrated. Here: an added power dP = gain S ex (P < 0: AC -> DC, so a low
        // V_dc asks for more import), as a d current at the base voltage (P = 1.5 v_d i_d).
        if (has_vlim) {
            const double e = Vdc_lim_meas / control_options_.dc_vlim_V;
            const double ex = e - std::clamp(e, control_options_.dc_vlim_low, control_options_.dc_vlim_high);
            const double vb = control_options_.outer_voltage_base > 0.0 ? control_options_.outer_voltage_base
                : std::max(Vac_mag, 1.0);
            iDelta_d_ref += control_options_.dc_vlim_gain * control_options_.dc_vlim_S * ex / (1.5 * vb);
        }
        if (control_options_.outer_voltage_base > 0.0)   // id_ref = PI_P / |V| (|V| after the ac_voltage filter)
            iDelta_d_ref *= control_options_.outer_voltage_base
                / std::max(Vac_mag, 0.01 * control_options_.outer_voltage_base);
        i += 1;
        if (has_occ) controls_["occ"]->setReference(iDelta_d_ref, 0);
    } else if (has_dc_voltage_ctrl) {
        // Port voltage in: SM capacitance is already in the plant (vC states).
        // dξ/dt = Ki (v* − v), i_d^{Δ*} = −(Kp (v* − v) + ξ).
        // The state is the integral part (PSCAD form: d xi/dt = Ki (v* - v), PI output Kp (v* - v) + xi), with the
        // PI_AntiWindUp output limit outer_pi_max (IdrefMax) and back-calculation. Equilibrium: pin
        // i_dc = P_dc/V_dc instead, because v is an input and d xi/dt is then independent of every state.
        auto* vdc_pi = dynamic_cast<ProportionalIntegralController*>(controls_["dc_voltage"].get());
        if (!vdc_pi) throw std::runtime_error("MMC '" + element_symbol + "': the dc_voltage controller must be a PI.");
        ProportionalIntegralController::Saturation vs;
        vs.integral_state = true;
        if (control_options_.outerBackCalc() && control_options_.outer_pi_max > 0.0 && !vdc_eq_idc_residual_) {
            vs.limit = control_options_.outer_pi_max;
            vs.windup = ProportionalIntegralController::Saturation::Windup::BackCalculation;
            vs.k_aw = control_options_.outer_aw_kaw * (V_dc / control_options_.outer_i_base);
            vs.hold_integral = true;
        }
        vdc_pi->setSaturation(vs);
        const auto vst = vdc_pi->step(0, x(i), Vdc, 0.0, !aw_equilibrium_);
        F(i) = vdc_eq_idc_residual_
            ? ((std::abs(Vdc) > 1e-3) ? P_dc / Vdc : 0.0) - 3.0 * iSigma_z
            : vst.dx;
        const double iDelta_d_ref = -vst.y;
        pi_rows_.push_back(i);
        if (has_occ) controls_["occ"]->setReference(iDelta_d_ref, 0);
        i += 1;
    }
    else if (directDcDroop()) {
        // Direct droop: no power controller. The law P = P* + k (V_dc - V_dc,ref) (machine sign, V_dc after the
        // dc_voltage filter) is turned into the d-axis current reference with the operating-point voltage,
        // i_d,ref = (2/3) P / V_m, as the fixed reference of an axis without an outer loop is. No state. The
        // delivered power follows the law as far as the terminal voltage stays at V_m.
        double Plaw = droop_direct_pref_ + control_options_.dc_droop * (Vdc - dcDroopRef());
        if (control_options_.p_ref_max > 0.0) Plaw = std::clamp(Plaw, -control_options_.p_ref_max, control_options_.p_ref_max);
        if (has_occ && V_m > 0.0) controls_["occ"]->setReference((2.0 / 3.0) * Plaw / V_m, 0);
    }
    // (the "droop" controller slot is the P-V_dc droop above: init_Controller turns it into control_options.dc_droop)

    bool has_reactive_power_ctrl = controls_.count("reactive_power");
    bool has_ac_voltage_ctrl = controls_.count("ac_voltage");
    const int outer_q_index = i;   // row of the q-axis outer integrator (for anti-windup)

    if (has_reactive_power_ctrl) {
        pi_rows_.push_back(i);
        // Q = 1.5(Vd iq − Vq id), so a positive PI output raises iq. PSCAD PI_AntiWindUp on the Q loop.
        double iDelta_q_ref = outerLoopStep("reactive_power", x(i), Qac, control_options_.outer_q_pi_max,
            control_options_.outer_aw_kaw * 1.5 * control_options_.outer_voltage_base, F(i));
        if (control_options_.outer_voltage_base > 0.0)   // iq_ref = PI_Q / |V|
            iDelta_q_ref *= control_options_.outer_voltage_base
                / std::max(Vac_mag, 0.01 * control_options_.outer_voltage_base);
        i += 1;
        if (has_occ) controls_["occ"]->setReference(iDelta_q_ref, 1);
    } else if (has_ac_voltage_ctrl) {
        pi_rows_.push_back(i);
        // The AC voltage magnitude |v| of the measured voltage (after the ac_voltage_dq filter), the same in the PLL and
        // the grid frame; its reference is V_ac (update_operating_point). In the PLL frame |v| = v_d to first order.
        // The "ac_voltage" filter (Vac_mag) does not act here; it feeds only the outer-voltage base and the DC limiter.
        state_variables = controls_["ac_voltage"]->define_equations(x(i), std::hypot(Vgd, Vgq), 0);
        F(i) = state_variables(0);
        // Equilibrium: the terminal voltage is an input, so d xi/dt depends on no state (as for dc_voltage); pin the
        // operating-point reactive power Q = Q_nom instead (residual as a current at the measured voltage).
        if (aw_equilibrium_) F(i) = (Q - Qac) / (1.5 * std::max(Vac_mag, 1.0));
        double iDelta_q_ref = state_variables(1);
        i += 1;
        if (has_occ) controls_["occ"]->setReference(iDelta_q_ref, 1);
    }

    // Current-reference limits and anti-windup (control_options; off by default).
    if (has_occ && control_options_.hasCurrentLimits()) {
        const bool has_d = has_active_power_ctrl || has_dc_voltage_ctrl;
        const bool has_q = has_reactive_power_ctrl || has_ac_voltage_ctrl;
        applyCurrentLimits(F, has_d ? outer_d_index : -1, has_q ? outer_q_index : -1,
            has_dc_voltage_ctrl && vdc_eq_idc_residual_);
    }

    if (controls_.count("energy")) {
        double wSigmaz = 3 * (C_arm * (pow(vCDelta_d, 2) + pow(vCDelta_q, 2) + pow(vCDelta_Zd, 2)
            + pow(vCDelta_Zq, 2) + pow(vCSigma_d, 2) + pow(vCSigma_q, 2) + 2 * pow(vCSigma_z, 2))) / (2.0 * N);
        controls_["energy"]->setReference(3.0 * C_arm * V_dc * V_dc / N, 0);
        pi_rows_.push_back(i);
        state_variables = controls_["energy"]->define_equations(x(i), wSigmaz, Pac);
        F(i) = state_variables(0);
        double iSigma_z_ref = state_variables(1) / 3.0 / Vdc;
        i += 1;
        if (controls_.count("zcc")) controls_["zcc"]->setReference({ iSigma_z_ref });
    }

    if (controls_.count("zcc")) {
        pi_rows_.push_back(i);
        state_variables = controls_["zcc"]->define_equations(x(i), iSigma_z, (-Vdc / 2));
        F(i) = state_variables(0);
        vMSigma_z_ref = -state_variables(1);
        i += 1;
    }

    if (has_occ && !has_gfm) {
        vector<double> refs = controls_["occ"]->getReference();
        // The references are in the control frame (the PLL frame with a PLL), also on an axis without an outer
        // loop, where they stay constant in that frame. (Before Dec 2026 a fixed pair was turned with the live PLL
        // angle, i.e. held constant in the grid frame, together with a q reference of the Q loop when there was no
        // d-axis loop; the shared grid-converter core of the 2LC, PV and WT4 keeps fixed references in the PLL frame.)
        x1 << x(i), x(i + 1);
        u1 << iDelta_d, iDelta_q;
        // Neptune (61): decoupling at ω_C = Δω + ω_0 (PLL frame). No PLL → ω_C = ω_0.
        c1 << omega_c * Leqac * iDelta_q + Vgd, -omega_c * Leqac * iDelta_d + Vgq;
        // control_options: decoupling at ω_0 and/or with a controller reactance.
        if (!control_options_.decoupling_at_pll_frequency || control_options_.decoupling_reactance >= 0.0) {
            const double w_dec = control_options_.decoupling_at_pll_frequency ? omega_c : omega_0;
            const double L_dec = (control_options_.decoupling_reactance >= 0.0)
                ? control_options_.decoupling_reactance / omega_0 : Leqac;
            c1 << w_dec * L_dec * iDelta_q + Vgd, -w_dec * L_dec * iDelta_d + Vgq;
        }
        pi_rows_.push_back(i); pi_rows_.push_back(i + 1);
        // Output limit occ_pi_max of the PI part: PSCAD PI_AntiWindUp (back-calculation occ_aw_gain, the integral
        // part limited as well), or conditional integration without a back-calculation gain.
        if (auto* occ_pi = dynamic_cast<ProportionalIntegralController*>(controls_["occ"].get())) {
            ProportionalIntegralController::Saturation os;
            if (control_options_.occ_pi_max > 0.0) {
                os.limit = control_options_.occ_pi_max;
                if (control_options_.occ_aw_gain > 0.0 && occ_pi->getKi() > 0.0) {
                    os.windup = ProportionalIntegralController::Saturation::Windup::BackCalculation;
                    os.k_aw = control_options_.occ_aw_gain;
                    os.hold_integral = true;
                }
                else os.windup = ProportionalIntegralController::Saturation::Windup::Conditional;
            }
            occ_pi->setSaturation(os);
            state_variables.resize(4);
            for (int a = 0; a < 2; ++a) {
                const auto st = occ_pi->step(a, x(i + a), u1(a), c1(a), !aw_equilibrium_);
                F(i + a) = st.dx;
                state_variables(2 + a) = st.y;
            }
        }
        else {
            state_variables = controls_["occ"]->define_equations(x1, u1, c1);
            F(i) = state_variables(0);
            F(i + 1) = state_variables(1);
        }
        vMDelta_d_ref = control_options_.modulation_gain * state_variables(2);   // modulation gain (default 1)
        vMDelta_q_ref = control_options_.modulation_gain * state_variables(3);
        Eigen::Vector2d vM_ref_c(vMDelta_d_ref, vMDelta_q_ref);
        Eigen::Vector2d vM_ref = I_theta * vM_ref_c;
        vMDelta_d_ref = vM_ref(0);
        vMDelta_q_ref = vM_ref(1);
        controls_["occ"]->setReference(refs);
        i += 2;
    } else if (has_gfm) {
        vMDelta_d_ref = gfm_vMDelta_d;
        vMDelta_q_ref = gfm_vMDelta_q;
    } else {
        // No current control: the constant AC arm-voltage reference V + Z I of the operating point, in the grid frame
        // (setUncontrolledArmRefs / solveEquilibrium). The same in the equilibrium, the linearisation and DQsym.
        vMDelta_d_ref = ol_vMDelta_d_ref_;
        vMDelta_q_ref = ol_vMDelta_q_ref_;
    }

    if (controls_.count("ccc")) {
        vector<double> refs = controls_["ccc"]->getReference();
        // CCC refs stay in the control frame (-2 theta; defaults [0, 0]), whatever the outer loops are. (Before
        // Dec 2026 they were turned with the PLL angle when there was no Q or AC-voltage loop, a condition unrelated
        // to the circulating current; no effect with the zero references.)
        x1 << x(i), x(i + 1);
        u1 << iSigma_d, iSigma_q;
        // Neptune (63): circulating decoupling at 2ω_C.
        c1 << -2 * omega_c * L_arm * iSigma_q, 2 * omega_c * L_arm * iSigma_d;
        // control_options: CCC decoupling at 2ω_0, or none.
        if (!control_options_.ccc_decoupling)
            c1 << 0.0, 0.0;
        else if (!control_options_.decoupling_at_pll_frequency)
            c1 << -2 * omega_0 * L_arm * iSigma_q, 2 * omega_0 * L_arm * iSigma_d;
        pi_rows_.push_back(i); pi_rows_.push_back(i + 1);
        state_variables = controls_["ccc"]->define_equations(x1, u1, c1);
        F(i) = state_variables(0);
        F(i + 1) = state_variables(1);
        vMSigma_d_ref = -state_variables(2);
        vMSigma_q_ref = -state_variables(3);
        Eigen::Vector2d vM_sigma_ref_c(vMSigma_d_ref, vMSigma_q_ref);
        Eigen::Vector2d vM_sigma_ref = I_2theta * vM_sigma_ref_c;
        vMSigma_d_ref = vM_sigma_ref(0);
        vMSigma_q_ref = vM_sigma_ref(1);
        controls_["ccc"]->setReference(refs);
        i += 2;
    }

    // GFM states are allocated after other controllers; skip them before delay/plant.
    if (has_gfm) {
        if (i != gfm_index_) {
            throw std::runtime_error(
                "GFM state index mismatch (controller walk landed at "
                + std::to_string(i) + ", expected " + std::to_string(gfm_index_) + ").");
        }
        i += 3;
    }
    // Measurement-filter states (computed at the top of the walk)
    if (n_meas_ > 0) {
        if (i != delay_start - n_meas_)
            throw std::runtime_error("MMC '" + element_symbol + "': measurement-filter state index mismatch.");
        i += n_meas_;
    }

    // Without a DC current controller (zcc) the DC insertion index is constant (m_Sigma,z = 1: each arm
    // inserts half of its capacitor sum), as in DQsym. A reference u(0) / 2 from the unfiltered terminal voltage,
    // normalised with the dc_voltage-filtered one (m = u(0) / V_dc,filtered), would be an instantaneous feed-forward
    // of the terminal voltage that leaves the DC port as F(s) / (s L) with the filter F, i.e. with a negative
    // conductance above the filter's phase lag (-44 deg at 1 kHz for a 2 kHz filter) and undamped DC-network
    // resonances. The PSCAD DC-port scan of C1 (benchmarking/PSCAD/pscad_mmc_gfl, DC port) is 1 / (s L) at -89.9 deg.
    // No effect without a dc_voltage filter.
    if (!controls_.count("zcc")) vMSigma_z_ref = Vdc / 2;
    // Algebraic feedforward bypasses inner loops when closed-loop KINSOL fails to converge.
    if (open_loop_modulation_) {
        vMDelta_d_ref = ol_vMDelta_d_ref_;
        vMDelta_q_ref = ol_vMDelta_q_ref_;
        vMSigma_z_ref = ol_vMSigma_z_ref_;
    }

    // === BEGIN DQsym side-channel: expose modulation refs ===
    last_vMDelta_d_ref_ = vMDelta_d_ref;
    last_vMDelta_q_ref_ = vMDelta_q_ref;
    last_vMSigma_d_ref_ = vMSigma_d_ref;
    last_vMSigma_q_ref_ = vMSigma_q_ref;
    last_vMSigma_z_ref_ = vMSigma_z_ref;
    // === END DQsym side-channel ===
    


    // Compute un-delayed modulation signals
    thirdHarmonicReference(vMDelta_d_ref, vMDelta_q_ref, vMDelta_Zd_ref, vMDelta_Zq_ref);   // off by default
    Eigen::VectorXd m_input(7);
    // control_options.ccc_h3_on_base: CCC and third harmonic on the operating-point V_dc (PSCAD)
    const double Vdc_b = control_options_.ccc_h3_on_base && V_dc > 0.0 ? V_dc : Vdc;
    m_input << -2 * vMDelta_d_ref / Vdc, -2 * vMDelta_q_ref / Vdc, -2 * vMDelta_Zd_ref / Vdc_b, -2 * vMDelta_Zq_ref / Vdc_b,
               2 * vMSigma_d_ref / Vdc_b, 2 * vMSigma_q_ref / Vdc_b, 2 * vMSigma_z_ref / Vdc;

    double mDelta_d = m_input(0);
    double mDelta_q = m_input(1);
    double mDelta_Zd = m_input(2);
    double mDelta_Zq = m_input(3);
    double mSigma_d = m_input(4);
    double mSigma_q = m_input(5);
    double mSigma_z = m_input(6);

    if (t_delay) {
		Eigen::VectorXd m(5);
		m << mDelta_d, mDelta_q, mSigma_d, mSigma_q, mSigma_z;
        Eigen::VectorXd xdelay = x.segment(i, 5*pade_order);
        F.segment(i, 5*pade_order) = Adelay * xdelay + Bdelay * m;
        Eigen::VectorXd mdelay = Cdelay * xdelay + Ddelay * m;
        i += 5*pade_order;
        mDelta_d = mdelay(0);
        mDelta_q = mdelay(1);
        mSigma_d = mdelay(2);
        mSigma_q = mdelay(3);
        mSigma_z = mdelay(4);
        // The third harmonic is a function of the fundamental reference, homogeneous of degree one and odd, so the
        // delayed third harmonic is that function of the delayed fundamental indices: m_Z = (V_dc / V_dc,b) f(m_Delta).
        // (Before Dec 2026 it bypassed the delay.)
        if (control_options_.third_harmonic != 0.0) {
            double zd = 0.0, zq = 0.0;
            thirdHarmonicReference(mDelta_d, mDelta_q, zd, zq);
            mDelta_Zd = zd * Vdc / Vdc_b;
            mDelta_Zq = zq * Vdc / Vdc_b;
        }
        // side channel for DQsym (control_options.dqsym_modulation_delay): the arm-loop input after the delay
        last_m_delayed_ << mDelta_d, mDelta_q, mDelta_Zd, mDelta_Zq, mSigma_d, mSigma_q, mSigma_z;
        last_m_delayed_valid_ = true;
    }
    else last_m_delayed_valid_ = false;

    // Plant dynamics in the grid dq frame (states and port voltages); the arm loop sees the DC terminal voltage
    // u(0), not the dc_voltage-filtered measurement.
    armStateDerivatives({ mDelta_d, mDelta_q, mDelta_Zd, mDelta_Zq, mSigma_d, mSigma_q, mSigma_z },
        Vgd_g, Vgq_g, iDelta_d_g, iDelta_q_g, iSigma_z, iSigma_d_g, iSigma_q_g,
        vCDelta_d, vCDelta_q, vCDelta_Zd, vCDelta_Zq, vCSigma_d, vCSigma_q, vCSigma_z,
        u(0), omega_0, Reqac, Leqac, F, i);

    for (int i = 0; i < F.size(); ++i) {
    if (std::isnan(F(i)) || std::isinf(F(i))) {
        throw std::runtime_error("MMC '" + element_symbol + "': state derivative contains NaN or Inf (state " + std::to_string(i) + " of " + std::to_string(F.size()) + ", Vdc = " + std::to_string(u(0)) + " V, Vg = " + std::to_string(u(1)) + ", " + std::to_string(u(2)) + " V, |x| = " + std::to_string(x.norm()) + ").");
    }
}

    return F;
}

// ---------------------------------------------------------------------------
// Current-reference limits with anti-windup (MMC::ControlOptions).
// The outer loops above have already set the OCC references; this clips them
// (per axis, then vector magnitude) and stops the outer integrators while an
// axis is limited or while the requested current exceeds freeze_above.
// ---------------------------------------------------------------------------
void MMC::applyCurrentLimits(Eigen::VectorXd& F, int d_index, int q_index, bool d_is_residual)
{
    const ControlOptions& o = control_options_;
    std::vector<double> refs = controls_["occ"]->getReference();
    const double id_raw = (d_index >= 0) ? refs[0] : 0.0;
    const double iq_raw = (q_index >= 0) ? refs[1] : 0.0;
    double id_ref = id_raw, iq_ref = iq_raw;
    if (o.id_ref_max > 0.0) id_ref = std::clamp(id_ref, -o.id_ref_max, o.id_ref_max);
    if (o.iq_ref_max > 0.0) iq_ref = std::clamp(iq_ref, -o.iq_ref_max, o.iq_ref_max);
    const double magnitude = std::hypot(id_ref, iq_ref);
    bool freeze = false;
    if (o.freeze_above > 0.0) {
        const double m = (o.i_ref_max > 0.0) ? std::min(magnitude, o.i_ref_max) : magnitude;
        freeze = m > o.freeze_above;
    }
    // d priority (PSCAD VSCControl1 ILimPriority 1): i_d first, i_q gets what is left.
    bool lim_d = false, lim_q = false;
    if (o.i_ref_max > 0.0 && o.i_ref_d_priority) {
        const double id_c = std::clamp(id_ref, -o.i_ref_max, o.i_ref_max);
        lim_d = id_c != id_ref;
        id_ref = id_c;
        const double iq_lim = std::sqrt(std::max(0.0, o.i_ref_max * o.i_ref_max - id_ref * id_ref));
        const double iq_c = std::clamp(iq_ref, -iq_lim, iq_lim);
        lim_q = iq_c != iq_ref;
        iq_ref = iq_c;
    }
    else if (o.i_ref_max > 0.0 && magnitude > o.i_ref_max) {
        const double k = o.i_ref_max / magnitude;
        id_ref *= k;
        iq_ref *= k;
    }
    if (!aw_equilibrium_) {
        if (!aw_latched_) {
            aw_hold_d_ = freeze || lim_d || (o.id_ref_max > 0.0 && std::abs(id_raw) >= o.id_ref_max);
            aw_hold_q_ = freeze || lim_q || (o.iq_ref_max > 0.0 && std::abs(iq_raw) >= o.iq_ref_max);
        }
        // with PSCAD's back-calculation on the outer PIs (outer_aw_kaw) the current-reference limit does not act on them
        if (o.outerBackCalc()) { aw_hold_d_ = false; aw_hold_q_ = false; }
        if (aw_hold_d_ && d_index >= 0 && !d_is_residual) F(d_index) = 0.0;
        if (aw_hold_q_ && q_index >= 0) F(q_index) = 0.0;
    }
    if (d_index >= 0) controls_["occ"]->setReference(id_ref, 0);
    if (q_index >= 0) controls_["occ"]->setReference(iq_ref, 1);
}

MMC::AntiWindupLatch::AntiWindupLatch(MMC& mmc, const Eigen::VectorXd& x0, const Eigen::VectorXd& u0)
    : mmc_(mmc)
{
    mmc_.aw_latched_ = false;
    if (mmc_.control_options_.hasCurrentLimits())
        mmc_.computeStateDerivatives(x0, u0);   // records the decisions at the operating point
    mmc_.aw_latched_ = true;
}

MMC::AntiWindupLatch::~AntiWindupLatch() { mmc_.aw_latched_ = false; }

/**
 * @brief The 12 arm-averaged plant equations (Sigma/Delta model): arm voltages from the insertion indices and
 * capacitor voltages, then the current and capacitor-voltage derivatives, written to F(i ... i+11).
 * @param m Insertion indices m_Delta,d, m_Delta,q, m_Delta,Zd, m_Delta,Zq, m_Sigma,d, m_Sigma,q, m_Sigma,z.
 * @param Vd, Vq AC terminal voltage; id, iq AC current; isz, isd, isq circulating currents (one frame).
 * @param vdcArm DC voltage seen by the arm loop (i_Sigma,z). @param w frame speed. @param Req, Leq AC series branch.
 */
void MMC::armStateDerivatives(const std::array<double, 7>& m, double Vd, double Vq, double id, double iq,
    double isz, double isd, double isq, double vCDelta_d, double vCDelta_q, double vCDelta_Zd, double vCDelta_Zq,
    double vCSigma_d, double vCSigma_q, double vCSigma_z, double vdcArm, double w, double Req, double Leq,
    Eigen::VectorXd& F, int& i) const
{
    const double mDelta_d = m[0], mDelta_q = m[1], mDelta_Zd = m[2], mDelta_Zq = m[3];
    const double mSigma_d = m[4], mSigma_q = m[5], mSigma_z = m[6];

    // Modulation (arm) voltages
    double vMDelta_d = (mDelta_q * vCSigma_q) / 4 - (mDelta_d * vCSigma_z) / 2 - (mDelta_d * vCSigma_d) / 4 - (mDelta_Zd * vCSigma_d) / 4
        + (mDelta_Zq * vCSigma_q) / 4 - (mSigma_d * vCDelta_d) / 4 - (mSigma_z * vCDelta_d) / 2 + (mSigma_q * vCDelta_q) / 4 - (mSigma_d * vCDelta_Zd) / 4 + (mSigma_q * vCDelta_Zq) / 4;
    double vMDelta_q = (mDelta_d * vCSigma_q) / 4 + (mDelta_q * vCSigma_d) / 4 - (mDelta_q * vCSigma_z) / 2 - (mDelta_Zd * vCSigma_q) / 4
        - (mDelta_Zq * vCSigma_d) / 4 + (mSigma_d * vCDelta_q) / 4 + (mSigma_q * vCDelta_d) / 4 - (mSigma_z * vCDelta_q) / 2 - (mSigma_d * vCDelta_Zq) / 4 - (mSigma_q * vCDelta_Zd) / 4;
    double vMSigma_d = (mDelta_d * vCDelta_d) / 4 - (mDelta_q * vCDelta_q) / 4 + (mDelta_d * vCDelta_Zd) / 4 + (mDelta_Zd * vCDelta_d) / 4
        + (mDelta_q * vCDelta_Zq) / 4 + (mDelta_Zq * vCDelta_q) / 4 + (mSigma_d * vCSigma_z) / 2 + (mSigma_z * vCSigma_d) / 2;
    double vMSigma_q = (mDelta_q * vCDelta_Zd) / 4 - (mDelta_q * vCDelta_d) / 4 - (mDelta_d * vCDelta_Zq) / 4 - (mDelta_d * vCDelta_q) / 4
        + (mDelta_Zd * vCDelta_q) / 4 - (mDelta_Zq * vCDelta_d) / 4 + (mSigma_q * vCSigma_z) / 2 + (mSigma_z * vCSigma_q) / 2;
    double vMSigma_z = (mDelta_d * vCDelta_d) / 4 + (mDelta_q * vCDelta_q) / 4 + (mDelta_Zd * vCDelta_Zd) / 4 + (mDelta_Zq * vCDelta_Zq) / 4
        + (mSigma_d * vCSigma_d) / 4 + (mSigma_q * vCSigma_q) / 4 + (mSigma_z * vCSigma_z) / 2;

    double diDeltad_dt = -(Vd - vMDelta_d + Req * id + Leq * iq * w) / Leq;
    double diDeltaq_dt = -(Vq - vMDelta_q + Req * iq - Leq * id * w) / Leq;
    double diSigmad_dt = -(vMSigma_d + R_arm * isd - 2 * L_arm * isq * w) / L_arm;
    double diSigmaq_dt = -(vMSigma_q + R_arm * isq + 2 * L_arm * isd * w) / L_arm;
    double diSigmaz_dt = -(vMSigma_z - vdcArm / 2 + R_arm * isz) / L_arm;

    double dvCSigmad_dt = (N * (isd * mSigma_z + isz * mSigma_d + id * (mDelta_d / 4 + mDelta_Zd / 4)
        - iq * (mDelta_q / 4 - mDelta_Zq / 4) + (4 * C_arm * vCSigma_q * w) / N)) / (2 * C_arm);
    double dvCSigmaq_dt = -(N * (iq * (mDelta_d / 4 - mDelta_Zd / 4) - isz * mSigma_q - isq * mSigma_z
        + id * (mDelta_q / 4 + mDelta_Zq / 4) + (4 * C_arm * vCSigma_d * w) / N)) / (2 * C_arm);
    double dvCSigmaz_dt = (N * (id * mDelta_d + iq * mDelta_q + 2 * isd * mSigma_d + 2 * isq * mSigma_q + 4 * isz * mSigma_z)) / (8 * C_arm);

    double dvCDeltad_dt = (N * (isz * mDelta_d - (iq * mSigma_q) / 4 + isd * (mDelta_d / 2 + mDelta_Zd / 2) - isq * (mDelta_q / 2 + mDelta_Zq / 2)
        + id * (mSigma_d / 4 + mSigma_z / 2) - (2 * C_arm * vCDelta_q * w) / N)) / (2 * C_arm);
    double dvCDeltaq_dt = -(N * ((id * mSigma_q) / 4 - isz * mDelta_q + isq * (mDelta_d / 2 - mDelta_Zd / 2) + isd * (mDelta_q / 2 - mDelta_Zq / 2)
        + iq * (mSigma_d / 4 - mSigma_z / 2) - (2 * C_arm * vCDelta_d * w) / N)) / (2 * C_arm);
    double dvCDeltaZd_dt = (N * (id * mSigma_d + 2 * isd * mDelta_d + iq * mSigma_q + 2 * isq * mDelta_q + 4 * isz * mDelta_Zd)) / (8 * C_arm) - 3 * vCDelta_Zq * w;
    double dvCDeltaZq_dt = 3 * vCDelta_Zd * w + (N * (iq * mSigma_d - id * mSigma_q + 2 * isd * mDelta_q - 2 * isq * mDelta_d + 4 * isz * mDelta_Zq)) / (8 * C_arm);

    F(i++) = diDeltad_dt; F(i++) = diDeltaq_dt; F(i++) = diSigmaz_dt; F(i++) = diSigmad_dt; F(i++) = diSigmaq_dt;
    F(i++) = dvCDeltad_dt; F(i++) = dvCDeltaq_dt; F(i++) = dvCDeltaZd_dt; F(i++) = dvCDeltaZq_dt;
    F(i++) = dvCSigmad_dt; F(i++) = dvCSigmaq_dt; F(i++) = dvCSigmaz_dt;
}
