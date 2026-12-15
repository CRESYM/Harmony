/**
 * @file GridConverterCore.cpp
 * @brief Grid-side converter shared by the 2LC, the PV plant and the type-4 wind turbine (see the header).
 */
#include "GridConverterCore.h"

#include "Solver/Helper_Functions/Differential_equations.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace gsc {

namespace {
using C = std::complex<double>;
C cx(const Eigen::Vector2d& v) { return { v(0), v(1) }; }
Eigen::Vector2d vx(const C& c) { return { c.real(), c.imag() }; }
}

void limitDisc(double& d, double& q, double limit) {
    const double mag = std::hypot(d, q);
    if (limit > 0.0 && mag > limit) {
        const double scale = limit / mag;
        d *= scale;
        q *= scale;
    }
}

void limitPriority(double& d, double& q, double limit) {
    if (!(limit > 0.0))
        return;
    q = std::max(-limit, std::min(limit, q));
    const double room = std::sqrt(std::max(0.0, limit * limit - q * q));
    d = std::max(-room, std::min(room, d));
}

void limitPriorityD(double& d, double& q, double limit) {
    if (!(limit > 0.0))
        return;
    d = std::max(-limit, std::min(limit, d));
    const double room = std::sqrt(std::max(0.0, limit * limit - d * d));
    q = std::max(-room, std::min(room, q));
}

// ---------------------------------------------------------------------------------------------- core
void GridConverterCore::configure(const Plant& plant, const Layout& layout, const Control& control) {
    pl_ = plant;
    lo_ = layout;
    ct_ = control;
    if (!pl_.external && !(pl_.L1 > 0.0)) throw std::invalid_argument("converter reactor inductance must be positive.");
    if (pl_.L2 > 0.0 && !(pl_.Cf > 0.0)) throw std::invalid_argument("L_f2 needs the filter capacitor C_f.");
    if (pl_.Cf > 0.0 && !(pl_.L2 > 0.0) && !(pl_.Rc > 0.0))
        throw std::invalid_argument("C_f without L_f2 needs its series resistance.");
    if (pl_.Cd > 0.0 && !(pl_.Rd > 0.0 || pl_.Ld > 0.0)) throw std::invalid_argument("C_damp needs R_damp or L_damp.");
    if (!ct_.occ) throw std::invalid_argument("the converter needs the current loop.");
    if (ct_.occ->getNumberOfSignals() < 2)
        throw std::invalid_argument("the current loop (occ) needs two channels (d and q), n = 2.");
    if (ct_.gfm.type != 0) {
        const Gfm& g = ct_.gfm;
        if (g.type < 1 || g.type > 3) throw std::invalid_argument("GFM type is 1 (droop), 2 (VSM) or 3 (dVOC).");
        if (!ct_.vac) throw std::invalid_argument("GFM needs the voltage loop (ac_voltage PI, used on both axes).");
        if (std::abs(ct_.vac->getParameters()[1]) < 1e-18) throw std::invalid_argument("GFM voltage loop needs ki.");
        if (lo_.theta < 0 || lo_.xi_vac < 0 || lo_.xi_vq < 0) throw std::invalid_argument("GFM layout: theta, xi_vac, xi_vq.");
        if (g.T_r > 0.0 && (lo_.gfm_p < 0 || lo_.gfm_q < 0)) throw std::invalid_argument("GFM layout: P/Q lag states.");
        if (g.type == 2 && (!(g.tau_f > 0.0) || lo_.gfm_w < 0)) throw std::invalid_argument("VSM needs tau_f > 0.");
        if (g.type == 3 && (!(g.tau_v > 0.0) || !(g.k2 > 0.0) || lo_.gfm_e < 0))
            throw std::invalid_argument("dVOC needs tau_v > 0 and k2 > 0.");
        if (g.k_d != 0.0 && (g.type != 2 || !ct_.pll || lo_.xi_pll < 0 || lo_.theta_pll < 0))
            throw std::invalid_argument("GFM damping is for the VSM and needs the PLL.");
    }
    const int nd = delayStates();
    if (nd) {
        Ad_ = Eigen::MatrixXd::Zero(nd, nd);
        Bd_ = Eigen::MatrixXd::Zero(nd, 2);
        Cd_ = Eigen::MatrixXd::Zero(2, nd);
        Dd_ = Eigen::MatrixXd::Zero(2, 2);
        if (ct_.pade_order == 2) padeDelaySystemMulti2(ct_.t_delay, Ad_, Bd_, Cd_, Dd_, 2);
        else if (ct_.pade_order == 3) padeDelaySystemMulti3(ct_.t_delay, Ad_, Bd_, Cd_, Dd_, 2);
        else throw std::invalid_argument("the Padé delay supports orders 2 and 3.");
    }
}

