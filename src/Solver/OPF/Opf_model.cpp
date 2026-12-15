#include "Opf_model.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <queue>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace opf {

double Var::value() const { return model_ ? model_->value(index_) : 0.0; }

// ---------------------------------------------------------------- expressions
LinExpr& LinExpr::operator+=(const LinExpr& o) {
    terms.insert(terms.end(), o.terms.begin(), o.terms.end());
    constant += o.constant;
    return *this;
}
LinExpr& LinExpr::operator-=(const LinExpr& o) {
    for (const auto& t : o.terms) terms.emplace_back(t.first, -t.second);
    constant -= o.constant;
    return *this;
}
LinExpr& LinExpr::operator*=(double k) {
    for (auto& t : terms) t.second *= k;
    constant *= k;
    return *this;
}
void LinExpr::compress() {
    std::map<int, double> sum;
    for (const auto& t : terms) sum[t.first] += t.second;
    terms.clear();
    for (const auto& [i, c] : sum)
        if (c != 0.0) terms.emplace_back(i, c);
}
double LinExpr::value(const Model& m) const {
    double v = constant;
    for (const auto& t : terms) v += t.second * m.value(t.first);
    return v;
}

QuadExpr& QuadExpr::operator+=(const QuadExpr& o) {
    quad.insert(quad.end(), o.quad.begin(), o.quad.end());
    lin += o.lin;
    return *this;
}
QuadExpr& QuadExpr::operator-=(const QuadExpr& o) {
    for (const auto& t : o.quad) quad.push_back({ t.i, t.j, -t.coef });
    lin -= o.lin;
    return *this;
}
QuadExpr& QuadExpr::operator*=(double k) {
    for (auto& t : quad) t.coef *= k;
    lin *= k;
    return *this;
}
void QuadExpr::compress() {
    std::map<std::pair<int, int>, double> sum;
    for (const auto& t : quad) sum[{ std::min(t.i, t.j), std::max(t.i, t.j) }] += t.coef;
    quad.clear();
    for (const auto& [ij, c] : sum)
        if (c != 0.0) quad.push_back({ ij.first, ij.second, c });
    lin.compress();
}

double QuadExpr::value(const Model& m) const {
    double v = lin.value(m);
    for (const auto& t : quad) v += t.coef * m.value(t.i) * m.value(t.j);
    return v;
}

LinExpr operator+(LinExpr a, const LinExpr& b) { a += b; return a; }
LinExpr operator-(LinExpr a, const LinExpr& b) { a -= b; return a; }
LinExpr operator-(LinExpr a) { a *= -1.0; return a; }
LinExpr operator*(LinExpr a, double k) { a *= k; return a; }
LinExpr operator*(double k, LinExpr a) { a *= k; return a; }
LinExpr operator/(LinExpr a, double k) { a *= 1.0 / k; return a; }

QuadExpr operator*(const LinExpr& a, const LinExpr& b) {
    QuadExpr q;
    for (const auto& s : a.terms)
        for (const auto& t : b.terms) q.quad.push_back({ s.first, t.first, s.second * t.second });
    for (const auto& s : a.terms) q.lin.terms.emplace_back(s.first, s.second * b.constant);
    for (const auto& t : b.terms) q.lin.terms.emplace_back(t.first, t.second * a.constant);
    q.lin.constant = a.constant * b.constant;
    return q;
}
QuadExpr operator+(QuadExpr a, const QuadExpr& b) { a += b; return a; }
QuadExpr operator-(QuadExpr a, const QuadExpr& b) { a -= b; return a; }
QuadExpr operator*(QuadExpr a, double k) { a *= k; return a; }
QuadExpr operator*(double k, QuadExpr a) { a *= k; return a; }

Constraint makeConstraint(const QuadExpr& lhs, Sense s, const QuadExpr& rhs) {
    Constraint c;
    c.expr = lhs - rhs;
    c.expr.compress();
    c.sense = s;
    return c;
}

// ---------------------------------------------------------------- model
Var Model::addVar(double lo, double hi, double, VarType t) {
    lb.push_back(lo);
    ub.push_back(hi);
    type.push_back(t);
    return Var(this, static_cast<int>(lb.size()) - 1);
}

