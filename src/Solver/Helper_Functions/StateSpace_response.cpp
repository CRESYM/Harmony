#include "StateSpace_response.h"
#include "Differential_equations.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {
constexpr double kTwoPi = 6.283185307179586476925286766559;
using cd = std::complex<double>;

std::string forcedMode() {
    const char* v = std::getenv("HARMONY_SS_MODE");
    return v ? std::string(v) : std::string("auto");
}

bool sameMatrix(const Eigen::MatrixXd& a, const Eigen::MatrixXd& b) {
    return a.rows() == b.rows() && a.cols() == b.cols() &&
        (a.size() == 0 || std::memcmp(a.data(), b.data(), sizeof(double) * a.size()) == 0);
}

/// Parlett-Reinsch balancing with powers of two (exact): Ab = S^-1 A S, returns diag(S).
Eigen::VectorXd balance(Eigen::MatrixXd& Ab) {
    const Eigen::Index n = Ab.rows();
    Eigen::VectorXd scale = Eigen::VectorXd::Ones(n);
    const double radix = 2.0, sqrdx = radix * radix;
    bool done = false;
    for (int iter = 0; !done && iter < 100; ++iter) {
        done = true;
        for (Eigen::Index i = 0; i < n; ++i) {
            double c = Ab.col(i).cwiseAbs().sum() - std::abs(Ab(i, i));
            double r = Ab.row(i).cwiseAbs().sum() - std::abs(Ab(i, i));
            if (c == 0.0 || r == 0.0) continue;
            const double s = c + r;
            double f = 1.0, g = r / radix;
            while (c < g) { f *= radix; c *= sqrdx; }
            g = r * radix;
            while (c >= g) { f /= radix; c /= sqrdx; }
            if ((c + r) / f < 0.95 * s) {
                done = false;
                scale(i) *= f;
                Ab.row(i) /= f;
                Ab.col(i) *= f;
            }
        }
    }
    return scale;
}
}  // namespace

Eigen::MatrixXcd StateSpaceResponse::direct(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
    const Eigen::MatrixXd& C, const Eigen::MatrixXd& D, std::complex<double> s) {
    Eigen::MatrixXcd Y = D.cast<cd>();
    if (A.rows() == 0) return Y;
    Eigen::MatrixXcd M = -A.cast<cd>();
    M.diagonal().array() += s;
    Y.noalias() += C.cast<cd>() * Eigen::PartialPivLU<Eigen::MatrixXcd>(M).solve(B.cast<cd>());
    return Y;
}

bool StateSpaceResponse::sameModel(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
    const Eigen::MatrixXd& C, const Eigen::MatrixXd& D) const {
    return prepared_ && sameMatrix(A, A_) && sameMatrix(B, B_) && sameMatrix(C, C_) && sameMatrix(D, D_);
}

bool StateSpaceResponse::prepareModal() {
    // balanced decomposition: unbalanced, badly scaled matrices (delay blocks) can give wrong modes
    Eigen::MatrixXcd V;
    bool ok = true;
    const Eigen::VectorXcd lambda = balancedEigenvalues(A_, &V, &ok);
    if (!ok) return false;
    const Eigen::PartialPivLU<Eigen::MatrixXcd> luV(V);
    // Conditioning guard: a nearly defective A loses ~cond(V)*eps accuracy in modal form.
    if (!(luV.rcond() > 1e-8)) return false;
    lambda_ = lambda;
    WB_ = luV.solve(B_.cast<cd>());
    CV_ = C_.cast<cd>() * V;
    return WB_.allFinite() && CV_.allFinite();
}

bool StateSpaceResponse::prepareHessenberg() {
    Eigen::MatrixXd Ab = A_;
    const Eigen::VectorXd sc = balance(Ab);   // Ab = S^-1 A S
    const Eigen::HessenbergDecomposition<Eigen::MatrixXd> hd(Ab);
    const Eigen::MatrixXd Q = hd.matrixQ();
    const Eigen::MatrixXd H = hd.matrixH();
    Hc_ = H.cast<cd>();
    QtB_ = (Q.transpose() * (sc.cwiseInverse().asDiagonal() * B_)).cast<cd>();
    CQ_ = ((C_ * sc.asDiagonal()) * Q).cast<cd>();
    return Hc_.allFinite() && QtB_.allFinite() && CQ_.allFinite();
}

