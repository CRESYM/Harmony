/**
 * @file TwoLC.cpp
 * @brief Two-level converter. Control walk follows MMC; the plant is a series reactor.
 *
 * State order: PLL (ξ, θ), outer P or Vdc, outer Q or Vac, OCC (ξd, ξq),
 * Padé delay on (m_d, m_q), extras (LCL v_Cf, i_L2; damping v_Cd, i_Ld; measurement filters),
 * then the reactor current (i_d, i_q). The equations are those of gsc::GridConverterCore (q-leading
 * frame); inputs and outputs are mapped to Harmony's mirrored frame (q -> -q).
 * i_dc = 1.5 (v_M . i) / V_dc
 */
#include "TwoLC.h"
#include "Control/Controller/Controller_slot.h"

#include "Solver/Helper_Functions/Differential_equations.h"
#include "network/Bus.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


TwoLC::TwoLC(const std::string& symbol, const std::string& location,
    const std::vector<double>& converter_params)
    : Converter(symbol, location)
{
    if (converter_params.size() < 10) {
        throw std::invalid_argument("2LC converter_params needs 10 values: omega, P, Q, theta, Vm, Pdc, Vdc, L, R, delay.");
    }
    omega_0 = converter_params[0];
    P = converter_params[1];
    Q = converter_params[2];
    theta = converter_params[3];
    V_m = converter_params[4];
    P_dc = converter_params[5];
    V_dc = converter_params[6];
    L_reactor = converter_params[7];
    R_reactor = converter_params[8];
    t_delay = converter_params[9];
    if (converter_params.size() > 10 && converter_params[10] > 0.0) {   // 0 = default (a later optional value is given)
        pade_order = static_cast<int>(std::lround(converter_params[10]));
    }
    if (L_reactor <= 0.0) {
        throw std::invalid_argument("2LC reactor inductance must be positive.");
    }
    if (t_delay != 0.0 && pade_order != 2 && pade_order != 3) {
        throw std::invalid_argument("2LC Padé delay supports orders 2 and 3.");
    }
    if (converter_params.size() > 17) {
        throw std::invalid_argument("2LC converter_params has at most 17 values.");
    }
    const auto opt = [&](size_t k) { return converter_params.size() > k ? converter_params[k] : 0.0; };
    C_f_ = opt(11); L_f2_ = opt(12); R_f2_ = opt(13); R_d_ = opt(14); L_d_ = opt(15); C_d_ = opt(16);
    for (double v : { C_f_, L_f2_, R_f2_, R_d_, L_d_, C_d_ })
        if (!(v >= 0.0)) throw std::invalid_argument("2LC filter values (C_f, L_f2, R_f2, R_damp, L_damp, C_damp) must be >= 0.");
    if ((C_f_ > 0.0) != (L_f2_ > 0.0))
        throw std::invalid_argument("2LC LCL filter needs both C_f and L_f2 (or neither).");
    if (R_f2_ > 0.0 && !hasLCL())
        throw std::invalid_argument("2LC R_f2 needs the LCL filter (C_f, L_f2).");
    if (C_d_ > 0.0 && !hasDamp())
        throw std::invalid_argument("2LC C_damp needs R_damp or L_damp.");
    P_min = -std::abs(P) - 1.0;
    P_max = std::abs(P) + 1.0;
    Q_min = -std::abs(P) - std::abs(Q) - 1.0;
    Q_max = std::abs(P) + std::abs(Q) + 1.0;
    const int channels[F_N] = { 1, 2, 2, 1 };
    for (int id = 0; id < F_N; ++id) filt_[id].channels = channels[id];
    Y_matrix.resize(3, 3);
}

TwoLC::TwoLC(const std::string& symbol, const std::string& location,
    const std::vector<double>& converter_params, const std::vector<double>& controller_params)
    : TwoLC(symbol, location, converter_params)
{
    initController(controller_params);
    finalize();
}

TwoLC::TwoLC(const std::string& symbol, const std::string& location,
    const std::vector<double>& converter_params, const std::vector<double>& controller_params,
    const std::vector<double>& filter_params)
    : TwoLC(symbol, location, converter_params, controller_params)
{
    readFilters(filter_params);
    finalize();
}

const std::vector<std::string>& TwoLC::controllerNames() {
    static const std::vector<std::string> n = {
        "pll", "dc_voltage", "active_power", "ac_voltage", "reactive_power", "energy", "zcc", "occ", "ccc",
        "droop", "gfm", "frequency_droop", "cf_compensation", "voltage_droop" };
    return n;
}

const std::vector<std::string>& TwoLC::filterNames() {
    static const std::vector<std::string> n = { "pll_voltage", "ff_voltage", "power_meter", "voltage_meter" };
    return n;
}

void TwoLC::readFilters(const std::vector<double>& fp) {
    size_t i = 0;
    for (int id = 0; id < F_N; ++id)
        i = filt_[id].read(fp, i, "2LC filter '" + filterNames()[static_cast<size_t>(id)] + "': ", { 0, 4 });
    if (i < fp.size())
        throw std::invalid_argument("2LC filter_params has more values than the 4 filter slots.");
}