void Model::addConstr(const Constraint& c, bool relaxation) {
    if (!c.expr.isLinear()) throw std::invalid_argument("opf::Model::addConstr: the constraint is not linear (use addQConstr)");
    LinExpr e = c.expr.lin;
    e.compress();
    if (e.terms.empty()) {
        const double v = e.constant;
        const bool ok = c.sense == Sense::LessEqual ? v <= 1e-9 : c.sense == Sense::GreaterEqual ? v >= -1e-9 : std::abs(v) <= 1e-9;
        if (!ok) throw std::runtime_error("opf::Model: a constraint without variables is violated (infeasible data)");
        return;
    }
    if (e.terms.size() == 1) {
        if (relaxation) throw std::invalid_argument("opf::Model::addConstr: a relaxation row needs two variables or more");
        // a * x + c (sense) 0 is a bound on x
        const int i = e.terms[0].first;
        const double a = e.terms[0].second, bound = -e.constant / a;
        Sense s = c.sense;
        if (a < 0.0 && s != Sense::Equal) s = (s == Sense::LessEqual) ? Sense::GreaterEqual : Sense::LessEqual;
        const size_t k = static_cast<size_t>(i);
        if (s == Sense::LessEqual || s == Sense::Equal) ub[k] = std::min(ub[k], bound);
        if (s == Sense::GreaterEqual || s == Sense::Equal) lb[k] = std::max(lb[k], bound);
        return;
    }
    Constraint compact;
    compact.expr = QuadExpr(e);
    compact.sense = c.sense;
    compact.relaxation = relaxation;
    linear.push_back(compact);
}

void Model::addQConstr(const Constraint& c, bool relaxation, bool lazy) {
    if (c.expr.isLinear()) { addConstr(c, relaxation); return; }
    quadratic.push_back(c);
    quadratic.back().relaxation = relaxation;
    quadratic.back().lazy = lazy && c.sense != Sense::Equal;
}

void Model::setObjective(const QuadExpr& obj) {
    objective = obj;
    objective.compress();
}

bool Model::hasIntegers() const {
    return std::any_of(type.begin(), type.end(), [](VarType t) { return t != Continuous; });
}

std::vector<double> Model::startPoint() const {
    std::vector<double> s(lb.size(), 0.0);
    for (size_t i = 0; i < s.size(); ++i) {
        const bool lo = std::isfinite(lb[i]), hi = std::isfinite(ub[i]);
        if (lo && hi) s[i] = 0.5 * (lb[i] + ub[i]);
        else if (lo) s[i] = lb[i] + 1.0;
        else if (hi) s[i] = ub[i] - 1.0;
    }
    for (const auto& st : starts) {
        const size_t i = static_cast<size_t>(st.first);
        if (i < s.size()) s[i] = std::min(std::max(st.second, lb[i]), ub[i]);
    }
    return s;
}

void Model::setStart(const Var& v, double value) {
    if (v.index() >= 0 && std::isfinite(value)) starts.emplace_back(v.index(), value);
}

const char* statusName(Status s) {
    switch (s) {
    case Status::Optimal: return "optimal";
    case Status::Suboptimal: return "suboptimal";
    case Status::Infeasible: return "infeasible";
    case Status::Unbounded: return "unbounded";
    case Status::Limit: return "time or iteration limit";
    case Status::Error: return "solver error";
    default: return "not solved";
    }
}

std::vector<std::string> availableSolvers() {
    std::vector<std::string> names;
#ifdef HARMONY_HAVE_GUROBI
    if (gurobiLibraryFound()) names.push_back("gurobi");   // loaded at run time, only when installed
#endif
#ifdef HARMONY_HAVE_CLARABEL
    names.push_back("clarabel");
#endif
#ifdef HARMONY_HAVE_SCIP
    names.push_back("scip");
#endif
#ifdef HARMONY_HAVE_IPOPT
    names.push_back("ipopt");
#endif
    return names;
}