Eigen::MatrixXcd StateSpaceResponse::evalModal(std::complex<double> s) const {
    Eigen::MatrixXcd Y = Dc_;
    Y.noalias() += CV_ * ((s - lambda_.array()).inverse().matrix().asDiagonal() * WB_);
    return Y;
}

Eigen::MatrixXcd StateSpaceResponse::evalHessenberg(std::complex<double> s) {
    // (sI - H) X = Q^T S^-1 B by Gaussian elimination with adjacent-row partial
    // pivoting (keeps the Hessenberg structure: O(n^2) per right-hand side).
    const Eigen::Index n = Hc_.rows();
    // per thread: the exact Nyquist count evaluates frequencies in parallel
    thread_local Eigen::MatrixXcd work_;
    work_ = -Hc_;
    work_.diagonal().array() += s;
    Eigen::MatrixXcd X = QtB_;
    for (Eigen::Index k = 0; k + 1 < n; ++k) {

        if (std::abs(work_(k + 1, k)) > std::abs(work_(k, k))) {
            for (Eigen::Index j = k; j < n; ++j) std::swap(work_(k, j), work_(k + 1, j));
            X.row(k).swap(X.row(k + 1));
        }
        const cd piv = work_(k, k);
        if (piv == cd(0.0, 0.0)) continue;   // s exactly on a pole
        const cd l = work_(k + 1, k) / piv;
        if (l == cd(0.0, 0.0)) continue;
        for (Eigen::Index j = k + 1; j < n; ++j) work_(k + 1, j) -= l * work_(k, j);
        X.row(k + 1) -= l * X.row(k);

    }
    work_.triangularView<Eigen::Upper>().solveInPlace(X);
    Eigen::MatrixXcd Y = Dc_;
    Y.noalias() += CQ_ * X;
    return Y;
}

bool StateSpaceResponse::selfTest(Path p) {
    // Compare with the direct LU solve at frequencies spanning typical ranges and the model's poles.
    double wmax = 1.0;
    if (p == Path::Modal) wmax = std::max(1.0, lambda_.cwiseAbs().maxCoeff());
    const double test_w[] = { kTwoPi * 1.0, kTwoPi * 50.0, kTwoPi * 1000.0, kTwoPi * 5000.0, 0.5 * wmax };
    for (double w : test_w) {
        const cd s(0.0, w);
        const Eigen::MatrixXcd ref = direct(A_, B_, C_, D_, s);
        const Eigen::MatrixXcd y = (p == Path::Modal) ? evalModal(s) : evalHessenberg(s);
        if (!y.allFinite()) return false;
        if ((y - ref).norm() > 1e-9 * std::max(ref.norm(), 1e-300)) return false;
    }
    return true;
}

void StateSpaceResponse::prepare(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
    const Eigen::MatrixXd& C, const Eigen::MatrixXd& D) {
    A_ = A; B_ = B; C_ = C; D_ = D;
    Dc_ = D.cast<cd>();
    prepared_ = true;
    path_ = Path::Direct;
    if (A.rows() == 0 || !A.allFinite() || !B.allFinite() || !C.allFinite()) return;
    const std::string mode = forcedMode();
    if (mode == "direct") return;
    if ((mode == "auto" || mode == "modal") && prepareModal() && selfTest(Path::Modal)) {
        path_ = Path::Modal;
        return;
    }
    if (mode != "modal" && prepareHessenberg() && selfTest(Path::Hessenberg))
        path_ = Path::Hessenberg;
}

Eigen::MatrixXcd StateSpaceResponse::evaluate(const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
    const Eigen::MatrixXd& C, const Eigen::MatrixXd& D, std::complex<double> s) {
    if (!sameModel(A, B, C, D)) prepare(A, B, C, D);
    if (A_.rows() == 0) return Dc_;
    switch (path_) {
    case Path::Modal:
        // Guard: s (almost) on a pole -> direct solve for this point.
        if ((s - lambda_.array()).abs().minCoeff() > 1e-9 * std::max(1.0, std::abs(s)))
            return evalModal(s);
        break;
    case Path::Hessenberg:
        return evalHessenberg(s);
    default:
        break;
    }
    return direct(A_, B_, C_, D_, s);
}
