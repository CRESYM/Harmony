/**
 * @file Differential_equations.cpp
 * @brief Implementation of Equilibrium finding, Padé delays, and discretization utilities.
 */
#include "Differential_equations.h"

#include <kinsol/kinsol.h>
#include <nvector/nvector_serial.h>
#include <sunlinsol/sunlinsol_dense.h>
#include <sunmatrix/sunmatrix_dense.h>
#include <sundials/sundials_context.h>
#include <sundials/sundials_types.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


// ===================================================================
//  Helpers: Eigen <-> SUNDIALS
// ===================================================================

static Eigen::VectorXd nv2eigen(N_Vector v, int n) {
    Eigen::VectorXd x(n);
    sunrealtype* d = N_VGetArrayPointer(v);
    for (int i = 0; i < n; ++i) x(i) = static_cast<double>(d[i]);
    return x;
}

static void eigen2nv(N_Vector v, const Eigen::VectorXd& x) {
    sunrealtype* d = N_VGetArrayPointer(v);
    for (int i = 0; i < static_cast<int>(x.size()); ++i)
        d[i] = static_cast<sunrealtype>(x(i));
}

static void eigen2sun(SUNMatrix J, const Eigen::MatrixXd& M) {
    int n = static_cast<int>(M.rows());
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i)
            SM_ELEMENT_D(J, i, j) = static_cast<sunrealtype>(M(i, j));
}


// ===================================================================
//  Callback user data
// ===================================================================

struct KINSOLUserData {
    const RHSFunc* rhs;
    const JacFunc* jac;
    Eigen::VectorXd u;
    int n;
};


// ===================================================================
//  KINSOL callbacks
// ===================================================================

static int kinsol_res_cb(N_Vector u, N_Vector fval, void* ud) {
    auto* d = static_cast<KINSOLUserData*>(ud);
    eigen2nv(fval, (*d->rhs)(0.0, nv2eigen(u, d->n), d->u));
    return 0;
}

static int kinsol_jac_cb(N_Vector u, N_Vector, SUNMatrix J, void* ud,
    N_Vector, N_Vector) {
    auto* d = static_cast<KINSOLUserData*>(ud);
    eigen2sun(J, (*d->jac)(0.0, nv2eigen(u, d->n), d->u));
    return 0;
}

static int kinsol_fd_jac_cb(N_Vector u, N_Vector, SUNMatrix J, void* ud,
    N_Vector, N_Vector) {
    auto* d = static_cast<KINSOLUserData*>(ud);
    auto [A, B] = computeJacobians(*d->rhs, nv2eigen(u, d->n), d->u, 0.0);
    (void)B;
    eigen2sun(J, A);
    return 0;
}

static KINSOLConfig withAutoScaling(
    const KINSOLConfig& cfg,
    const RHSFunc& rhs,
    const Eigen::VectorXd& x0,
    const Eigen::VectorXd& u,
    const Eigen::VectorXd& x_typical = Eigen::VectorXd())
{
    // KINSOL multiplies by its scaling vectors (D_u du, D_F F): they are the inverses of the typical sizes.
    // States: max(|x0_j|, 1), or max(|x0_j|, x_typical_j) when the caller gives the typical sizes (states that are
    // small by construction, e.g. Pade delay states). Equations: the largest term of equation i, max_j |J_ij| x_typ_j
    // (and the inputs, |B_ik| |u_k|), so that the tolerance is relative to the size of the equation and does not
    // depend on the residual at the start point. (Scaling by the typical sizes themselves, not their inverses, puts
    // the residual tolerance out of reach: the solves then stop on the step tolerance, at an accuracy that depends
    // on how far the start point is from the solution.)
    KINSOLConfig scaled = cfg;
    const Eigen::VectorXd x_typ = (x_typical.size() == x0.size())
        ? Eigen::VectorXd(x0.cwiseAbs().cwiseMax(x_typical.cwiseAbs()).cwiseMax(1e-30))
        : Eigen::VectorXd(x0.cwiseAbs().cwiseMax(1.0));
    if (scaled.x_scale.size() != x0.size())
        scaled.x_scale = x_typ.cwiseInverse();
    if (scaled.f_scale.size() != x0.size()) {
        const auto [A, B] = computeJacobians(rhs, x0, u, 0.0);
        Eigen::VectorXd f_typ = Eigen::VectorXd::Ones(x0.size());
        for (int i = 0; i < x0.size(); ++i) {
            double s = 0.0;
            for (int j = 0; j < A.cols(); ++j) s = std::max(s, std::abs(A(i, j)) * x_typ(j));
            for (int k = 0; k < B.cols() && k < u.size(); ++k) s = std::max(s, std::abs(B(i, k) * u(k)));
            if (std::isfinite(s) && s > 0.0) f_typ(i) = s;
        }
        scaled.f_scale = f_typ.cwiseInverse();
    }
    return scaled;
}