namespace {
std::string& processDefault() { static std::string s; return s; }
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return s;
}
}
std::string checkedSolverName(const std::string& nameIn) {
    const std::string name = lower(nameIn);
    if (name.empty()) return "auto";
    if (name != "auto" && name != "gurobi" && name != "clarabel" && name != "scip" && name != "ipopt")
        throw std::invalid_argument("unknown OPF solver '" + nameIn + "' (gurobi, clarabel, scip, ipopt or auto)");
    return name;
}
void setDefaultSolver(const std::string& name) { processDefault() = checkedSolverName(name); }
const std::string& defaultSolver() { return processDefault(); }

bool solverAvailable(const std::string& name) {
    const auto names = availableSolvers();
    return std::find(names.begin(), names.end(), name) != names.end();
}

#ifndef HARMONY_HAVE_GUROBI
Status solveGurobi(Model&, const SolveOptions&) { throw std::runtime_error("this build of Harmony has no Gurobi"); }
bool gurobiLibraryFound(std::string* where) {
    if (where) *where = "not in this build (-DHARMONY_WITH_GUROBI=OFF)";
    return false;
}
#endif
#ifndef HARMONY_HAVE_CLARABEL
Status solveClarabel(Model&, const SolveOptions&) { throw std::runtime_error("this build of Harmony has no Clarabel"); }
#endif
#ifndef HARMONY_HAVE_SCIP
Status solveScip(Model&, const SolveOptions&) { throw std::runtime_error("this build of Harmony has no SCIP"); }
#endif
#ifndef HARMONY_HAVE_IPOPT
Status solveIpopt(Model&, const SolveOptions&) { throw std::runtime_error("this build of Harmony has no Ipopt"); }
#endif

// CPLEX LP format, read by Gurobi, SCIP, CPLEX and others (for checking a model outside Harmony).
void Model::writeLp(const std::string& path) const {
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot write " + path);
    out << std::setprecision(17);
    auto linear_ = [&](const LinExpr& e) {
        for (const auto& t : e.terms) out << (t.second < 0 ? " - " : " + ") << std::abs(t.second) << " x" << t.first;
    };
    auto quad_ = [&](const std::vector<QuadExpr::Term>& q, double factor) {
        if (q.empty()) return;
        out << " + [";
        for (const auto& t : q) {
            const double c = factor * t.coef;
            out << (c < 0 ? " - " : " + ") << std::abs(c) << " x" << t.i;
            if (t.i == t.j) out << " ^ 2";
            else out << " * x" << t.j;
        }
        out << " ]";
    };
    QuadExpr obj = objective;
    obj.compress();
    out << "Minimize\n obj:";
    linear_(obj.lin);
    quad_(obj.quad, 2.0);
    if (!obj.quad.empty()) out << " / 2";
    if (obj.lin.terms.empty() && obj.quad.empty()) out << " 0 x0";
    out << "\nSubject To\n";
    int k = 0;
    auto constraint = [&](const Constraint& cIn, const char* tag) {
        QuadExpr e = cIn.expr;
        e.compress();
        if (e.lin.terms.empty() && e.quad.empty()) return;
        out << ' ' << tag << k++ << ':';
        linear_(e.lin);
        quad_(e.quad, 1.0);
        out << (cIn.sense == Sense::LessEqual ? " <= " : cIn.sense == Sense::GreaterEqual ? " >= " : " = ") << -e.lin.constant << "\n";
    };
    for (const auto& c : linear) constraint(c, "c");
    for (const auto& c : quadratic) constraint(c, "q");
    out << "Bounds\n";
    for (size_t i = 0; i < lb.size(); ++i) {
        if (lb[i] == -kInf && ub[i] == kInf) out << " x" << i << " free\n";
        else if (lb[i] == ub[i]) out << " x" << i << " = " << lb[i] << "\n";
        else {
            out << ' ';
            if (lb[i] == -kInf) out << "-inf";
            else out << lb[i];
            out << " <= x" << i << " <= ";
            if (ub[i] == kInf) out << "+inf";
            else out << ub[i];
            out << "\n";
        }
    }
    bool any = false;
    for (size_t i = 0; i < type.size(); ++i)
        if (type[i] == Binary) { out << (any ? "" : "Binaries\n") << " x" << i << "\n"; any = true; }
    out << "End\n";
}

