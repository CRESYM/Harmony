#pragma once
/**
 * @file Opf_model.h
 * @brief Solver-neutral optimisation model of the OPF and the list of solver backends.
 *
 * The OPF (Powerflow_solver.cpp) is written once against the small modelling layer below: continuous
 * and binary variables, linear constraints, convex quadratic constraints and a linear or convex
 * quadratic objective. opf::Model::optimize() hands the stored model to one of the backends:
 *
 *   gurobi    commercial; SOCP and the mixed-integer mode (MISOCP)
 *   clarabel  open (Apache 2.0); interior point for the cone program; integer variables by branch and bound here
 *   scip      open (Apache 2.0); SOCP and the mixed-integer mode
 *   ipopt     open (EPL 2.0); interior point for the same model as a nonlinear program; no integer variables
 *
 * A backend is compiled when its library is found at configure time (HARMONY_HAVE_GUROBI: always, Gurobi
 * itself is loaded at run time; ..._CLARABEL,
 * ..._SCIP, ..._IPOPT). The expression classes follow the part of the Gurobi C++ interface that the
 * constraint code uses.
 */
#include "Harmony_solvers.h"   // generated at configure time: HARMONY_HAVE_GUROBI, _CLARABEL, _SCIP, _IPOPT

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace opf {

constexpr double kInf = std::numeric_limits<double>::infinity();
enum VarType { Continuous, Binary };
enum class Sense { LessEqual, Equal, GreaterEqual };
enum class Status { Optimal, Suboptimal, Infeasible, Unbounded, Limit, Error, NotSolved };

class Model;

/// A variable of a model (an index into it). Default-constructed variables belong to no model.
class Var {
public:
    Var() = default;
    Var(Model* m, int i) : model_(m), index_(i) {}
    int index() const { return index_; }
    /// Value in the last solution.
    double value() const;
private:
    Model* model_ = nullptr;
    int index_ = -1;
};

/// constant + sum of coef * variable
class LinExpr {
public:
    LinExpr() = default;
    LinExpr(double c) : constant(c) {}
    LinExpr(const Var& v) { terms.emplace_back(v.index(), 1.0); }
    LinExpr& operator+=(const LinExpr& o);
    LinExpr& operator-=(const LinExpr& o);
    LinExpr& operator*=(double k);
    /// Value in the last solution of @p m.
    double value(const Model& m) const;
    std::vector<std::pair<int, double>> terms;   ///< may hold an index more than once; see compress()
    double constant = 0.0;
    void compress();
};

/// LinExpr + sum of coef * variable * variable
class QuadExpr {
public:
    QuadExpr() = default;
    QuadExpr(double c) : lin(c) {}
    QuadExpr(const Var& v) : lin(v) {}
    QuadExpr(const LinExpr& l) : lin(l) {}
    QuadExpr& operator+=(const QuadExpr& o);
    QuadExpr& operator-=(const QuadExpr& o);
    QuadExpr& operator*=(double k);
    struct Term { int i, j; double coef; };
    std::vector<Term> quad;
    LinExpr lin;
    void compress();
    bool isLinear() const { return quad.empty(); }
    /// Value in the last solution of @p m.
    double value(const Model& m) const;
};

// ---- arithmetic ----
LinExpr operator+(LinExpr a, const LinExpr& b);
LinExpr operator-(LinExpr a, const LinExpr& b);
LinExpr operator-(LinExpr a);
LinExpr operator*(LinExpr a, double k);
LinExpr operator*(double k, LinExpr a);
LinExpr operator/(LinExpr a, double k);
inline LinExpr operator+(const Var& a, const Var& b) { return LinExpr(a) + LinExpr(b); }
inline LinExpr operator-(const Var& a, const Var& b) { return LinExpr(a) - LinExpr(b); }
inline LinExpr operator+(const Var& a, double b) { return LinExpr(a) + LinExpr(b); }
inline LinExpr operator+(double a, const Var& b) { return LinExpr(a) + LinExpr(b); }
inline LinExpr operator-(const Var& a, double b) { return LinExpr(a) - LinExpr(b); }
inline LinExpr operator-(double a, const Var& b) { return LinExpr(a) - LinExpr(b); }
inline LinExpr operator-(const Var& a) { return -LinExpr(a); }
inline LinExpr operator*(const Var& a, double k) { return LinExpr(a) * k; }
inline LinExpr operator*(double k, const Var& a) { return LinExpr(a) * k; }
inline LinExpr operator/(const Var& a, double k) { return LinExpr(a) / k; }

QuadExpr operator*(const LinExpr& a, const LinExpr& b);
inline QuadExpr operator*(const Var& a, const Var& b) { return LinExpr(a) * LinExpr(b); }
inline QuadExpr operator*(const Var& a, const LinExpr& b) { return LinExpr(a) * b; }
inline QuadExpr operator*(const LinExpr& a, const Var& b) { return a * LinExpr(b); }
QuadExpr operator+(QuadExpr a, const QuadExpr& b);
QuadExpr operator-(QuadExpr a, const QuadExpr& b);
QuadExpr operator*(QuadExpr a, double k);
QuadExpr operator*(double k, QuadExpr a);
// every mixed pair has its own overload, so that no call needs a choice between two conversions
#define OPF_LIN_MIXED(OP)                                                                              \
    inline LinExpr operator OP(const LinExpr& a, const Var& b) { return a OP LinExpr(b); }             \
    inline LinExpr operator OP(const Var& a, const LinExpr& b) { return LinExpr(a) OP b; }             \
    inline LinExpr operator OP(const LinExpr& a, double b) { return a OP LinExpr(b); }                 \
    inline LinExpr operator OP(double a, const LinExpr& b) { return LinExpr(a) OP b; }
OPF_LIN_MIXED(+)
OPF_LIN_MIXED(-)
#undef OPF_LIN_MIXED
#define OPF_QUAD_MIXED(OP, T)                                                                          \
    inline QuadExpr operator OP(const QuadExpr& a, T b) { return a OP QuadExpr(b); }                   \
    inline QuadExpr operator OP(T a, const QuadExpr& b) { return QuadExpr(a) OP b; }
OPF_QUAD_MIXED(+, const LinExpr&)
OPF_QUAD_MIXED(-, const LinExpr&)
OPF_QUAD_MIXED(+, const Var&)
OPF_QUAD_MIXED(-, const Var&)
OPF_QUAD_MIXED(+, double)
OPF_QUAD_MIXED(-, double)
#undef OPF_QUAD_MIXED
inline QuadExpr operator-(const QuadExpr& a) { return a * -1.0; }
inline QuadExpr operator/(const QuadExpr& a, double k) { return a * (1.0 / k); }

/// expr (sense) 0
struct Constraint {
    QuadExpr expr;
    Sense sense = Sense::LessEqual;
    /// A row of the cone relaxation that the exact AC model replaces by its own equations (a cone, a bound that
    /// only strengthens the relaxation): left out by Model::withoutRelaxationRows().
    bool relaxation = false;
    /// An inequality that is expected to be inactive at most solutions (a branch thermal limit). The Ipopt back end
    /// leaves such rows out at first and adds those that the solution violates or comes close to (solveIpopt);
    /// the other back ends take them as any other row.
    bool lazy = false;
};
Constraint makeConstraint(const QuadExpr& lhs, Sense s, const QuadExpr& rhs);

#define OPF_COMPARE(OP, SENSE) \
    inline Constraint operator OP(const QuadExpr& a, const QuadExpr& b) { return makeConstraint(a, SENSE, b); } \
    inline Constraint operator OP(const QuadExpr& a, const LinExpr& b) { return makeConstraint(a, SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const LinExpr& a, const QuadExpr& b) { return makeConstraint(QuadExpr(a), SENSE, b); } \
    inline Constraint operator OP(const LinExpr& a, const LinExpr& b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const QuadExpr& a, const Var& b) { return makeConstraint(a, SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const Var& a, const QuadExpr& b) { return makeConstraint(QuadExpr(a), SENSE, b); } \
    inline Constraint operator OP(const LinExpr& a, const Var& b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const Var& a, const LinExpr& b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const Var& a, const Var& b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const QuadExpr& a, double b) { return makeConstraint(a, SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const LinExpr& a, double b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(const Var& a, double b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(double a, const QuadExpr& b) { return makeConstraint(QuadExpr(a), SENSE, b); } \
    inline Constraint operator OP(double a, const LinExpr& b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); } \
    inline Constraint operator OP(double a, const Var& b) { return makeConstraint(QuadExpr(a), SENSE, QuadExpr(b)); }
OPF_COMPARE(<=, Sense::LessEqual)
OPF_COMPARE(>=, Sense::GreaterEqual)
OPF_COMPARE(==, Sense::Equal)
#undef OPF_COMPARE

struct SolveOptions {
    std::string solver = "auto";   ///< gurobi, clarabel, scip, ipopt, or auto (first available that can solve the model)
    double timeLimit = 600.0;      ///< s
    int threads = 8;
    bool verbose = true;      ///< the [OPF] lines of Harmony (solver, notes)
    bool solverLog = false;   ///< the iteration log of the solver itself
    /// Ipopt: the start values of the model are a point to stay close to (the relaxed solution for the exact AC OPF),
    /// so a variable at a bound is moved inside by 1e-8 of its range, not by the default 1e-2.
    bool warmStart = false;
    /// Base power of the model in MVA (its powers are per unit of it). Above 0, a returned point must also meet
    /// Model::kMaxEquationResidualMW; 0: no test in MW (a model that is not in per unit of a power).
    double powerBaseMVA = 0.0;
};

/// Names of the solvers compiled into this build, in the order "auto" tries them.
std::vector<std::string> availableSolvers();
/// True when @p name is one of availableSolvers().
bool solverAvailable(const std::string& name);
/// Gurobi is loaded at run time (Opf_backend_gurobi.cpp): true when its library was found and loaded; @p where gets
/// the path and version, or the reason it was not found.
bool gurobiLibraryFound(std::string* where = nullptr);
/// Default of this process for "auto" (CLI --opf-solver); empty = HARMONY_OPF_SOLVER, else the first usable solver.
void setDefaultSolver(const std::string& name);
const std::string& defaultSolver();
/// Throws std::invalid_argument unless @p name is gurobi, clarabel, scip, ipopt or auto (any case).
std::string checkedSolverName(const std::string& name);

class Model {
public:
    Var addVar(double lb, double ub, double /*objCoef: unused, kept for the call shape*/, VarType type);
    /// @p relaxation marks a row of the cone relaxation (Constraint::relaxation); such a row has two variables or more.
    void addConstr(const Constraint& c, bool relaxation = false);    ///< linear
    void addQConstr(const Constraint& c, bool relaxation = false, bool lazy = false);   ///< quadratic (or linear)
    /// Copy of the model without the rows marked as relaxation (variables, bounds, objective and solution kept).
    Model withoutRelaxationRows() const {
        Model m = *this;
        auto drop = [](std::vector<Constraint>& rows) {
            rows.erase(std::remove_if(rows.begin(), rows.end(), [](const Constraint& c) { return c.relaxation; }), rows.end());
        };
        drop(m.linear);
        drop(m.quadratic);
        return m;
    }
    void setObjective(const QuadExpr& obj); ///< minimised
    /// Solves with @p opt.solver. Throws std::runtime_error when that solver is not in this build or
    /// cannot solve this kind of model (integer variables with ipopt).
    Status optimize(const SolveOptions& opt = {});

    Status status() const { return status_; }
    double objectiveValue() const { return objective_; }
    Status branchAndBound(const std::string& solver, const SolveOptions& opt);   ///< integer variables with clarabel
    void writeLp(const std::string& path) const;              ///< the model in LP format (also: HARMONY_OPF_WRITE_LP)
    double maxViolation() const;                              ///< largest violation of bounds and constraints at x
    double violation() const { return violation_; }           ///< maxViolation() of the last solution
    /// Largest violation at x, each row relative to the size of its terms: |violation| / max(1, |constant|,
    /// max_k |term_k(x)|); a bound relative to max(1, |bound|).
    double maxScaledViolation() const;
    /// Every solver: a returned point whose scaled violation exceeds this is not a solution (failed solve).
    /// Accepted solutions of the shipped cases reach 5.6e-5 (Gurobi, rts24 + HVDC, absolute 3.4e-3 pu); the rejected
    /// Gurobi point of the infeasible opf_csv has 4.3, and a Gurobi point of opf_single_area with 7.2e-4 is 1 % below the optimum.
    /// The test does not bound the cost error: a point of opf_single_area that Gurobi reports optimal has 6.3e-5
    /// and is 0.065 % below the optimum (Clarabel, Ipopt and SCIP return points below 1e-6).
    static constexpr double kMaxScaledViolation = 1e-4;
    /// Largest residual |a x + c| of the linear equality rows at x, in per unit (the power balances and the flow
    /// definitions of the OPF; the scaled test divides a row by its largest term, which is an admittance of 1e4 pu
    /// and more on a short line, so megawatts pass it).
    double maxEquationResidual() const;
    /// With SolveOptions::powerBaseMVA: a returned point whose maxEquationResidual() x base exceeds this is not a
    /// solution. Measured on the bundled OPF cases and a 415-bus network (11 Dec 2026): Clarabel at most 0.002 MW,
    /// Gurobi at most 0.05 MW on the cases where its cost agrees, 0.72 MW on opf_single_area (cost 0.065 % low)
    /// and 61 MW on the 415-bus peak case (AC losses 56 MW too high), both of which passed the scaled test.
    static constexpr double kMaxEquationResidualMW = 0.1;
    /// One line per solver tried by the last optimize(): "name: outcome".
    const std::vector<std::string>& outcomes() const { return outcomes_; }
    const std::string& solverUsed() const { return solverUsed_; }
    double value(int index) const { return index >= 0 && index < static_cast<int>(x.size()) ? x[static_cast<size_t>(index)] : 0.0; }
    bool hasIntegers() const;
    int numVars() const { return static_cast<int>(lb.size()); }

    // ---- stored model (read by the backends) ----
    std::vector<double> lb, ub;
    std::vector<VarType> type;
    std::vector<Constraint> linear;      ///< expr (sense) 0, expr linear, at least two variables
    std::vector<Constraint> quadratic;   ///< expr (sense) 0
    QuadExpr objective;
    std::vector<double> x;               ///< solution (set by the backend)
    /// Start point for the interior-point NLP backend: the start value of a variable where one was given
    /// (setStart, moved into the bounds), else inside the bounds, away from zero.
    std::vector<double> startPoint() const;
    /// Start value of a variable (used by Ipopt only; the cone solvers choose their own start).
    void setStart(const Var& v, double value);
    std::vector<std::pair<int, double>> starts;   ///< (variable, start value)

    // set by the backends
    Status status_ = Status::NotSolved;
    double objective_ = 0.0;
    double violation_ = 0.0;
    std::string solverUsed_;
    std::vector<std::string> outcomes_;
};

// The model without its alias variables. A row a x_i + b x_j + c = 0 makes x_i a copy of x_j (the OPF has c_ij = c_ji,
// s_ij = -s_ji, V_i^2 = c_ii and more). As rows they are satisfied to the solver tolerance only, and that error is
// multiplied by the branch admittances in the balances (1e5 pu for a short line): Ipopt then moves along the copies
// instead of the model and does not converge. Here every such x_i is replaced by k x_rep + d in all rows, the bounds
// of the copies go to x_rep, and rows that become equal are passed once.
struct Reduced {
    struct Alias { int rep; double k, d; };   // x = k * x_rep + d; rep: variable of the full model
    Model model;
    std::vector<Alias> alias;
    std::vector<int> index;                   // root variable of the full model -> variable of the reduced model

    Alias find(int i) {
        double k = 1.0, d = 0.0;
        int r = i;
        while (alias[static_cast<size_t>(r)].rep != r) {
            const Alias& a = alias[static_cast<size_t>(r)];
            d += k * a.d;
            k *= a.k;
            r = a.rep;
        }
        if (r != i) alias[static_cast<size_t>(i)] = { r, k, d };
        return { r, k, d };
    }
    QuadExpr substitute(const QuadExpr& e) {
        QuadExpr o;
        o.lin.constant = e.lin.constant;
        for (const auto& t : e.lin.terms) {
            const Alias p = find(t.first);
            o.lin.terms.emplace_back(index[static_cast<size_t>(p.rep)], t.second * p.k);
            o.lin.constant += t.second * p.d;
        }
        for (const auto& t : e.quad) {
            const Alias p = find(t.i), q = find(t.j);
            const int pi = index[static_cast<size_t>(p.rep)], qi = index[static_cast<size_t>(q.rep)];
            o.quad.push_back({ pi, qi, t.coef * p.k * q.k });
            if (q.d != 0.0) o.lin.terms.emplace_back(pi, t.coef * p.k * q.d);
            if (p.d != 0.0) o.lin.terms.emplace_back(qi, t.coef * q.k * p.d);
            o.lin.constant += t.coef * p.d * q.d;
        }
        o.compress();
        return o;
    }
    explicit Reduced(const Model& m) {
        const int n = m.numVars();
        alias.resize(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) alias[static_cast<size_t>(i)] = { i, 1.0, 0.0 };
        std::vector<char> used(m.linear.size(), 0);
        for (size_t r = 0; r < m.linear.size(); ++r) {
            const Constraint& c = m.linear[r];
            if (c.sense != Sense::Equal || c.expr.lin.terms.size() != 2) continue;
            const auto& ti = c.expr.lin.terms[0];
            const auto& tj = c.expr.lin.terms[1];
            if (m.type[static_cast<size_t>(ti.first)] != Continuous || m.type[static_cast<size_t>(tj.first)] != Continuous) continue;
            const Alias p = find(ti.first), q = find(tj.first);
            if (p.rep == q.rep) continue;                 // already copies of each other: the row is kept
            const double den = ti.second * p.k;
            const double k = -(tj.second * q.k) / den;
            if (!std::isfinite(k) || std::abs(k) < 1e-6 || std::abs(k) > 1e6) continue;
            alias[static_cast<size_t>(p.rep)] = { q.rep, k, -(ti.second * p.d + tj.second * q.d + c.expr.lin.constant) / den };
            used[r] = 1;
        }
        // variables of the reduced model: the roots, with the bounds of all their copies
        index.assign(static_cast<size_t>(n), -1);
        std::vector<double> lo(static_cast<size_t>(n), -kInf), hi(static_cast<size_t>(n), kInf);
        for (int i = 0; i < n; ++i) {
            const Alias p = find(i);
            double a = (m.lb[static_cast<size_t>(i)] - p.d) / p.k, b = (m.ub[static_cast<size_t>(i)] - p.d) / p.k;
            if (p.k < 0.0) std::swap(a, b);
            lo[static_cast<size_t>(p.rep)] = std::max(lo[static_cast<size_t>(p.rep)], a);
            hi[static_cast<size_t>(p.rep)] = std::min(hi[static_cast<size_t>(p.rep)], b);
        }
        for (int i = 0; i < n; ++i) {
            if (alias[static_cast<size_t>(i)].rep != i) continue;
            double a = lo[static_cast<size_t>(i)], b = hi[static_cast<size_t>(i)];
            if (a > b && a - b <= 1e-9 * std::max(1.0, std::abs(a))) a = b = 0.5 * (a + b);   // rounding of the copies
            index[static_cast<size_t>(i)] = model.addVar(a, b, 0.0, m.type[static_cast<size_t>(i)]).index();
        }
        for (size_t r = 0; r < m.linear.size(); ++r)
            if (!used[r]) model.addQConstr({ substitute(m.linear[r].expr), m.linear[r].sense });
        std::set<std::vector<double>> seen;   // equal rows (two cones of a converter over copies) once
        for (const auto& c : m.quadratic) {
            Constraint s{ substitute(c.expr), c.sense };
            s.lazy = c.lazy;
            std::vector<double> key{ static_cast<double>(static_cast<int>(s.sense)), s.expr.lin.constant };
            for (const auto& t : s.expr.lin.terms) { key.push_back(t.first); key.push_back(t.second); }
            key.push_back(-1.0);
            for (const auto& t : s.expr.quad) { key.push_back(t.i); key.push_back(t.j); key.push_back(t.coef); }
            if (seen.insert(key).second) model.addQConstr(s, false, s.lazy);
        }
        model.objective = substitute(m.objective);
        for (const auto& st : m.starts) {
            const Alias p = find(st.first);
            model.starts.emplace_back(index[static_cast<size_t>(p.rep)], (st.second - p.d) / p.k);
        }
    }
    void expand(Model& m) {
        for (int i = 0; i < m.numVars(); ++i) {
            const Alias p = find(i);
            m.x[static_cast<size_t>(i)] = p.k * model.x[static_cast<size_t>(index[static_cast<size_t>(p.rep)])] + p.d;
        }
    }
};

// ---- backends (each defined in its own file when compiled in) ----
Status solveGurobi(Model& m, const SolveOptions& opt);
Status solveClarabel(Model& m, const SolveOptions& opt);
Status solveScip(Model& m, const SolveOptions& opt);
Status solveIpopt(Model& m, const SolveOptions& opt);

const char* statusName(Status s);

} // namespace opf
