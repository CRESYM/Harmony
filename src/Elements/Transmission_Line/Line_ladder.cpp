#include "Line_ladder.h"
#include <Eigen/Eigenvalues>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <iostream>
#include <complex>
#include <fstream>
#include <iomanip>
#include "core/Output_paths.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

int LadderLine::autoSections(const Eigen::MatrixXd& Lp, const Eigen::MatrixXd& Cp, double length)
{
    if (!(length > 0.0) || Cp.isZero(0.0)) return 1;
    // slowest-mode travel time per metre: sqrt(max eig(L'C'))
    const Eigen::VectorXcd ev = (Lp * Cp).eigenvalues();
    double lam = 0.0;
    for (int i = 0; i < ev.size(); ++i) lam = std::max(lam, std::abs(ev(i)));
    const double tau = std::sqrt(lam);   // s/m
    const int n = static_cast<int>(std::ceil(10.0 * length * kLadderMaxFrequency * tau));
    return std::clamp(n, 1, kLadderMaxSections);
}

bool LadderLine::ladderStateSpace(const Eigen::MatrixXd& Rp, const Eigen::MatrixXd& Lp,
    const Eigen::MatrixXd& Gp, const Eigen::MatrixXd& Cp, double length, int sections,
    Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D)
{
    const int n = static_cast<int>(Lp.rows());
    if (n == 0 || !(length > 0.0)) return false;
    const bool shunt = !(Cp.isZero(0.0));
    const int N = shunt ? std::max(1, sections) : 0;   // no shunt: one series R-L branch
    const double d = shunt ? length / N : length;
    const int nL = (N + 1) * n;      // series currents i_0..i_N
    const int nx = nL + N * n;       // + node voltages v_1..v_N
    A = Eigen::MatrixXd::Zero(nx, nx);
    B = Eigen::MatrixXd::Zero(nx, 2 * n);
    C = Eigen::MatrixXd::Zero(2 * n, nx);
    D = Eigen::MatrixXd::Zero(2 * n, 2 * n);

    const Eigen::FullPivLU<Eigen::MatrixXd> luL(Lp);
    if (!luL.isInvertible()) throw std::runtime_error("ladder: L' is singular.");
    const Eigen::MatrixXd Linv = luL.inverse() / d;          // (L' d)^-1
    Eigen::MatrixXd Cinv;
    if (shunt) {
        const Eigen::FullPivLU<Eigen::MatrixXd> luC(Cp);
        if (!luC.isInvertible()) throw std::runtime_error("ladder: C' is singular.");
        Cinv = luC.inverse() / d;                             // (C' d)^-1
    }
    auto iIdx = [n](int k) { return k * n; };
    auto vIdx = [n, nL](int m) { return nL + (m - 1) * n; };  // m = 1..N

    for (int k = 0; k <= N; ++k) {
        const bool end = shunt && (k == 0 || k == N);
        const double f = end ? 2.0 : 1.0;                     // half sections at the ends
        const Eigen::MatrixXd Lk_inv = f * Linv;              // (L_k)^-1
        const Eigen::MatrixXd Rk = (shunt ? (end ? 0.5 : 1.0) * d : length) * Rp;
        // L_k di_k/dt = v_left - v_right - R_k i_k
        A.block(iIdx(k), iIdx(k), n, n) = -Lk_inv * Rk;
        if (k == 0) B.block(iIdx(k), 0, n, n) = Lk_inv;                       // v_left = port 1
        else A.block(iIdx(k), vIdx(k), n, n) = Lk_inv;                       // v_left = v_k
        if (k == N) B.block(iIdx(k), n, n, n) = -Lk_inv;                      // v_right = port 2
        else A.block(iIdx(k), vIdx(k + 1), n, n) = -Lk_inv;                  // v_right = v_{k+1}
    }
    for (int m = 1; m <= N; ++m) {
        // C' d dv_m/dt = i_{m-1} - i_m - G' d v_m
        A.block(vIdx(m), iIdx(m - 1), n, n) = Cinv;
        A.block(vIdx(m), iIdx(m), n, n) = -Cinv;
        A.block(vIdx(m), vIdx(m), n, n) = -Cinv * (Gp * d);
    }
    C.block(0, iIdx(0), n, n) = Eigen::MatrixXd::Identity(n, n);
    C.block(n, iIdx(N), n, n) = -Eigen::MatrixXd::Identity(n, n);
    return true;
}