double Model::maxViolation() const {
    double worst = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        worst = std::max(worst, lb[i] - x[i]);
        worst = std::max(worst, x[i] - ub[i]);
    }
    auto check = [&](const Constraint& c) {
        const double v = c.expr.value(*this);
        if (c.sense == Sense::LessEqual) worst = std::max(worst, v);
        else if (c.sense == Sense::GreaterEqual) worst = std::max(worst, -v);
        else worst = std::max(worst, std::abs(v));
    };
    for (const auto& c : linear) check(c);
    for (const auto& c : quadratic) check(c);
    return worst;
}

double Model::maxScaledViolation() const {
    double worst = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        if (lb[i] != -kInf) worst = std::max(worst, (lb[i] - x[i]) / std::max(1.0, std::abs(lb[i])));
        if (ub[i] != kInf) worst = std::max(worst, (x[i] - ub[i]) / std::max(1.0, std::abs(ub[i])));
    }
    auto check = [&](const Constraint& c) {
        const QuadExpr& e = c.expr;
        double v = e.lin.constant, size = std::max(1.0, std::abs(e.lin.constant));
        for (const auto& t : e.lin.terms) {
            const double a = t.second * x[static_cast<size_t>(t.first)];
            v += a;
            size = std::max(size, std::abs(a));
        }
        for (const auto& t : e.quad) {
            const double a = t.coef * x[static_cast<size_t>(t.i)] * x[static_cast<size_t>(t.j)];
            v += a;
            size = std::max(size, std::abs(a));
        }
        const double viol = c.sense == Sense::LessEqual ? v : c.sense == Sense::GreaterEqual ? -v : std::abs(v);
        worst = std::max(worst, viol / size);
    };
    for (const auto& c : linear) check(c);
    for (const auto& c : quadratic) check(c);
    return worst;
}

double Model::maxEquationResidual() const {
    double worst = 0.0;
    for (const auto& c : linear)
        if (c.sense == Sense::Equal) worst = std::max(worst, std::abs(c.expr.value(*this)));
    return worst;
}

// Branch and bound on the binary variables for Clarabel (a continuous solver): best bound first,
// branching on the most fractional binary. Every node is the convex model with some binaries fixed, so the
// result is the optimum of the mixed-integer model. The OPF has a few binaries per converter (current
// segments, one of them selected), which keeps the tree small.
Status Model::branchAndBound(const std::string& name, const SolveOptions& optIn) {
    struct Node {
        double bound;
        std::vector<std::pair<int, double>> fixed;
        bool operator<(const Node& o) const { return bound > o.bound; }   // priority_queue: smallest bound on top
    };
    SolveOptions opt = optIn;
    opt.verbose = false;
    opt.solverLog = false;
    const std::vector<double> lb0 = lb, ub0 = ub;
    const std::vector<VarType> type0 = type;
    std::vector<int> binaries;
    for (size_t i = 0; i < type.size(); ++i)
        if (type[i] == Binary) {
            binaries.push_back(static_cast<int>(i));
            lb[i] = std::max(lb[i], 0.0);
            ub[i] = std::min(ub[i], 1.0);
        }
    const std::vector<double> lbRoot = lb, ubRoot = ub;
    std::fill(type.begin(), type.end(), Continuous);

    auto objectiveAt = [&]() {
        double v = objective.lin.constant;
        for (const auto& t : objective.lin.terms) v += t.second * x[static_cast<size_t>(t.first)];
        for (const auto& t : objective.quad) v += t.coef * x[static_cast<size_t>(t.i)] * x[static_cast<size_t>(t.j)];
        return v;
    };
    const auto start = std::chrono::steady_clock::now();
    const int maxNodes = 20000;
    std::priority_queue<Node> open;
    open.push({ -kInf, {} });
    std::vector<double> best;
    double bestObj = kInf;
    int nodes = 0;
    bool limit = false;
    try {
        while (!open.empty()) {
            Node node = open.top();
            open.pop();
            const double tol = 1e-7 * std::max(1.0, std::abs(bestObj));
            if (node.bound >= bestObj - tol) break;      // best bound first: nothing better is left
            if (nodes >= maxNodes || std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > optIn.timeLimit) {
                limit = true;
                break;
            }
            ++nodes;
            lb = lbRoot;
            ub = ubRoot;
            for (const auto& f : node.fixed) lb[static_cast<size_t>(f.first)] = ub[static_cast<size_t>(f.first)] = f.second;
            x.assign(lb.size(), 0.0);
            const Status st = solveClarabel(*this, opt);
            if (st != Status::Optimal && st != Status::Suboptimal) continue;     // infeasible node
            const double obj = objectiveAt();
            if (obj >= bestObj - tol) continue;
            int branch = -1;
            double worst = 1e-5;
            for (int i : binaries) {
                const double xi = x[static_cast<size_t>(i)];
                const double frac = std::min(std::abs(xi), std::abs(1.0 - xi));
                if (frac > worst) { worst = frac; branch = i; }
            }
            if (branch < 0) {
                bestObj = obj;
                best = x;
                for (int i : binaries) best[static_cast<size_t>(i)] = std::round(best[static_cast<size_t>(i)]);
                continue;
            }
            for (double value : { 1.0, 0.0 }) {
                Node child{ obj, node.fixed };
                child.fixed.emplace_back(branch, value);
                open.push(std::move(child));
            }
        }
    }
    catch (...) {
        lb = lb0; ub = ub0; type = type0;
        throw;
    }
    lb = lb0; ub = ub0; type = type0;
    if (optIn.verbose)
        std::cout << "[OPF] branch and bound with " << name << ": " << binaries.size() << " binary variables, " << nodes
            << " nodes" << (limit ? " (limit reached)" : "") << "\n";
    if (best.empty()) return limit ? Status::Limit : Status::Infeasible;
    x = best;
    return limit ? Status::Suboptimal : Status::Optimal;
}