GridConverterCore::Signals GridConverterCore::signals(const Eigen::VectorXd& x, const Eigen::Vector2d& v_t) const {
    Signals s;
    s.v_t = v_t;
    s.i1 = pl_.external ? i_ext_ : Eigen::Vector2d(x.segment<2>(lo_.i1));
    s.v_cf = v_t;
    s.i2 = s.i1;
    if (pl_.Cf > 0.0) {
        const Eigen::Vector2d vc = x.segment<2>(lo_.vc);
        if (pl_.L2 > 0.0) {
            s.i2 = x.segment<2>(lo_.i2);
            s.v_cf = vc + pl_.Rc * (s.i1 - s.i2);
        }
        else {
            s.i2 = s.i1 - (v_t - vc) / pl_.Rc;
        }
    }
    s.i_port = s.i2;
    const double w = pl_.omega;
    if (pl_.Rd > 0.0 || pl_.Ld > 0.0) {
        Eigen::Vector2d vb = v_t;
        if (pl_.Cd > 0.0) vb -= x.segment<2>(lo_.vcd);
        if (pl_.Rd > 0.0) s.i_port -= vb / pl_.Rd;
        if (pl_.Ld > 0.0) s.i_port -= x.segment<2>(lo_.ild);
    }
    if (pl_.Ct > 0.0) s.i_port -= Eigen::Vector2d(-w * pl_.Ct * v_t(1), w * pl_.Ct * v_t(0));
    s.theta = lo_.theta >= 0 ? x(lo_.theta) : 0.0;
    s.v_t_c = toControl(s.theta, s.v_t);
    s.v_cf_c = toControl(s.theta, s.v_cf);
    s.i1_c = toControl(s.theta, s.i1);
    s.i2_c = toControl(s.theta, s.i2);
    s.i_port_c = toControl(s.theta, s.i_port);
    return s;
}

Eigen::Vector2d GridConverterCore::feed(const Measured& m, double omega_c) const {
    const double wd = ct_.decoupling_pll ? omega_c : nominal();
    const double L = ct_.L_dec > 0.0 ? ct_.L_dec : pl_.L1;
    return { (ct_.decoupling ? -wd * L * m.i_loop(1) : 0.0) + ct_.k_ff * m.v_ff(0),
             (ct_.decoupling ? wd * L * m.i_loop(0) : 0.0) + ct_.k_ff * m.v_ff(1) };
}