// ====================================================================== wideband series impedance
namespace {
/// Non-negative least squares (Lawson-Hanson): min |A x - b|, x >= 0.
Eigen::VectorXd nnls(const Eigen::MatrixXd& A, const Eigen::VectorXd& b)
{
    const int n = static_cast<int>(A.cols());
    Eigen::VectorXd x = Eigen::VectorXd::Zero(n);
    std::vector<char> passive(static_cast<size_t>(n), 0);
    const double tol = 1e-12 * std::max(1.0, (A.transpose() * b).cwiseAbs().maxCoeff());
    for (int outer = 0; outer < 5 * n + 20; ++outer) {
        const Eigen::VectorXd w = A.transpose() * (b - A * x);
        int best = -1;
        double wmax = tol;
        for (int j = 0; j < n; ++j) if (!passive[static_cast<size_t>(j)] && w(j) > wmax) { wmax = w(j); best = j; }
        if (best < 0) break;
        passive[static_cast<size_t>(best)] = 1;
        for (int inner = 0; inner < 5 * n + 20; ++inner) {
            std::vector<int> idx;
            for (int j = 0; j < n; ++j) if (passive[static_cast<size_t>(j)]) idx.push_back(j);
            Eigen::MatrixXd Ap(A.rows(), static_cast<int>(idx.size()));
            for (size_t c = 0; c < idx.size(); ++c) Ap.col(static_cast<int>(c)) = A.col(idx[c]);
            const Eigen::VectorXd sp = Ap.colPivHouseholderQr().solve(b);
            Eigen::VectorXd s = Eigen::VectorXd::Zero(n);
            for (size_t c = 0; c < idx.size(); ++c) s(idx[c]) = sp(static_cast<int>(c));
            bool ok = true;
            double alpha = 1.0;
            for (int j : idx) if (s(j) <= 0.0) { ok = false; alpha = std::min(alpha, x(j) / (x(j) - s(j))); }
            if (ok) { x = s; break; }
            x += alpha * (s - x);
            for (int j : idx) if (x(j) <= 1e-15 * std::max(1.0, x.cwiseAbs().maxCoeff())) { x(j) = 0.0; passive[static_cast<size_t>(j)] = 0; }
        }
    }
    return x;
}
} // namespace

Eigen::MatrixXcd WidebandSeriesFit::evaluate(double omega) const
{
    const std::complex<double> s(0.0, omega);
    Eigen::MatrixXcd Z = R0.cast<std::complex<double>>() + s * Linf.cast<std::complex<double>>();
    for (size_t m = 0; m < poles.size(); ++m) Z += (s / (s + poles[m])) * Rm[m].cast<std::complex<double>>();
    return Z;
}

