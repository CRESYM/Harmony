/**
 * @file Dynamic_device_hss.cpp
 * @brief A dynamic device linearised about a periodic operating point: periodic orbit, periodic Jacobians,
 *        harmonic transfer function.
 *
 * An unbalanced terminal voltage is a 100 Hz component of the dq inputs. The state equations
 * x' = f(x, u0(t)), y = g(x, u0(t)) then have a periodic steady state x0(t) (period T = pi / w0), and the
 * linearisation along it is periodic: x' = A(t) x + B(t) u, y = C(t) x + D(t) u. With
 * A(t) = sum_m A_m e^{j 2 m w0 t} (and B, C, D alike) the harmonics of a perturbation
 * x(t) = sum_k X_k e^{(s + j 2 k w0) t} obey
 *     (s + j 2 k w0) X_k = sum_l A_{k-l} X_l + B_{k-l} U_l,     Y_k = sum_l C_{k-l} X_l + D_{k-l} U_l,
 * the harmonic transfer function H(s) = C_L (s I - A_L)^-1 B_L + D_L. Delays and filters are states of A and are
 * shifted with it. The device supplies its state equations, its linearisation rule and its port conventions
 * (the hss... hooks); everything else is shared.
 */
#include "Dynamic_device.h"

#include "Solver/Helper_Functions/Differential_equations.h"

#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>

using namespace Eigen;
using hsscd = std::complex<double>;

namespace {
const double kHssPi = 3.14159265358979323846;
}

void DynamicDevice::hssAddRipple(VectorXd&, double, double) const {
    throw std::runtime_error("periodic linearisation is not available for '" + getElementSymbol() + "'.");
}
VectorXd DynamicDevice::hssDerivative(const VectorXd&, const VectorXd&) {
    throw std::runtime_error("periodic linearisation is not available for '" + getElementSymbol() + "'.");
}
DynamicDevice::Linearisation DynamicDevice::hssLinearise(const VectorXd&, const VectorXd&, bool) {
    throw std::runtime_error("periodic linearisation is not available for '" + getElementSymbol() + "'.");
}
VectorXd DynamicDevice::hssOutput(const VectorXd&, const VectorXd&) {
    throw std::runtime_error("the port currents along the periodic orbit are not available for '" + getElementSymbol() + "'.");
}

Vector2d DynamicDevice::periodicMeanVoltage() const {
    const VectorXd u0 = hssMeanInput();
    VectorXd ud = u0, uq = u0;
    hssAddRipple(ud, 1.0, 0.0);
    hssAddRipple(uq, 0.0, 1.0);
    // the entries of the input the ripple is added to
    const VectorXd ed = ud - u0, eq = uq - u0;
    return Vector2d(ed.dot(u0) / ed.squaredNorm(), eq.dot(u0) / eq.squaredNorm());
}

void DynamicDevice::periodicPortCurrent(VectorXd& mean, VectorXcd& phasor) {
    if (hss_orbit_.size() == 0)
        throw std::runtime_error("[periodicPortCurrent] '" + getElementSymbol() + "': solvePeriodicOrbit() first.");
    const int N = static_cast<int>(hss_orbit_.cols());
    const auto guard = hssGuard(hssMeanInput());
    for (int k = 0; k < N; ++k) {
        const VectorXd y = hssOutput(hss_orbit_.col(k), hssInput(k, N));
        if (k == 0) { mean = VectorXd::Zero(y.size()); phasor = VectorXcd::Zero(y.size()); }
        mean += y / N;
        phasor += (2.0 / N) * std::exp(hsscd(0.0, -2.0 * kHssPi * k / N)) * y.cast<hsscd>();
    }
    if (const double C = hssPortCapacitance(); C != 0.0) {       // the d, q rows are the last two
        const hsscd s(0.0, 2.0 * hssOmega());
        phasor(phasor.size() - 2) -= s * C * hss_Ud_;
        phasor(phasor.size() - 1) -= s * C * hss_Uq_;
    }
}