void TwoLC::finalize() {
    gsc::GridConverterCore::Layout lo;
    int i = 0;
    if (gfm_.type != 0) {   // GFM angle, voltage loops, then the optional states
        lo.theta = i++; lo.xi_vac = i++; lo.xi_vq = i++;
        if (gfm_.T_r > 0.0) { lo.gfm_p = i++; lo.gfm_q = i++; }
        if (gfm_.type == 2) lo.gfm_w = i++;
        if (gfm_.type == 3) lo.gfm_e = i++;
        if (controls_.count("pll")) { lo.xi_pll = i++; lo.theta_pll = i++; }
    }
    else {
    if (controls_.count("pll")) { lo.xi_pll = i++; lo.theta = i++; }
    if (controls_.count("active_power") || controls_.count("dc_voltage")) lo.xi_d = i++;
    if (controls_.count("reactive_power")) lo.xi_q = i++;
    else if (controls_.count("ac_voltage")) lo.xi_vac = i++;
    }
    lo.xi_occ = i; i += 2;
    const int nd = (t_delay != 0.0) ? 2 * pade_order : 0;
    if (nd) { lo.delay = i; i += nd; }
    if (hasLCL()) { lo.vc = i; i += 2; lo.i2 = i; i += 2; }
    if (C_d_ > 0.0) { lo.vcd = i; i += 2; }
    if (L_d_ > 0.0) { lo.ild = i; i += 2; }
    for (auto& f : filt_) {
        f.base = -1;
        if (!f.on) continue;
        f.base = i;
        i += f.channels * f.statesPerChannel();
    }
    lo.i1 = i; i += 2;
    number_of_states = i;

    gsc::GridConverterCore::Plant pl;
    pl.omega = omega_0;
    pl.L1 = L_reactor; pl.R1 = R_reactor;
    pl.Cf = C_f_; pl.L2 = L_f2_; pl.R2 = R_f2_;
    pl.Rd = R_d_; pl.Ld = L_d_; pl.Cd = C_d_;
    gsc::GridConverterCore::Control c;
    using GC = gsc::GridConverterCore;
    auto ptr = [&](const char* n) { return controls_.count(n) ? controls_.at(n).get() : nullptr; };
    c.pll = ptr("pll");
    c.occ = ptr("occ");
    if (controls_.count("active_power")) { c.dloop = GC::DLoop::Power; c.d = ptr("active_power"); }
    else if (controls_.count("dc_voltage")) { c.dloop = GC::DLoop::DcVoltage; c.d = ptr("dc_voltage"); }
    else c.dloop = GC::DLoop::Follow;
    if (controls_.count("reactive_power")) { c.qloop = GC::QLoop::Power; c.q = ptr("reactive_power"); }
    else if (controls_.count("ac_voltage")) { c.qloop = GC::QLoop::AcVoltage; c.vac = ptr("ac_voltage"); }
    else c.qloop = GC::QLoop::Follow;
    if (gfm_.type != 0) {
        c.gfm = gfm_;
        c.dloop = GC::DLoop::Hold; c.qloop = GC::QLoop::Hold;
        c.vac = ptr("ac_voltage");
    }
    c.k_pf = k_pf_; c.w_pf = w_pf_;
    c.k_vq = k_vq_; c.q_base = q_vq_;
    c.cf_compensation = cf_comp_;
    c.decoupling = true; c.decoupling_pll = true; c.k_ff = 1.0;
    c.t_delay = t_delay; c.pade_order = pade_order;
    core_.configure(pl, lo, c);
}