WidebandSeriesFit LadderLine::fitSeriesImpedance(const std::function<Eigen::MatrixXcd(double)>& Zp,
    double refHz, double fminHz, double fmaxHz, int poles)
{
    if (!(fminHz > 0.0) || !(fmaxHz > fminHz)) throw std::invalid_argument("wideband line: need 0 < fmin < fmax.");
    const double decades = std::log10(fmaxHz / fminHz);
    const int M = poles > 0 ? poles : std::max(3, static_cast<int>(std::lround(decades)));
    const int K = std::max(40, static_cast<int>(std::ceil(20.0 * decades)));
    const double wref = 2.0 * M_PI * refHz;
    const Eigen::MatrixXcd Zref = Zp(wref);
    const int n = static_cast<int>(Zref.rows());
    // constant real modal transformation: eigenvectors of the symmetric part of L' at the reference frequency
    Eigen::MatrixXd Lref = Zref.imag() / wref;
    Lref = 0.5 * (Lref + Lref.transpose()).eval();
    const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> es(Lref);
    const Eigen::MatrixXd T = es.eigenvectors();

    WidebandSeriesFit fit;
    fit.fmin = fminHz; fit.fmax = fmaxHz;
    fit.poles.resize(static_cast<size_t>(M));
    for (int m = 0; m < M; ++m)
        fit.poles[static_cast<size_t>(m)] = 2.0 * M_PI * fminHz * std::pow(fmaxHz / fminHz, (m + 0.5) / M);
    std::vector<double> w(static_cast<size_t>(K));
    std::vector<Eigen::MatrixXcd> Zs(static_cast<size_t>(K));
    for (int k = 0; k < K; ++k) {
        w[static_cast<size_t>(k)] = 2.0 * M_PI * fminHz * std::pow(fmaxHz / fminHz, static_cast<double>(k) / (K - 1));
        Zs[static_cast<size_t>(k)] = Zp(w[static_cast<size_t>(k)]);
    }
    Eigen::VectorXd r0 = Eigen::VectorXd::Zero(n), linf = Eigen::VectorXd::Zero(n);
    Eigen::MatrixXd rm = Eigen::MatrixXd::Zero(n, M);
    // The constant term is the DC resistance (Z at 1e-3 of the lowest fitted frequency), not a
    // free parameter: fitted from 0.1 Hz it comes out 0.6 % low for the 200 km CIGRE B4 cable loop (4.41 against
    // 4.437 ohm), an offset of 0.1-0.2 kV of V_dc in the link runs. The poles and L_inf fit the rest.
    const Eigen::MatrixXd Rdc = Zp(2.0 * M_PI * 1e-3 * fminHz).real();
    for (int i = 0; i < n; ++i) {
        std::vector<std::complex<double>> z(static_cast<size_t>(K));
        for (int k = 0; k < K; ++k) z[static_cast<size_t>(k)] = (T.col(i).transpose() * Zs[static_cast<size_t>(k)] * T.col(i))(0, 0);
        const double r0fix = std::max(0.0, (T.col(i).transpose() * Rdc * T.col(i))(0, 0));
        // Linf > 0 is needed for the state-space form: keep at least 30 % of L at the top of the band
        double lmin = 0.3 * z.back().imag() / w.back();
        if (!(lmin > 0.0)) lmin = 0.3 * std::max(es.eigenvalues()(i), 1e-12);
        Eigen::MatrixXd Amat(2 * K, 2 + M);
        Eigen::VectorXd rhs(2 * K);
        for (int k = 0; k < K; ++k) {
            const double wk = w[static_cast<size_t>(k)], sc = 1.0 / std::max(std::abs(z[static_cast<size_t>(k)]), 1e-300);
            Amat(2 * k, 0) = 0.0;             Amat(2 * k + 1, 0) = 0.0;          // R0: fixed to the DC value
            Amat(2 * k, 1) = 0.0;             Amat(2 * k + 1, 1) = sc * wk;      // Linf - lmin
            for (int m = 0; m < M; ++m) {
                const double p = fit.poles[static_cast<size_t>(m)], den = wk * wk + p * p;
                Amat(2 * k, 2 + m) = sc * wk * wk / den;
                Amat(2 * k + 1, 2 + m) = sc * wk * p / den;
            }
            rhs(2 * k) = sc * (z[static_cast<size_t>(k)].real() - r0fix);
            rhs(2 * k + 1) = sc * (z[static_cast<size_t>(k)].imag() - wk * lmin);
        }
        const Eigen::VectorXd x = nnls(Amat, rhs);
        r0(i) = r0fix;
        linf(i) = lmin + x(1);
        rm.row(i) = x.tail(M).transpose();
    }
    fit.R0 = T * r0.asDiagonal() * T.transpose();
    fit.Linf = T * linf.asDiagonal() * T.transpose();
    fit.Rm.resize(static_cast<size_t>(M));
    for (int m = 0; m < M; ++m) fit.Rm[static_cast<size_t>(m)] = T * rm.col(m).asDiagonal() * T.transpose();
    for (int k = 0; k < K; ++k) {
        const double e = (fit.evaluate(w[static_cast<size_t>(k)]) - Zs[static_cast<size_t>(k)]).norm() / std::max(Zs[static_cast<size_t>(k)].norm(), 1e-300);
        fit.maxRelError = std::max(fit.maxRelError, e);
    }
    return fit;
}

