// Ipopt backend of the OPF model (see Opf_model.h): the same model as a nonlinear program
// (interior point, exact first and second derivatives of the quadratic functions).
#include "Opf_model.h"
#ifdef HARMONY_HAVE_IPOPT

#include <IpIpoptApplication.hpp>
#include <IpTNLP.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace opf {

namespace {
using namespace Ipopt;

class OpfNlp : public TNLP {
public:
    /// @p skipQuadratic: per quadratic row of @p m, 1 = not part of this problem (a lazy row that is not yet needed)
    OpfNlp(Model& m, const std::vector<char>& skipQuadratic) : m_(m) {
        // A row whose variables are all fixed by their bounds is a constant: left out (Ipopt takes fixed variables
        // out of the problem; a constant inequality at its bound has no interior). Model::optimize checks it at
        // the returned point with every other row.
        auto constant = [&](const Constraint& c) {
            auto fixed = [&](int i) { return m.lb[static_cast<size_t>(i)] == m.ub[static_cast<size_t>(i)]; };
            for (const auto& t : c.expr.lin.terms) if (!fixed(t.first)) return false;
            for (const auto& t : c.expr.quad) if (!fixed(t.i) || !fixed(t.j)) return false;
            return true;
        };
        for (const auto& c : m.linear) if (!constant(c)) cons_.push_back(&c);
        for (size_t r = 0; r < m.quadratic.size(); ++r)
            if (!constant(m.quadratic[r]) && !(r < skipQuadratic.size() && skipQuadratic[r])) cons_.push_back(&m.quadratic[r]);
        // Jacobian pattern: per constraint the variables of its linear and quadratic part
        for (const Constraint* c : cons_) {
            std::vector<int> vars;
            for (const auto& t : c->expr.lin.terms) vars.push_back(t.first);
            for (const auto& t : c->expr.quad) { vars.push_back(t.i); vars.push_back(t.j); }
            std::sort(vars.begin(), vars.end());
            vars.erase(std::unique(vars.begin(), vars.end()), vars.end());
            jacVars_.push_back(vars);
            nnzJac_ += static_cast<int>(vars.size());
        }
        // Rotated cones sum a_k x_k^2 <= c y z (y, z >= 0) are passed in their convex form sum a_k x_k^2 / (c y) - z <= 0.
        // As the quadratic x^2 - c y z <= 0 the row is not convex (indefinite Hessian): Ipopt left the cone on the
        // 415-bus case and did not come back within thousands of iterations. With the convex form the Hessian of the
        // Lagrangian is positive semidefinite and the stationary point is the optimum of the cone program.
        cone_.resize(cons_.size());
        for (size_t r = 0; r < cons_.size(); ++r) {
            const Constraint& c = *cons_[r];
            if (c.expr.quad.empty() || c.sense == Sense::Equal || !c.expr.lin.terms.empty() || c.expr.lin.constant != 0.0) continue;
            const double sign = c.sense == Sense::LessEqual ? 1.0 : -1.0;
            Cone k;
            int products = 0;
            bool ok = true;
            for (const auto& t : c.expr.quad) {
                if (t.i == t.j) { if (sign * t.coef > 0.0) k.squares.emplace_back(t.i, sign * t.coef); else ok = false; }
                else if (sign * t.coef < 0.0) { ++products; k.y = t.i; k.z = t.j; k.c = -sign * t.coef; }
                else ok = false;
            }
            if (!ok || products != 1 || k.squares.empty()) continue;
            for (const auto& s : k.squares) if (s.first == k.y || s.first == k.z) ok = false;
            if (!ok) continue;
            // divide by the factor that is further from zero
            if (m.lb[static_cast<size_t>(k.z)] > m.lb[static_cast<size_t>(k.y)]) std::swap(k.y, k.z);
            if (!(m.ub[static_cast<size_t>(k.y)] > 0.0) || m.lb[static_cast<size_t>(k.y)] < 0.0) continue;
            k.active = true;
            cone_[r] = k;
        }
        // Hessian pattern (lower triangle): products of the objective and of every constraint
        auto note = [&](int i, int j) { hess_.emplace(std::make_pair(std::max(i, j), std::min(i, j)), 0); };
        for (const auto& t : m.objective.quad) note(t.i, t.j);
        for (size_t r = 0; r < cons_.size(); ++r) {
            for (const auto& t : cons_[r]->expr.quad) note(t.i, t.j);
            if (cone_[r].active) {
                note(cone_[r].y, cone_[r].y);
                for (const auto& s : cone_[r].squares) note(s.first, cone_[r].y);
            }
        }
        int k = 0;
        for (auto& h : hess_) h.second = k++;
        // position of every product in the Hessian values, looked up once (eval_h runs at every iteration)
        auto pos = [&](int i, int j) { return hess_.at({ std::max(i, j), std::min(i, j) }); };
        for (const auto& t : m.objective.quad) objHess_.push_back(pos(t.i, t.j));
        rowHess_.resize(cons_.size());
        for (size_t r = 0; r < cons_.size(); ++r) {
            auto& idx = rowHess_[r];
            if (!cone_[r].active) {
                for (const auto& t : cons_[r]->expr.quad) idx.push_back(pos(t.i, t.j));
                continue;
            }
            for (const auto& s : cone_[r].squares) { idx.push_back(pos(s.first, s.first)); idx.push_back(pos(s.first, cone_[r].y)); }
            idx.push_back(pos(cone_[r].y, cone_[r].y));
        }
    }