VectorXd DynamicDevice::hssInput(int n, int N) const {
    VectorXd u = hssMeanInput();
    const hsscd e = std::exp(hsscd(0.0, 2.0 * kHssPi * n / N));      // e^{j 2 w0 t_n}, t_n = n T / N
    hssAddRipple(u, (hss_Ud_ * e).real(), (hss_Uq_ * e).real());
    hssAddDcRipple(u, (hss_Udc_ * e).real());
    return u;
}

int DynamicDevice::solvePeriodicOrbit(int N) {
    if (equilibrium_.size() == 0)
        throw std::runtime_error("[solvePeriodicOrbit] '" + getElementSymbol() + "': no equilibrium state.");
    if (N < 7 || N % 2 == 0)
        throw std::invalid_argument("[solvePeriodicOrbit] needs an odd number of points >= 7.");
    const int n = static_cast<int>(equilibrium_.size());
    const double w2 = 2.0 * hssOmega();                       // rad/s of the period
    const VectorXd u0 = hssMeanInput();
    const auto guard = hssGuard(u0);

    // Start: the equilibrium plus the first-order ripple (j 2 w0 I - A)^-1 B U.
    const Linearisation L0 = hssLinearise(equilibrium_, u0, false);
    VectorXd Ur = VectorXd::Zero(u0.size()), Ui = Ur;
    hssAddRipple(Ur, hss_Ud_.real(), hss_Uq_.real());
    hssAddRipple(Ui, hss_Ud_.imag(), hss_Uq_.imag());
    hssAddDcRipple(Ur, hss_Udc_.real());
    hssAddDcRipple(Ui, hss_Udc_.imag());
    const VectorXcd U = Ur.cast<hsscd>() + hsscd(0.0, 1.0) * Ui.cast<hsscd>();
    const VectorXcd X2 = (hsscd(0.0, w2) * MatrixXcd::Identity(n, n) - L0.A.cast<hsscd>()).fullPivLu().solve(L0.B.cast<hsscd>() * U);
    MatrixXd X(n, N);
    for (int k = 0; k < N; ++k)
        X.col(k) = equilibrium_ + (X2 * std::exp(hsscd(0.0, 2.0 * kHssPi * k / N))).real();
    if (hss_Ud_ == hsscd(0.0) && hss_Uq_ == hsscd(0.0) && hss_Udc_ == hsscd(0.0)) {
        hss_orbit_step_ = 0.0;     // the equilibrium is the orbit: nothing to iterate
        hss_orbit_ = X;
        hss_A_.clear();
        return 0;
    }

    // Fourier differentiation matrix for N equispaced points over the period 2 pi / w2 (N odd: every harmonic
    // up to (N - 1) / 2 is differentiated; an even N would leave the sawtooth mode undetermined).
    MatrixXd D = MatrixXd::Zero(N, N);
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j)
            if (i != j)
                D(i, j) = 0.5 * w2 * (((i - j) % 2) ? -1.0 : 1.0) / std::sin(kHssPi * (i - j) / N);

    // Directions the device alone leaves free: a zero eigenvalue of A (an integrator whose input is fixed by a stiff
    // terminal, e.g. the DC-voltage loop at a fixed DC voltage; an angle the equations do not depend on). The
    // equations do not fix the mean of the orbit along such a direction; it stays at its equilibrium value: the
    // mean along the right null vector is pinned in the rows of the left one.
    std::vector<std::pair<VectorXd, VectorXd>> freeModes;      // (left, right) null vectors, unit norm
    {
        MatrixXcd Vr, Vl;
        const VectorXcd er = balancedEigenvalues(L0.A, &Vr), el = balancedEigenvalues(MatrixXd(L0.A.transpose()), &Vl);
        for (int i = 0; i < er.size(); ++i) {
            if (std::abs(er(i)) > 1e-6) continue;               // rad/s
            int jl = 0;
            for (int j = 1; j < el.size(); ++j)
                if (std::abs(el(j) - er(i)) < std::abs(el(jl) - er(i))) jl = j;
            if (std::abs(el(jl)) > 1e-6) continue;
            freeModes.push_back({ Vl.col(jl).real().normalized(), Vr.col(i).real().normalized() });
        }
    }

    // Newton on R_k = sum_j D(k, j) x_j - f(x_k, u_k); the step is measured against the size of each state.
    VectorXd scale = X.cwiseAbs().rowwise().maxCoeff();
    const double smax = scale.maxCoeff();
    for (int i = 0; i < n; ++i) scale(i) = std::max(scale(i), 1e-9 * std::max(smax, 1.0));
    int it = 0;
    double step = 1.0;
    std::string hist;
    double best = 1e300;
    int stalled = 0;
    // The Jacobians are finite differences: the steps settle at their noise (about 1e-4 of a state's size).
    for (; it < 40 && step > 1e-10 && stalled < 2; ++it) {
        MatrixXd J = MatrixXd::Zero(n * N, n * N);
        VectorXd R(n * N);
        for (int k = 0; k < N; ++k) {
            const VectorXd uk = hssInput(k, N);
            const Linearisation Lk = hssLinearise(X.col(k), uk, false);
            VectorXd r = -hssDerivative(X.col(k), uk);
            for (int j = 0; j < N; ++j) {
                r += D(k, j) * X.col(j);
                J.block(k * n, j * n, n, n).diagonal().array() += D(k, j);
            }
            J.block(k * n, k * n, n, n) -= Lk.A;
            R.segment(k * n, n) = r;
        }
        for (const auto& [yl, vr] : freeModes)
            for (int k = 0; k < N; ++k)
                for (int j = 0; j < N; ++j) J.block(k * n, j * n, n, n) += (w2 / N) * yl * vr.transpose();
        if (!R.allFinite())
            throw std::runtime_error("[solvePeriodicOrbit] '" + getElementSymbol() + "': non-finite residual.");
        // Row and column equilibration (Ruiz): delay and filter states put entries of 1 and 1e11 in one block.
        VectorXd dr = VectorXd::Ones(n * N), dc = VectorXd::Ones(n * N);
        for (int pass = 0; pass < 6; ++pass) {
            const VectorXd r = J.cwiseAbs().rowwise().maxCoeff().cwiseMax(1e-300).cwiseSqrt().cwiseInverse();
            J = r.asDiagonal() * J;
            const VectorXd c = J.cwiseAbs().colwise().maxCoeff().transpose().cwiseMax(1e-300).cwiseSqrt().cwiseInverse();
            J = J * c.asDiagonal();
            dr.array() *= r.array();
            dc.array() *= c.array();
        }
        const VectorXd dx = dc.asDiagonal() * J.partialPivLu().solve(-(dr.asDiagonal() * R));
        // The full step unless it doubles the equilibrated residual; then backtracking until the residual falls
        // (the full step again where no shorter one lowers it: the noise of the Jacobians).
        const double phi0 = (dr.asDiagonal() * R).norm();
        const MatrixXd Xold = X;
        double alpha = 1.0;
        for (int back = 0; back < 7; ++back, alpha *= 0.5) {
            for (int k = 0; k < N; ++k) X.col(k) = Xold.col(k) + alpha * dx.segment(k * n, n);
            VectorXd Rn(n * N);
            for (int k = 0; k < N; ++k) {
                VectorXd r = -hssDerivative(X.col(k), hssInput(k, N));
                for (int j = 0; j < N; ++j) r += D(k, j) * X.col(j);
                Rn.segment(k * n, n) = r;
            }
            if (Rn.allFinite() && (dr.asDiagonal() * Rn).norm() < (back == 0 ? 2.0 : 1.0) * phi0) break;
        }
        bool forced = false;
        if (alpha < 0.01) {
            alpha = 1.0;
            forced = true;
            for (int k = 0; k < N; ++k) X.col(k) = Xold.col(k) + dx.segment(k * n, n);
        }
        step = 0.0;
        for (int k = 0; k < N; ++k)
            step = std::max(step, alpha * (dx.segment(k * n, n).array() / scale.array()).abs().maxCoeff());
        hist += " " + std::to_string(step) + (forced ? "(full step, no descent)" : "");
        stalled = (it >= 3 && step > 0.5 * best) ? stalled + 1 : 0;
        best = std::min(best, step);
    }
    if (best > 1e-3 || step > 1e-3 || !X.allFinite())
        throw std::runtime_error("[solvePeriodicOrbit] '" + getElementSymbol() + "': harmonic balance did not converge (last step "
            + std::to_string(step) + "; steps:" + hist + ").");
    // The orbit kept is the last iterate: its step, not the best one, says how far it is from the solution. Accepted
    // up to 1e-3 of each state's size, but loud above 1e-6 (converged runs end orders of magnitude below).
    if (step > 1e-6)
        std::cerr << "[WARN] [solvePeriodicOrbit] '" << getElementSymbol() << "': harmonic balance stopped at a relative step of "
                  << step << " after " << it << " iterations (target 1e-10; steps:" << hist << "); the periodic orbit is approximate.\n";
    hss_orbit_step_ = step;
    hss_orbit_ = X;
    hss_A_.clear();
    return it;
}