bool LadderLine::widebandStateSpace(const WidebandSeriesFit& fit,
    const Eigen::MatrixXd& Gp, const Eigen::MatrixXd& Cp, double length, int sections,
    Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D)
{
    const int n = static_cast<int>(fit.Linf.rows());
    const int M = static_cast<int>(fit.poles.size());
    if (n == 0 || !(length > 0.0)) return false;
    const bool shunt = !(Cp.isZero(0.0));
    const int N = shunt ? std::max(1, sections) : 0;
    const double d = shunt ? length / N : length;
    const int nI = (N + 1) * n;             // series currents
    const int nW = (N + 1) * M * n;         // Foster inductor currents
    const int nx = nI + nW + N * n;
    A = Eigen::MatrixXd::Zero(nx, nx);
    B = Eigen::MatrixXd::Zero(nx, 2 * n);
    C = Eigen::MatrixXd::Zero(2 * n, nx);
    D = Eigen::MatrixXd::Zero(2 * n, 2 * n);
    const Eigen::FullPivLU<Eigen::MatrixXd> luL(fit.Linf);
    if (!luL.isInvertible()) throw std::runtime_error("wideband line: Linf is singular.");
    const Eigen::MatrixXd Linv = luL.inverse();
    Eigen::MatrixXd Cinv;
    if (shunt) {
        const Eigen::FullPivLU<Eigen::MatrixXd> luC(Cp);
        if (!luC.isInvertible()) throw std::runtime_error("wideband line: C' is singular.");
        Cinv = luC.inverse() / d;
    }
    Eigen::MatrixXd Rsum = fit.R0;
    for (const auto& R : fit.Rm) Rsum += R;
    auto iIdx = [n](int k) { return k * n; };
    auto wIdx = [n, nI, M](int k, int m) { return nI + (k * M + m) * n; };
    auto vIdx = [n, nI, nW](int m) { return nI + nW + (m - 1) * n; };
    for (int k = 0; k <= N; ++k) {
        // the per-length branch equation does not depend on the branch length except through the node voltages:
        // l Linf di/dt = v_left - v_right - l (R0 + sum R_m) i + l sum R_m w_m
        const double l = shunt ? ((k == 0 || k == N) ? 0.5 * d : d) : length;
        A.block(iIdx(k), iIdx(k), n, n) = -Linv * Rsum;
        for (int m = 0; m < M; ++m) {
            A.block(iIdx(k), wIdx(k, m), n, n) = Linv * fit.Rm[static_cast<size_t>(m)];
            A.block(wIdx(k, m), iIdx(k), n, n) = fit.poles[static_cast<size_t>(m)] * Eigen::MatrixXd::Identity(n, n);
            A.block(wIdx(k, m), wIdx(k, m), n, n) = -fit.poles[static_cast<size_t>(m)] * Eigen::MatrixXd::Identity(n, n);
        }
        const Eigen::MatrixXd Lk_inv = Linv / l;
        if (k == 0) B.block(iIdx(k), 0, n, n) = Lk_inv;
        else A.block(iIdx(k), vIdx(k), n, n) = Lk_inv;
        if (k == N) B.block(iIdx(k), n, n, n) = -Lk_inv;
        else A.block(iIdx(k), vIdx(k + 1), n, n) = -Lk_inv;
    }
    for (int m = 1; m <= N; ++m) {
        A.block(vIdx(m), iIdx(m - 1), n, n) = Cinv;
        A.block(vIdx(m), iIdx(m), n, n) = -Cinv;
        A.block(vIdx(m), vIdx(m), n, n) = -Cinv * (Gp * d);
    }
    C.block(0, iIdx(0), n, n) = Eigen::MatrixXd::Identity(n, n);
    C.block(n, iIdx(N), n, n) = -Eigen::MatrixXd::Identity(n, n);
    return true;
}