void TwoLC::initController(const std::vector<double>& controller_params) {
    int i = 0;
    const int np = static_cast<int>(controller_params.size());
    for (const auto& controller_name : controllerNames()) {
        if (i >= np) {
            break;
        }
        if (controller_name == "cf_compensation") {   // enable flag only
            cf_comp_ = controller_params[i] != 0.0;
            i += 1;
            continue;
        }
        if (controller_name == "frequency_droop" || controller_name == "voltage_droop") {   // 1, type 1 (P), kp, n = 1, ref
            if (controller_params[i] == 0.0) { i += 1; continue; }
            if (i + 4 >= np || controller_params[i + 1] != 1.0 || controller_params[i + 3] != 1.0)
                throw std::invalid_argument("2LC " + controller_name + " is a P block: 1, 1, kp, 1, ref.");
            if (controller_name == "frequency_droop") { k_pf_ = controller_params[i + 2]; w_pf_ = controller_params[i + 4]; }
            else { k_vq_ = controller_params[i + 2]; q_vq_ = controller_params[i + 4]; }
            i += 5;
            continue;
        }
        if (!static_cast<bool>(controller_params[i])) {
            i += 1;
            continue;
        }
        if (controller_name == "gfm") {   // 1, 0, k_f, k_v, 6, type, T_r, tau_f, damping, k2, tau_v
            if (i + 10 >= np || controller_params[i + 4] != 6.0)
                throw std::invalid_argument("2LC gfm: kp (rad/s per W), ki (V per var), ref = [type, T_r, tau_f, damping, k2, tau_v].");
            gfm_.k_f = controller_params[i + 2]; gfm_.k_v = controller_params[i + 3];
            gfm_.type = static_cast<int>(std::lround(controller_params[i + 5]));
            gfm_.T_r = controller_params[i + 6]; gfm_.tau_f = controller_params[i + 7];
            gfm_.k_d = controller_params[i + 8]; gfm_.k2 = controller_params[i + 9]; gfm_.tau_v = controller_params[i + 10];
            if (gfm_.type < 1 || gfm_.type > 3)
                throw std::invalid_argument("2LC gfm type (ref[0]) is 1 (droop), 2 (VSM) or 3 (dVOC).");
            i += 11;
            continue;
        }
        if (controller_name == "energy" || controller_name == "zcc" || controller_name == "ccc"
            || controller_name == "droop") {
            throw std::invalid_argument("2LC has no arm energy, circulating current or DC droop loop.");
        }
        controls_[controller_name] = readControllerSlot(controller_params, i, "2LC " + controller_name, false).make(controller_name);
    }
    if (i < np)
        throw std::invalid_argument("2LC controller_params has more values than the controller slots.");
    if (gfm_.type != 0) {
        if (!controls_.count("ac_voltage"))
            throw std::invalid_argument("2LC gfm needs ac_voltage (the PI of the d and q voltage loops).");
        if (controls_.count("active_power") || controls_.count("reactive_power") || controls_.count("dc_voltage"))
            throw std::invalid_argument("2LC gfm excludes the active-power, reactive-power and DC-voltage loops.");
        if (k_pf_ != 0.0 || k_vq_ != 0.0)
            throw std::invalid_argument("2LC gfm has its own droops (kp, ki); frequency_droop and voltage_droop are for the PLL-based control.");
        if (gfm_.k_d != 0.0 && !controls_.count("pll"))
            throw std::invalid_argument("2LC gfm damping (ref[3]) needs the pll as frequency sensor.");
    }
    if (k_pf_ != 0.0 && !(controls_.count("pll") && controls_.count("active_power")))
        throw std::invalid_argument("2LC frequency_droop needs the PLL and the active-power loop.");
    if (k_vq_ != 0.0 && !controls_.count("ac_voltage"))
        throw std::invalid_argument("2LC voltage_droop needs the AC-voltage loop.");
    if (cf_comp_ && !hasLCL())
        throw std::invalid_argument("2LC cf_compensation needs the LCL filter (C_f, L_f2).");
    if (controls_.count("dc_voltage") && controls_.count("active_power")) {
        throw std::invalid_argument("2LC cannot enable DC voltage and active power together.");
    }
    if (controls_.count("ac_voltage") && controls_.count("reactive_power")) {
        throw std::invalid_argument("2LC cannot enable AC voltage and reactive power together.");
    }
    if (!controls_.count("occ")) {
        throw std::invalid_argument("2LC requires the output-current loop.");
    }
}

void TwoLC::update_operating_point(double Vm, double theta_new, double Pac, double Qac, double Vdc, double Pdc) {
    V_m = Vm;
    theta = theta_new;
    P = Pac;
    Q = Qac;
    V_dc = Vdc;
    P_dc = Pdc;
    if (controls_.count("dc_voltage")) controls_["dc_voltage"]->setReference({ Vdc });
    // with the P-f droop the loop regulates P + k (dw - dw0): at dw = 0 the reference holds the droop term
    if (controls_.count("active_power")) controls_["active_power"]->setReference({ Pac - k_pf_ * w_pf_ });
    if (controls_.count("reactive_power")) controls_["reactive_power"]->setReference({ Qac });
    // The voltage loop acts on v_d: |v| in the PLL frame, v cos(theta) without a PLL.
    if (controls_.count("ac_voltage"))   // with the Q-V droop the reference holds the droop term at Q
        controls_["ac_voltage"]->setReference({ (controls_.count("pll") ? Vm : Vm * std::cos(theta_new)) - k_vq_ * (q_vq_ - Qac) });
}

Eigen::Vector3d TwoLC::operatingInput() const {
    return Eigen::Vector3d(V_dc, V_m * std::cos(theta), -V_m * std::sin(theta));
}

// Measurements at the control point: C_f with the grid-side current (LCL), else the terminal with the reactor current.
gsc::GridConverterCore::Measured TwoLC::measure(const gsc::GridConverterCore::Signals& s, double vdc,
    const Eigen::VectorXd& x, Eigen::VectorXd* F) const {
    gsc::GridConverterCore::Measured m;
    const Eigen::Vector2d& vm = hasLCL() ? s.v_cf : s.v_t;
    const Eigen::Vector2d& im = hasLCL() ? s.i2 : s.i1;
    const Eigen::Vector2d& vc = hasLCL() ? s.v_cf_c : s.v_t_c;
    const double Pm = 1.5 * (vm(0) * im(0) + vm(1) * im(1));
    const double Qm = 1.5 * (vm(1) * im(0) - vm(0) * im(1));
    Eigen::VectorXd dummy;
    Eigen::VectorXd& Fr = F ? *F : dummy;
    auto ap = [&](int id, int ch, double u) {
        if (!filt_[id].on) return u;
        if (F) return filt_[id].apply(ch, x, u, Fr);
        return filt_[id].out(ch, x, u);
    };
    m.P = ap(F_PQ, 0, Pm);
    m.Q = ap(F_PQ, 1, Qm);
    double vq_pll = vc(1);
    const int theta_pll = core_.layout().theta_pll;
    if (theta_pll >= 0) {   // GFM with the PLL as frequency sensor: v_q in the PLL's own frame
        const double d = x(theta_pll) - s.theta;
        vq_pll = -std::sin(d) * vc(0) + std::cos(d) * vc(1);
    }
    m.v_pll_q = ap(F_PLL, 0, vq_pll);
    m.v_ff = Eigen::Vector2d(ap(F_FF, 0, vc(0)), ap(F_FF, 1, vc(1)));
    m.V_ac = ap(F_VM, 0, vc(0));
    m.i_loop = s.i1_c;
    m.V_dc = vdc;
    return m;
}