// ===================================================================
//  KINSOL single-strategy solve (internal)
// ===================================================================

// Error handler for the SUNDIALS context: keeps the last message (in *err_user_data, a std::string).
static void kinsol_collect_err(int, const char*, const char*, const char* msg, SUNErrCode,
                               void* err_user_data, SUNContext)
{
    if (err_user_data && msg) *static_cast<std::string*>(err_user_data) = msg;
}

static Eigen::VectorXd kinsolSolve(
    const RHSFunc& rhs, const Eigen::VectorXd& x0,
    const Eigen::VectorXd& u, const KINSOLConfig& cfg,
    const JacFunc& jac)
{
    int n = static_cast<int>(x0.size());

    SUNContext ctx;
    if (SUNContext_Create(SUN_COMM_NULL, &ctx) != 0)
        throw std::runtime_error("SUNContext_Create failed");
    // SUNDIALS' own handler prints every failure as an "[ERROR]" line, also when a later strategy of
    // findEquilibriumRobust solves the problem. The message is kept here and goes into the exception instead.
    std::string sundials_msg;
    SUNContext_ClearErrHandlers(ctx);
    SUNContext_PushErrHandler(ctx, kinsol_collect_err, &sundials_msg);

    N_Vector y = N_VNew_Serial(static_cast<sunindextype>(n), ctx);
    N_Vector xs = N_VNew_Serial(static_cast<sunindextype>(n), ctx);
    N_Vector fs = N_VNew_Serial(static_cast<sunindextype>(n), ctx);
    eigen2nv(y, x0);

    if (cfg.x_scale.size() == n) eigen2nv(xs, cfg.x_scale);
    else N_VConst(1.0, xs);
    if (cfg.f_scale.size() == n) eigen2nv(fs, cfg.f_scale);
    else N_VConst(1.0, fs);

    void* kin = KINCreate(ctx);
    KINSOLUserData ud = { &rhs, &jac, u, n };
    KINSetUserData(kin, &ud);
    KINInit(kin, kinsol_res_cb, y);
    KINSetFuncNormTol(kin, static_cast<sunrealtype>(cfg.ftol));
    KINSetScaledStepTol(kin, static_cast<sunrealtype>(cfg.stol));
    KINSetNumMaxIters(kin, cfg.max_iter);
    // No cap on the Newton step: KINSOL's default (1000 times the scaled start vector) stops the first steps from a
    // start at zero (scale 1) towards states of 1e5 (five capped steps: flag -7). The strategies of
    // findEquilibriumRobust are the globalisation.
    KINSetMaxNewtonStep(kin, 1e300);

    if (cfg.damping < 1.0 && cfg.damping > 0.0)
        KINSetDamping(kin, static_cast<sunrealtype>(cfg.damping));
    if (cfg.strategy == KINSOLStrategy::FixedPoint && cfg.maa > 0)
        KINSetMAA(kin, static_cast<long>(cfg.maa));

    SUNMatrix A = nullptr;
    SUNLinearSolver LS = nullptr;
    if (cfg.strategy != KINSOLStrategy::FixedPoint) {
        A = SUNDenseMatrix(static_cast<sunindextype>(n), static_cast<sunindextype>(n), ctx);
        LS = SUNLinSol_Dense(y, A, ctx);
        KINSetLinearSolver(kin, LS, A);
        if (cfg.use_analytical_jac && jac)
            KINSetJacFn(kin, kinsol_jac_cb);
        else
            KINSetJacFn(kin, kinsol_fd_jac_cb);
    }

    int strat;
    switch (cfg.strategy) {
    case KINSOLStrategy::Newton:     strat = KIN_NONE;       break;
    case KINSOLStrategy::LineSearch:  strat = KIN_LINESEARCH; break;
    case KINSOLStrategy::Picard:     strat = KIN_PICARD;     break;
    case KINSOLStrategy::FixedPoint: strat = KIN_FP;         break;
    default:                         strat = KIN_LINESEARCH; break;
    }

    int flag = KINSol(kin, y, strat, xs, fs);

    // KIN_STEP_LT_STPTOL (2): KINSOL stopped because the step became small, not because the scaled residual
    // met ftol; the point may be a stagnation, not a solution. Accept it only when the scaled residual is small
    // (max norm of D_F F below max(1e-6, 1e3 ftol)); otherwise it is a failure and the next strategy is tried.
    double stall_norm = 0.0;
    if (flag == KIN_STEP_LT_STPTOL) {
        const Eigen::VectorXd fr = rhs(0.0, nv2eigen(y, n), u);
        for (int i = 0; i < n; ++i) {
            const double s = (cfg.f_scale.size() == n) ? cfg.f_scale(i) : 1.0;
            stall_norm = std::max(stall_norm, std::abs(s * fr(i)));
        }
        if (!(stall_norm <= std::max(1e-6, 1e3 * cfg.ftol))) flag = -101;
    }

    Eigen::VectorXd result;
    if (flag >= 0) {
        result = nv2eigen(y, n);
        long nfe = 0, nni = 0;
        KINGetNumFuncEvals(kin, &nfe);
        KINGetNumNonlinSolvIters(kin, &nni);
        std::cout << "[KINSOL] Evals:" << nfe << " Iters:" << nni << "\n";
    }

    N_VDestroy(y); N_VDestroy(xs); N_VDestroy(fs);
    KINFree(&kin);
    if (LS) SUNLinSolFree(LS);
    if (A)  SUNMatDestroy(A);
    SUNContext_Free(&ctx);

    // a step that left the finite numbers is no solution, whatever the flag says
    if (flag >= 0 && (!result.allFinite() || !rhs(0.0, result, u).allFinite())) flag = -100;
    if (flag < 0) {
        std::string msg = flag == -100 ? std::string("KINSOL: no finite solution")
            : flag == -101 ? "KINSOL: stopped on the step tolerance with scaled residual " + std::to_string(stall_norm)
            : "KINSOL flag " + std::to_string(flag);
        if (flag == KIN_LINESEARCH_NONCONV) msg += " (line search failed)";
        else if (flag == KIN_MAXITER_REACHED) msg += " (max iterations)";
        if (!sundials_msg.empty()) msg += ": " + sundials_msg;
        throw std::runtime_error(msg);
    }
    return result;
}


