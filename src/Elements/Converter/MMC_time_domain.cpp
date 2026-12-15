/**
 * @file MMC_time_domain.cpp
 * @brief MMC in the DQsym time domain: network stamp, start, controller stepping, harmonic states.
 */
#include "MMC.h"
#include "Control/Controller/ProportionalIntegral_controller.h"

#include <algorithm>
#include <cmath>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// ===================================================================
//  writeMNAmatrix — 12-state sigma-delta abc model
// ===================================================================
//
//  Terminal 1 = AC bus (3 pins: phase a,b,c)
//  Terminal 2 = DC bus (2 pins: pin0=DC+, pin1=DC-)
//
//  States at offset+0..11:
//    0-2:  i^D_abc   3-5:  i^S_abc   6-8:  v_C^D_abc   9-11: v_C^S_abc
//
std::vector<RCP<const Basic>> MMC::getVirtualInputSymbols() const
{
    std::vector<RCP<const Basic>> syms;
    for (int i = 0; i < 3; ++i) syms.push_back(symbol("u_vMD_" + element_symbol + "_" + std::to_string(i)));
    for (int i = 0; i < 3; ++i) syms.push_back(symbol("u_vMS_" + element_symbol + "_" + std::to_string(i)));
    for (int i = 0; i < 3; ++i) syms.push_back(symbol("u_PD_" + element_symbol + "_" + std::to_string(i)));
    for (int i = 0; i < 3; ++i) syms.push_back(symbol("u_PS_" + element_symbol + "_" + std::to_string(i)));
    return syms;
}

void MMC::writeMNAmatrix(
    SymEngine::DenseMatrix& MNA, std::unordered_map<Bus*, int>& busMap,
    int offset, std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map)
{
    Bus* ac_bus = nullptr; Bus* dc_bus = nullptr;
    for (auto& [bus, terminal] : connections) {
        if (terminal == 1) ac_bus = bus;
        if (terminal == 2) dc_bus = bus;
    }

    RCP<const Basic> Leq = real_double(L_eq), Req = real_double(R_eq);
    // C_arm is the capacitance of one submodule; the arm-sum capacitor voltages (vCDelta, vCSigma)
    // see the series connection of the N submodules, C_arm / N, as in the dq model.
    // (The plain C_arm would make the arm N times too stiff.)
    RCP<const Basic> La = real_double(L_arm), Ra = real_double(R_arm), Ca = real_double(C_arm / std::max(1, N));
    int lastCol = MNA.ncols() - 1;

    std::vector<RCP<const Basic>> state_syms;
    for (int i = 0; i < 12; ++i)
        state_syms.push_back(symbol("x_" + element_symbol + "_" + std::to_string(i)));
    symbol_map[this] = state_syms;

    auto vi = getVirtualInputSymbols();

    int dcp = -1, dcn = -1, ac0 = -1;
    if (dc_bus && busMap.count(dc_bus)) { dcp = busMap[dc_bus]; dcn = busMap[dc_bus] + 1; }
    if (ac_bus && busMap.count(ac_bus)) ac0 = busMap[ac_bus];

    for (int ph = 0; ph < 3; ++ph) {
        int iD = offset + ph, iS = offset + 3 + ph, vD = offset + 6 + ph, vS = offset + 9 + ph;

        // iΔ: linear R/L + sources + virtual input
        MNA.set(iD, iD, one);
        if (ac0 >= 0) MNA.set(iD, ac0 + ph, div(one, Leq));
        if (dcp >= 0) {
            MNA.set(iD, dcp, addSym(MNA.get(iD, dcp), div(minus_one, mul(integer(2), Leq))));
            MNA.set(iD, dcn, addSym(MNA.get(iD, dcn), div(minus_one, mul(integer(2), Leq))));
        }
        RCP<const Basic> rhs = MNA.get(iD, lastCol);
        rhs = addSym(rhs, mul(div(neg(Req), Leq), state_syms[ph]));
        rhs = addSym(rhs, mul(div(one, Leq), vi[ph]));
        MNA.set(iD, lastCol, rhs);

        // iΣ: linear R/L + sources + virtual input
        MNA.set(iS, iS, one);
        if (dcp >= 0) {
            MNA.set(iS, dcp, addSym(MNA.get(iS, dcp), div(minus_one, mul(integer(2), La))));
            MNA.set(iS, dcn, addSym(MNA.get(iS, dcn), div(one, mul(integer(2), La))));
        }
        rhs = MNA.get(iS, lastCol);
        rhs = addSym(rhs, mul(div(neg(Ra), La), state_syms[3 + ph]));
        rhs = addSym(rhs, mul(div(neg(one), La), vi[3 + ph]));
        MNA.set(iS, lastCol, rhs);

        // vCΔ: pure virtual input
        MNA.set(vD, vD, one);
        rhs = MNA.get(vD, lastCol);
        rhs = addSym(rhs, mul(div(one, mul(integer(2), Ca)), vi[6 + ph]));
        MNA.set(vD, lastCol, rhs);

        // vCΣ: pure virtual input
        MNA.set(vS, vS, one);
        rhs = MNA.get(vS, lastCol);
        rhs = addSym(rhs, mul(div(one, mul(integer(2), Ca)), vi[9 + ph]));
        MNA.set(vS, lastCol, rhs);

        // KCL (right-hand side = current injected into the node, as for the other elements):
        // iDelta = i_upper - i_lower flows into the AC node; the upper arm draws
        // i_upper = iSigma + iDelta/2 from DC+, the lower arm returns i_lower = iSigma - iDelta/2 to DC-.
        // The DC loop current is conserved; an ideal DC source at the MMC bus would hide a sign error here,
        // a DC network does not.
        if (ac0 >= 0) MNA.set(ac0 + ph, lastCol, addSym(MNA.get(ac0 + ph, lastCol), state_syms[ph]));
        if (dcp >= 0) {
            MNA.set(dcp, lastCol, addSym(MNA.get(dcp, lastCol),
                neg(addSym(div(state_syms[ph], integer(2)), state_syms[3 + ph]))));
            MNA.set(dcn, lastCol, addSym(MNA.get(dcn, lastCol),
                addSym(div(neg(state_syms[ph]), integer(2)), state_syms[3 + ph])));
        }
    }
}