    bool get_nlp_info(Ipopt::Index& n, Ipopt::Index& mm, Ipopt::Index& nnzJ, Ipopt::Index& nnzH, IndexStyleEnum& style) override {
        n = m_.numVars(); mm = static_cast<Ipopt::Index>(cons_.size()); nnzJ = nnzJac_; nnzH = static_cast<Ipopt::Index>(hess_.size());
        style = TNLP::C_STYLE;
        return true;
    }
    bool get_bounds_info(Ipopt::Index n, Ipopt::Number* xl, Ipopt::Number* xu, Ipopt::Index mm, Ipopt::Number* gl, Ipopt::Number* gu) override {
        for (Ipopt::Index i = 0; i < n; ++i) {
            xl[i] = m_.lb[static_cast<size_t>(i)] == -kInf ? -2e19 : m_.lb[static_cast<size_t>(i)];
            xu[i] = m_.ub[static_cast<size_t>(i)] == kInf ? 2e19 : m_.ub[static_cast<size_t>(i)];
        }
        for (Ipopt::Index k = 0; k < mm; ++k) {
            const Constraint& c = *cons_[static_cast<size_t>(k)];
            const double rhs = -c.expr.lin.constant;        // g(x) excludes the constant
            gl[k] = c.sense == Sense::LessEqual ? -2e19 : rhs;
            gu[k] = c.sense == Sense::GreaterEqual ? 2e19 : rhs;
            if (cone_[static_cast<size_t>(k)].active) { gl[k] = -2e19; gu[k] = 0.0; }
        }
        return true;
    }
    // sum a_k x_k^2 of a cone row
    static double coneNum(const std::vector<std::pair<int, double>>& squares, const Ipopt::Number* x) {
        double n = 0.0;
        for (const auto& s : squares) n += s.second * x[s.first] * x[s.first];
        return n;
    }
    bool get_starting_point(Ipopt::Index n, bool, Ipopt::Number* x, bool, Ipopt::Number*, Ipopt::Number*, Ipopt::Index, bool, Ipopt::Number*) override {
        const auto s = m_.startPoint();
        for (Ipopt::Index i = 0; i < n; ++i) x[i] = s[static_cast<size_t>(i)];
        return true;
    }
    static double evalNoConst(const QuadExpr& e, const Ipopt::Number* x) {
        double v = 0.0;
        for (const auto& t : e.lin.terms) v += t.second * x[t.first];
        for (const auto& t : e.quad) v += t.coef * x[t.i] * x[t.j];
        return v;
    }
    bool eval_f(Ipopt::Index, const Ipopt::Number* x, bool, Ipopt::Number& f) override {
        f = evalNoConst(m_.objective, x) + m_.objective.lin.constant;
        return true;
    }
    bool eval_grad_f(Ipopt::Index n, const Ipopt::Number* x, bool, Ipopt::Number* g) override {
        std::fill(g, g + n, 0.0);
        for (const auto& t : m_.objective.lin.terms) g[t.first] += t.second;
        for (const auto& t : m_.objective.quad) { g[t.i] += t.coef * x[t.j]; g[t.j] += t.coef * x[t.i]; }
        return true;
    }
    bool eval_g(Ipopt::Index, const Ipopt::Number* x, bool, Ipopt::Index mm, Ipopt::Number* g) override {
        for (Ipopt::Index k = 0; k < mm; ++k) {
            const Cone& cn = cone_[static_cast<size_t>(k)];
            if (!cn.active) { g[k] = evalNoConst(cons_[static_cast<size_t>(k)]->expr, x); continue; }
            if (!(x[cn.y] > 0.0)) return false;   // outside the domain: Ipopt shortens the step
            g[k] = coneNum(cn.squares, x) / (cn.c * x[cn.y]) - x[cn.z];
        }
        return true;
    }
    bool eval_jac_g(Ipopt::Index, const Ipopt::Number* x, bool, Ipopt::Index mm, Ipopt::Index, Ipopt::Index* iRow, Ipopt::Index* jCol, Ipopt::Number* values) override {
        Ipopt::Index p = 0;
        for (Ipopt::Index k = 0; k < mm; ++k) {
            const auto& vars = jacVars_[static_cast<size_t>(k)];
            if (values == nullptr) {
                for (int vv : vars) { iRow[p] = k; jCol[p] = vv; ++p; }
                continue;
            }
            const Constraint& c = *cons_[static_cast<size_t>(k)];
            const Ipopt::Index base = p;
            for (size_t q = 0; q < vars.size(); ++q) values[base + static_cast<Ipopt::Index>(q)] = 0.0;
            auto at = [&](int var) { return base + static_cast<Ipopt::Index>(std::lower_bound(vars.begin(), vars.end(), var) - vars.begin()); };
            const Cone& cn = cone_[static_cast<size_t>(k)];
            if (cn.active) {
                const double y = x[cn.y];
                if (!(y > 0.0)) return false;
                for (const auto& s : cn.squares) values[at(s.first)] += 2.0 * s.second * x[s.first] / (cn.c * y);
                values[at(cn.y)] += -coneNum(cn.squares, x) / (cn.c * y * y);
                values[at(cn.z)] += -1.0;
                p += static_cast<Ipopt::Index>(vars.size());
                continue;
            }
            for (const auto& t : c.expr.lin.terms) values[at(t.first)] += t.second;
            for (const auto& t : c.expr.quad) { values[at(t.i)] += t.coef * x[t.j]; values[at(t.j)] += t.coef * x[t.i]; }
            p += static_cast<Ipopt::Index>(vars.size());
        }
        return true;
    }
    bool eval_h(Ipopt::Index, const Ipopt::Number* x, bool, Ipopt::Number objFactor, Ipopt::Index mm, const Ipopt::Number* lambda, bool, Ipopt::Index, Ipopt::Index* iRow, Ipopt::Index* jCol,
        Ipopt::Number* values) override {
        if (values == nullptr) {
            for (const auto& h : hess_) { iRow[h.second] = h.first.first; jCol[h.second] = h.first.second; }
            return true;
        }
        std::fill(values, values + hess_.size(), 0.0);
        auto add = [&](const QuadExpr& e, const std::vector<int>& idx, double w) {
            for (size_t q = 0; q < e.quad.size(); ++q) {
                const auto& t = e.quad[q];
                values[idx[q]] += w * t.coef * (t.i == t.j ? 2.0 : 1.0);   // d2/dxi dxj of coef xi xj
            }
        };
        add(m_.objective, objHess_, objFactor);
        for (Ipopt::Index k = 0; k < mm; ++k) {
            const Cone& cn = cone_[static_cast<size_t>(k)];
            const std::vector<int>& idx = rowHess_[static_cast<size_t>(k)];
            if (!cn.active) { add(cons_[static_cast<size_t>(k)]->expr, idx, lambda[k]); continue; }
            const double y = x[cn.y];
            if (!(y > 0.0)) return false;
            size_t q = 0;
            for (const auto& s : cn.squares) {
                values[idx[q++]] += lambda[k] * 2.0 * s.second / (cn.c * y);
                values[idx[q++]] += lambda[k] * -2.0 * s.second * x[s.first] / (cn.c * y * y);
            }
            values[idx[q]] += lambda[k] * 2.0 * coneNum(cn.squares, x) / (cn.c * y * y * y);
        }
        return true;
    }
    void finalize_solution(SolverReturn, Ipopt::Index n, const Ipopt::Number* x, const Ipopt::Number*, const Ipopt::Number*, Ipopt::Index, const Ipopt::Number*, const Ipopt::Number*,
        Ipopt::Number, const IpoptData*, IpoptCalculatedQuantities*) override {
        for (Ipopt::Index i = 0; i < n; ++i) m_.x[static_cast<size_t>(i)] = x[i];
    }

private:
    struct Cone {
        bool active = false;
        std::vector<std::pair<int, double>> squares;   // (x_k, a_k)
        int y = -1, z = -1;                            // the row is divided by y
        double c = 1.0;
    };
    Model& m_;
    std::vector<const Constraint*> cons_;
    std::vector<Cone> cone_;
    std::vector<std::vector<int>> jacVars_;
    int nnzJac_ = 0;
    std::map<std::pair<int, int>, int> hess_;
    std::vector<int> objHess_;                 // per product of the objective: its position in the Hessian values
    std::vector<std::vector<int>> rowHess_;    // per constraint: the positions of its products (a cone: per square two, then y y)
};
}