void DynamicDevice::computePeriodicJacobians() {
    if (hss_orbit_.size() == 0) solvePeriodicOrbit();
    const int N = static_cast<int>(hss_orbit_.cols());
    const auto guard = hssGuard(hssMeanInput());
    std::vector<MatrixXcd>* H[4] = { &hss_A_, &hss_B_, &hss_C_, &hss_D_ };
    MatrixXd Mmax[4];
    for (int k = 0; k < N; ++k) {
        const Linearisation L = hssLinearise(hss_orbit_.col(k), hssInput(k, N), true);
        const MatrixXd* M[4] = { &L.A, &L.B, &L.C, &L.D };
        for (int q = 0; q < 4; ++q) {
            if (k == 0) {
                H[q]->assign(2 * HSS_M + 1, MatrixXcd::Zero(M[q]->rows(), M[q]->cols()));
                Mmax[q] = MatrixXd::Zero(M[q]->rows(), M[q]->cols());
            }
            Mmax[q] = Mmax[q].cwiseMax(M[q]->cwiseAbs());
            for (int m = -HSS_M; m <= HSS_M; ++m)
                (*H[q])[m + HSS_M] += (std::exp(hsscd(0.0, -2.0 * kHssPi * m * k / N)) / static_cast<double>(N)) * M[q]->cast<hsscd>();
        }
    }
    // An entry that is constant along the orbit has harmonics at the rounding of its Fourier sum (1e-16 of the
    // entry). The states differ in scale by many decades (filter and delay states), so these are set to zero:
    // a harmonic below 1e-11 of the entry's largest value is not a harmonic.
    for (int q = 0; q < 4; ++q)
        for (int m = -HSS_M; m <= HSS_M; ++m) {
            if (m == 0) continue;
            MatrixXcd& Hm = (*H[q])[m + HSS_M];
            Hm = (Hm.cwiseAbs().array() < 1e-11 * Mmax[q].array()).select(hsscd(0.0), Hm);
        }
}