void MMC::simulateInputStep(
    const std::vector<MatrixXcd>& states, int nKeep,
    std::vector<MatrixXcd>& out) const
{
    auto ensure3 = [nKeep](MatrixXcd& M) {
        if (M.rows() != 3 || M.cols() != nKeep)
            M = MatrixXcd::Zero(3, nKeep);
        else
            M.setZero();
    };

    if (out.size() != 4)
        out.resize(4);
    for (auto& M : out)
        ensure3(M);

    if (states.size() < 4)
        return;

    const MatrixXcd& iD = states[0], & iS = states[1], & vCD = states[2], & vCS = states[3];

    MatrixXcd mD_ol, mS_ol;
    const MatrixXcd* mD = &mD_dqsym_;
    const MatrixXcd* mS = &mS_dqsym_;
    if (!dqsym_initialized_) {
        mD_ol = MatrixXcd::Zero(3, nKeep);
        mS_ol = MatrixXcd::Zero(3, nKeep);
        if (!(dqsym_start_ramp_ > 0.0)) {   // cold start with the arm-voltage ramp: no arm voltage before the controllers
            mD_ol(0, 1) = -m_1;
            mS_ol(2, 0) = 1.0;
        }
        mD = &mD_ol;
        mS = &mS_ol;
    }

    dq_multiply_into(*mD, vCS, dq_prod_a_, nKeep);
    dq_multiply_into(*mS, vCD, dq_prod_b_, nKeep);
    out[0].noalias() = dq_prod_a_;
    out[0].noalias() += dq_prod_b_;
    out[0] *= -0.5;
    // No zero-sequence AC EMF unless control_options.ac_zero_sequence (valve winding in delta or
    // ungrounded star). Otherwise the common-mode third harmonic of the ripple products (and of the third-harmonic
    // injection) would drive a zero-sequence current through the grounded AC sources of the network.
    if (!control_options_.ac_zero_sequence) out[0].row(2).setZero();

    dq_multiply_into(*mS, vCS, dq_prod_a_, nKeep);
    dq_multiply_into(*mD, vCD, dq_prod_b_, nKeep);
    out[1].noalias() = dq_prod_a_;
    out[1].noalias() += dq_prod_b_;
    out[1] *= 0.5;
    if (dqsym_initialized_ && dqsym_ramp_ < 1.0) {   // arm voltages during the start ramp (see stepControllers)
        out[0] *= dqsym_ramp_;
        out[1] *= dqsym_ramp_;
    }

    dq_multiply_into(*mS, iD, dq_prod_a_, nKeep);
    dq_multiply_into(*mD, iS, dq_prod_b_, nKeep);
    out[2].noalias() = dq_prod_a_;
    out[2] *= 0.5;
    out[2].noalias() += dq_prod_b_;

    dq_multiply_into(*mD, iD, dq_prod_a_, nKeep);
    dq_multiply_into(*mS, iS, dq_prod_b_, nKeep);
    out[3].noalias() = dq_prod_a_;
    out[3] *= 0.5;
    out[3].noalias() += dq_prod_b_;
}


std::complex<double> MMC::dqsymEmf(const std::vector<Eigen::MatrixXcd>& states) const
{
    if (states.size() < 4 || states[0].cols() < 2) return { 0.0, 0.0 };
    std::vector<Eigen::MatrixXcd> out;
    simulateInputStep(states, static_cast<int>(states[0].cols()), out);
    return out[0](0, 1);
}

std::complex<double> MMC::dqsymPreviewEmf(double dt, const std::vector<Eigen::MatrixXcd>& states,
    const Eigen::Vector2d& Vg_dq, double Vdc_terminal)
{
    const Eigen::VectorXd xc = x_ctrl_dqsym_;
    const Eigen::MatrixXcd mD = mD_dqsym_, mS = mS_dqsym_;
    const bool init = dqsym_initialized_, hold = dqsym_hold_first_step_, bump = dqsym_bumpless_pending_;
    const double elapsed = dqsym_elapsed_, ramp = dqsym_ramp_;
    const Eigen::Vector4d mpu = meas_prev_u_; const bool mpv = meas_prev_valid_;
    const Eigen::Vector4d mdu = meas_delay_u_; const bool mdv = meas_delay_valid_;
    const Eigen::Vector4d mdu2 = meas_delay2_u_; const bool mdv2 = meas_delay2_valid_;
    const double vdd = vdc_delay_; const bool vdv = vdc_delay_valid_;
    stepControllers(dt, states, Vg_dq, Vdc_terminal);
    dqsym_elapsed_ = elapsed;
    const std::complex<double> E = dqsymEmf(states);
    dqsym_ramp_ = ramp;
    x_ctrl_dqsym_ = xc; mD_dqsym_ = mD; mS_dqsym_ = mS;
    meas_prev_u_ = mpu; meas_prev_valid_ = mpv;
    meas_delay_u_ = mdu; meas_delay_valid_ = mdv;
    meas_delay2_u_ = mdu2; meas_delay2_valid_ = mdv2;
    vdc_delay_ = vdd; vdc_delay_valid_ = vdv;
    dqsym_initialized_ = init; dqsym_hold_first_step_ = hold; dqsym_bumpless_pending_ = bump;
    return E;
}