TwoLC::Evaluation TwoLC::evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
    requireControls();
    Evaluation out;
    out.F = Eigen::VectorXd::Zero(number_of_states);
    double Vdc = u(0);
    if (std::abs(Vdc) < 1e-6) {
        Vdc = (std::abs(V_dc) > 1e-6) ? V_dc : 1.0;
    }
    const Eigen::Vector2d v_t(u(1), -u(2));   // mirrored -> q-leading
    const auto r = core_.evaluate(x, v_t, Vdc, out.F,
        [&](const gsc::GridConverterCore::Signals& s) { return measure(s, u(0), x, &out.F); });
    last_vMd_ = r.v_conv(0);
    last_vMq_ = r.v_conv(1);
    out.y << r.p_conv / Vdc, r.i_port(0), -r.i_port(1);
    return out;
}

Eigen::MatrixXd TwoLC::computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
    return evaluate(x, u).F;
}

void TwoLC::requireControls() const {
    if (!core_.control().occ)
        throw std::runtime_error("2LC '" + element_symbol + "' has no control loops: give the \"controllers\" block "
            "(at least \"occ\").");
}

void TwoLC::solveEquilibrium() {
    requireControls();
    const Eigen::Vector3d u = operatingInput();
    const Eigen::Vector2d v_t(u(1), -u(2));
    const double denom = v_t.squaredNorm();
    if (denom < 1e-6) {
        throw std::runtime_error("2LC voltage magnitude is too small.");
    }
    // terminal current for the exported P, Q (q-leading frame)
    const Eigen::Vector2d i_port(
        (2.0 / 3.0) * (v_t(0) * P + v_t(1) * Q) / denom,
        (2.0 / 3.0) * (v_t(1) * P - v_t(0) * Q) / denom);
    const gsc::GridConverterCore::Steady st = core_.steady(v_t, i_port);
    const Eigen::Vector2d vm = hasLCL() ? st.v_cf : v_t;
    const Eigen::Vector2d im = hasLCL() ? st.i2 : st.i1;
    const bool gfm = gfm_.type != 0;
    const bool pll = controls_.count("pll") > 0;
    const double th = gfm ? std::atan2(vm(1), vm(0)) : !pll ? 0.0 : (hasExtras() ? std::atan2(vm(1), vm(0)) : theta);
    const double Pm = 1.5 * vm.dot(im), Qm = 1.5 * (vm(1) * im(0) - vm(0) * im(1));
    if (gfm) {   // the references are the operating point: E = V_nom, v_q = 0
        gsc::GridConverterCore::Gfm& g = core_.control().gfm;
        g.p_ref = Pm; g.q_ref = Qm; g.v_nom = vm.norm();
    }
    else if (hasExtras()) {
        // The references hold the operating point at the control point (C_f): they replace the given ones. A
        // given reference that is neither the terminal operating point (what update_operating_point sets) nor
        // the value set here before is not used: say so.
        const double tolS = 1e-6 * std::max(1.0, std::hypot(P, Q)), tolV = 1e-6 * std::max(1.0, V_m);
        auto setRef = [&](const char* name, int k, double value, double terminal, double tol) {
            if (!controls_.count(name)) return;
            const double old = controls_[name]->getReference()[0];
            if (std::abs(old - value) > tol && std::abs(old - terminal) > tol && !(ref_set_[k] && std::abs(old - ref_value_[k]) <= tol))
                std::cerr << "[WARN] 2LC '" << element_symbol << "': " << name << " ref " << old
                          << " is not used; with the LCL or damping branch the equilibrium sets it to " << value
                          << " (operating point at the control point; terminal value " << terminal << ").\n";
            controls_[name]->setReference({ value });
            ref_set_[k] = true;
            ref_value_[k] = value;
        };
        // P-f droop: the loop regulates P + k (dw - dw0), at dw = 0 the reference holds -k dw0
        setRef("active_power", 0, Pm - k_pf_ * w_pf_, P - k_pf_ * w_pf_, tolS);
        setRef("reactive_power", 1, Qm, Q, tolS);
        setRef("ac_voltage", 2, (pll ? vm.norm() : vm(0)) - k_vq_ * (q_vq_ - Qm),
            (pll ? V_m : V_m * std::cos(theta)) - k_vq_ * (q_vq_ - Q), tolV);
    }
    gsc::GridConverterCore::Measured m;
    const Eigen::Vector2d vc = gsc::toControl(th, vm);
    m.v_ff = vc;
    m.v_pll_q = vc(1);
    m.i_loop = gsc::toControl(th, st.i1);
    m.P = Pm;
    m.Q = Qm;
    m.V_ac = vc(0);
    m.V_dc = u(0);
    Eigen::VectorXd x = Eigen::VectorXd::Zero(number_of_states);
    core_.initialise(st, th, m, u(0), x);
    core_.initOuter(core_.referencesFor(m), m, x);
    filt_[F_PLL].init(0, vc(1), x);
    filt_[F_FF].init(0, vc(0), x);
    filt_[F_FF].init(1, vc(1), x);
    filt_[F_VM].init(0, vc(0), x);
    filt_[F_PQ].init(0, Pm, x);
    filt_[F_PQ].init(1, Qm, x);

    Evaluation eq = evaluate(x, u);
    const double scale = 1e-4 * std::max(1.0, i_port.norm());
    for (int it = 0; it < 8 && eq.F.norm() > scale * 1e-3 && (hasExtras() || anyFilter() || gfm); ++it) {
        // Newton polish (the analytic point is exact up to rounding)
        RHSFunc rhs = [this](double, const Eigen::VectorXd& xx, const Eigen::VectorXd& uu) {
            return computeStateDerivatives(xx, uu);
        };
        auto [A, B] = computeJacobians(rhs, x, u);
        (void)B;
        x -= A.colPivHouseholderQr().solve(eq.F);
        eq = evaluate(x, u);
    }
    if (eq.F.norm() > 1e-4 * std::max(1.0, hasExtras() ? i_port.norm() : 1.0)) {
        throw std::runtime_error("[2LC::solveEquilibrium] '" + element_symbol + "' residual " + std::to_string(eq.F.norm())
            + (gfm || hasExtras() ? std::string()
                : std::string(": the outer-loop references must hold the operating point (active_power: P_nom - kp * ref "
                    "of frequency_droop; reactive_power: Q_nom; ac_voltage: V_ac, with voltage_droop less kp (ref - Q_nom)), "
                    "or the OPF must set them")));
    }
    equilibrium_ = x;
    operating_input_ = u;
    eq_out_ = eq.y.tail<2>();
    eq_vM_ = Eigen::Vector2d(last_vMd_, last_vMq_);   // converter voltage of this equilibrium (equilibriumCurrents)
}

