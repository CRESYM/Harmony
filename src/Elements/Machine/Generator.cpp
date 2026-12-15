/**
 * @file Generator.cpp
 * @brief Synchronous generator: PSCAD-style dq machine with exciter and governor.
 */
#include "Generator.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {
constexpr double kPiSg = 3.14159265358979323846;
}

Generator::Generator(const std::string& symbol, const std::string& location, double V_setpoint,
    const SgMachineData& machine, const SgExciterData& exciter, const SgGovernorData& governor,
    const SgOperatingPoint& op, const SgPssData& pss)
    : RES_base(symbol, location), m_(machine), sg_controls_(exciter, governor, pss), op_(op), v_setpoint_(V_setpoint)
{
    if (m_.V_ll <= 0.0) m_.V_ll = V_setpoint;
    if (v_setpoint_ <= 0.0) v_setpoint_ = m_.V_ll;
    validate();
    vbase_ = m_.V_ll * std::sqrt(2.0 / 3.0);
    ibase_ = m_.S / (1.5 * vbase_);
    wb_ = 2.0 * kPiSg * m_.f;
    if (op_.Vm <= 0.0) op_.Vm = vbase_ * v_setpoint_ / m_.V_ll;
    deriveCircuit();
    buildLayout();
    Y_matrix.resize(2, 2);   // dq admittance (writeFile / stability use its size)
}

Generator::Generator(const std::string& symbol, const std::string& location, int pins, double V,
    const std::vector<double>& values)
    : Generator(symbol, location, V, [V] { SgMachineData m; m.V_ll = V; return m; }(),
        SgExciterData{}, SgGovernorData{}, SgOperatingPoint{})
{
    (void)values;   // legacy R_f, T_f, X_d of a phasor model: ignored
    rating_from_opf_ = true;   // no machine data given: rated from the OPF limits once they are set
    if (pins != 3)
        throw std::invalid_argument("[Generator] '" + symbol + "': the synchronous generator is three-phase (pins = 3).");
}

void Generator::validate() const
{
    auto bad = [&](const std::string& what) {
        throw std::invalid_argument("[Generator] '" + element_symbol + "': " + what);
    };
    if (m_.S <= 0.0 || m_.V_ll <= 0.0 || m_.f <= 0.0) bad("S_MVA, V_kV and f_Hz must be > 0");
    if (m_.Ra < 0.0 || m_.Xl <= 0.0 || m_.H <= 0.0) bad("Ra >= 0, Xl > 0 and H > 0 are required");
    if (!(m_.Xd > m_.Xd_p && m_.Xd_p > m_.Xd_pp && m_.Xd_pp > m_.Xl))
        bad("d-axis reactances must satisfy Xd > Xd' > Xd'' > Xl");
    if (m_.Xq_p > 0.0) {
        if (!(m_.Xq > m_.Xq_p && m_.Xq_p > m_.Xq_pp && m_.Xq_pp > m_.Xl))
            bad("q-axis reactances must satisfy Xq > Xq' > Xq'' > Xl");
        if (m_.Tq0_p <= m_.Tq0_pp || m_.Tq0_pp <= 0.0) bad("Tq0' > Tq0'' > 0 is required with two q-axis dampers");
    }
    else if (!(m_.Xq > m_.Xq_pp && m_.Xq_pp > m_.Xl))
        bad("q-axis reactances must satisfy Xq > Xq'' > Xl");
    if (m_.Td0_p <= m_.Td0_pp || m_.Td0_pp <= 0.0 || (m_.Xq_p <= 0.0 && m_.Tq0_pp <= 0.0))
        bad("open-circuit time constants must satisfy Td0' > Td0'' > 0 and Tq0'' > 0");
    sg_controls_.validate(element_symbol);
}