bool MMC::dqsymStartAtOperatingPoint(int nKeep)
{
    try {
        if (equilibrium_.size() != number_of_states) solveEquilibrium();
    }
    catch (const std::exception&) { return false; }
    if (equilibrium_.size() != number_of_states || !equilibrium_.allFinite()) return false;
    const int n_ctrl = std::max(0, number_of_states - 12);
    const Eigen::VectorXd& x = equilibrium_;
    double vMd = 0.0, vMq = 0.0, vMz = 0.0;
    if (!(std::abs(V_dc) > 1.0)) return false;
    // DC current of the lossless balance (as the DC-side start), so a DC-voltage holder starts at V_dc
    computeOpenLoopArmRefs(x(n_ctrl), x(n_ctrl + 1), V_dc, P_dc / (3.0 * V_dc), vMd, vMq, vMz);
    x_ctrl_dqsym_ = x.head(n_ctrl);
    mD_dqsym_ = Eigen::MatrixXcd::Zero(3, nKeep);
    mS_dqsym_ = Eigen::MatrixXcd::Zero(3, nKeep);
    // The start also carries the capacitor-voltage ripple (seedHarmonicsFromEquilibrium), which
    // enters the internal AC voltage (m_Sigma v_CDelta). The modulation that belongs to it is the one the
    // controllers give at the equilibrium, not the open-loop arm voltage E = V + Z I.
    // (Without occ and gfm the cascade returns the constant open-loop reference of the operating point.)
    if (!std::getenv("HARMONY_DQ_NO_RIPPLE_START")) {
        const Eigen::Vector3d u0 = (operating_input_.size() >= 3)
            ? Eigen::Vector3d(operating_input_.head(3))
            : makeOperatingInput(V_dc, P_dc, controls_.count("dc_voltage") > 0, V_m, theta);
        computeStateDerivatives(x, u0);
        if (std::isfinite(last_vMDelta_d_ref_) && std::isfinite(last_vMDelta_q_ref_)) {
            vMd = last_vMDelta_d_ref_;
            vMq = last_vMDelta_q_ref_;
        }
        // the zero-sequence arm voltage also carries the DC part of the ripple products (m_Delta v_CDelta)
        if (controls_.count("zcc") && std::isfinite(last_vMSigma_z_ref_)) vMz = last_vMSigma_z_ref_;
        if (controls_.count("ccc") && nKeep > 2 && std::isfinite(last_vMSigma_d_ref_) && std::isfinite(last_vMSigma_q_ref_))
            mS_dqsym_(1, 2) = std::complex<double>(0.0, -1.0)
                * std::complex<double>(last_vMSigma_d_ref_, last_vMSigma_q_ref_) * (2.0 / V_dc);
    }
    warnInsertionIndexOnce(vMd, vMq, vMz, "DQsym steady-state start");
    if (nKeep > 1) mD_dqsym_(0, 1) = std::complex<double>(-2.0 * vMd / V_dc, 2.0 * vMq / V_dc);   // conjugate of the model frame
    if (control_options_.third_harmonic != 0.0 && nKeep > 3) mD_dqsym_(2, 3) = thirdHarmonicModulation(vMd, vMq, V_dc);
    mS_dqsym_(2, 0) = 2.0 * vMz / V_dc;
    dqsym_initialized_ = true;
    dqsym_hold_first_step_ = true;   // the network states are solved inside the first step
    dqsym_bumpless_pending_ = true;
    dqsym_start_refs_ << vMd, vMq, vMz;
    return true;
}

bool MMC::seedHarmonicsFromEquilibrium(std::vector<Eigen::MatrixXcd>& states, bool seedDcCurrent) const
{
    if (states.size() < 4 || equilibrium_.size() != number_of_states || number_of_states < 12
        || !equilibrium_.allFinite())
        return false;
    for (int g = 0; g < 4; ++g)
        if (states[static_cast<size_t>(g)].rows() < 3 || states[static_cast<size_t>(g)].cols() < 2) return false;
    const int ip = number_of_states - 12;
    const Eigen::VectorXd& x = equilibrium_;
    using cd = std::complex<double>;
    // same conventions as fillPlantFromHarmonics, read the other way
    states[0](0, 1) = cd(x(ip + 0), -x(ip + 1));                       // i_Delta: conjugate of (d, q)
    if (seedDcCurrent) states[1](2, 0) = x(ip + 2);                                       // i_Sigma, DC: enters the capacitor current (m_Delta i_Sigma)
    states[2](0, 1) = cd(x(ip + 5), -x(ip + 6));                       // v_CDelta
    if (states[1].cols() > 2) states[1](1, 2) = cd(x(ip + 4), -x(ip + 3));   // i_Sigma: (d, q) = j * phasor
    if (states[3].cols() > 2) states[3](1, 2) = cd(x(ip + 10), -x(ip + 9));  // v_CSigma
    if (states[2].cols() > 3) states[2](2, 3) = cd(-x(ip + 7), x(ip + 8));   // v_CDelta, zero sequence, 3rd harmonic
    // mean sum capacitor voltage: with the ripple it is not V_dc (the product m_Delta v_CDelta has a DC part)
    states[3](2, 0) = x(ip + 11);
    return true;
}

std::complex<double> MMC::instantaneousPhasor(const Eigen::MatrixXcd& M, double theta)
{
    if (M.rows() != 3 || M.cols() < 2) return { 0.0, 0.0 };
    Eigen::MatrixXcd E = Eigen::MatrixXcd::Zero(3, 2);
    Eigen::Vector3d a1, a2, v;
    E(0, 1) = 1.0;
    dqn2abc_group_into(E, 0, theta, a1);
    E(0, 1) = std::complex<double>(0.0, 1.0);
    dqn2abc_group_into(E, 0, theta, a2);
    dqn2abc_group_into(M, 0, theta, v);
    Eigen::Matrix<double, 3, 2> B;
    B.col(0) = a1; B.col(1) = a2;
    const Eigen::Vector2d c = (B.transpose() * B).ldlt().solve(B.transpose() * v);
    return { c(0), c(1) };
}