Eigen::VectorXd TwoLC::hssMeanInput() const {
    if (operating_input_.size() >= 3) return Eigen::VectorXd(operating_input_.head(3));
    return Eigen::VectorXd(operatingInput());
}

DynamicDevice::Linearisation TwoLC::hssLinearise(const Eigen::VectorXd& x0, const Eigen::VectorXd& u0v, bool outputs) {
    const Eigen::Vector3d u0 = u0v.head(3);
    RHSFunc rhs = [this](double, const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
        return computeStateDerivatives(x, u);
    };
    Linearisation L;
    // central step 1e-5 (relative above 1): the equations are linear or quadratic in the states, and a
    // smaller step loses digits to the cancellation in the reactor and filter equations
    auto [A, B] = computeJacobians(rhs, x0, u0, 0.0, 1e-5);
    L.A = A;
    L.B = B;
    if (!outputs) return L;

    // C and D by central differences with the steps of computeJacobians (states 1e-5 max(1, |x|), inputs
    // 1e-5 of the largest input), so that the outputs are as accurate as A and B
    const int n = static_cast<int>(x0.size());
    const double eps = 1e-5;
    L.C = Eigen::MatrixXd::Zero(3, n);
    for (int k = 0; k < n; ++k) {
        const double h = eps * std::max(1.0, std::abs(x0(k)));
        Eigen::VectorXd xp = x0, xm = x0;
        xp(k) += h;
        xm(k) -= h;
        const Eigen::Vector3d dy = evaluate(xp, u0).y - evaluate(xm, u0).y;
        L.C.col(k) = dy / (2.0 * h);
    }
    double u_scale = 1.0;
    for (int k = 0; k < 3; ++k) u_scale = std::max(u_scale, std::abs(u0(k)));
    L.D = Eigen::MatrixXd::Zero(3, 3);
    for (int k = 0; k < 3; ++k) {
        const double h = eps * u_scale;
        Eigen::Vector3d up = u0, um = u0;
        up(k) += h;
        um(k) -= h;
        const Eigen::Vector3d dy = evaluate(x0, up).y - evaluate(x0, um).y;
        L.D.col(k) = dy / (2.0 * h);
    }
    return L;
}

void TwoLC::computeABCD() {
    if (equilibrium_.size() == 0) {
        throw std::runtime_error("[2LC::computeABCD] No equilibrium state.");
    }
    const Linearisation L = hssLinearise(equilibrium_, hssMeanInput(), true);
    A_ = L.A;
    B_ = L.B;
    C_ = L.C;
    D_ = L.D;
}