void Generator::deriveCircuit()
{
    // Classical conversion of the standard data (Kundur, Sec. 4.2; PSCAD "standard data"):
    // X' = Xl + Lad||Lfd, X'' = Xl + Lad||Lfd||L1d, T' = (Lad+Lfd)/(wb Rfd),
    // T'' = (L1d + Lad||Lfd)/(wb R1d), all open-circuit; same in the q axis.
    auto par = [](double a, double b) { return a * b / (a + b); };
    c_.Ll = m_.Xl;
    c_.Lad = m_.Xd - m_.Xl;
    c_.Laq = m_.Xq - m_.Xl;
    const double a1 = m_.Xd_p - m_.Xl;
    c_.Lfd = c_.Lad * a1 / (c_.Lad - a1);
    const double a2 = m_.Xd_pp - m_.Xl;
    c_.L1d = 1.0 / (1.0 / a2 - 1.0 / c_.Lad - 1.0 / c_.Lfd);
    c_.Rfd = (c_.Lad + c_.Lfd) / (wb_ * m_.Td0_p);
    c_.R1d = (c_.L1d + par(c_.Lad, c_.Lfd)) / (wb_ * m_.Td0_pp);
    if (m_.Xq_p > 0.0) {
        c_.q_dampers = 2;
        const double b1 = m_.Xq_p - m_.Xl;
        c_.L1q = c_.Laq * b1 / (c_.Laq - b1);
        const double b2 = m_.Xq_pp - m_.Xl;
        c_.L2q = 1.0 / (1.0 / b2 - 1.0 / c_.Laq - 1.0 / c_.L1q);
        c_.R1q = (c_.Laq + c_.L1q) / (wb_ * m_.Tq0_p);
        c_.R2q = (c_.L2q + par(c_.Laq, c_.L1q)) / (wb_ * m_.Tq0_pp);
    }
    else {
        c_.q_dampers = 1;
        const double b2 = m_.Xq_pp - m_.Xl;
        c_.L1q = c_.Laq * b2 / (c_.Laq - b2);
        c_.R1q = (c_.Laq + c_.L1q) / (wb_ * m_.Tq0_pp);
    }
    if (!(c_.Lfd > 0 && c_.L1d > 0 && c_.L1q > 0 && (c_.q_dampers == 1 || c_.L2q > 0)))
        throw std::invalid_argument("[Generator] '" + element_symbol
            + "': the standard data give a non-physical equivalent circuit (negative leakage).");

    // flux = M * [-i_stator; i_rotor...]
    Eigen::Matrix3d Md;
    Md << c_.Ll + c_.Lad, c_.Lad, c_.Lad,
          c_.Lad, c_.Lad + c_.Lfd, c_.Lad,
          c_.Lad, c_.Lad, c_.Lad + c_.L1d;
    Md_inv_ = Md.inverse();
    Eigen::Matrix3d Mq = Eigen::Matrix3d::Identity();
    if (c_.q_dampers == 2) {
        Mq << c_.Ll + c_.Laq, c_.Laq, c_.Laq,
              c_.Laq, c_.Laq + c_.L1q, c_.Laq,
              c_.Laq, c_.Laq, c_.Laq + c_.L2q;
    }
    else {
        Mq << c_.Ll + c_.Laq, c_.Laq, 0.0,
              c_.Laq, c_.Laq + c_.L1q, 0.0,
              0.0, 0.0, 1.0;
    }
    Mq_inv_ = Mq.inverse();
}

void Generator::buildLayout()
{
    Layout l;
    int k = 0;
    l.psid = k++; l.psiq = k++; l.psifd = k++; l.psi1d = k++; l.psi1q = k++;
    l.psi2q = (c_.q_dampers == 2) ? k++ : -1;
    l.w = k++; l.delta = k++;
    l.n = sg_controls_.layout(k);
    layout_ = l;
}