void MMC::fillPlantFromHarmonics(Eigen::VectorXd& x,
    const std::vector<Eigen::MatrixXcd>& states) const
{
    if (states.size() < 4)
        return;

    auto at = [](const Eigen::MatrixXcd& M, int r, int c) -> std::complex<double> {
        if (r < 0 || c < 0 || r >= M.rows() || c >= M.cols())
            return { 0.0, 0.0 };
        return M(r, c);
    };

    const Eigen::MatrixXcd& iD = states[0];
    const Eigen::MatrixXcd& iS = states[1];
    const Eigen::MatrixXcd& vCD = states[2];
    const Eigen::MatrixXcd& vCS = states[3];

    int n_ctrl = static_cast<int>(x.size()) - 12;
    if (n_ctrl < 0)
        n_ctrl = 0;
    const int ip = n_ctrl;

    if (static_cast<int>(x.size()) < ip + 12)
        return;

    // The dq model is written in the mirrored frame (E = V + (R - j w L) I, Q = 1.5 (v_d i_q - v_q i_d)):
    // its (d, q) pairs are the complex conjugates of the DQsym phasors (unmirrored imaginary parts would
    // invert the decoupling terms and the sign of Q).
    x(ip + 0) = at(iD, 0, 1).real();    // iDelta_d
    x(ip + 1) = -at(iD, 0, 1).imag();   // iDelta_q
    x(ip + 2) = at(iS, 2, 0).real();    // iSigma_z
    // Circulating quantities: negative sequence at 2 w (row 1, column 2); the model's (d, q) pair is
    // j times that phasor. Zero-sequence third harmonic of vCDelta (row 2, column 3): minus the conjugate.
    // (Their fundamental column is empty; reading it would leave the circulating current control and the
    // ripple terms inactive in DQsym.)
    x(ip + 3) = -at(iS, 1, 2).imag();   // iSigma_d
    x(ip + 4) = at(iS, 1, 2).real();    // iSigma_q
    x(ip + 5) = at(vCD, 0, 1).real();   // vCDelta_d
    x(ip + 6) = -at(vCD, 0, 1).imag();  // vCDelta_q
    x(ip + 7) = -at(vCD, 2, 3).real();  // vCDelta_Zd
    x(ip + 8) = at(vCD, 2, 3).imag();   // vCDelta_Zq
    x(ip + 9) = -at(vCS, 1, 2).imag();  // vCSigma_d
    x(ip + 10) = at(vCS, 1, 2).real();  // vCSigma_q
    x(ip + 11) = at(vCS, 2, 0).real();  // vCSigma_z
}