bool LadderLine::linePortStateSpace(const std::string& name, const std::function<Eigen::MatrixXcd(double)>& Zp,
    const Eigen::MatrixXd& Rp, const Eigen::MatrixXd& Lp, const Eigen::MatrixXd& Gp, const Eigen::MatrixXd& Cp,
    double length, Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D) const
{
    if (!wideband_) {
        const int N = ladder_sections_ > 0 ? ladder_sections_ : autoSections(Lp, Cp, length);
        return ladderStateSpace(Rp, Lp, Gp, Cp, length, N, A, B, C, D);
    }
    if (wideband_fit_.poles.empty()) {
        wideband_fit_ = fitSeriesImpedance(Zp, ladder_fit_hz_, wideband_fmin_, wideband_fmax_, wideband_poles_);
        if (dc_r_scale_ != 1.0) wideband_fit_.R0 *= dc_r_scale_;   // dc_resistance_scale
    }
    // sections from the high-frequency (smallest) inductance: the fastest travelling wave
    const int N = ladder_sections_ > 0 ? ladder_sections_ : autoSections(wideband_fit_.Linf, Cp, length);
    if (!wideband_reported_) {
        std::cout << "[line] " << name << ": wideband series impedance, " << wideband_fit_.poles.size() << " poles over "
            << wideband_fit_.fmin << " Hz - " << wideband_fit_.fmax << " Hz, max fit error "
            << 100.0 * wideband_fit_.maxRelError << " %, " << N << " sections\n";
        wideband_reported_ = true;
        try {
            // fit quality for scripts and the web GUI: first conductor, exact Z'(jw) against the fitted model
            std::ofstream f(harmony_output::file(name + "_wideband_fit.csv"));
            f << "wideband_hz,r_exact_ohm_per_km,r_fit_ohm_per_km,l_exact_mh_per_km,l_fit_mh_per_km,error_percent\n" << std::setprecision(8);
            const int n = 80;
            for (int k = 0; k < n && f; ++k) {
                const double fr = wideband_fit_.fmin * std::pow(wideband_fit_.fmax / wideband_fit_.fmin, k / (n - 1.0));
                const double w = 2.0 * M_PI * fr;
                const Eigen::MatrixXcd ze = Zp(w), zf = wideband_fit_.evaluate(w);
                if (ze.rows() == 0 || zf.rows() != ze.rows()) break;
                f << fr << ',' << ze(0, 0).real() * 1e3 << ',' << zf(0, 0).real() * 1e3 << ','
                  << ze(0, 0).imag() / w * 1e6 << ',' << zf(0, 0).imag() / w * 1e6 << ','
                  << 100.0 * (zf - ze).norm() / std::max(ze.norm(), 1e-300) << '\n';
            }
        }
        catch (const std::exception&) {}   // the report is optional
    }
    if (front_damping_ > 0.0 && !Cp.isZero(0.0) && N > 0) {
        // One more Foster term (R_d parallel to gamma Linf) with its pole at the cut-off of a section,
        // omega_c = 2 / (d sqrt(lambda_max(Linf C'))) (slowest mode). The low-frequency inductance is unchanged.
        WidebandSeriesFit fit = wideband_fit_;
        const Eigen::EigenSolver<Eigen::MatrixXd> es(fit.Linf * Cp, false);
        const double lambda = es.eigenvalues().real().maxCoeff();
        if (lambda > 0.0) {
            const double p = 2.0 / ((length / N) * std::sqrt(lambda));
            fit.poles.push_back(p);
            fit.Rm.push_back(p * front_damping_ * fit.Linf);
            fit.Linf *= (1.0 - front_damping_);
            return widebandStateSpace(fit, Gp, Cp, length, N, A, B, C, D);
        }
    }
    return widebandStateSpace(wideband_fit_, Gp, Cp, length, N, A, B, C, D);
}