void TwoLC::warnModulationOnce(const char* where)
{
    // v_M = m V_dc / 2: a sinusoidal reference reaches the DC rails at m = 1, a reference with a zero-sequence
    // component (third harmonic, space-vector modulation) at 2/sqrt(3). The averaged model has no such limit and
    // no modulation scheme: the operating point solves, and nothing clips it in a time-domain run. Once per device.
    if (modulation_warned_ || equilibrium_.size() == 0) return;
    const double m = modulationIndex();
    if (!std::isfinite(m) || !(m > 1.0)) return;
    modulation_warned_ = true;
    const double lim3 = 2.0 / std::sqrt(3.0);
    std::cerr << "[WARN] 2LC " << element_symbol << ": the " << where << " needs a modulation index of " << m
              << " (peak, 2 |v_M| / V_dc). "
              << (m > lim3 ? "No modulation reaches it (limit 1 for a sinusoidal reference, 1.155 with a third harmonic "
                             "or space-vector modulation): a converter cannot hold this point."
                           : "Above 1 a sinusoidal reference leaves the linear range; up to 1.155 the point needs a third "
                             "harmonic or space-vector modulation.")
              << " The averaged model carries it and does not limit the converter voltage. Raise V_dc or lower the "
              << "AC voltage at the converter." << std::endl;
}

std::vector<std::vector<std::complex<double>>> TwoLC::compute_y_parameters(double frequency) {
    warnModulationOnce("frequency-domain operating point");
    const int n = static_cast<int>(A_.rows());
    std::vector<std::vector<std::complex<double>>> Y_val(3, std::vector<std::complex<double>>(3, { 0.0, 0.0 }));
    if (n == 0) {
        return Y_val;
    }
    const std::complex<double> s(0.0, 2.0 * M_PI * frequency);
    const Eigen::MatrixXcd Y = ss_response_.evaluate(A_, B_, C_, D_, s);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            Y_val[r][c] = Y(r, c);
        }
    }
    return Y_val;
}

void TwoLC::printElementValues() {
    Element::printElementInfo();
    std::cout << "2LC reactor L=" << L_reactor << " H, R=" << R_reactor
        << " ohm, delay=" << t_delay << " s, Padé " << pade_order << "\n";
    if (hasLCL())
        std::cout << "  LCL C_f=" << C_f_ << " F, L_f2=" << L_f2_ << " H, R_f2=" << R_f2_ << " ohm\n";
    if (hasDamp())
        std::cout << "  damping R=" << R_d_ << " ohm || L=" << L_d_ << " H, C=" << C_d_ << " F\n";
    if (k_pf_ != 0.0) std::cout << "  P-f droop " << k_pf_ << " W/(rad/s)\n";
    if (k_vq_ != 0.0) std::cout << "  Q-V droop " << k_vq_ << " V/var (Q ref " << q_vq_ << " var)\n";
    if (cf_comp_) std::cout << "  C_f current compensation\n";
    if (gfm_.type != 0)
        std::cout << "  GFM " << (gfm_.type == 1 ? "droop" : gfm_.type == 2 ? "VSM" : "dVOC") << ": P-f " << gfm_.k_f
            << " rad/s per W, Q-V " << gfm_.k_v << " V/var, T_r " << gfm_.T_r << " s\n";
}


// ---------------------------------------------------------------------------------------------
// DQsym current injection (same scheme as RES_base): the network sees a current source u_inj in
// parallel with a Norton conductance G_N; u_inj = i_converter + G_N v, so G_N cancels in steady state
// and only makes the terminal node well defined. The converter states are integrated with a
// slightly damped trapezoidal rule on the state Jacobian at the operating point.
// ---------------------------------------------------------------------------------------------
std::vector<RCP<const Basic>> TwoLC::getVirtualInputSymbols() const
{
    std::vector<RCP<const Basic>> syms;
    for (int p = 0; p < 3; ++p)
        syms.push_back(symbol("u_inj_" + element_symbol + "_" + std::to_string(p)));
    if (td_dc_coupled_)   // DC current, three equal copies (zero sequence), each a third of i_dc
        for (int p = 0; p < 3; ++p)
            syms.push_back(symbol("u_idc_" + element_symbol + "_" + std::to_string(p)));
    return syms;
}