// ===================================================================
//  PUBLIC: findEquilibriumRobust — cascade
// ===================================================================

Eigen::VectorXd findEquilibriumRobust(
    const RHSFunc& rhs, const Eigen::VectorXd& x0,
    const Eigen::VectorXd& u, const JacFunc& jac, const Eigen::VectorXd& x_typical)
{
    if (x0.size() == 0 || u.size() == 0)
        throw std::invalid_argument("x0 and u must be non-empty.");

    // 1. Newton (MMC JSON/GFL often fails KIN_LINESEARCH then recovers here)
    try {
        KINSOLConfig c;
        c.strategy = KINSOLStrategy::Newton;
        c.max_iter = 300;
        c = withAutoScaling(c, rhs, x0, u, x_typical);
        std::cout << "[Robust] Newton...\n";
        return kinsolSolve(rhs, x0, u, c, jac);
    }
    catch (const std::exception& e) {
        std::cout << "[Robust] Newton failed: " << e.what() << "\n";
    }

    // 2. LineSearch
    try {
        KINSOLConfig c;
        c.strategy = KINSOLStrategy::LineSearch;
        c.max_iter = 300;
        c = withAutoScaling(c, rhs, x0, u, x_typical);
        std::cout << "[Robust] LineSearch...\n";
        return kinsolSolve(rhs, x0, u, c, jac);
    }
    catch (const std::exception& e) {
        std::cout << "[Robust] LineSearch failed: " << e.what() << "\n";
    }

    // 3. Relaxed warmup → tight
    try {
        KINSOLConfig cw;
        cw.strategy = KINSOLStrategy::LineSearch;
        cw.ftol = 1e-4;
        cw.stol = 1e-4;
        cw.max_iter = 500;
        cw = withAutoScaling(cw, rhs, x0, u, x_typical);
        std::cout << "[Robust] Relaxed warmup...\n";
        auto xw = kinsolSolve(rhs, x0, u, cw, jac);

        KINSOLConfig ct;
        ct.strategy = KINSOLStrategy::Newton;
        ct.max_iter = 200;
        ct = withAutoScaling(ct, rhs, xw, u, x_typical);
        std::cout << "[Robust] Tight finish...\n";
        return kinsolSolve(rhs, xw, u, ct, jac);
    }
    catch (const std::exception& e) {
        std::cout << "[Robust] Warmup/Newton failed: " << e.what() << "\n";
    }

    // 4. Damped Picard → Newton
    try {
        KINSOLConfig cp;
        cp.strategy = KINSOLStrategy::Picard;
        cp.damping = 0.5;
        cp.max_iter = 2000;
        cp.ftol = 1e-8;
        cp.stol = 1e-8;
        cp = withAutoScaling(cp, rhs, x0, u, x_typical);
        std::cout << "[Robust] Damped Picard...\n";
        auto xp = kinsolSolve(rhs, x0, u, cp, jac);

        KINSOLConfig ct;
        ct.strategy = KINSOLStrategy::Newton;
        ct.max_iter = 100;
        ct = withAutoScaling(ct, rhs, xp, u, x_typical);
        return kinsolSolve(rhs, xp, u, ct, jac);
    }
    catch (const std::exception& e) {
        std::cout << "[Robust] Picard/Newton failed: " << e.what() << "\n";
    }

    throw std::runtime_error("[KINSOL] All strategies exhausted.");
}