Status Model::optimize(const SolveOptions& optIn) {
    SolveOptions opt = optIn;
    std::string name = opt.solver;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    const auto names = availableSolvers();
    auto list = [&]() {
        std::string s;
        for (const auto& n : names) s += (s.empty() ? "" : ", ") + n;
        return s.empty() ? std::string("none") : s;
    };
    const bool integers = hasIntegers();
    // Ipopt is a continuous solver; Clarabel is one too and gets the integers by branchAndBound()
    auto canSolve = [&](const std::string& n) { return !integers || n != "ipopt"; };

    // "auto": --opf-solver, else HARMONY_OPF_SOLVER (default of a machine and of the C++ examples), else the first solver of the
    // build that can take the model and that starts (a Gurobi without a licence is passed over).
    std::vector<std::string> candidates;
    bool automatic = false;
    if (name.empty() || name == "auto") {
        name.clear();
        if (!defaultSolver().empty() && defaultSolver() != "auto") name = defaultSolver();
        else if (const char* env = std::getenv("HARMONY_OPF_SOLVER")) {
            const std::string e = lower(env);
            if (!e.empty() && e != "auto") name = e;
        }
        if (name.empty()) {
            automatic = true;
            // Clarabel first (ieee118: about 40 s against 157 s with Ipopt), then Ipopt, Gurobi, SCIP; Ipopt takes
            // no integers, so a MISOCP goes to clarabel, gurobi or scip
            for (const char* n : { "clarabel", "ipopt", "gurobi", "scip" })
                if (solverAvailable(n) && canSolve(n)) candidates.push_back(n);
            if (candidates.empty())
                throw std::runtime_error(integers && !names.empty()
                    ? "the mixed-integer model (MISOCP) needs gurobi, clarabel or scip; this build has: " + list()
                    : std::string("no OPF solver in this build of Harmony (Gurobi, Clarabel, SCIP or Ipopt; see the installation chapter of the manual)"));
        }
    }
    if (!automatic) {
        if (name != "gurobi" && name != "clarabel" && name != "scip" && name != "ipopt")
            throw std::runtime_error("unknown OPF solver '" + name + "' (gurobi, clarabel, scip, ipopt or auto)");
        if (std::find(names.begin(), names.end(), name) == names.end())
            throw std::runtime_error("OPF solver '" + name + "' is not in this build of Harmony (available: " + list() + ")");
        if (!canSolve(name))
            throw std::runtime_error("OPF solver 'ipopt' cannot solve the mixed-integer model (MISOCP); use gurobi, clarabel or scip");
        candidates.push_back(name);
    }

    for (auto& c : linear) c.expr.compress();
    for (auto& c : quadratic) c.expr.compress();
    objective.compress();
    // sum a x^2 <= c y z describes a convex set only with y, z >= 0 (the cone; the mirror image y, z <= 0 is
    // never meant). The bounds are stated, so that every solver sees the same convex model.
    for (const auto& c : quadratic) {
        if (c.sense == Sense::Equal) continue;
        const double sign = c.sense == Sense::LessEqual ? 1.0 : -1.0;
        int products = 0, by = -1, bz = -1;
        bool squaresOnly = true;
        for (const auto& t : c.expr.quad) {
            if (t.i == t.j) { if (sign * t.coef < 0.0) squaresOnly = false; }
            else if (sign * t.coef < 0.0) { ++products; by = t.i; bz = t.j; }
            else squaresOnly = false;
        }
        if (products == 1 && squaresOnly) {
            lb[static_cast<size_t>(by)] = std::max(lb[static_cast<size_t>(by)], 0.0);
            lb[static_cast<size_t>(bz)] = std::max(lb[static_cast<size_t>(bz)], 0.0);
        }
    }
    // HARMONY_OPF_WRITE_LP=<file>: the model as an LP file, to solve it with a solver outside Harmony
    if (const char* lp = std::getenv("HARMONY_OPF_WRITE_LP"))
        if (*lp) writeLp(lp);
    status_ = Status::NotSolved;
    outcomes_.clear();
    std::string infeasibleBy;   // a convex solver that found the model infeasible
    for (size_t k = 0; k < candidates.size(); ++k) {
        name = candidates[k];
        x.assign(lb.size(), 0.0);
        solverUsed_ = name;
        if (opt.verbose)
            std::cout << "[OPF] solver: " << name << " (" << lb.size() << " variables, " << linear.size() << " linear and "
                << quadratic.size() << " quadratic constraints" << (integers ? ", integer variables" : "") << ")\n";
        try {
            const auto solveStart = std::chrono::steady_clock::now();
            if (name == "gurobi") status_ = solveGurobi(*this, opt);
            else if (name == "scip") status_ = solveScip(*this, opt);
            else if (integers) status_ = branchAndBound(name, opt);   // clarabel
            else if (name == "clarabel") status_ = solveClarabel(*this, opt);
            else status_ = solveIpopt(*this, opt);
            // Gurobi without a usable point (numerical trouble, or a point that fails the test below): once more on
            // the model without its copied variables (opf::Reduced). Measured on the bundled cases and a 415-bus
            // network: that model solves ieee39 + HVDC, where the full one ends in numerical trouble, and fails on
            // opf_single_area, which the full one solves; so it is the second try, not the first. For Clarabel it
            // is no gain (worse residuals on the 415-bus cases).
            auto usable = [&]() {
                return (status_ == Status::Optimal || status_ == Status::Suboptimal) && maxScaledViolation() <= kMaxScaledViolation
                       && !(opt.powerBaseMVA > 0.0 && maxEquationResidual() * opt.powerBaseMVA > kMaxEquationResidualMW);
            };
            if (name == "gurobi" && !integers && !usable() && (status_ == Status::Error || status_ == Status::Optimal || status_ == Status::Suboptimal)) {
                const std::vector<double> xFull = x;
                const Status statusFull = status_;
                Reduced reduced(*this);
                reduced.model.x.assign(reduced.model.lb.size(), 0.0);
                SolveOptions quiet = opt;
                quiet.solverLog = false;
                status_ = solveGurobi(reduced.model, quiet);
                reduced.expand(*this);
                if (usable()) {
                    if (opt.verbose) std::cout << "[OPF] gurobi: solved on the model without copied variables (" << reduced.model.numVars()
                                               << " variables) after " << statusName(statusFull) << " on the full model\n";
                }
                else {
                    x = xFull;
                    status_ = statusFull;
                }
            }
            // the call of the back end: translation of the model, the solver and its retries
            if (opt.verbose)
                std::cout << "[OPF] " << name << ": " << statusName(status_) << " in " << std::setprecision(3)
                          << std::chrono::duration<double>(std::chrono::steady_clock::now() - solveStart).count()
                          << std::setprecision(6) << " s\n";
            std::string outcome = statusName(status_);
            // A returned point is a solution only when it satisfies the model: every back end, every status that
            // carries a point (optimal, Ipopt "acceptable", Clarabel "almost solved", a SCIP
            // or branch-and-bound limit). Otherwise the solve failed, whatever the back end reported.
            if (status_ == Status::Optimal || status_ == Status::Suboptimal) {
                const double scaled = maxScaledViolation();
                const double residualMW = opt.powerBaseMVA > 0.0 ? maxEquationResidual() * opt.powerBaseMVA : 0.0;
                if (!(scaled <= kMaxScaledViolation)) {   // also NaN
                    std::ostringstream s;
                    s << statusName(status_) << " point rejected: constraint violation " << scaled << " (scaled; absolute "
                      << maxViolation() << ") above the tolerance " << kMaxScaledViolation;
                    outcome = s.str();
                    status_ = Status::Error;
                    std::cout << "[WARN] OPF: " << name << ": " << outcome << "\n";
                }
                else if (!(residualMW <= kMaxEquationResidualMW)) {
                    std::ostringstream s;
                    s << statusName(status_) << " point rejected: residual of the power equations " << residualMW
                      << " MW above the tolerance " << kMaxEquationResidualMW << " MW";
                    outcome = s.str();
                    status_ = Status::Error;
                    std::cout << "[WARN] OPF: " << name << ": " << outcome << "\n";
                }
                else if (!infeasibleBy.empty() && opt.verbose)
                    std::cout << "[OPF] note: " << infeasibleBy << " reported the model infeasible; " << name
                              << " returned a point that satisfies it (scaled violation " << scaled << ")\n";
            }
            else if (status_ == Status::Infeasible && name != "ipopt" && infeasibleBy.empty()) infeasibleBy = name;
            outcomes_.push_back(name + ": " + outcome);
            // automatic choice: a solver that ends without a solution (Ipopt is a local solver) hands the model on
            if (automatic && k + 1 < candidates.size() && status_ != Status::Optimal && status_ != Status::Suboptimal) {
                std::cout << "[OPF] " << name << ": " << outcome << ", trying " << candidates[k + 1] << "\n";
                continue;
            }
            break;
        }
        catch (const std::exception& e) {
            outcomes_.push_back(name + ": not usable (" + e.what() + ")");
            if (k + 1 == candidates.size()) throw;
            std::cout << "[OPF] " << name << " not usable (" << e.what() << "), trying " << candidates[k + 1] << "\n";
        }
    }
    // with no solution, a failure of a later solver does not hide a convex solver's proof of infeasibility
    if (status_ != Status::Optimal && status_ != Status::Suboptimal && !infeasibleBy.empty()) status_ = Status::Infeasible;
    if (status_ == Status::Optimal || status_ == Status::Suboptimal) {
        double v = objective.lin.constant;
        for (const auto& t : objective.lin.terms) v += t.second * x[static_cast<size_t>(t.first)];
        for (const auto& t : objective.quad) v += t.coef * x[static_cast<size_t>(t.i)] * x[static_cast<size_t>(t.j)];
        objective_ = v;
        violation_ = maxViolation();
        if (const char* lp = std::getenv("HARMONY_OPF_WRITE_LP"))
            if (*lp) std::cout << "[OPF] model written to " << lp << "; objective of the " << name << " solution as in that file (no constant): "
                << std::setprecision(10) << objective_ - objective.lin.constant << std::setprecision(6) << "\n";
        // 1e-6: the model has coefficients up to 1e4, a violation above this is megawatts in the balance
        if (opt.verbose && violation_ > 1e-6)
            std::cout << "[OPF] note: largest constraint violation of the " << name << " solution: " << violation_
                << " (scaled " << maxScaledViolation() << ", accepted up to " << kMaxScaledViolation
                << "; the cost can be lower than the optimum; compare with another solver)\n";
        if (opt.verbose && status_ == Status::Suboptimal && name != "scip")
            std::cout << "[OPF] note: " << name << " stopped short of its tolerances; the result is approximate\n";
    }
    return status_;
}

} // namespace opf