std::vector<double> DynamicDevice::periodicJacobianNorms() const {
    std::vector<double> v;
    for (int m = 0; m <= HSS_M && !hss_A_.empty(); ++m) v.push_back(hss_A_[m + HSS_M].norm());
    return v;
}

/// Eigenvalues in the right half plane of the lifted matrix with blocks Am(k - l) - j 2 k w0 delta_kl, k, l = -K..K.
/// Balanced by the state scales of the mean block (delay and filter states span many decades).
static int liftedRhpCount(const std::function<MatrixXcd(int)>& Am, int K, double w0) {
    const MatrixXd A0 = Am(0).cwiseAbs();
    const int n = static_cast<int>(A0.rows()), nb = 2 * K + 1;
    VectorXd d = VectorXd::Ones(n);
    for (int pass = 0; pass < 20; ++pass)
        for (int i = 0; i < n; ++i) {
            double r = 0.0, c = 0.0;
            for (int j = 0; j < n; ++j)
                if (j != i) { r += A0(i, j) * d(j) / d(i); c += A0(j, i) * d(i) / d(j); }
            if (r > 0.0 && c > 0.0) d(i) *= std::sqrt(r / c);
        }
    MatrixXcd AL = MatrixXcd::Zero(n * nb, n * nb);
    for (int k = -K; k <= K; ++k)
        for (int l = -K; l <= K; ++l) {
            AL.block((k + K) * n, (l + K) * n, n, n) = d.cwiseInverse().asDiagonal() * Am(k - l) * d.asDiagonal();
            if (k == l)
                AL.block((k + K) * n, (k + K) * n, n, n).diagonal().array() -= hsscd(0.0, 2.0 * k * w0);
        }
    const VectorXcd ev = AL.eigenvalues();
    const double scale = std::max(1.0, ev.cwiseAbs().maxCoeff());
    int count = 0;
    for (int i = 0; i < ev.size(); ++i)
        if (ev(i).real() > 1e-9 * scale) ++count;
    return count;
}