// ===================================================================
//  PUBLIC: computeJacobiansScaled — central differences, step chosen per entry
// ===================================================================

std::pair<Eigen::MatrixXd, Eigen::MatrixXd> computeJacobiansScaled(
    const RHSFunc& rhs, const Eigen::VectorXd& x,
    const Eigen::VectorXd& u, double t)
{
    // Relative step 1e-3: the device equations are mostly bilinear (central differences exact) and their terms
    // reach 1e8, so round-off decides. MMC admittance near a 13 Hz resonance (pscad_mmc_gfl c6): 1e-3 against
    // 3e-4 and 3e-3 within 1.5e-5; 1e-5 is 1e-3 off, 1e-6 1.4e-2.
    const double rel = 1e-3, floor_small = 1e-8;
    const int nx = static_cast<int>(x.size());
    auto [A, B] = computeJacobians(rhs, x, u, t, rel);   // large steps: rel * max(1, |x|)
    auto column = [&](int i, double h) {
        Eigen::VectorXd xp = x, xm = x;
        xp(i) += h; xm(i) -= h;
        return Eigen::VectorXd((rhs(t, xp, u) - rhs(t, xm, u)) / (2.0 * h));
    };
    for (int i = 0; i < nx; ++i) {
        const double h_small = std::max(rel * std::abs(x(i)), floor_small);
        if (rel <= 4.0 * h_small) continue;              // |x| of 0.25 and above: one step serves
        const Eigen::VectorXd c_small = column(i, h_small);
        const Eigen::VectorXd c_mid = column(i, std::sqrt(rel * h_small));
        for (int r = 0; r < A.rows(); ++r)
            if (std::abs(A(r, i) - c_mid(r)) > std::abs(c_mid(r) - c_small(r)))
                A(r, i) = c_small(r);                    // curvature inside the large step
    }
    return { A, B };
}


// ===================================================================
//  PUBLIC: computeJacobians — central differences, adaptive step
// ===================================================================