GridConverterCore::Result GridConverterCore::evaluate(const Eigen::VectorXd& x, const Eigen::Vector2d& v_t, double v_dc,
    Eigen::VectorXd& F, const MeasureFn& measure) {
    Result r;
    r.sig = signals(x, v_t);
    const Signals& s = r.sig;
    r.meas = measure(s);
    const Measured& m = r.meas;
    const double w = pl_.omega;

    // PLL: the PI drives v_q to zero; the angle integrates the PLL frequency less the frame speed
    const double wn = nominal();
    double omega_c = wn;
    const Gfm& g = ct_.gfm;
    double e_gfm = 0.0;
    if (g.type != 0) {
        const bool lag = g.T_r > 0.0;
        const double Pf = lag ? x(lo_.gfm_p) : m.P, Qf = lag ? x(lo_.gfm_q) : m.Q;
        double dw_pll = 0.0;
        if (lo_.theta_pll >= 0) {   // PLL as frequency sensor: its own angle; the host gives v_q in that frame
            const auto pll = PhaseLockedLoop(ct_.pll).step(x(lo_.xi_pll), -m.v_pll_q);
            F(lo_.xi_pll) = pll.dxi;
            F(lo_.theta_pll) = pll.dw + (wn - w);
            dw_pll = pll.dw;
        }
        const auto gs = g.step(m.P, m.Q, Pf, Qf, g.type == 2 ? x(lo_.gfm_w) : 0.0, g.type == 3 ? x(lo_.gfm_e) : 0.0, dw_pll);
        if (lag) {
            F(lo_.gfm_p) = gs.dPf;
            F(lo_.gfm_q) = gs.dQf;
        }
        if (g.type == 2) F(lo_.gfm_w) = gs.ddw;
        if (g.type == 3) F(lo_.gfm_e) = gs.dE;
        r.dw = gs.dw;
        e_gfm = gs.E;
        F(lo_.theta) = r.dw + (wn - w);
        omega_c = wn + r.dw;
    }
    else if (ct_.pll) {
        const auto pll = PhaseLockedLoop(ct_.pll).step(x(lo_.xi_pll), -m.v_pll_q);
        F(lo_.xi_pll) = pll.dxi;
        F(lo_.theta) = pll.dw + (wn - w);
        r.dw = pll.dw;
        omega_c = wn + r.dw;
    }
    // outer loops -> current references (controller frame)
    double id_ref = ct_.dloop == DLoop::Follow ? m.i_loop(0) : ct_.id_hold;
    double iq_ref = ct_.qloop == QLoop::Follow ? m.i_loop(1) : ct_.iq_hold;
    if (g.type != 0) {   // voltage loops on both axes: the d axis holds E, the q axis zero (the host's reference is kept)
        const std::vector<double> keep = ct_.vac->getReference();
        ct_.vac->setReference({ e_gfm });
        const Eigen::VectorXd vd = ct_.vac->define_equations(x(lo_.xi_vac), m.v_ff(0), 0.0);
        ct_.vac->setReference({ 0.0 });
        const Eigen::VectorXd vq = ct_.vac->define_equations(x(lo_.xi_vq), m.v_ff(1), 0.0);
        ct_.vac->setReference(keep);
        F(lo_.xi_vac) = vd(0);
        F(lo_.xi_vq) = vq(0);
        id_ref = vd(1);
        iq_ref = vq(1);
    }
    else if (ct_.dloop == DLoop::Power) {
        const Eigen::VectorXd o = ct_.d->define_equations(x(lo_.xi_d), m.P + ct_.k_pf * (r.dw - ct_.w_pf), 0.0);
        F(lo_.xi_d) = o(0);
        id_ref = o(1);
    }
    else if (ct_.dloop == DLoop::DcVoltage) {
        const Eigen::VectorXd o = ct_.d->define_equations(x(lo_.xi_d), m.V_dc, 0.0);
        F(lo_.xi_d) = o(0);
        id_ref = -o(1);
    }
    if (g.type != 0) {}
    else if (ct_.qloop == QLoop::Power) {
        const Eigen::VectorXd o = ct_.q->define_equations(x(lo_.xi_q), m.Q, 0.0);
        F(lo_.xi_q) = o(0);
        iq_ref = -o(1);
    }
    else if (ct_.qloop == QLoop::AcVoltage) {
        const double v_meas = ct_.k_vq != 0.0 ? m.V_ac - ct_.k_vq * (ct_.q_base - m.Q) : m.V_ac;
        const Eigen::VectorXd o = ct_.vac->define_equations(x(lo_.xi_vac), v_meas, 0.0);
        F(lo_.xi_vac) = o(0);
        iq_ref = -o(1);
    }
    else if (ct_.qloop == QLoop::PowerAndVoltage) {   // the voltage loop adds to the Q reference
        const Eigen::VectorXd v = ct_.vac->define_equations(x(lo_.xi_vac), m.V_ac, 0.0);
        F(lo_.xi_vac) = v(0);
        const std::vector<double> keep = ct_.q->getReference();   // the host's reference is kept
        ct_.q->setReference({ ct_.q_base + ct_.vac_gain * v(1) });
        const Eigen::VectorXd o = ct_.q->define_equations(x(lo_.xi_q), m.Q, 0.0);
        ct_.q->setReference(keep);
        F(lo_.xi_q) = o(0);
        iq_ref = -o(1);
    }
    if (ct_.cf_compensation) {   // steady C_f current j omega0 C_f v
        id_ref += -w * pl_.Cf * m.v_ff(1);
        iq_ref += w * pl_.Cf * m.v_ff(0);
    }
    if (ct_.limit_d_first) limitPriorityD(id_ref, iq_ref, ct_.i_limit);
    else limitPriority(id_ref, iq_ref, ct_.i_limit);
    r.i_ref = { id_ref, iq_ref };

    // current loop (its stored reference is restored: evaluate leaves the controllers unchanged)
    const std::vector<double> keep_occ = ct_.occ->getReference();
    ct_.occ->setReference({ id_ref, iq_ref });
    const Eigen::VectorXd occ = ct_.occ->define_equations(x.segment(lo_.xi_occ, 2), m.i_loop, feed(m, omega_c));
    ct_.occ->setReference(keep_occ);
    F(lo_.xi_occ) = occ(0);
    F(lo_.xi_occ + 1) = occ(1);
    double vd_c = occ(2), vq_c = occ(3);
    limitDisc(vd_c, vq_c, ct_.v_limit);
    vd_c *= m.k_mod;
    vq_c *= m.k_mod;
    Eigen::Vector2d v_conv = toGrid(s.theta, Eigen::Vector2d(vd_c, vq_c));

    // modulation delay (grid frame): Padé delay of the dq signal and the rotation by -omega0 tau that a delay of
    // the abc signal adds in the rotating frame (applied, not compensated)
    const int nd = delayStates();
    if (nd) {
        Eigen::Vector2d mod = 2.0 * v_conv / v_dc;
        const Eigen::VectorXd xd = x.segment(lo_.delay, nd);
        F.segment(lo_.delay, nd) = Ad_ * xd + Bd_ * mod;
        mod = Cd_ * xd + Dd_ * mod;
        const double a = w * ct_.t_delay, ca = std::cos(a), sa = std::sin(a);
        mod = Eigen::Vector2d(ca * mod(0) + sa * mod(1), -sa * mod(0) + ca * mod(1));
        v_conv = mod * v_dc / 2.0;
    }
    r.v_conv = v_conv;

    // plant
    const Eigen::Vector2d& i1 = s.i1;
    Eigen::Vector2d vnode = v_t;
    if (pl_.Cf > 0.0) {
        const Eigen::Vector2d vc = x.segment<2>(lo_.vc);
        const Eigen::Vector2d ic = s.i1 - s.i2;
        F(lo_.vc) = (ic(0) + w * pl_.Cf * vc(1)) / pl_.Cf;
        F(lo_.vc + 1) = (ic(1) - w * pl_.Cf * vc(0)) / pl_.Cf;
        if (pl_.L2 > 0.0) {
            vnode = s.v_cf;
            const Eigen::Vector2d& i2 = s.i2;
            F(lo_.i2) = (vnode(0) - v_t(0) - pl_.R2 * i2(0) + w * pl_.L2 * i2(1)) / pl_.L2;
            F(lo_.i2 + 1) = (vnode(1) - v_t(1) - pl_.R2 * i2(1) - w * pl_.L2 * i2(0)) / pl_.L2;
        }
    }
    if (!pl_.external) {
        F(lo_.i1) = (v_conv(0) - vnode(0) - pl_.R1 * i1(0) + w * pl_.L1 * i1(1)) / pl_.L1;
        F(lo_.i1 + 1) = (v_conv(1) - vnode(1) - pl_.R1 * i1(1) - w * pl_.L1 * i1(0)) / pl_.L1;
    }
    if (pl_.Rd > 0.0 || pl_.Ld > 0.0) {
        Eigen::Vector2d vb = v_t;
        Eigen::Vector2d ib = Eigen::Vector2d::Zero();
        if (pl_.Cd > 0.0) vb -= x.segment<2>(lo_.vcd);
        if (pl_.Rd > 0.0) ib += vb / pl_.Rd;
        if (pl_.Ld > 0.0) {
            const Eigen::Vector2d il = x.segment<2>(lo_.ild);
            ib += il;
            F(lo_.ild) = (vb(0) + w * pl_.Ld * il(1)) / pl_.Ld;
            F(lo_.ild + 1) = (vb(1) - w * pl_.Ld * il(0)) / pl_.Ld;
        }
        if (pl_.Cd > 0.0) {
            const Eigen::Vector2d vc = x.segment<2>(lo_.vcd);
            F(lo_.vcd) = (ib(0) + w * pl_.Cd * vc(1)) / pl_.Cd;
            F(lo_.vcd + 1) = (ib(1) - w * pl_.Cd * vc(0)) / pl_.Cd;
        }
    }
    r.i_port = s.i_port;
    r.p_conv = 1.5 * (v_conv(0) * i1(0) + v_conv(1) * i1(1));
    return r;
}