void MMC::stepControllers(double dt,
    const std::vector<Eigen::MatrixXcd>& states,
    const Eigen::Vector2d& Vg_dq,
    double Vdc_terminal)
{
    if (states.size() < 4) return;
    warnUncontrolledOnce();   // no occ and no gfm (a run without a steady-state start never solves the equilibrium)
    if (dqsym_hold_first_step_) {
        // operating-point start: the controllers first act on the solved network state (next step)
        dqsym_hold_first_step_ = false;
        return;
    }
    const int nKeep = static_cast<int>(states[0].cols());

    // ----- One-time init -----
    if (!dqsym_initialized_) {
        int n_ctrl = number_of_states - 12;
        if (n_ctrl < 0) n_ctrl = 0;
        x_ctrl_dqsym_ = Eigen::VectorXd::Zero(n_ctrl);
        mD_dqsym_ = Eigen::MatrixXcd::Zero(3, nKeep);
        mS_dqsym_ = Eigen::MatrixXcd::Zero(3, nKeep);
        // Bumpless start: open-loop modulation. Cold start (arm-voltage ramp): the controllers start from
        // zero, so does the AC modulation (each arm inserts half of its submodules).
        mD_dqsym_(0, 1) = dqsym_start_ramp_ > 0.0 ? std::complex<double>(0.0, 0.0) : std::complex<double>(-m_1);
        // With the arm-voltage ramp the DC modulation starts at zero as well, so the full arm voltage does not reach
        // an uncharged cable in the first network step.
        mS_dqsym_(2, 0) = dqsym_start_ramp_ > 0.0 ? 0.0 : 1.0;
        dqsym_initialized_ = true;
        dqsym_elapsed_ = 0.0;
        pll_snap_theta_next_ = 0.0;   // tvekta storage is 0 at a cold start
        dqsym_ramp_ = dqsym_start_ramp_ > 0.0 ? 0.0 : 1.0;
        // A grid-forming MMC takes its internal voltage E from the operating point. At a zero start
        // (no steady-state start, no power flow for grid-forming stations) nothing else solves the operating point,
        // so it is solved once here; the controller states still start from zero.
        if (controls_.count("gfm") && !(gfm_E_ref_ > 0.0) && std::hypot(ol_vMDelta_d_ref_, ol_vMDelta_q_ref_) == 0.0) {
            // Without it E stays 0 and the station forms no voltage; that is an error, not a result.
            try { if (equilibrium_.size() != number_of_states) solveEquilibrium(); }
            catch (const std::exception& ex) {
                throw std::runtime_error(element_symbol + ": no internal voltage E of the grid-forming control at the zero "
                    "start (operating point: " + std::string(ex.what()) + ")");
            }
        }
    }

    // ----- Build x_fake -----
    Eigen::VectorXd x_fake = Eigen::VectorXd::Zero(number_of_states);
    int n_ctrl = number_of_states - 12;
    if (n_ctrl > 0) x_fake.head(n_ctrl) = x_ctrl_dqsym_;
    fillPlantFromHarmonics(x_fake, states);

    Eigen::Vector2d Vg_inst = Vg_dq;
    if (control_options_.instantaneous_measurement && meas_inst_ && dqsym_initialized_) {   // instantaneous measurement: fundamental plus harmonics
        const std::complex<double> ii = instantaneousPhasor(states[0], meas_theta_);
        x_fake(n_ctrl) = ii.real();
        x_fake(n_ctrl + 1) = -ii.imag();
        Vg_inst(0) += meas_harm_v_.real();
        Vg_inst(1) += meas_harm_v_.imag();
    }
    // ----- Build u_fake -----
    Eigen::VectorXd u_fake(3);
    // DC voltage seen by the controllers and used to normalise the modulation, as in the dq model
    // (m = 2 v_ref / V_dc with V_dc the DC terminal voltage; v_CSigma,z ~ V_dc at the operating point).
    // (2 v_CSigma,z ~ 2 V_dc here would halve the OCC/energy loop gains.)
    double Vdc_meas = std::isfinite(Vdc_terminal) ? Vdc_terminal : V_dc;
    if (control_options_.measurement_step_delay) {   // one-step delay of the DC-voltage measurement
        const double now = Vdc_meas;
        if (vdc_delay_valid_) Vdc_meas = vdc_delay_;
        vdc_delay_ = now; vdc_delay_valid_ = true;
    }
    if (std::abs(Vdc_meas) < 1.0) Vdc_meas = V_dc;
    u_fake << Vdc_meas, Vg_inst(0), -Vg_inst(1);   // Vg_dq is the DQsym phasor (Re, Im); the model frame is its conjugate

    // ----- Call shared controller cascade (fills last_*_ side-channel) -----
    // Measurement filters: trapezoidal step to the present time
    Eigen::Matrix<double, 8, 1> meas_new;
    int meas_row = -1;
    if (control_options_.measurement_step_delay && n_meas_ >= 8 && !controls_.count("gfm") && n_ctrl > 0) {
        const int ndelay = t_delay ? 5 * pade_order : 0;
        meas_row = number_of_states - 12 - ndelay - n_meas_;
        const double wn = 2.0 * M_PI * control_options_.measurement_filter_f, zf = control_options_.measurement_filter_zeta;
        Eigen::Matrix4d A;
        A << 0.0, -omega_0, 1.0, 0.0,
            omega_0, 0.0, 0.0, 1.0,
            -wn * wn, 0.0, -2.0 * zf * wn, -omega_0,
            0.0, -wn * wn, omega_0, -2.0 * zf * wn;
        const Eigen::Matrix4d Mi = (Eigen::Matrix4d::Identity() - 0.5 * dt * A).inverse();
        const Eigen::Matrix4d M1 = Mi * (Eigen::Matrix4d::Identity() + 0.5 * dt * A);
        // Measurement timing: DQsym's controller sees the AC voltage and current of the
        // middle of the step it acts on (implicit feed-forward solve, half-step predictor) and the DC voltage half a
        // step earlier (averaged probe). PSCAD's controls act one step after their voltage sample, and their current
        // and DC voltage are one step older still (thetaPLL = angle of the filtered valve voltage of the same
        // step; id, iq = filtered I2 one step late; Edc_pu = filtered V_dc one step late). So: AC voltage one step
        // late, AC current two steps, DC voltage one step (below, in the u_fake build).
        const Eigen::Vector4d u_act(u_fake(1), u_fake(2), x_fake(n_ctrl), x_fake(n_ctrl + 1));
        Eigen::Vector4d u_now = meas_delay_valid_ ? meas_delay_u_ : u_act;
        if (meas_delay2_valid_) { u_now(2) = meas_delay2_u_(2); u_now(3) = meas_delay2_u_(3); }
        if (meas_delay_valid_) { meas_delay2_u_ = meas_delay_u_; meas_delay2_valid_ = true; }
        meas_delay_u_ = u_act; meas_delay_valid_ = true;
        if (!meas_prev_valid_) meas_prev_u_ = u_now;
        for (int sgl = 0; sgl < 2; ++sgl) {
            Eigen::Vector4d b = Eigen::Vector4d::Zero();
            b(2) = wn * wn * (meas_prev_u_(2 * sgl) + u_now(2 * sgl));
            b(3) = wn * wn * (meas_prev_u_(2 * sgl + 1) + u_now(2 * sgl + 1));
            const Eigen::Vector4d xo = x_ctrl_dqsym_.segment(meas_row + 4 * sgl, 4);
            meas_new.segment(4 * sgl, 4) = meas_prev_valid_ ? Eigen::Vector4d(M1 * xo + Mi * (0.5 * dt * b)) : xo;
        }
        x_fake.segment(meas_row, 8) = meas_new;
        meas_prev_u_ = u_now;
        meas_prev_valid_ = true;
    }
    Eigen::VectorXd F = computeStateDerivatives(x_fake, u_fake);

    if (dqsym_bumpless_pending_) {
        // Bumpless start: the references the cascade returns at the solved operating point must equal
        // the start modulation. The remaining mismatch (harmonic states start at zero, cross-coupling
        // carried by the integrators) is put into the inner-loop integrators: for each reference, the
        // controller state with the largest direct gain.
        dqsym_bumpless_pending_ = false;
        const bool hasZ = controls_.count("zcc") > 0;
        const int nref = (controls_.count("occ") ? 2 : 0) + (hasZ ? 1 : 0);
        if (n_ctrl > 0 && nref > 0) {
            auto refs = [&]() { return Eigen::Vector3d(last_vMDelta_d_ref_, last_vMDelta_q_ref_, last_vMSigma_z_ref_); };
            const Eigen::Vector3d r0 = refs();
            Eigen::MatrixXd J(3, n_ctrl);
            for (int c = 0; c < n_ctrl; ++c) {
                Eigen::VectorXd xp = x_fake;
                const double h = 1e-6 * std::max(1.0, std::abs(xp(c)));
                xp(c) += h;
                computeStateDerivatives(xp, u_fake);
                J.col(c) = (refs() - r0) / h;
            }
            std::vector<int> rows, cols;
            auto pick = [&](int r) {
                int best = -1;
                for (int c = 0; c < n_ctrl; ++c) {
                    if (std::find(cols.begin(), cols.end(), c) != cols.end()) continue;
                    if (best < 0 || std::abs(J(r, c)) > std::abs(J(r, best))) best = c;
                }
                if (best >= 0 && std::abs(J(r, best)) > 1e-9) { rows.push_back(r); cols.push_back(best); }
            };
            if (controls_.count("occ")) { pick(0); pick(1); }
            if (hasZ) pick(2);
            const int k = static_cast<int>(rows.size());
            if (k > 0) {
                Eigen::MatrixXd Jk(k, k);
                Eigen::VectorXd d(k);
                for (int a = 0; a < k; ++a) {
                    d(a) = dqsym_start_refs_(rows[static_cast<size_t>(a)]) - r0(rows[static_cast<size_t>(a)]);
                    for (int c = 0; c < k; ++c) Jk(a, c) = J(rows[static_cast<size_t>(a)], cols[static_cast<size_t>(c)]);
                }
                const Eigen::VectorXd dx = Jk.fullPivLu().solve(d);
                if (dx.allFinite())
                    for (int c = 0; c < k; ++c) x_ctrl_dqsym_(cols[static_cast<size_t>(c)]) += dx(c);
                x_fake.head(n_ctrl) = x_ctrl_dqsym_;
            }
            F = computeStateDerivatives(x_fake, u_fake);
        }
    }


    // ----- Integrate controller states -----
    // The modulation-delay states (Pade, poles about -6 / t_delay, i.e. -6e5 1/s for 10 us) are
    // integrated exactly (zero-order hold); forward Euler is unstable for them at any DQsym step above ~3 us (it would
    // grow from round-off, x13 per step at 20 us). The held input is m_k, the indices of this step's cascade
    // (Bm = F - A x_k = B m_k), over [t_k, t_k + dt]: x_k+1 = Phi x_k + Gamma B m_k. Their output C x_k + D m_k is the
    // modulation only with control_options.dqsym_modulation_delay (below); by default DQsym takes the undelayed
    // references.
    if (n_ctrl > 0) {
        const int ndelay = t_delay ? 5 * pade_order : 0;
        const int ds = n_ctrl - ndelay;
        Eigen::VectorXd xd;
        if (ndelay > 0 && ds >= 0 && Adelay.rows() == ndelay) {
            if (dqsym_delay_dt_ != dt) {
                dqsym_delay_phi_ = (Adelay * dt).exp();
                dqsym_delay_gam_ = Adelay.fullPivLu().solve(dqsym_delay_phi_ - Eigen::MatrixXd::Identity(ndelay, ndelay));
                dqsym_delay_dt_ = dt;
            }
            const Eigen::VectorXd x0 = x_ctrl_dqsym_.segment(ds, ndelay);
            const Eigen::VectorXd Bm = F.segment(ds, ndelay) - Adelay * x0;
            xd = dqsym_delay_phi_ * x0 + dqsym_delay_gam_ * Bm;
        }
        // PLL before its release time, as the PSCAD B4 model (tvekta, TREL): every step the PLL angle is set to
        // the angle of the filtered measured voltage plus the frequency of the tvekta integrator times dt (with a
        // voltage base; without one the integrator stays at zero); after the release it integrates from there.
        // While the converter's own voltage dominates the terminal voltage, the angle follows itself one step
        // later and the terminal voltage turns at several kHz (rate set by the step) until the station re-blocks;
        // PSCAD's PLL angle does the same. Sample P and Q at the step, not coarser, before filtering them.
        const bool pll_snap = dqsym_pll_release_ > 0.0 && dqsym_elapsed_ < dqsym_pll_release_ && pll_row_ >= 0
            && pll_row_ + 1 < n_ctrl;
        if (pll_snap) {
            F(pll_row_) = 0.0;
            F(pll_row_ + 1) = 0.0;
        }
        const double xpll_int_before = pll_snap ? x_ctrl_dqsym_(pll_row_) : 0.0;
        x_ctrl_dqsym_ += F.head(n_ctrl) * dt;
        if (meas_row >= 0) x_ctrl_dqsym_.segment(meas_row, 8) = meas_new;
        if (xd.size() == ndelay && ndelay > 0) x_ctrl_dqsym_.segment(ds, ndelay) = xd;
        if (pll_snap && std::hypot(pll_meas_d_, pll_meas_q_) > 1e-9) {
            // T(theta) [vd; vq] has a zero q component for theta = atan2(-vq, vd)
            // The PSCAD tvekta integrator is not held during TREL:
            //   err = atan2(cos(th - phi), sin(th - phi)) - pi/2,  th = thetaNext of the previous step
            //   temp += err dt;  w = W + Gi temp + Gp err (limited);  thetaNext = phi + w dt
            // err lies in (-3pi/2, pi/2], so the jumps of the voltage angle during the source ramp do not cancel and
            // temp holds a frequency offset at the release (link A1: the PLL sits at its 60 Hz limit for 8 ms after
            // 50 ms). Harmony's integrator x = Vb temp (Ki = Gi / Vb, Kp = Gp / Vb); without a voltage base it stays at zero.
            const double phi = std::atan2(-pll_meas_q_, pll_meas_d_);
            const double vb = control_options_.outer_voltage_base;
            if (vb > 0.0) {
                const double d = pll_snap_theta_next_ - phi;
                const double err = std::atan2(std::cos(d), std::sin(d)) - 0.5 * M_PI;
                const auto pp = controls_["pll"]->getParameters();
                x_ctrl_dqsym_(pll_row_) = xpll_int_before + vb * err * dt;
                double dw = pp[1] * x_ctrl_dqsym_(pll_row_) + pp[0] * vb * err;
                if (control_options_.pll_dw_max > 0.0)
                    dw = std::clamp(dw, -control_options_.pll_dw_max * omega_0, control_options_.pll_dw_max * omega_0);
                pll_snap_theta_next_ = phi + dw * dt;
                x_ctrl_dqsym_(pll_row_ + 1) = pll_snap_theta_next_;
            }
            else {
                x_ctrl_dqsym_(pll_row_) = 0.0;
                x_ctrl_dqsym_(pll_row_ + 1) = phi;
            }
        }
    }

    // ----- Translate modulation refs → mD/mS harmonic matrices -----
    mD_dqsym_.setZero();
    mS_dqsym_.setZero();
    double Vdc_use = (std::abs(Vdc_meas) > 1.0) ? Vdc_meas : V_dc;
    // With a dc_voltage filter the fundamental modulation is normalised with the filtered DC voltage,
    // as in the dq model (m = -2 v_ref / V_dc,f) and as PSCAD does (VSCControl1: Vref = |v1ref| / Edc_pu, Edc the
    // 2 kHz-filtered measurement). The unfiltered terminal voltage would follow fast DC-voltage changes about 0.1 ms
    // earlier than PSCAD. PSCAD's records confirm it: |n_B - n_T| Edc_pu / |v1ref| is 1.0000 with no scatter at B2,
    // B3, A1 and C1 over 52-200 ms of the cold starts; with the unfiltered voltage it scatters by 0.01-0.09 %.
    if (std::isfinite(last_vdc_filtered_) && std::abs(last_vdc_filtered_) > 1.0) Vdc_use = last_vdc_filtered_;
    // An arm cannot insert more than its submodules; keep the divisor away from zero
    // during start-up / deep sags.
    if (V_dc > 0.0 && std::abs(Vdc_use) < 0.1 * V_dc) Vdc_use = (Vdc_use < 0.0 ? -0.1 : 0.1) * V_dc;

    // AC modulation: the arm-voltage reference of the controller cascade, from OCC or GFM, or without either the
    // constant open-loop reference V + Z I of the operating point, as in the equilibrium and the linearisation.
    // (Before Dec 2026 an MMC without current control took the fixed index m_1 = 2 V_m / (sqrt(3) V_dc) at angle 0,
    // a third model next to the two of the dq model.)
    const bool armRef = true;
    // control_options.dqsym_modulation_delay: the modulation is the output of the Pade delay of the dq model,
    // y_k = C x_k + D m_k (computeStateDerivatives at x_fake, whose delay states are x_k, the states at the start of
    // this step, before the exact step above moves them to x_k+1 with m_k held). That is the dq model sampled at t_k,
    // the instant at which the undelayed path takes m_k; with t_delay -> 0 it is m_k. The indices are already divided
    // by the DC voltage the dq model uses, which is Vdc_use (the dc_voltage-filtered value, else the terminal one,
    // with the same 10 % guard), and by V_dc for the CCC and the third harmonic with ccc_h3_on_base, as below.
    const bool delayed = control_options_.dqsym_modulation_delay && t_delay && last_m_delayed_valid_;
    if (delayed)
        mD_dqsym_(0, 1) = std::complex<double>(last_m_delayed_(0), -last_m_delayed_(1));   // conjugate of the model pair
    else
        mD_dqsym_(0, 1) = std::complex<double>(-2.0 * last_vMDelta_d_ref_ / Vdc_use,
            2.0 * last_vMDelta_q_ref_ / Vdc_use);   // conjugate: model frame -> DQsym phasor
    if (control_options_.modulation_max > 0.0 && std::abs(mD_dqsym_(0, 1)) > control_options_.modulation_max)
        mD_dqsym_(0, 1) *= control_options_.modulation_max / std::abs(mD_dqsym_(0, 1));

    // DC modulation: from ZCC if enabled, else 1.0 (unity DC bus passthrough). Without zcc the dq model delays the
    // constant 1 (v_MSigma,z = V_dc / 2 divided by the same V_dc), whose delayed value is 1 once the delay states
    // have settled; DQsym keeps 1 then, also at a cold start (each arm inserts half of its capacitor sum).
    if (controls_.count("zcc")) {
        mS_dqsym_(2, 0) = delayed ? last_m_delayed_(6) : 2.0 * last_vMSigma_z_ref_ / Vdc_use;
    }
    else {
        mS_dqsym_(2, 0) = 1.0;  // open-loop fallback
    }

    // Circulating current control: second-harmonic negative-sequence modulation (needs n_keep >= 3)
    if (controls_.count("ccc") && nKeep > 2) {
        const std::complex<double> vM(last_vMSigma_d_ref_, last_vMSigma_q_ref_);
        if (delayed)   // (m_Sigma d + j m_Sigma q) = 2 vM / V_b of the model, delayed
            mS_dqsym_(1, 2) = std::complex<double>(0.0, -1.0) * std::complex<double>(last_m_delayed_(4), last_m_delayed_(5));
        else
            mS_dqsym_(1, 2) = std::complex<double>(0.0, -1.0) * vM * (2.0 / (control_options_.ccc_h3_on_base ? V_dc : Vdc_use));
        // ccc_all_components (below) has no counterpart in the dq model and stays undelayed.
        if (control_options_.ccc_all_components && states[1].rows() == 3) {
            const double g = controls_["ccc"]->getParameters()[0] * 2.0 / (control_options_.ccc_h3_on_base ? V_dc : Vdc_use);
            const Eigen::MatrixXcd& iS = states[1];
            const int nh = static_cast<int>(std::min<Eigen::Index>(iS.cols(), nKeep));
            for (int r = 0; r < 2; ++r)
                for (int h = 0; h < nh; ++h)
                    if (!(r == 1 && h == 2)) mS_dqsym_(r, h) += g * iS(r, h);
        }
    }

    // Zero-sequence third harmonic of the arm voltage reference (control_options.third_harmonic, needs n_keep >= 4).
    // Applied in DQsym as in the dq model.
    // With control_options.ccc_h3_on_base on the operating-point DC voltage, as PSCAD (VSCControl1: Ref_3 = h3Mag
    // |v1ref|, taken before the division by Edc_pu), else on the measured one as the fundamental.
    // Delayed: the dq model's third harmonic of the delayed fundamental, (m_Zd, m_Zq), mapped as the undelayed one
    // (thirdHarmonicModulation: the DQsym phasor is minus the conjugate of the model pair).
    if (control_options_.third_harmonic != 0.0 && nKeep > 3 && armRef) {
        if (delayed)
            mD_dqsym_(2, 3) = std::complex<double>(-last_m_delayed_(2), last_m_delayed_(3));
        else
            mD_dqsym_(2, 3) = thirdHarmonicModulation(last_vMDelta_d_ref_, last_vMDelta_q_ref_,
                control_options_.ccc_h3_on_base ? V_dc : Vdc_use);
    }

    // An arm cannot insert more than all or fewer than none of its submodules, n = 0.5 (m_S -+ m)
    // in [0, 1] (PSCAD: clamp of the insertion index). In every run: the cold start (with or without the arm-voltage
    // ramp mmc_start_ramp) and the steady-state start. An operating point that needs more (|m| above 1; warned once
    // at the start, warnInsertionIndexOnce) is not one a converter can hold: the clip limits the AC voltage there, so
    // an unstable case ends in a limit cycle instead of a non-finite state.
    {
        const double mS0 = mS_dqsym_.rows() > 2 && mS_dqsym_.cols() > 0 ? mS_dqsym_(2, 0).real() : 1.0;
        const double lim = std::min(mS0, 2.0 - mS0);
        // the third harmonic relative to the fundamental as it is now (it no longer scales with the measured V_dc)
        const double m1a = mD_dqsym_.cols() > 1 ? std::abs(mD_dqsym_(0, 1)) : 0.0;
        const double k3 = (mD_dqsym_.rows() > 2 && mD_dqsym_.cols() > 3 && m1a > 0.0)
            ? std::abs(mD_dqsym_(2, 3)) / m1a : 0.0;
        const double mpk = m1a * thirdHarmonicPeakFactor(k3);
        // PSCAD clips each of the six insertion indices instantaneously at 0 and 1. The
        // indices n = 0.5 (m_S -+ m_D) are rebuilt over one period from the harmonics, clipped, and projected back on
        // the kept harmonics. This limits the fundamental and, unlike a describing function of the fundamental alone,
        // removes the circulating-current control and the third harmonic while an arm is saturated:
        // m_S = n_U + n_L stays 1 there, as in PSCAD's records. Link cold start: the circulating current of A1 at
        // 12 ms is 105 A, PSCAD 106 A.
        if (lim > 0.0 && mpk > 0.98 * lim) {
            // exact clipping of the six insertion indices over one period, projected back on the kept harmonics
            static const std::complex<double> al(-0.5, 0.8660254037844386), al2(-0.5, -0.8660254037844386);
            const int Ns = 96, nh = nKeep;
            Eigen::MatrixXcd XD(3, nh), XS(3, nh);
            for (int h = 0; h < nh; ++h) {   // sequence -> phase coefficients (real: sin, imag: cos; h = 0: real)
                for (int k = 0; k < 2; ++k) {
                    const Eigen::MatrixXcd& M = k == 0 ? mD_dqsym_ : mS_dqsym_;
                    Eigen::MatrixXcd& X = k == 0 ? XD : XS;
                    X(0, h) = M(0, h) + M(1, h) + M(2, h);
                    X(1, h) = al2 * M(0, h) + al * M(1, h) + M(2, h);
                    X(2, h) = al * M(0, h) + al2 * M(1, h) + M(2, h);
                }
            }
            Eigen::MatrixXcd YD = Eigen::MatrixXcd::Zero(3, nh), YS = Eigen::MatrixXcd::Zero(3, nh);
            for (int n = 0; n < Ns; ++n) {
                const double th = 2.0 * 3.14159265358979323846 * n / Ns;
                for (int i = 0; i < 3; ++i) {
                    double d = XD(i, 0).real(), sg = XS(i, 0).real();
                    for (int h = 1; h < nh; ++h) {
                        const double sn = std::sin(h * th), cs = std::cos(h * th);
                        d += XD(i, h).real() * sn + XD(i, h).imag() * cs;
                        sg += XS(i, h).real() * sn + XS(i, h).imag() * cs;
                    }
                    const double nU = std::clamp(0.5 * (sg + d), 0.0, 1.0), nL = std::clamp(0.5 * (sg - d), 0.0, 1.0);
                    const double dc = nU - nL, sc = nU + nL;
                    YD(i, 0) += dc / Ns; YS(i, 0) += sc / Ns;
                    for (int h = 1; h < nh; ++h) {
                        const double sn = std::sin(h * th), cs = std::cos(h * th);
                        YD(i, h) += std::complex<double>(dc * sn, dc * cs) * (2.0 / Ns);
                        YS(i, h) += std::complex<double>(sc * sn, sc * cs) * (2.0 / Ns);
                    }
                }
            }
            for (int h = 0; h < nh; ++h) {   // phase -> sequence
                for (int k = 0; k < 2; ++k) {
                    const Eigen::MatrixXcd& Y = k == 0 ? YD : YS;
                    Eigen::MatrixXcd& M = k == 0 ? mD_dqsym_ : mS_dqsym_;
                    M(0, h) = (Y(0, h) + al * Y(1, h) + al2 * Y(2, h)) / 3.0;
                    M(1, h) = (Y(0, h) + al2 * Y(1, h) + al * Y(2, h)) / 3.0;
                    M(2, h) = (Y(0, h) + Y(1, h) + Y(2, h)) / 3.0;
                }
            }
        }
    }
    dqsym_elapsed_ += dt;
    // The ramp scales the arm voltages only (simulateInputStep), not the modulation. PSCAD's arm is a
    // controlled source n V_cs with a ramp-up time on its output, while the capacitor-sum integrators take n i_arm
    // unscaled (benchmarking/PSCAD/pscad_hvdc_p2p/data/startup/startup_sequence.md, 2.3), so during the ramp the
    // capacitors exchange the full n i_arm. DCS2 E1 (no AC current before 1 s): its capacitor sums fall 19 kV in
    // 20 ms in PSCAD; scaling the modulation instead would give 4 kV.
    dqsym_ramp_ = (dqsym_start_ramp_ > 0.0 && dqsym_elapsed_ < dqsym_start_ramp_) ? dqsym_elapsed_ / dqsym_start_ramp_ : 1.0;
}