std::pair<Eigen::MatrixXd, Eigen::MatrixXd> computeJacobians(
    const RHSFunc& rhs, const Eigen::VectorXd& x,
    const Eigen::VectorXd& u, double t, double eps, double state_floor)
{
    if (state_floor < 0.0) state_floor = eps;
    const int nx = static_cast<int>(x.size());
    const int nu = static_cast<int>(u.size());
    const int nf = static_cast<int>(rhs(t, x, u).size());

    Eigen::MatrixXd A(nf, nx), B(nf, nu);

    for (int i = 0; i < nx; ++i) {
        double h = std::max(eps * std::abs(x(i)), state_floor);
        Eigen::VectorXd xp = x, xm = x;
        xp(i) += h; xm(i) -= h;
        A.col(i) = (rhs(t, xp, u) - rhs(t, xm, u)) / (2.0 * h);
    }
    // Inputs of one call share a scale (MMC/2LC/PV: volts). A zero q-axis
    // voltage must not shrink that channel to eps*1, or ∂f/∂vq is lost in
    // the cancellation of the large d-axis terms.
    double u_scale = 1.0;
    for (int j = 0; j < nu; ++j)
        u_scale = std::max(u_scale, std::abs(u(j)));
    for (int j = 0; j < nu; ++j) {
        double h = eps * std::max(u_scale, std::abs(u(j)));
        Eigen::VectorXd up = u, um = u;
        up(j) += h; um(j) -= h;
        B.col(j) = (rhs(t, x, up) - rhs(t, x, um)) / (2.0 * h);
    }
    return { A, B };
}


// ===================================================================
//  Padé delay
// ===================================================================

void padeDelaySystemMulti3(double T, MatrixXd& Ad, MatrixXd& Bd, MatrixXd& Cd, MatrixXd& Dd, int ns) {
    double a3 = T * T * T, a2 = 12 * T * T, a1 = 60 * T, a0 = 120;
    double b3 = -T * T * T, b2 = 12 * T * T, b1 = -60 * T, b0 = 120;
    Eigen::MatrixXd A(3, 3); A << -a2 / a3, -a1 / a3, -a0 / a3, 1, 0, 0, 0, 1, 0;
    Eigen::MatrixXd B(3, 1); B << 1, 0, 0;
    Eigen::MatrixXd C(1, 3); C << (b2 - b3 * a2 / a3) / a3, (b1 - b3 * a1 / a3) / a3, (b0 - b3 * a0 / a3) / a3;
    Eigen::MatrixXd D(1, 1); D << b3 / a3;
    for (int i = 0; i < ns; ++i) { Ad.block(i * 3, i * 3, 3, 3) = A; Bd.block(i * 3, i, 3, 1) = B; Cd.block(i, i * 3, 1, 3) = C; Dd(i, i) = D(0, 0); }
}

void padeDelaySystemMulti2(double T, MatrixXd& Ad, MatrixXd& Bd, MatrixXd& Cd, MatrixXd& Dd, int ns) {
    // Pade (2,2): e^{-sT} ~ (T^2 s^2 - 6 T s + 12) / (T^2 s^2 + 6 T s + 12), gain +1 at s = 0 and s -> inf.
    // The sign of the numerator matters: the opposite sign gives -e^{-sT}, an inverted modulation with
    // right-half-plane poles in the device model.
    double a2 = T * T, a1 = 6 * T, a0 = 12, b2 = T * T, b1 = -6 * T, b0 = 12;
    Eigen::MatrixXd A(2, 2); A << -a1 / a2, -a0 / a2, 1, 0;
    Eigen::MatrixXd B(2, 1); B << 1, 0;
    Eigen::MatrixXd C(1, 2); C << (b1 - b2 * a1 / a2) / a2, (b0 - b2 * a0 / a2) / a2;
    Eigen::MatrixXd D(1, 1); D << b2 / a2;
    for (int i = 0; i < ns; ++i) { 
        Ad.block(i * 2, i * 2, 2, 2) = A; 
        Bd.block(i * 2, i, 2, 1) = B; 
        Cd.block(i, i * 2, 1, 2) = C; 
        Dd(i, i) = D(0, 0); 
    }
}


// ===================================================================
//  Discretization (Tustin / bilinear)
// ===================================================================

