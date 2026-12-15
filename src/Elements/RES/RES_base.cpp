/**
 * @file RES_base.cpp
 * @brief Implementation of Base class for renewable energy source (RES) plant models.
 */
#include "RES_base.h"
#include "Solver/Helper_Functions/Differential_equations.h"
#include "network/Bus.h"
#include <cstdlib>
#include <iostream>
#include <fstream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void RES_base::computePowerFlow(std::map<std::string, double>& branchData,
    std::map<std::string, double>& globalParams) const
{
    std::string area = element_location.substr(0, 2);

    if ((area[0] == 'A' || area[0] == 'a') && (area[1] == 'C' || area[1] == 'c')) {
        branchData["grid"] = locationAreaNumber(element_location);
        branchData["area"] = locationAreaNumber(element_location);
    }
    else if ((area[0] == 'D' || area[0] == 'd') && (area[1] == 'C' || area[1] == 'c')) {
        branchData["grid"] = locationAreaNumber(element_location);
        branchData["area"] = locationAreaNumber(element_location);
    }
    else {
        throw std::runtime_error("[RES_base::computePowerFlow] Invalid network type.");
    }
}

std::vector<RCP<const Basic>> RES_base::getVirtualInputSymbols() const
{
    std::vector<RCP<const Basic>> syms;
    for (int p = 0; p < 3; ++p)
        syms.push_back(symbol("u_inj_" + element_symbol + "_" + std::to_string(p)));
    return syms;
}

void RES_base::writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices,
    int location, std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map)
{
    Bus* bus = nullptr;
    for (auto& [b, terminal] : connections)
        if (terminal == 1) bus = b;
    if (!bus || bus_indices.count(bus) == 0) return;
    const int base = bus_indices[bus];
    const int rhs = static_cast<int>(matrix.ncols()) - 1;
    const auto u = getVirtualInputSymbols();
    resPrepare();
    const Eigen::MatrixXd& D = resD();
    // Norton conductance: the plant's own algebraic conductance (-D), at least 1 p.u. of the
    // operating point (|S| / (1.5 |V|^2)) so the terminal node is well defined even for plants
    // that behave as pure current sources (D = 0). It is compensated in the injected current.
    td_gn_ = (D.rows() >= 2 && D.cols() >= 2) ? std::max(0.0, -0.5 * (D(0, 0) + D(1, 1))) : 0.0;
    {
        const Eigen::VectorXd& u0 = resOperatingInput();
        Eigen::Vector2d port0;
        resEvaluate(resEquilibrium(), u0, &port0);
        const double v2 = u0.head<2>().squaredNorm();
        if (v2 > 0.0) {
            const double s = 1.5 * std::sqrt(v2) * port0.norm();
            td_gn_ = std::max(td_gn_, s / (1.5 * v2));
        }
        td_gn_ = std::max(td_gn_, resMinNortonConductance());
        td_gn_ *= units_ / (voltageRatio() * voltageRatio());   // N units in parallel, referred to the bus
    }
    const double Cf = stampCapacitance();
    if (Cf > 0.0) {
        // Terminal capacitor to ground as network states (same stamp as Capacitor): v = Vc, Cf dVc/dt leaves the node.
        std::vector<RCP<const Basic>> vc;
        for (int p = 0; p < 3; ++p) {
            const int row = location + p, r = base + p;
            vc.push_back(symbol("Vc_" + element_symbol + std::to_string(p)));
            matrix.set(row, rhs, vc.back());
            matrix.set(row, r, one);
            matrix.set(r, row, addSym(matrix.get(r, row), real_double(Cf)));
        }
        symbol_map[this] = vc;
    }
    for (int p = 0; p < 3; ++p) {
        const int r = base + p;
        // injected current enters the node: + u on the KCL right-hand side
        matrix.set(r, rhs, addSym(matrix.get(r, rhs), u[static_cast<size_t>(p)]));
        if (td_gn_ > 0.0)
            matrix.set(r, r, addSym(matrix.get(r, r), real_double(td_gn_)));
    }
}

void RES_base::simulateInputStep(const std::vector<MatrixXcd>& /*states*/, int nKeep,
    std::vector<MatrixXcd>& out) const
{
    if (out.size() != 1) out.resize(1);
    auto& I = out[0];
    if (I.rows() != 3 || I.cols() != nKeep) I = MatrixXcd::Zero(3, nKeep);
    else I.setZero();
    if (nKeep > 1) I(0, 1) = td_i_;   // positive-sequence fundamental
}

std::complex<double> RES_base::nortonSource(const Eigen::Vector2d& port, const Eigen::Vector2d& u) const
{
    const double n = voltageRatio();
    double id = units_ * port(0) / n + td_gn_ * n * u(0);
    double iq = units_ * port(1) / n + td_gn_ * n * u(1);
    const double Cf = units_ * resTerminalCapacitance() / (n * n);
    if (Cf > 0.0) {
        const double w = resOmega();
        id += -w * Cf * n * u(1);
        iq += w * Cf * n * u(0);
    }
    return { id, kQSign * iq };
}