Status solveIpopt(Model& full, const SolveOptions& opt) {
    Reduced reduced(full);
    Model& m = reduced.model;
    m.x.assign(m.lb.size(), 0.0);
    if (opt.verbose)
        std::cout << "[OPF] ipopt: " << m.numVars() << " variables, " << m.linear.size() << " linear and " << m.quadratic.size()
                  << " quadratic constraints after the substitution of copied variables\n";
    // Lazy rows (the branch thermal limits: two cones per rated branch, of which a handful bind). With all of them in
    // the problem Ipopt needs many more iterations (415-bus peak case, relaxation: 198 s against 5 s without limits).
    // They are left out, except those that the start point violates or loads above kLazyLoad of the limit; after a
    // solve the rows that the solution violates or loads above kLazyLoad are added and the problem is solved again from
    // that solution, until none is violated. The result satisfies every row, so it is the optimum of the full model
    // (convex model) or a local optimum of it (exact AC OPF).
    constexpr double kLazyLoad = 0.9;       // |S| / rateA above which a limit is in the problem
    constexpr size_t kLazyMinRows = 20;     // fewer lazy rows than this: all in the problem from the start
    std::vector<size_t> lazy;
    for (size_t r = 0; r < m.quadratic.size(); ++r)
        if (m.quadratic[r].lazy && m.quadratic[r].sense != Sense::Equal) lazy.push_back(r);
    std::vector<char> skip(m.quadratic.size(), 0);
    // value of a lazy row at x: > 0 violated; the load is sqrt(1 + value / |constant|) for p^2 + q^2 - s^2 <= 0
    auto needed = [&](size_t r, const std::vector<double>& x) {
        const Constraint& c = m.quadratic[r];
        double v = c.expr.lin.constant;
        for (const auto& t : c.expr.lin.terms) v += t.second * x[static_cast<size_t>(t.first)];
        for (const auto& t : c.expr.quad) v += t.coef * x[static_cast<size_t>(t.i)] * x[static_cast<size_t>(t.j)];
        if (c.sense == Sense::GreaterEqual) v = -v;
        const double size = std::abs(c.expr.lin.constant);
        return size > 0.0 ? v > (kLazyLoad * kLazyLoad - 1.0) * size : v > -1e-9;
    };
    int lazyIn = static_cast<int>(lazy.size());
    if (lazy.size() >= kLazyMinRows) {
        const std::vector<double> x0 = m.startPoint();
        lazyIn = 0;
        for (size_t r : lazy) {
            skip[r] = needed(r, x0) ? 0 : 1;
            if (!skip[r]) ++lazyIn;
        }
    }
    const auto solveStart = std::chrono::steady_clock::now();
    const std::vector<std::pair<int, double>> firstStarts = m.starts;
    ApplicationReturnStatus st = Internal_Error;
    bool fromSolution = false;
    for (int round = 0; ; ++round) {
    const double timeLeft = opt.timeLimit - std::chrono::duration<double>(std::chrono::steady_clock::now() - solveStart).count();
    if (round > 0 && timeLeft <= 0.0) { st = Maximum_WallTime_Exceeded; break; }
    SmartPtr<IpoptApplication> app = IpoptApplicationFactory();
    app->Options()->SetIntegerValue("print_level", opt.solverLog ? 5 : 0);
    app->Options()->SetStringValue("sb", "yes");
    app->Options()->SetNumericValue("max_wall_time", std::max(timeLeft, 1.0));
    app->Options()->SetNumericValue("tol", 1e-8);
    // The relaxed OPF carries very large coefficients (the admittance of a short line, 1e5 pu on the 415-bus
    // case), so a violation of 1e-8 of a bound or an equation already moves megawatts. Bounds are
    // therefore kept exactly (no relaxation), the equations to 1e-10, and the looser "acceptable"
    // termination is switched off. Iterations: 13 to 27 on the bundled cases (ieee118: 27), 635 on the low-load
    // case of the 415-bus network with its 811 thermal limits.
    app->Options()->SetNumericValue("bound_relax_factor", 0.0);
    app->Options()->SetStringValue("honor_original_bounds", "yes");
    app->Options()->SetNumericValue("constr_viol_tol", 1e-10);
    app->Options()->SetIntegerValue("acceptable_iter", 0);
    app->Options()->SetIntegerValue("max_iter", 5000);
    app->Options()->SetStringValue("hessian_constant", "no");
    if (opt.warmStart || fromSolution) {   // also a solve from the solution of the solve before
        // Ipopt moves a start value at a bound inside by 1 % of the range. The start of the exact AC OPF is the
        // relaxed solution, with voltages and c_ij at their bounds: 1 % of c_ij times the admittance of a short line
        // (1e5 pu) breaks every balance (415-bus peak case: 217 s and 282 iterations; with 1e-8, 10 s and 185).
        app->Options()->SetNumericValue("bound_push", 1e-8);
        app->Options()->SetNumericValue("bound_frac", 1e-8);
    }
    if (app->Initialize() != Solve_Succeeded) throw std::runtime_error("Ipopt could not be initialised");
    SmartPtr<TNLP> nlp = new OpfNlp(m, skip);
    st = app->OptimizeTNLP(nlp);
    if (lazyIn == static_cast<int>(lazy.size())) break;
    if (st != Solve_Succeeded) {
        // no solution with rows left out: the full problem once, from the original start
        std::fill(skip.begin(), skip.end(), 0);
        lazyIn = static_cast<int>(lazy.size());
        m.starts = firstStarts;
        fromSolution = false;
        if (opt.verbose) std::cout << "[OPF] ipopt: no solution without the inactive thermal-limit rows; solving with all of them\n";
        continue;
    }
    int added = 0;
    bool violated = false;
    for (size_t r : lazy) {
        if (!skip[r] || !needed(r, m.x)) continue;
        skip[r] = 0;
        ++added;
        const Constraint& c = m.quadratic[r];
        const double v = (c.sense == Sense::GreaterEqual ? -1.0 : 1.0) * c.expr.value(m);
        if (v > 1e-9 * std::max(1.0, std::abs(c.expr.lin.constant))) violated = true;
    }
    lazyIn += added;
    if (opt.verbose)
        std::cout << "[OPF] ipopt: " << lazyIn << " of " << lazy.size() << " thermal-limit rows in the problem after solve "
                  << round + 1 << (violated ? " (limits exceeded: solved again)" : "") << "\n";
    if (!violated) break;   // rows that are only close to their limit are satisfied: the point is the solution
    m.starts.clear();
    for (int i = 0; i < m.numVars(); ++i) m.starts.emplace_back(i, m.x[static_cast<size_t>(i)]);
    fromSolution = true;
    }
    reduced.expand(full);
    switch (st) {
    case Solve_Succeeded: return Status::Optimal;
    case Solved_To_Acceptable_Level: return Status::Suboptimal;
    case Infeasible_Problem_Detected: return Status::Infeasible;
    case Diverging_Iterates: return Status::Unbounded;
    case Maximum_Iterations_Exceeded:
    case Maximum_CpuTime_Exceeded:
    case Maximum_WallTime_Exceeded: return Status::Limit;
    default: return Status::Error;
    }
}

} // namespace opf
#endif