int DynamicDevice::periodicRhpPoles(int K) const {
    if (K < 0 || hss_A_.empty()) {      // the model about the equilibrium
        if (A_.size() == 0) return 0;
        const MatrixXcd A = A_.cast<hsscd>();
        return liftedRhpCount([&](int) { return A; }, 0, hssOmega());
    }
    if (2 * K > HSS_M) return 0;
    return liftedRhpCount([&](int m) { return hss_A_[m + HSS_M]; }, K, hssOmega());
}

MatrixXcd DynamicDevice::compute_y_parameters_hss(double frequency, int K) const {
    if (hss_A_.empty())
        throw std::runtime_error("[compute_y_parameters_hss] '" + getElementSymbol() + "': computePeriodicJacobians() first.");
    if (K < 0 || 2 * K > HSS_M)
        throw std::invalid_argument("[compute_y_parameters_hss] order 0.." + std::to_string(HSS_M / 2) + ".");
    const int n = static_cast<int>(hss_A_[HSS_M].rows()), nb = 2 * K + 1;
    const int ni = static_cast<int>(hss_B_[HSS_M].cols()), no = static_cast<int>(hss_C_[HSS_M].rows());
    const hsscd s(0.0, 2.0 * kHssPi * frequency);
    const double w0 = hssOmega();
    MatrixXcd M = MatrixXcd::Zero(n * nb, n * nb), BL = MatrixXcd::Zero(n * nb, ni * nb);
    MatrixXcd CL = MatrixXcd::Zero(no * nb, n * nb), H = MatrixXcd::Zero(no * nb, ni * nb);
    for (int k = -K; k <= K; ++k)
        for (int l = -K; l <= K; ++l) {
            M.block((k + K) * n, (l + K) * n, n, n) = -hss_A_[k - l + HSS_M];
            BL.block((k + K) * n, (l + K) * ni, n, ni) = hss_B_[k - l + HSS_M];
            CL.block((k + K) * no, (l + K) * n, no, n) = hss_C_[k - l + HSS_M];
            H.block((k + K) * no, (l + K) * ni, no, ni) = hss_D_[k - l + HSS_M];
            if (k == l)
                M.block((k + K) * n, (k + K) * n, n, n).diagonal().array() += s + hsscd(0.0, 2.0 * k * w0);
        }
    H += CL * M.partialPivLu().solve(BL);
    return hssToPorts(H, K, s);
}