GridConverterCore::Steady GridConverterCore::steady(const Eigen::Vector2d& v_t, const Eigen::Vector2d& i_port) const {
    Steady st;
    const double w = pl_.omega;
    const C j(0.0, 1.0);
    const C vt = cx(v_t);
    C ipre = cx(i_port);
    if (pl_.Ct > 0.0) ipre += j * w * pl_.Ct * vt;
    C idmp(0.0, 0.0), vcd(0.0, 0.0), ild(0.0, 0.0);
    if (pl_.Rd > 0.0 || pl_.Ld > 0.0) {
        C yb(0.0, 0.0);
        if (pl_.Rd > 0.0) yb += 1.0 / pl_.Rd;
        if (pl_.Ld > 0.0) yb += 1.0 / (j * w * pl_.Ld);
        idmp = pl_.Cd > 0.0 ? yb * vt / (1.0 + yb / (j * w * pl_.Cd)) : yb * vt;
        if (pl_.Cd > 0.0) vcd = idmp / (j * w * pl_.Cd);
        if (pl_.Ld > 0.0) ild = (vt - vcd) / (j * w * pl_.Ld);
    }
    ipre += idmp;
    C i1 = ipre, vnode = vt, vc(0.0, 0.0), vcf = vt;
    if (pl_.Cf > 0.0) {
        vnode = vt + (pl_.R2 + j * w * pl_.L2) * ipre;
        vc = vnode / (1.0 + j * w * pl_.Rc * pl_.Cf);
        i1 = ipre + j * w * pl_.Cf * vc;
        if (pl_.L2 > 0.0) vcf = vnode;
    }
    const C vconv = vnode + (pl_.R1 + j * w * pl_.L1) * i1;
    st.v_t = v_t;
    st.i_port = i_port;
    st.i_pre = vx(ipre);
    st.i1 = vx(i1);
    st.vc = vx(vc);
    st.i2 = vx(ipre);
    st.v_cf = vx(vcf);
    st.vcd = vx(vcd);
    st.ild = vx(ild);
    st.v_conv = vx(vconv);
    st.p_conv = 1.5 * (vconv.real() * i1.real() + vconv.imag() * i1.imag());
    return st;
}