std::vector<std::string> Generator::stateLabels() const
{
    std::vector<std::string> s(static_cast<size_t>(layout_.n));
    auto set = [&](int i, const char* name) { if (i >= 0) s[static_cast<size_t>(i)] = name; };
    set(layout_.psid, "psi_d"); set(layout_.psiq, "psi_q"); set(layout_.psifd, "psi_fd");
    set(layout_.psi1d, "psi_1d"); set(layout_.psi1q, "psi_1q"); set(layout_.psi2q, "psi_2q");
    set(layout_.w, "omega_r"); set(layout_.delta, "delta");
    sg_controls_.labels(s);
    return s;
}

Eigen::VectorXd Generator::evaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) const
{
    const Layout& L = layout_;
    Eigen::VectorXd F = Eigen::VectorXd::Zero(L.n);
    const double w = x(L.w);
    const double delta = x(L.delta);
    const std::complex<double> rot = std::polar(1.0, -delta);
    const std::complex<double> vnet(u(0) / vbase_, u(1) / vbase_);
    const std::complex<double> vm = vnet * rot;
    const double vd = vm.real(), vq = vm.imag();

    const Eigen::Vector3d zd = Md_inv_ * Eigen::Vector3d(x(L.psid), x(L.psifd), x(L.psi1d));
    const double id = -zd(0), ifd = zd(1), i1d = zd(2);
    const Eigen::Vector3d zq = Mq_inv_ * Eigen::Vector3d(x(L.psiq), x(L.psi1q), L.psi2q >= 0 ? x(L.psi2q) : 0.0);
    const double iq = -zq(0), i1q = zq(1), i2q = (L.psi2q >= 0) ? zq(2) : 0.0;

    // Controls (Sg_controls): exciter -> Efd (pu, 1 pu = rated open-circuit voltage at rated speed),
    // governor -> mechanical torque (pu), PSS into the exciter
    SgControls::Inputs in;
    in.vt = std::abs(vnet);
    in.vref = u(2);
    in.pref = u(3);
    in.w = w;
    in.ifd = c_.Lad * ifd;   // exciter base: IFD = Efd at steady state
    in.pe = (x(L.psid) * iq - x(L.psiq) * id) * w;   // air-gap power (pss2b)
    const SgControls::Outputs co = sg_controls_.evaluate(x, in, F);
    const double efd = co.efd, tm = co.tm;

    // Stator (flux transients), rotor windings
    F(L.psid) = wb_ * (vd + m_.Ra * id + w * x(L.psiq));
    F(L.psiq) = wb_ * (vq + m_.Ra * iq - w * x(L.psid));
    F(L.psifd) = wb_ * c_.Rfd * (efd / c_.Lad - ifd);
    F(L.psi1d) = -wb_ * c_.R1d * i1d;
    F(L.psi1q) = -wb_ * c_.R1q * i1q;
    if (L.psi2q >= 0) F(L.psi2q) = -wb_ * c_.R2q * i2q;

    // Mechanics
    const double te = x(L.psid) * iq - x(L.psiq) * id;
    F(L.w) = (tm - te - m_.D * (w - 1.0)) / (2.0 * m_.H);
    F(L.delta) = wb_ * (w - 1.0);

    if (port) {
        const std::complex<double> inet = std::complex<double>(id, iq) * std::conj(rot) * ibase_;
        *port << inet.real(), inet.imag();
    }
    return F;
}

void Generator::update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc)
{
    (void)Vdc; (void)Pdc;
    if (Vm > 0.0) op_.Vm = Vm;
    op_.theta = theta;
    op_.P = Pac;
    op_.Q = Qac;
}

void Generator::setRatedPower(double S)
{
    if (!(S > 0.0)) throw std::invalid_argument("[Generator] '" + element_symbol + "': rated power must be > 0");
    m_.S = S;
    ibase_ = m_.S / (1.5 * vbase_);
}

