// Clarabel backend of the OPF model (see Opf_model.h): interior point for the cone program.
#include "Opf_model.h"
#ifdef HARMONY_HAVE_CLARABEL

#include <clarabel.hpp>
#include <Eigen/Sparse>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <stdexcept>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace opf {

namespace {
struct Rows {
    std::vector<Eigen::Triplet<double>> a;
    std::vector<double> b;
    int add(const std::vector<std::pair<int, double>>& terms, double scale, double rhs) {
        const int r = static_cast<int>(b.size());
        for (const auto& t : terms) a.emplace_back(r, t.first, scale * t.second);
        b.push_back(rhs);
        return r;
    }
};
}

Status solveClarabel(Model& m, const SolveOptions& opt) {
    const int n = m.numVars();
    Rows zero, nonneg, soc;
    std::vector<int> socDims;

    // linear constraints: expr (sense) 0, with A x + s = b and s in the cone
    for (const auto& c : m.linear) {
        const LinExpr& e = c.expr.lin;
        if (c.sense == Sense::Equal) zero.add(e.terms, 1.0, -e.constant);
        else if (c.sense == Sense::LessEqual) nonneg.add(e.terms, 1.0, -e.constant);
        else nonneg.add(e.terms, -1.0, e.constant);
    }
    // bounds
    for (int i = 0; i < n; ++i) {
        const double lo = m.lb[static_cast<size_t>(i)], hi = m.ub[static_cast<size_t>(i)];
        if (std::isfinite(lo) && std::isfinite(hi) && lo == hi) { zero.add({ { i, 1.0 } }, 1.0, lo); continue; }
        if (std::isfinite(hi)) nonneg.add({ { i, 1.0 } }, 1.0, hi);
        if (std::isfinite(lo)) nonneg.add({ { i, 1.0 } }, -1.0, -lo);
    }
    // quadratic constraints as second-order cones
    for (const auto& cIn : m.quadratic) {
        QuadExpr e = cIn.expr;
        if (cIn.sense == Sense::Equal)
            throw std::runtime_error("clarabel: a quadratic equality is not a convex constraint");
        if (cIn.sense == Sense::GreaterEqual) e *= -1.0;     // now e <= 0
        std::vector<std::pair<int, double>> squares;         // a_k x_k^2, a_k > 0
        int by = -1, bz = -1;
        double bc = 0.0;                                     // - bc * y * z, bc > 0
        for (const auto& t : e.quad) {
            if (t.i == t.j && t.coef > 0.0) squares.emplace_back(t.i, t.coef);
            else if (t.i != t.j && t.coef < 0.0 && by < 0) { by = t.i; bz = t.j; bc = -t.coef; }
            else throw std::runtime_error("clarabel: a quadratic constraint is not of the form sum a x^2 <= c y z or sum a x^2 <= linear");
        }
        const bool hasLinear = !e.lin.terms.empty() || e.lin.constant != 0.0;
        if (by >= 0) {
            if (hasLinear) throw std::runtime_error("clarabel: a quadratic constraint has both a product y z and a linear part");
            // (y + z)^2 >= (y - z)^2 + 4 sum (a/c) x^2
            soc.add({ { by, 1.0 }, { bz, 1.0 } }, -1.0, 0.0);
            soc.add({ { by, 1.0 }, { bz, -1.0 } }, -1.0, 0.0);
            for (const auto& s : squares) soc.add({ { s.first, 2.0 * std::sqrt(s.second / bc) } }, -1.0, 0.0);
        }
        else {
            // t = -L(x) >= sum a x^2:  (t + 1)^2 >= (t - 1)^2 + 4 sum a x^2
            soc.add(e.lin.terms, 1.0, 1.0 - e.lin.constant);
            soc.add(e.lin.terms, 1.0, -1.0 - e.lin.constant);
            for (const auto& s : squares) soc.add({ { s.first, 2.0 * std::sqrt(s.second) } }, -1.0, 0.0);
        }
        socDims.push_back(2 + static_cast<int>(squares.size()));
    }

    const int nz = static_cast<int>(zero.b.size()), nn = static_cast<int>(nonneg.b.size()), ns = static_cast<int>(soc.b.size());
    std::vector<Eigen::Triplet<double>> trip;
    trip.reserve(zero.a.size() + nonneg.a.size() + soc.a.size());
    for (const auto& t : zero.a) trip.emplace_back(t.row(), t.col(), t.value());
    for (const auto& t : nonneg.a) trip.emplace_back(nz + t.row(), t.col(), t.value());
    for (const auto& t : soc.a) trip.emplace_back(nz + nn + t.row(), t.col(), t.value());
    Eigen::SparseMatrix<double> A(nz + nn + ns, n);
    A.setFromTriplets(trip.begin(), trip.end());
    A.makeCompressed();
    Eigen::VectorXd b(nz + nn + ns);
    for (int i = 0; i < nz; ++i) b(i) = zero.b[static_cast<size_t>(i)];
    for (int i = 0; i < nn; ++i) b(nz + i) = nonneg.b[static_cast<size_t>(i)];
    for (int i = 0; i < ns; ++i) b(nz + nn + i) = soc.b[static_cast<size_t>(i)];

    // objective 1/2 x' P x + q' x, P upper triangular
    std::vector<Eigen::Triplet<double>> ptrip;
    for (const auto& t : m.objective.quad) {
        if (t.i == t.j) ptrip.emplace_back(t.i, t.i, 2.0 * t.coef);
        else ptrip.emplace_back(std::min(t.i, t.j), std::max(t.i, t.j), t.coef);
    }
    Eigen::SparseMatrix<double> P(n, n);
    P.setFromTriplets(ptrip.begin(), ptrip.end());
    P.makeCompressed();
    Eigen::VectorXd q = Eigen::VectorXd::Zero(n);
    for (const auto& t : m.objective.lin.terms) q(t.first) += t.second;

    for (const auto& t : trip)
        if (!std::isfinite(t.value())) throw std::runtime_error("clarabel: a constraint coefficient is not finite (variable x" + std::to_string(t.col()) + ")");
    if (!b.allFinite() || !q.allFinite()) throw std::runtime_error("clarabel: a bound, right-hand side or cost coefficient is not finite");
    std::vector<clarabel::SupportedConeT<double>> cones;
    if (nz > 0) cones.push_back(clarabel::ZeroConeT<double>(static_cast<uintptr_t>(nz)));
    if (nn > 0) cones.push_back(clarabel::NonnegativeConeT<double>(static_cast<uintptr_t>(nn)));
    for (int d : socDims) cones.push_back(clarabel::SecondOrderConeT<double>(static_cast<uintptr_t>(d)));

    clarabel::DefaultSettings<double> settings = clarabel::DefaultSettings<double>::default_settings();
    settings.verbose = opt.solverLog;
    settings.time_limit = opt.timeLimit;
    settings.max_iter = 500;
    if (opt.threads > 0) settings.max_threads = static_cast<uint32_t>(opt.threads);

    // The relaxed OPF is degenerate in places (branch currents of bus pairs without a branch are free), and
    // the default settings can stop short of the tolerances on it. A solve that does not end as "Solved" is
    // repeated with other regularisation and refinement settings; the first "Solved" result is taken, else the
    // first "AlmostSolved" one (reported as suboptimal).
    std::vector<double> almost;
    Status last = Status::Error;
    for (int attempt = 0; attempt < 5; ++attempt) {
        clarabel::DefaultSettings<double> st = settings;
        if (attempt == 1) { st.dynamic_regularization_eps = 1e-10; st.dynamic_regularization_delta = 1e-5; }
        if (attempt == 2) { st.iterative_refinement_max_iter = 50; st.iterative_refinement_reltol = 1e-14; }
        if (attempt == 3) st.equilibrate_max_iter = 50;
        if (attempt == 4) st.static_regularization_constant = 1e-6;
        if (attempt > 0) st.verbose = false;
        clarabel::DefaultSolver<double> solver(P, q, A, b, cones, st);
        solver.solve();
        clarabel::DefaultSolution<double> sol = solver.solution();
        auto take = [&](std::vector<double>& to) {
            to.assign(static_cast<size_t>(n), 0.0);
            for (int i = 0; i < n && i < sol.x.size(); ++i) to[static_cast<size_t>(i)] = sol.x(i);
        };
        switch (sol.status) {
        case clarabel::SolverStatus::Solved:
            take(m.x);
            if (attempt > 0 && opt.verbose) std::cout << "[OPF] clarabel: solved at attempt " << attempt + 1 << " (other numerical settings)\n";
            return Status::Optimal;
        case clarabel::SolverStatus::AlmostSolved:
            if (almost.empty()) take(almost);
            break;
        case clarabel::SolverStatus::PrimalInfeasible:
        case clarabel::SolverStatus::AlmostPrimalInfeasible: return Status::Infeasible;
        case clarabel::SolverStatus::DualInfeasible:
        case clarabel::SolverStatus::AlmostDualInfeasible: return Status::Unbounded;
        case clarabel::SolverStatus::MaxTime: last = Status::Limit; attempt = 5; break;
        case clarabel::SolverStatus::MaxIterations: last = Status::Limit; break;
        default: last = Status::Error; break;     // NumericalError, InsufficientProgress
        }
    }
    if (!almost.empty()) {
        m.x = almost;
        return Status::Suboptimal;
    }
    return last;
}

} // namespace opf
#endif