void GridConverterCore::initialise(const Steady& s, double theta, const Measured& m, double v_dc, Eigen::VectorXd& x) const {
    if (!pl_.external) x.segment<2>(lo_.i1) = s.i1;
    if (pl_.Cf > 0.0) x.segment<2>(lo_.vc) = s.vc;
    if (pl_.Cf > 0.0 && pl_.L2 > 0.0) x.segment<2>(lo_.i2) = s.i2;
    if (pl_.Cd > 0.0) x.segment<2>(lo_.vcd) = s.vcd;
    if (pl_.Ld > 0.0 && (pl_.Rd > 0.0 || pl_.Ld > 0.0)) x.segment<2>(lo_.ild) = s.ild;
    if (lo_.theta >= 0) x(lo_.theta) = theta;
    if (lo_.theta_pll >= 0) x(lo_.theta_pll) = theta;
    if (lo_.gfm_p >= 0) x(lo_.gfm_p) = m.P;
    if (lo_.gfm_q >= 0) x(lo_.gfm_q) = m.Q;
    if (lo_.gfm_w >= 0) x(lo_.gfm_w) = pl_.omega - nominal();
    if (lo_.gfm_e >= 0) x(lo_.gfm_e) = ct_.gfm.v_nom;
    if (lo_.xi_pll >= 0) {   // the PLL holds the frame speed
        const double ki_pll = ct_.pll ? ct_.pll->getParameters()[1] : 0.0;
        x(lo_.xi_pll) = std::abs(ki_pll) > 1e-18 ? (pl_.omega - nominal()) / ki_pll : 0.0;
    }
    // the command before the delay rotation: v_conv = R(-a) v_cmd
    Eigen::Vector2d v_cmd = s.v_conv;
    const int nd = delayStates();
    if (nd) {
        const double a = pl_.omega * ct_.t_delay, ca = std::cos(a), sa = std::sin(a);
        v_cmd = Eigen::Vector2d(ca * s.v_conv(0) - sa * s.v_conv(1), sa * s.v_conv(0) + ca * s.v_conv(1));
        const Eigen::Vector2d mod = 2.0 * v_cmd / v_dc;
        x.segment(lo_.delay, nd) = -Ad_.colPivHouseholderQr().solve(Bd_ * mod);
    }
    const Eigen::Vector2d v_c = toControl(theta, v_cmd) / m.k_mod;
    const auto* pi = dynamic_cast<const ProportionalIntegralController*>(ct_.occ);
    const double ki_d = pi ? pi->getKi(0) : ct_.occ->getParameters()[1];
    const double ki_q = (pi && pi->getNumberOfSignals() > 1) ? pi->getKi(1) : ki_d;
    const Eigen::Vector2d ff = feed(m, pl_.omega);
    if (std::abs(ki_d) > 1e-18) x(lo_.xi_occ) = (v_c(0) - ff(0)) / ki_d;
    if (std::abs(ki_q) > 1e-18) x(lo_.xi_occ + 1) = (v_c(1) - ff(1)) / ki_q;
}