std::complex<double> RES_base::dqInjectionTrial(double dt, std::complex<double> v_pos)
{
    if (td_x_.size() == 0 || dt != td_dt_) dqInjectionStart(dt);
    v_pos /= voltageRatio();
    Eigen::VectorXd u = resOperatingInput();
    u(0) = v_pos.real();
    u(1) = kQSign * v_pos.imag();
    Eigen::VectorXd x = td_x_;
    x += td_lu_.solve(dt * resEvaluate(x, u, nullptr));
    Eigen::Vector2d port;
    resEvaluate(x, u, &port);
    return nortonSource(port, u.head<2>());
}

void RES_base::updateInjection(const Eigen::Vector2d& port, const Eigen::Vector2d& u)
{
    // port is the plant terminal current (injection) in the plant frame; G_N v is added back (nortonSource).
    // u is the unit-side voltage; everything is referred to the bus (unit transformer n):
    // i_bus = N i_unit / n, v_bus = n v_unit, G_N and C_f are bus-side values. The plant subtracts the steady
    // capacitor current; the network capacitor carries it.
    const double n = voltageRatio();
    td_i_ = nortonSource(port, u);
    td_port_ = units_ / n * std::complex<double>(port(0), kQSign * port(1));
}

void RES_base::dqInjectionSetOperatingPoint(std::complex<double> V)
{
    double P = 0.0, Q = 0.0;
    resSetpoint(P, Q);
    // plant frame: v_d = Vm cos(theta), v_q = Vm sin(theta) with v_d + j kQSign v_q = V
    const double theta = std::atan2(kQSign * V.imag(), V.real());
    update_operating_point(std::abs(V) / voltageRatio(), theta, P, Q, 0.0, 0.0);
    resResolve();
}

void RES_base::dqInjectionSetOperatingPointPQ(std::complex<double> V, std::complex<double> S)
{
    const double theta = std::atan2(kQSign * V.imag(), V.real());
    update_operating_point(std::abs(V) / voltageRatio(), theta, S.real() / units_, S.imag() / units_, 0.0, 0.0);
    resResolve();
}

std::complex<double> RES_base::dqInjectionVoltage() const
{
    const Eigen::VectorXd& u0 = resOperatingInput();
    if (u0.size() < 2) return { 0.0, 0.0 };
    const double n = voltageRatio();   // bus-side voltage
    return { n * u0(0), n * kQSign * u0(1) };
}

void RES_base::dqInjectionStart(double dt)
{
    resPrepare();
    td_x_ = resEquilibrium();
    const Eigen::VectorXd& u0 = resOperatingInput();
    Eigen::Vector2d port;
    resEvaluate(td_x_, u0, &port);
    td_v_ = { u0(0), kQSign * u0(1) };
    updateInjection(port, u0.head<2>());
    const Eigen::MatrixXd& J = resA();
    double theta = 0.55;   // slightly damped trapezoid: stiff modes decay, 2nd-order-like accuracy
    if (const char* e = std::getenv("HARMONY_RES_THETA")) theta = std::atof(e);   // developer knob
    td_lu_.compute(Eigen::MatrixXd::Identity(J.rows(), J.cols()) - theta * dt * J);
    if (const char* d = std::getenv("HARMONY_RES_DUMP")) {
        const Eigen::IOFormat f(Eigen::FullPrecision, 0, ",", "\n");
        std::ofstream(std::string(d) + "/" + element_symbol + "_A.csv") << resA().format(f);
        std::ofstream(std::string(d) + "/" + element_symbol + "_D.csv") << resD().format(f);
        std::ofstream(std::string(d) + "/" + element_symbol + "_B.csv") << resB().format(f);
        std::ofstream(std::string(d) + "/" + element_symbol + "_C.csv") << resC().format(f);
        std::ofstream(std::string(d) + "/" + element_symbol + "_u0.csv") << u0.transpose().format(f);
    }
    td_dt_ = dt;
}

// The network solves the terminal node with the Norton source port + G_N v_used of the last
// plant step and the conductance G_N, so at this step's voltage V it carries port + G_N (v_used - V). The plant
// current alone (port) would pair the new voltage with the old current; in PSCAD the R_c branch of the filter
// responds within the step (e.g. at the event sample of a PV voltage step).
std::vector<std::string> RES_base::dqStateNames() const
{
    const int n = resStateCount();
    std::vector<std::string> names(static_cast<size_t>(std::max(0, n)));
    for (int k = 0; k < n; ++k) names[static_cast<size_t>(k)] = "x" + std::to_string(k);
    resStateNames(names);
    return names;
}