void Generator::solveEquilibrium()
{
    if (rating_from_opf_ && !element_OPF_info.empty()) {
        // Same rule as the JSON builder: without machine data the rating is 1.1 x the largest OPF limit.
        // The rating and the operating point themselves are no OPF data (setRatedPower, setDispatch).
        auto get = [&](const char* k) { const auto it = element_OPF_info.find(k); return it == element_OPF_info.end() ? 0.0 : std::abs(it->second); };
        const double lim = std::max({ get("Pmax"), get("Qmax"), get("Qmin") });
        const double S = 1.1 * lim;
        if (S > 0.0 && std::abs(S * 1e6 - m_.S) > 1.0) setRatedPower(S * 1e6);
        rating_from_opf_ = false;
    }
    const Layout& L = layout_;
    const std::complex<double> V = std::polar(op_.Vm / vbase_, op_.theta);
    const std::complex<double> S(op_.P / m_.S, op_.Q / m_.S);
    if (std::abs(V) < 1e-6)
        throw std::runtime_error("[Generator::solveEquilibrium] '" + element_symbol + "': zero terminal voltage.");
    const std::complex<double> I = std::conj(S / V);
    const std::complex<double> E = V + std::complex<double>(m_.Ra, m_.Xq) * I;   // along the q axis
    const double delta = std::arg(E) - 0.5 * kPiSg;
    const std::complex<double> rot = std::polar(1.0, -delta);
    const std::complex<double> v = V * rot, i = I * rot;
    const double vd = v.real(), vq = v.imag(), id = i.real(), iq = i.imag();
    const double ifd = (vq + m_.Ra * iq + m_.Xd * id) / c_.Lad;
    const double psid = vq + m_.Ra * iq;
    const double psiq = -(vd + m_.Ra * id);

    Eigen::VectorXd x = Eigen::VectorXd::Zero(L.n);
    x(L.psid) = psid;
    x(L.psiq) = psiq;
    x(L.psifd) = -c_.Lad * id + (c_.Lad + c_.Lfd) * ifd;
    x(L.psi1d) = -c_.Lad * id + c_.Lad * ifd;
    x(L.psi1q) = -c_.Laq * iq;
    if (L.psi2q >= 0) x(L.psi2q) = -c_.Laq * iq;
    x(L.w) = 1.0;
    x(L.delta) = delta;
    efd0_ = c_.Lad * ifd;
    pm0_ = psid * iq - psiq * id;   // = Te at rated speed

    double vref = efd0_, pref = pm0_;
    sg_controls_.initialize(efd0_, pm0_, std::abs(V), c_.Lad * ifd, x, vref, pref, element_symbol);
    operating_input_ = Eigen::Vector4d(V.real() * vbase_, V.imag() * vbase_, vref, pref);
    td_p_ref_ = op_.P;
    td_v_ref_ = op_.Vm;
    const double residual = evaluate(x, operating_input_, nullptr).lpNorm<Eigen::Infinity>();
    if (residual > 1e-7) {
        std::ostringstream msg;
        msg << "[Generator::solveEquilibrium] '" << element_symbol << "': ODE residual " << residual
            << " (no equilibrium: is a control limit active at this operating point?)";
        throw std::runtime_error(msg.str());
    }
    equilibrium_ = x;
    A_.resize(0, 0);
}