void TwoLC::tdNorton()
{
    // The converter current is computed from the terminal voltage of the previous step. The network
    // returns G_N (v_k - v_{k+1}) of it, a backward-Euler capacitor of G_N dt: with G_N equal to the
    // step admittance of the reactor, theta dt / (L + theta dt R), the pair is the theta-rule of the
    // reactor and no capacitor is added. (A larger G_N would add tens of nF at the terminal, which with the
    // grid inductance gives a kHz resonance that the delayed current loop makes unstable at small steps.)
    if (hasExtras() && td_gn_dt_ > 0.0) {
        // Filter or damping branch at the terminal: the step admittance of the whole model,
        // -d i_out / d v over one theta step, (theta dt C (I - theta dt A)^-1 B + D), mean of the diagonal.
        if (equilibrium_.size() != number_of_states) solveEquilibrium();
        if (A_.rows() != number_of_states) computeABCD();
        const double th = 0.55, h = th * td_gn_dt_;
        const Eigen::MatrixXd Mx = Eigen::MatrixXd::Identity(number_of_states, number_of_states) - h * A_;
        const Eigen::MatrixXd S = Mx.partialPivLu().solve(B_.rightCols(2));
        const Eigen::Matrix2d Ystep = h * C_.bottomRows(2) * S + D_.bottomRightCorner(2, 2);
        const double g = -0.5 * (Ystep(0, 0) + Ystep(1, 1));
        if (std::isfinite(g) && g > 0.0) {
            td_gn_ = g;
            return;
        }
    }
    if (td_gn_dt_ > 0.0 && L_reactor > 0.0) {
        const double th = 0.55;
        td_gn_ = th * td_gn_dt_ / (L_reactor + th * td_gn_dt_ * R_reactor);
        return;
    }
    // without a step: at least the operating-point current per volt (|S| / (1.5 |V|^2)), and a tenth of the reactor admittance
    const double v2 = V_m * V_m;
    const double zr = std::abs(std::complex<double>(R_reactor + R_f2_, omega_0 * (L_reactor + L_f2_)));
    td_gn_ = v2 > 0.0 ? std::hypot(P, Q) / (1.5 * v2) : 0.0;
    if (zr > 0.0) td_gn_ = std::max(td_gn_, 0.1 / zr);
}

void TwoLC::writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices,
    int /*location*/, std::map<Element*, std::vector<RCP<const Basic>>>& /*symbol_map*/)
{
    Bus* bus = nullptr;
    Bus* dcBus = nullptr;
    for (auto& [b, terminal] : connections) {
        if (terminal == 1) bus = b;
        if (terminal == 2) dcBus = b;
    }
    if (!bus || bus_indices.count(bus) == 0) return;
    const int base = bus_indices[bus];
    const int rhs = static_cast<int>(matrix.ncols()) - 1;
    const auto u = getVirtualInputSymbols();
    tdNorton();
    for (int p = 0; p < 3; ++p) {
        const int r = base + p;
        matrix.set(r, rhs, addSym(matrix.get(r, rhs), u[static_cast<size_t>(p)]));
        if (td_gn_ > 0.0) matrix.set(r, r, addSym(matrix.get(r, r), real_double(td_gn_)));
    }
    if (td_dc_coupled_ && u.size() == 6 && dcBus && !dcBus->isGround() && bus_indices.count(dcBus)) {
        // i_dc leaves DC+ and returns at DC- (KCL right-hand side = current injected into the node).
        // Its direct response to V_dc (through the modulation m = 2 v_M / V_dc and the feed-through of
        // the Pade delay, about -P / V_dc^2) is stamped as a conductance G_dc, and the virtual input
        // carries i_dc - G_dc v_dc of the previous step. Explicitly, a DC node held only by a load
        // resistance (the MMC arms are a current source within a step) had a loop gain of about 16.
        if (equilibrium_.size() != number_of_states) solveEquilibrium();
        {
            const Eigen::Vector3d u0 = operatingInput();
            const double h = 1e-4 * std::max(1.0, std::abs(u0(0)));
            Eigen::Vector3d up = u0, um = u0;
            up(0) += h; um(0) -= h;
            td_gdc_ = (evaluate(equilibrium_, up).y(0) - evaluate(equilibrium_, um).y(0)) / (2.0 * h);
            if (!std::isfinite(td_gdc_)) td_gdc_ = 0.0;
        }
        const int dcp = bus_indices[dcBus];
        const bool twoPins = dcBus->getPinNumber() >= 2;
        const RCP<const Basic> idc = div(add(add(u[3], u[4]), u[5]), integer(3));
        matrix.set(dcp, rhs, addSym(matrix.get(dcp, rhs), neg(idc)));
        if (twoPins) matrix.set(dcp + 1, rhs, addSym(matrix.get(dcp + 1, rhs), idc));
        if (td_gdc_ != 0.0) {
            const RCP<const Basic> g = real_double(td_gdc_);
            matrix.set(dcp, dcp, addSym(matrix.get(dcp, dcp), g));
            if (twoPins) {
                matrix.set(dcp + 1, dcp + 1, addSym(matrix.get(dcp + 1, dcp + 1), g));
                matrix.set(dcp, dcp + 1, addSym(matrix.get(dcp, dcp + 1), neg(g)));
                matrix.set(dcp + 1, dcp, addSym(matrix.get(dcp + 1, dcp), neg(g)));
            }
        }
    }
}

void TwoLC::simulateInputStep(const std::vector<MatrixXcd>& /*states*/, int nKeep,
    std::vector<MatrixXcd>& out) const
{
    const size_t groups = td_dc_coupled_ ? 2 : 1;
    if (out.size() != groups) out.resize(groups);
    for (auto& M : out) {
        if (M.rows() != 3 || M.cols() != nKeep) M = MatrixXcd::Zero(3, nKeep);
        else M.setZero();
    }
    if (nKeep > 1) out[0](0, 1) = td_i_;   // positive-sequence fundamental
    if (td_dc_coupled_ && nKeep > 0) out[1](2, 0) = td_idc_ - td_gdc_ * td_vdc_;   // zero sequence, harmonic 0
}