void discretizeABCD(
    const Eigen::MatrixXd& A, const Eigen::MatrixXd& B,
    const Eigen::MatrixXd& C, const Eigen::MatrixXd& D, double Ts,
    Eigen::MatrixXd& Ad, Eigen::MatrixXd& Bd,
    Eigen::MatrixXd& Cd, Eigen::MatrixXd& Dd)
{
    if (Ts <= 0) throw std::invalid_argument("Ts must be positive.");
    if (A.rows() == 0 || A.cols() == 0) throw std::runtime_error("the network has no states (no inductor, capacitor, line or source). "
        "A time-domain run needs a network: connect the device to a grid (e.g. an ac_source through a line).");
    if (A.rows() != A.cols()) throw std::runtime_error("A must be square.");
    if (B.rows() != A.rows()) throw std::runtime_error("B rows != A rows.");
    if (C.cols() != A.cols()) throw std::runtime_error("C cols != A cols.");
    if (D.rows() != C.rows() || D.cols() != B.cols()) throw std::runtime_error("D mismatch.");

    const int n = static_cast<int>(A.rows());
    Eigen::MatrixXd I = Eigen::MatrixXd::Identity(n, n);
    Eigen::PartialPivLU<Eigen::MatrixXd> S(I - 0.5 * Ts * A);
    // Compute into temporaries first: callers may pass the same matrix as input and output
    // (e.g. C and Cd). Overwriting C before Dd = D + C S^-1 (Ts/2) B dropped the half-step
    // feed-through term and caused an O(Ts) amplitude error in DQsym.
    Eigen::MatrixXd Ad_n = S.solve(I + 0.5 * Ts * A);
    Eigen::MatrixXd Bd_n = S.solve(B) * std::sqrt(Ts);
    Eigen::MatrixXd Cd_n = std::sqrt(Ts) * C * S.solve(I);
    Eigen::MatrixXd Dd_n = D + C * S.solve(0.5 * Ts * B);
    Ad = std::move(Ad_n);
    Bd = std::move(Bd_n);
    Cd = std::move(Cd_n);
    Dd = std::move(Dd_n);
}


// ===================================================================
//  Eigenvalues with balancing
// ===================================================================

Eigen::VectorXcd balancedEigenvalues(const Eigen::MatrixXd& A, Eigen::MatrixXcd* V, bool* ok)
{
    const int n = static_cast<int>(A.rows());
    if (ok) *ok = true;
    if (n == 0 || A.cols() != n) { if (ok) *ok = false; return Eigen::VectorXcd(); }
    Eigen::MatrixXd M = A;
    Eigen::VectorXd scale = Eigen::VectorXd::Ones(n);
    // Parlett-Reinsch: make row and column norms (without the diagonal) comparable, with powers of 2
    const double radix = 2.0, sqrdx = radix * radix;
    for (int sweep = 0; sweep < 200; ++sweep) {
        bool done = true;
        for (int i = 0; i < n; ++i) {
            double c = 0.0, r = 0.0;
            for (int j = 0; j < n; ++j)
                if (j != i) { c += std::abs(M(j, i)); r += std::abs(M(i, j)); }
            if (c == 0.0 || r == 0.0 || !std::isfinite(c) || !std::isfinite(r)) continue;
            double g = r / radix, f = 1.0;
            const double s = c + r;
            while (c < g) { f *= radix; c *= sqrdx; }
            g = r * radix;
            while (c > g) { f /= radix; c /= sqrdx; }
            if ((c + r) / f < 0.95 * s) {
                done = false;
                scale(i) *= f;
                M.row(i) /= f;
                M.col(i) *= f;
            }
        }
        if (done) break;
    }
    Eigen::EigenSolver<Eigen::MatrixXd> es(M, V != nullptr);
    if (es.info() != Eigen::Success) {
        if (ok) *ok = false;
        Eigen::EigenSolver<Eigen::MatrixXd> plain(A, V != nullptr);
        if (V) *V = plain.eigenvectors();
        return plain.eigenvalues();
    }
    if (V) {
        *V = scale.cast<std::complex<double>>().asDiagonal() * es.eigenvectors();
        for (int k = 0; k < V->cols(); ++k) {
            const double nrm = V->col(k).norm();
            if (nrm > 0.0) V->col(k) /= nrm;
        }
    }
    return es.eigenvalues();
}