Eigen::Vector2d GridConverterCore::referencesFor(const Measured& m) const {
    Eigen::Vector2d r = m.i_loop;
    if (ct_.cf_compensation) {
        r(0) -= -pl_.omega * pl_.Cf * m.v_ff(1);
        r(1) -= pl_.omega * pl_.Cf * m.v_ff(0);
    }
    return r;
}

void GridConverterCore::initOuter(const Eigen::Vector2d& i_ref, const Measured& /*m*/, Eigen::VectorXd& x) const {
    auto ki = [](Controller* c) { return c ? c->getParameters()[1] : 0.0; };
    auto put = [&](int idx, double v, double k) { if (idx >= 0) x(idx) = std::abs(k) > 1e-18 ? v / k : 0.0; };
    if (ct_.gfm.type != 0) {   // E = V_nom and v_q = 0 at the operating point: the integrators hold the references
        put(lo_.xi_vac, i_ref(0), ki(ct_.vac));
        put(lo_.xi_vq, i_ref(1), ki(ct_.vac));
        return;
    }
    if (ct_.dloop == DLoop::Power) put(lo_.xi_d, i_ref(0), ki(ct_.d));
    else if (ct_.dloop == DLoop::DcVoltage) put(lo_.xi_d, -i_ref(0), ki(ct_.d));
    if (ct_.qloop == QLoop::Power) put(lo_.xi_q, -i_ref(1), ki(ct_.q));
    else if (ct_.qloop == QLoop::AcVoltage) put(lo_.xi_vac, -i_ref(1), ki(ct_.vac));
    else if (ct_.qloop == QLoop::PowerAndVoltage) {
        if (lo_.xi_vac >= 0) x(lo_.xi_vac) = 0.0;
        put(lo_.xi_q, -i_ref(1), ki(ct_.q));
    }
}

}  // namespace gsc