std::complex<double> RES_base::dqTerminalCurrentAt(std::complex<double> V) const
{
    if (td_x_.size() == 0 || td_v_ == std::complex<double>(0.0, 0.0)) return td_port_;
    return td_port_ + td_gn_ * (voltageRatio() * td_v_ - V);
}

void RES_base::dqInjectionStep(double dt, std::complex<double> v_pos)
{
    if (td_x_.size() == 0 || dt != td_dt_) dqInjectionStart(dt);
    v_pos /= voltageRatio();   // bus voltage -> unit terminal
    td_v_ = v_pos;
    Eigen::VectorXd u = resOperatingInput();
    u(0) = v_pos.real();
    u(1) = kQSign * v_pos.imag();
    const Eigen::VectorXd f = resEvaluate(td_x_, u, nullptr);
    td_x_ += td_lu_.solve(dt * f);
    Eigen::Vector2d port;
    resEvaluate(td_x_, u, &port);
    updateInjection(port, u.head<2>());
}

void RES_base::linearizePlant(const std::string& who)
{
    if (equilibrium_.size() == 0 || operating_input_.size() != 2)
        throw std::runtime_error("[" + who + "::computeABCD] No equilibrium state.");
    const Linearisation L = hssLinearise(equilibrium_, operating_input_, true);
    A_ = L.A;
    B_ = L.B;
    C_ = L.C;
    D_ = L.D;
}

DynamicDevice::Linearisation RES_base::hssLinearise(const Eigen::VectorXd& x0, const Eigen::VectorXd& u0, bool outputs)
{
    RHSFunc rhs = [this](double, const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
        return resEvaluate(x, u, nullptr);
    };
    Linearisation L;
    auto [A, B] = computeJacobians(rhs, x0, u0);
    L.A = A;
    L.B = B;
    if (!outputs) return L;

    const int n = static_cast<int>(x0.size());
    const double eps = 1e-8;
    L.C = Eigen::MatrixXd::Zero(2, n);
    for (int k = 0; k < n; ++k) {
        const double h = eps * std::max(1.0, std::abs(x0(k)));
        Eigen::VectorXd xp = x0, xm = x0;
        xp(k) += h;
        xm(k) -= h;
        Eigen::Vector2d yp, ym;
        resEvaluate(xp, u0, &yp);
        resEvaluate(xm, u0, &ym);
        L.C.col(k) = (yp - ym) / (2.0 * h);
    }
    L.D = Eigen::MatrixXd::Zero(2, 2);
    for (int k = 0; k < 2; ++k) {
        const double h = eps * std::max(1.0, std::abs(u0(k)));
        Eigen::VectorXd up = u0, um = u0;
        up(k) += h;
        um(k) -= h;
        Eigen::Vector2d yp, ym;
        resEvaluate(x0, up, &yp);
        resEvaluate(x0, um, &ym);
        L.D.col(k) = (yp - ym) / (2.0 * h);
    }
    return L;
}

/// As plantAdmittance, block by block: less (s + j 2 k w0) C_stamped on the diagonal of block (k, k), the q axis
/// mirrored, times the units.
Eigen::MatrixXcd RES_base::hssToPorts(Eigen::MatrixXcd H, int order, std::complex<double> s) const
{
    const double C = resTerminalCapacitance();
    const double scale = units_ / (voltageRatio() * voltageRatio());
    const int nb = 2 * order + 1;
    for (int k = 0; k < nb; ++k)
        for (int l = 0; l < nb; ++l) {
            if (k == l && C != 0.0) {
                const std::complex<double> sk = s + std::complex<double>(0.0, 2.0 * (k - order) * resOmega());
                H(2 * k, 2 * l) -= sk * C;
                H(2 * k + 1, 2 * l + 1) -= sk * C;
            }
            H(2 * k, 2 * l + 1) *= -1.0;
            H(2 * k + 1, 2 * l) *= -1.0;
        }
    return H * scale;
}

std::vector<std::vector<std::complex<double>>> RES_base::plantAdmittance(double frequency, const std::string& who,
    double stampedCapacitance)
{
    if (A_.rows() == 0)
        throw std::runtime_error("[" + who + "::compute_y_parameters] Call computeABCD() first.");
    std::vector<std::vector<std::complex<double>>> Y(2, std::vector<std::complex<double>>(2, { 0.0, 0.0 }));
    const std::complex<double> s(0.0, 2.0 * 3.14159265358979323846 * frequency);
    Eigen::MatrixXcd Ydq = ss_response_.evaluate(A_, B_, C_, D_, s);
    if (stampedCapacitance != 0.0) {   // the algebraic omega C is in D; s C is not a state
        Ydq(0, 0) -= s * stampedCapacitance;
        Ydq(1, 1) -= s * stampedCapacitance;
    }
    Y[0][0] = Ydq(0, 0);
    Y[0][1] = -Ydq(0, 1);
    Y[1][0] = -Ydq(1, 0);
    Y[1][1] = Ydq(1, 1);
    return scaleByUnits(Y);
}
