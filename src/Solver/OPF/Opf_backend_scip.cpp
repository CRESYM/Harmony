// SCIP backend of the OPF model (see Opf_model.h): cone program and the mixed-integer mode.
#include "Opf_model.h"
#ifdef HARMONY_HAVE_SCIP

#include <scip/scip.h>
#include <scip/scipdefplugins.h>

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace opf {

namespace {
void check(SCIP_RETCODE rc, const char* what) {
    if (rc != SCIP_OKAY) throw std::runtime_error(std::string("SCIP error in ") + what + " (code " + std::to_string(static_cast<int>(rc)) + ")");
}
}

Status solveScip(Model& m, const SolveOptions& opt) {
    SCIP* scip = nullptr;
    check(SCIPcreate(&scip), "SCIPcreate");
    std::vector<SCIP_VAR*> v;
    std::vector<SCIP_CONS*> conss;
    Status result = Status::Error;
    try {
        check(SCIPincludeDefaultPlugins(scip), "plugins");
        check(SCIPcreateProbBasic(scip, "harmony_opf"), "problem");
        check(SCIPsetObjsense(scip, SCIP_OBJSENSE_MINIMIZE), "objective sense");
        check(SCIPsetIntParam(scip, "display/verblevel", opt.solverLog ? 4 : 0), "verbosity");
        check(SCIPsetRealParam(scip, "limits/time", opt.timeLimit), "time limit");
        check(SCIPsetRealParam(scip, "limits/gap", 1e-4), "gap");
        // SCIP works on linear outer approximations of the cones; 1e-7 keeps its cost within about 1e-6 of
        // the interior-point solvers
        check(SCIPsetRealParam(scip, "numerics/feastol", 1e-7), "feastol");
        // Every constraint of the model is convex by construction (cones with y, z >= 0, convex quadratics).
        // SCIP does not recognise all of the cones on its own and would branch spatially on the rest, without end.
        check(SCIPsetBoolParam(scip, "constraints/nonlinear/assumeconvex", TRUE), "convexity");
        // safety net with integer variables: stop when 20000 nodes brought no better solution
        if (m.hasIntegers()) check(SCIPsetLongintParam(scip, "limits/stallnodes", 20000LL), "stall limit");

        const int n = m.numVars();
        std::vector<double> objCoef(static_cast<size_t>(n), 0.0);
        for (const auto& t : m.objective.lin.terms) objCoef[static_cast<size_t>(t.first)] += t.second;
        v.assign(static_cast<size_t>(n), nullptr);
        for (int i = 0; i < n; ++i) {
            const size_t k = static_cast<size_t>(i);
            const double lo = m.lb[k] == -kInf ? -SCIPinfinity(scip) : m.lb[k];
            const double hi = m.ub[k] == kInf ? SCIPinfinity(scip) : m.ub[k];
            const std::string name = "x" + std::to_string(i);
            check(SCIPcreateVarBasic(scip, &v[k], name.c_str(), lo, hi, objCoef[k],
                m.type[k] == Binary ? SCIP_VARTYPE_BINARY : SCIP_VARTYPE_CONTINUOUS), "variable");
            check(SCIPaddVar(scip, v[k]), "variable");
        }
        auto addQuad = [&](const QuadExpr& e, Sense sense, SCIP_VAR* extra, double extraCoef, const std::string& name) {
            std::vector<SCIP_VAR*> lv, q1, q2;
            std::vector<double> lc, qc;
            for (const auto& t : e.lin.terms) { lv.push_back(v[static_cast<size_t>(t.first)]); lc.push_back(t.second); }
            if (extra) { lv.push_back(extra); lc.push_back(extraCoef); }
            for (const auto& t : e.quad) { q1.push_back(v[static_cast<size_t>(t.i)]); q2.push_back(v[static_cast<size_t>(t.j)]); qc.push_back(t.coef); }
            const double rhs = -e.lin.constant;
            const double lo = sense == Sense::LessEqual ? -SCIPinfinity(scip) : rhs;
            const double hi = sense == Sense::GreaterEqual ? SCIPinfinity(scip) : rhs;
            SCIP_CONS* c = nullptr;
            if (q1.empty())
                check(SCIPcreateConsBasicLinear(scip, &c, name.c_str(), static_cast<int>(lv.size()), lv.data(), lc.data(), lo, hi), "linear constraint");
            else
                check(SCIPcreateConsBasicQuadraticNonlinear(scip, &c, name.c_str(), static_cast<int>(lv.size()), lv.data(), lc.data(),
                    static_cast<int>(q1.size()), q1.data(), q2.data(), qc.data(), lo, hi), "quadratic constraint");
            check(SCIPaddCons(scip, c), "constraint");
            conss.push_back(c);
        };
        int k = 0;
        for (const auto& c : m.linear) addQuad(c.expr, c.sense, nullptr, 0.0, "l" + std::to_string(k++));
        for (const auto& c : m.quadratic) addQuad(c.expr, c.sense, nullptr, 0.0, "q" + std::to_string(k++));

        // SCIP has a linear objective: a quadratic part goes to a constraint  quad - t <= 0  with t minimised
        if (!m.objective.quad.empty()) {
            SCIP_VAR* t = nullptr;
            check(SCIPcreateVarBasic(scip, &t, "objquad", -SCIPinfinity(scip), SCIPinfinity(scip), 1.0, SCIP_VARTYPE_CONTINUOUS), "variable");
            check(SCIPaddVar(scip, t), "variable");
            v.push_back(t);
            QuadExpr q;
            q.quad = m.objective.quad;
            addQuad(q, Sense::LessEqual, t, -1.0, "objquad");
        }
        check(SCIPaddOrigObjoffset(scip, m.objective.lin.constant), "objective offset");

        check(SCIPsolve(scip), "solve");
        const SCIP_STATUS st = SCIPgetStatus(scip);
        SCIP_SOL* sol = SCIPgetBestSol(scip);
        if (sol != nullptr && (st == SCIP_STATUS_OPTIMAL || st == SCIP_STATUS_GAPLIMIT || st == SCIP_STATUS_TIMELIMIT
                || st == SCIP_STATUS_STALLNODELIMIT)) {
            for (int i = 0; i < n; ++i) m.x[static_cast<size_t>(i)] = SCIPgetSolVal(scip, sol, v[static_cast<size_t>(i)]);
            const bool proven = st == SCIP_STATUS_OPTIMAL || st == SCIP_STATUS_GAPLIMIT;
            result = proven ? Status::Optimal : Status::Suboptimal;
            if (!proven && opt.verbose)
                std::cout << "[OPF] scip: stopped at the " << (st == SCIP_STATUS_TIMELIMIT ? "time" : "node")
                    << " limit with the best solution found; remaining gap to its bound " << 100.0 * SCIPgetGap(scip) << " %\n";
        }
        else if (st == SCIP_STATUS_INFEASIBLE || st == SCIP_STATUS_INFORUNBD) result = Status::Infeasible;
        else if (st == SCIP_STATUS_UNBOUNDED) result = Status::Unbounded;
        else if (st == SCIP_STATUS_TIMELIMIT) result = Status::Limit;
        else result = Status::Error;
    }
    catch (...) {
        for (auto* c : conss) SCIPreleaseCons(scip, &c);
        for (auto* x : v) if (x) SCIPreleaseVar(scip, &x);
        SCIPfree(&scip);
        throw;
    }
    for (auto* c : conss) SCIPreleaseCons(scip, &c);
    for (auto* x : v) if (x) SCIPreleaseVar(scip, &x);
    SCIPfree(&scip);
    return result;
}

} // namespace opf
#endif