void Generator::computeABCD()
{
    if (equilibrium_.size() == 0 || operating_input_.size() != 4)
        throw std::runtime_error("[Generator::computeABCD] No equilibrium state.");
    const Eigen::VectorXd& x0 = equilibrium_;
    const Eigen::VectorXd& u0 = operating_input_;
    const int n = static_cast<int>(x0.size());
    A_.resize(n, n); C_.resize(2, n); B_.resize(n, 2); D_.resize(2, 2);
    Eigen::Vector2d yp, ym;
    for (int k = 0; k < n; ++k) {
        const double h = 1e-7 * std::max(1.0, std::abs(x0(k)));
        Eigen::VectorXd xp = x0, xm = x0;
        xp(k) += h; xm(k) -= h;
        A_.col(k) = (evaluate(xp, u0, &yp) - evaluate(xm, u0, &ym)) / (2.0 * h);
        C_.col(k) = (yp - ym) / (2.0 * h);
    }
    // inputs: the terminal voltage only (references are held constant)
    for (int k = 0; k < 2; ++k) {
        const double h = 1e-7 * std::max(vbase_, std::abs(u0(k)));
        Eigen::VectorXd up = u0, um = u0;
        up(k) += h; um(k) -= h;
        B_.col(k) = (evaluate(x0, up, &yp) - evaluate(x0, um, &ym)) / (2.0 * h);
        D_.col(k) = (yp - ym) / (2.0 * h);
    }
}

std::vector<std::vector<std::complex<double>>> Generator::compute_y_parameters(double frequency)
{
    resPrepare();
    const std::complex<double> s(0.0, 2.0 * kPiSg * frequency);
    const Eigen::MatrixXcd Ydq = ss_response_.evaluate(A_, B_, C_, D_, s);
    // Same dq convention as the PV/WT plants (Harmony's mirrored q axis).
    return scaleByUnits({ { Ydq(0, 0), -Ydq(0, 1) }, { -Ydq(1, 0), Ydq(1, 1) } });
}

double Generator::resMinNortonConductance() const
{
    // Subtransient admittance: the machine's stiffness seen by the network within one step.
    return 0.5 * (1.0 / m_.Xd_pp + 1.0 / m_.Xq_pp) / baseImpedance();
}

std::complex<double> Generator::operationalLd(std::complex<double> s) const
{
    // Ld(s) = Ll + Lad || (Lfd + Rfd/s) || (L1d + R1d/s), s in pu (s_SI / wb)
    const std::complex<double> one(1.0, 0.0);
    const std::complex<double> y = one / c_.Lad + one / (c_.Lfd + c_.Rfd / s) + one / (c_.L1d + c_.R1d / s);
    return c_.Ll + one / y;
}

std::complex<double> Generator::operationalLq(std::complex<double> s) const
{
    const std::complex<double> one(1.0, 0.0);
    std::complex<double> y = one / c_.Laq + one / (c_.L1q + c_.R1q / s);
    if (c_.q_dampers == 2) y += one / (c_.L2q + c_.R2q / s);
    return c_.Ll + one / y;
}

void Generator::computePowerFlow(std::map<std::string, double>& gen,
    std::map<std::string, double>& globalParams) const
{
    const std::string area = element_location.substr(0, 2);
    if ((area[0] != 'A' && area[0] != 'a') || (area[1] != 'C' && area[1] != 'c'))
        throw std::runtime_error("Power flow is defined only for AC networks.");
    for (auto& [key, value] : element_OPF_info)
        gen[key] = value;
    gen["grid"] = locationAreaNumber(element_location);
    gen["area"] = locationAreaNumber(element_location);
    // set-point at the bus: the terminal voltage times the ratio of the unit transformer ("ideal_transformer")
    gen["Vg"] = v_setpoint_ * voltageRatio() / 1e3 / globalParams["ACbaseKV"];
    gen["Zsrc"] = 0.0;
}

void Generator::printElementValues()
{
    Element::printElementInfo();
    std::cout << "Synchronous generator S=" << m_.S / 1e6 << " MVA, V=" << m_.V_ll / 1e3 << " kV, "
              << layout_.n << " states, exciter " << exciter().type << ", governor " << governor().type
              << ", pss " << pss().type << "\n";
    if (equilibrium_.size()) {
        std::cout << "  P=" << op_.P / 1e6 << " MW, Q=" << op_.Q / 1e6 << " MVAr, delta="
                  << rotorAngle() * 180.0 / kPiSg << " deg, Efd=" << efd0_ << " pu, Pm=" << pm0_ << " pu\n";
    }
}