void TwoLC::tdUpdateInjection(const Eigen::VectorXd& x)
{
    // terminal current of the model (mirrored frame): reactor, or grid-side inductor less the damping branch
    const Eigen::Vector3d u(td_dc_coupled_ ? td_vdc_ : V_dc, td_v_.real(), -td_v_.imag());
    const Eigen::Vector3d y = evaluate(x, u).y;
    td_port_ = std::complex<double>(y(1), -y(2));
    td_i_ = td_port_ + td_gn_ * td_v_;
}

std::complex<double> TwoLC::dqInjectionVoltage() const
{
    const Eigen::Vector3d u = operatingInput();
    return { u(1), -u(2) };
}

void TwoLC::dqInjectionStart(double dt)
{
    if (equilibrium_.size() != number_of_states) solveEquilibrium();
    if (A_.rows() != number_of_states) computeABCD();
    warnModulationOnce("DQsym steady-state start");
    tdNorton();
    td_x_ = equilibrium_;
    td_v_ = dqInjectionVoltage();
    tdUpdateInjection(td_x_);
    td_vdc_ = V_dc;
    td_idc_ = evaluate(td_x_, operatingInput()).y(0);
    const double theta = 0.55;   // as RES_base: stiff modes decay, close to second-order accurate (also in tdNorton)
    td_lu_.compute(Eigen::MatrixXd::Identity(A_.rows(), A_.cols()) - theta * dt * A_);
    td_dt_ = dt;
}

void TwoLC::dqInjectionStep(double dt, std::complex<double> v_pos)
{
    if (td_x_.size() == 0 || dt != td_dt_) dqInjectionStart(dt);
    td_v_ = v_pos;
    const Eigen::Vector3d u(td_dc_coupled_ ? td_vdc_ : V_dc, v_pos.real(), -v_pos.imag());
    const Eigen::VectorXd f = evaluate(td_x_, u).F;
    td_x_ += td_lu_.solve(dt * f);
    tdUpdateInjection(td_x_);
    td_idc_ = evaluate(td_x_, u).y(0);
}

void TwoLC::dqInjectionSetOperatingPoint(std::complex<double> V)
{
    update_operating_point(std::abs(V), std::arg(V), P, Q, V_dc, P_dc);
    solveEquilibrium();
    computeABCD();
}

void TwoLC::dqInjectionSetOperatingPointPQ(std::complex<double> V, std::complex<double> S)
{
    update_operating_point(std::abs(V), std::arg(V), S.real(), S.imag(), V_dc, S.real());
    solveEquilibrium();
    computeABCD();
}

bool TwoLC::dqLinearizeAt(const Eigen::VectorXd& x, const Eigen::VectorXd& u)
{
    if (x.size() != number_of_states || u.size() < 3) return false;
    equilibrium_ = x;
    operating_input_ = u.head(3);
    eq_out_ = evaluate(x, operating_input_).y.tail<2>();
    eq_vM_ = Eigen::Vector2d(last_vMd_, last_vMq_);
    computeABCD();
    return true;
}

std::vector<std::string> TwoLC::stateLabels() const
{
    std::vector<std::string> L(static_cast<size_t>(number_of_states));
    for (int k = 0; k < number_of_states; ++k) L[static_cast<size_t>(k)] = "x" + std::to_string(k + 1);
    auto set = [&](int i, const std::string& s) { if (i >= 0 && i < number_of_states) L[static_cast<size_t>(i)] = s; };
    auto set2 = [&](int i, const std::string& s) { if (i >= 0) { set(i, s + "_d"); set(i + 1, s + "_q"); } };
    const auto& lo = core_.layout();
    set(lo.xi_pll, "pll_xi");
    set(lo.theta, gfm_.type != 0 ? "gfm_theta" : "pll_theta");
    set(lo.theta_pll, "pll_theta");
    set(lo.xi_d, controls_.count("dc_voltage") ? "dc_voltage_xi" : "active_power_xi");
    set(lo.xi_q, "reactive_power_xi");
    set(lo.xi_vac, gfm_.type != 0 ? "ac_voltage_xi_d" : "ac_voltage_xi");
    set(lo.xi_vq, "ac_voltage_xi_q");
    set(lo.gfm_p, "gfm_P_f");
    set(lo.gfm_q, "gfm_Q_f");
    set(lo.gfm_w, "gfm_dw");
    set(lo.gfm_e, "gfm_E");
    set2(lo.xi_occ, "occ_xi");
    if (lo.delay >= 0) for (int k = 0; k < core_.delayStates(); ++k) set(lo.delay + k, "t_d_" + std::to_string(k + 1));
    set2(lo.vc, "v_Cf");
    set2(lo.i2, "i_L2");
    set2(lo.vcd, "v_Cd");
    set2(lo.ild, "i_Ld");
    for (int id = 0; id < F_N; ++id) {
        const Filter& f = filt_[id];
        if (!f.on || f.base < 0) continue;
        const int n = f.channels * f.statesPerChannel();
        for (int k = 0; k < n; ++k) set(f.base + k, "filter_" + filterNames()[static_cast<size_t>(id)] + "_" + std::to_string(k + 1));
    }
    set2(lo.i1, "i_L1");
    return L;
}
