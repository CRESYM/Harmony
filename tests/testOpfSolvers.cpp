// The OPF model layer (Solver/OPF/Opf_model.h) and its solvers: every solver of the build has to give the
// same optimum on small models with a known answer and on the IEEE 9-bus case.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "Solver/OPF/Opf_model.h"
#include "Solver/OPF/Powerflow.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

// Runs body(solver) for every solver of the build. A solver that cannot start (Gurobi without a licence) is
// passed over; returns the number of solvers that ran.
int forEachSolver(const std::function<void(const std::string&)>& body, bool integers = false) {
	int ran = 0;
	for (const std::string& name : opf::availableSolvers()) {
		if (integers && name == "ipopt") continue;
		if (name == "gurobi") {
			opf::Model probe;
			opf::Var x = probe.addVar(0.0, 1.0, 0.0, opf::Continuous);
			opf::Var y = probe.addVar(0.0, 1.0, 0.0, opf::Continuous);
			probe.addConstr(x + y >= 1.0);
			probe.setObjective(opf::QuadExpr(x + y));
			opf::SolveOptions o;
			o.solver = name;
			o.verbose = false;
			try { probe.optimize(o); }
			catch (const std::exception&) { continue; }
		}
		SCOPED_TRACE("solver " + name);
		body(name);
		++ran;
	}
	return ran;
}

opf::SolveOptions quiet(const std::string& solver) {
	opf::SolveOptions o;
	o.solver = solver;
	o.verbose = false;
	o.timeLimit = 60;
	return o;
}

} // namespace


// The acceptance measure of a returned point: each row relative to the size of its terms, each bound relative to
// the bound. A point off by 62 in a row of unit terms is far outside; round-off on large terms is inside.
TEST(OpfModel, ScaledViolationMeasuresReturnedPoints) {
	opf::Model m;
	opf::Var x = m.addVar(0.0, 10.0, 0.0, opf::Continuous);
	opf::Var y = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
	m.addConstr(x + y == 1.0);
	m.x = { 0.5, 0.5 };
	EXPECT_LE(m.maxScaledViolation(), 1e-15);
	m.x = { 0.5, 62.5 };                          // x + y - 1 = 62
	EXPECT_NEAR(m.maxScaledViolation(), 62.0 / 62.5, 1e-12);
	EXPECT_GT(m.maxScaledViolation(), opf::Model::kMaxScaledViolation);
	m.x = { 1e4, 1.0 - 1e4 + 1e-3 };              // above the bound of x by 9990 and the row off by 1e-3 on 1e4
	EXPECT_NEAR(m.maxScaledViolation(), 9990.0 / 10.0, 1e-9);
	m.x = { 10.0, -9.0 + 5e-4 };                  // row off by 5e-4 on terms of size 10: 5e-5, accepted
	EXPECT_NEAR(m.maxScaledViolation(), 5e-5, 1e-12);
	EXPECT_LE(m.maxScaledViolation(), opf::Model::kMaxScaledViolation);
}

// The second acceptance measure: the residual of the linear equations in MW. A flow row over a short line has
// admittances of 1e4 pu, so a residual of 0.1 pu (10 MW on a 100 MVA base) passes the scaled test.
TEST(OpfModel, EquationResidualIsInPerUnitOfTheBase) {
	opf::Model m;
	opf::Var p = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
	opf::Var ci = m.addVar(0.0, 2.0, 0.0, opf::Continuous);
	opf::Var cj = m.addVar(0.0, 2.0, 0.0, opf::Continuous);
	m.addConstr(p == 1e4 * ci - 1e4 * cj);
	m.addConstr(p + ci <= 3.0);                    // an inequality is not part of the measure
	m.x = { 1.0, 1.0, 1.0 - 1e-4 };
	EXPECT_NEAR(m.maxEquationResidual(), 0.0, 1e-9);
	m.x = { 0.9, 1.0, 1.0 - 1e-4 };               // the row is off by 0.1 pu on terms of 1e4
	EXPECT_NEAR(m.maxEquationResidual(), 0.1, 1e-9);
	EXPECT_LE(m.maxScaledViolation(), opf::Model::kMaxScaledViolation);
	EXPECT_GT(m.maxEquationResidual() * 100.0, opf::Model::kMaxEquationResidualMW);
}

TEST(OpfModel, ExpressionsEvaluate) {
	opf::Model m;
	opf::Var x = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
	opf::Var y = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
	m.x = { 2.0, 3.0 };
	const opf::LinExpr lin = 2.0 * x + y - 3.0 - (x - y) / 2.0;       // 4 + 3 - 3 + 0.5
	EXPECT_NEAR(lin.value(m), 4.5, 1e-12);
	const opf::QuadExpr quad = (x + 1.0) * (y - 1.0) + x * x - 2.0 * lin;   // 3*2 + 4 - 9
	EXPECT_NEAR(quad.value(m), 1.0, 1e-12);
	EXPECT_FALSE(quad.isLinear());
}

TEST(OpfModel, SingleVariableConstraintsBecomeBounds) {
	opf::Model m;
	opf::Var x = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
	opf::Var y = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
	m.addConstr(x >= 1.0);
	m.addConstr(-2.0 * x >= -8.0);      // x <= 4
	m.addConstr(y == 0.5);
	m.addConstr(x + y - y <= 3.0);      // y cancels: x <= 3
	EXPECT_TRUE(m.linear.empty());
	EXPECT_DOUBLE_EQ(m.lb[0], 1.0);
	EXPECT_DOUBLE_EQ(m.ub[0], 3.0);
	EXPECT_DOUBLE_EQ(m.lb[1], 0.5);
	EXPECT_DOUBLE_EQ(m.ub[1], 0.5);
	EXPECT_THROW(m.addConstr(x * x <= 1.0), std::invalid_argument);
}

// The model that Ipopt gets: a variable tied to another one by a row of two variables is replaced by it in every
// row, with its bounds, and the solution of the smaller model gives back every variable.
TEST(OpfModel, CopiedVariablesAreSubstituted) {
	opf::Model m;
	opf::Var x = m.addVar(-5.0, 5.0, 0.0, opf::Continuous);
	opf::Var y = m.addVar(-1.0, 8.0, 0.0, opf::Continuous);
	opf::Var z = m.addVar(-opf::kInf, 0.5, 0.0, opf::Continuous);
	opf::Var w = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
	opf::Var u = m.addVar(0.0, 4.0, 0.0, opf::Continuous);
	m.addConstr(x == y);                 // y is x
	m.addConstr(z + x == 0.0);           // z = -x, so x >= -0.5
	m.addConstr(w - 2.0 * y == 1.0);     // w = 2 x + 1
	m.addConstr(x + u + w <= 9.0);       // 3 x + u <= 8
	m.addQConstr(y * y + z * z <= u * 2.0);             // 2 x^2 <= 2 u
	m.setObjective(opf::QuadExpr(-1.0 * w + u));        // min u - 2 x - 1
	m.setStart(w, 3.0);
	m.x.assign(5, 0.0);

	opf::Reduced r(m);
	ASSERT_EQ(r.model.numVars(), 2);                    // one of x, y, z, w, and u
	EXPECT_EQ(r.model.linear.size(), 1u);
	EXPECT_EQ(r.model.quadratic.size(), 1u);
	const opf::Reduced::Alias ax = r.find(x.index());   // x = k root + d
	const size_t ix = static_cast<size_t>(r.index[static_cast<size_t>(ax.rep)]);
	const double b1 = ax.k * r.model.lb[ix] + ax.d, b2 = ax.k * r.model.ub[ix] + ax.d;
	EXPECT_NEAR(std::min(b1, b2), -0.5, 1e-12);         // from z <= 0.5
	EXPECT_NEAR(std::max(b1, b2), 5.0, 1e-12);
	const opf::Reduced::Alias aw = r.find(w.index());
	EXPECT_NEAR(aw.k * r.model.startPoint()[ix] + aw.d, 3.0, 1e-12);   // the start of w reaches the root
	r.model.x.assign(2, 0.0);
	r.model.x[ix] = (1.5 - ax.d) / ax.k;
	r.expand(m);
	EXPECT_DOUBLE_EQ(x.value(), 1.5);
	EXPECT_DOUBLE_EQ(y.value(), 1.5);
	EXPECT_DOUBLE_EQ(z.value(), -1.5);
	EXPECT_DOUBLE_EQ(w.value(), 4.0);
}

// The shape of the relaxed power flow that Ipopt did not solve on a 415-bus case: cones over copied variables
// (c_ij = c_ji, s_ij = -s_ji), a fixed variable with its own cone (s_ii^2 <= 0) and large coefficients in the
// balance. max p = 1e4 (c - v1) + 1e4 s with c^2 + s^2 <= v1 v2, 0.81 <= v1, v2 <= 1.21, |s| <= 0.01:
// s = 0.01, v2 = 1.21, v1 = 0.81, c = sqrt(1.21 * 0.81 - 1e-4), p = 1e4 (c - 0.81) + 100 = 1899.49.
TEST(OpfSolvers, ConesOverCopiedVariables) {
	const int ran = forEachSolver([](const std::string& solver) {
		opf::Model m;
		opf::Var v1 = m.addVar(0.81, 1.21, 0.0, opf::Continuous);
		opf::Var v2 = m.addVar(0.81, 1.21, 0.0, opf::Continuous);
		opf::Var c = m.addVar(-1.21, 1.21, 0.0, opf::Continuous);
		opf::Var cji = m.addVar(-1.21, 1.21, 0.0, opf::Continuous);
		opf::Var s = m.addVar(-0.01, 0.01, 0.0, opf::Continuous);
		opf::Var sji = m.addVar(-1.21, 1.21, 0.0, opf::Continuous);
		opf::Var sii = m.addVar(-1.21, 1.21, 0.0, opf::Continuous);
		opf::Var p = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
		m.addConstr(c == cji);
		m.addConstr(s + sji == 0.0);
		m.addConstr(sii + sii == 0.0);
		m.addQConstr(sii * sii <= 0.0);
		m.addQConstr(c * c + s * s <= v1 * v2);
		m.addQConstr(cji * cji + sji * sji <= v1 * v2);
		m.addConstr(p == 1e4 * cji - 1e4 * v1 - 1e4 * sji);
		m.setObjective(opf::QuadExpr(-1.0 * p));
		for (const opf::Var* v : { &v1, &v2, &c, &cji }) m.setStart(*v, 1.0);
		const opf::Status st = m.optimize(quiet(solver));
		ASSERT_TRUE(st == opf::Status::Optimal || st == opf::Status::Suboptimal) << opf::statusName(st);
		const double cOpt = std::sqrt(1.21 * 0.81 - 1e-4);
		EXPECT_NEAR(p.value(), 1e4 * (cOpt - 0.81) + 100.0, 0.2);
		EXPECT_NEAR(c.value(), cji.value(), 1e-6);
		EXPECT_NEAR(s.value(), -sji.value(), 1e-6);
	});
	if (ran == 0) GTEST_SKIP() << "no OPF solver in this build";
}

TEST(OpfSolvers, UnknownOrUnusableSolverIsAnError) {
	EXPECT_THROW(opf::checkedSolverName("cplex"), std::invalid_argument);
	EXPECT_EQ(opf::checkedSolverName("Clarabel"), "clarabel");
	EXPECT_EQ(opf::checkedSolverName(""), "auto");
	PowerFlow pf;
	EXPECT_THROW(pf.setSolver("cplex"), std::invalid_argument);
	EXPECT_NO_THROW(pf.setSolver("SCIP"));
	EXPECT_EQ(pf.solver(), "scip");

	opf::Model m;
	opf::Var x = m.addVar(0.0, 1.0, 0.0, opf::Continuous);
	opf::Var y = m.addVar(0.0, 1.0, 0.0, opf::Continuous);
	m.addConstr(x + y >= 1.0);
	m.setObjective(opf::QuadExpr(x + y));
	for (const char* name : { "gurobi", "clarabel", "scip", "ipopt" })
		if (!opf::solverAvailable(name)) EXPECT_THROW(m.optimize(quiet(name)), std::runtime_error) << name;
}

// min x^2 + y^2  with  x + y >= 1:  x = y = 0.5, objective 0.5
TEST(OpfSolvers, ConvexQuadraticProgram) {
	const int ran = forEachSolver([](const std::string& solver) {
		opf::Model m;
		opf::Var x = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
		opf::Var y = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
		m.addConstr(x + y >= 1.0);
		m.setObjective(x * x + y * y);
		const opf::Status st = m.optimize(quiet(solver));
		ASSERT_TRUE(st == opf::Status::Optimal || st == opf::Status::Suboptimal) << opf::statusName(st);
		EXPECT_EQ(m.solverUsed(), solver);
		EXPECT_NEAR(m.objectiveValue(), 0.5, 1e-4);
		EXPECT_NEAR(x.value(), 0.5, 1e-3);
		EXPECT_NEAR(y.value(), 0.5, 1e-3);
		EXPECT_LT(m.violation(), 1e-5);
	});
	if (ran == 0) GTEST_SKIP() << "no OPF solver in this build";
}

// The constraint form of the relaxed power flow: x^2 + w^2 <= y z.  max x with y + z <= 2, w = 0.6:
// y = z = 1, x = 0.8
TEST(OpfSolvers, RotatedSecondOrderCone) {
	const int ran = forEachSolver([](const std::string& solver) {
		opf::Model m;
		opf::Var x = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
		opf::Var w = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
		opf::Var y = m.addVar(0.0, opf::kInf, 0.0, opf::Continuous);
		opf::Var z = m.addVar(0.0, opf::kInf, 0.0, opf::Continuous);
		m.addConstr(w == 0.6);
		m.addConstr(y + z <= 2.0);
		m.addQConstr(x * x + w * w <= y * z);
		m.setObjective(opf::QuadExpr(-1.0 * x));
		const opf::Status st = m.optimize(quiet(solver));
		ASSERT_TRUE(st == opf::Status::Optimal || st == opf::Status::Suboptimal) << opf::statusName(st);
		EXPECT_NEAR(x.value(), 0.8, 2e-3);
		EXPECT_NEAR(y.value(), 1.0, 5e-2);
	});
	if (ran == 0) GTEST_SKIP() << "no OPF solver in this build";
}

// x = 0.2 b1 + 0.9 b2 with exactly one of b1, b2: min (x - 0.6)^2. The relaxation takes x = 0.6 with both
// binaries fractional; the answer is b2 = 1, x = 0.9, objective 0.09.
TEST(OpfSolvers, MixedIntegerModel) {
	const int ran = forEachSolver([](const std::string& solver) {
		opf::Model m;
		opf::Var x = m.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
		opf::Var b1 = m.addVar(0.0, 1.0, 0.0, opf::Binary);
		opf::Var b2 = m.addVar(0.0, 1.0, 0.0, opf::Binary);
		m.addConstr(b1 + b2 == 1.0);
		m.addConstr(x == 0.2 * b1 + 0.9 * b2);
		m.setObjective((x - 0.6) * (x - 0.6));
		ASSERT_TRUE(m.hasIntegers());
		const opf::Status st = m.optimize(quiet(solver));
		ASSERT_TRUE(st == opf::Status::Optimal || st == opf::Status::Suboptimal) << opf::statusName(st);
		EXPECT_NEAR(b2.value(), 1.0, 1e-6);
		EXPECT_NEAR(b1.value(), 0.0, 1e-6);
		EXPECT_NEAR(x.value(), 0.9, 1e-4);
		EXPECT_NEAR(m.objectiveValue(), 0.09, 1e-4);
	}, true);
	if (ran == 0) GTEST_SKIP() << "no solver for integer variables in this build";
}

TEST(OpfSolvers, IpoptRejectsIntegerVariables) {
	if (!opf::solverAvailable("ipopt")) GTEST_SKIP() << "no Ipopt in this build";
	opf::Model m;
	opf::Var x = m.addVar(0.0, 1.0, 0.0, opf::Continuous);
	opf::Var b = m.addVar(0.0, 1.0, 0.0, opf::Binary);
	m.addConstr(x + b >= 1.0);
	m.setObjective(opf::QuadExpr(x + b));
	EXPECT_THROW(m.optimize(quiet("ipopt")), std::runtime_error);
}

TEST(OpfSolvers, InfeasibleModelIsReported) {
	const int ran = forEachSolver([](const std::string& solver) {
		opf::Model m;
		opf::Var x = m.addVar(0.0, 1.0, 0.0, opf::Continuous);
		opf::Var y = m.addVar(0.0, 1.0, 0.0, opf::Continuous);
		m.addConstr(x + y >= 3.0);
		m.setObjective(opf::QuadExpr(x + y));
		const opf::Status st = m.optimize(quiet(solver));
		EXPECT_FALSE(st == opf::Status::Optimal || st == opf::Status::Suboptimal) << opf::statusName(st);
	});
	if (ran == 0) GTEST_SKIP() << "no OPF solver in this build";
}

// MATPOWER case9: 5296.69 $/h; the relaxation gives 5296.67 with every solver.
TEST(OpfSolvers, Ieee9SameCostWithEverySolver) {
	const int ran = forEachSolver([](const std::string& solver) {
		PowerFlow pf;
		pf.setSolver(solver);
		EXPECT_NO_THROW(pf.solve_opf("", "ieee9", nullptr, false, false, false, false));
		ASSERT_TRUE(pf.opfSolved());
		EXPECT_EQ(pf.solverUsed(), solver);
		EXPECT_NEAR(pf.totalGenerationCost(), 5296.67, 0.1);
	});
	if (ran == 0) GTEST_SKIP() << "no OPF solver in this build";
}

// With HVDC links the relaxed model is less well conditioned: the interior-point solvers agree closely,
// SCIP (linear outer approximation) to a few 1e-4 of the cost.
TEST(OpfSolvers, Ieee9HvdcCostAgreesBetweenSolvers) {
	std::vector<double> costs;
	const int ran = forEachSolver([&](const std::string& solver) {
		PowerFlow pf;
		pf.setSolver(solver);
		EXPECT_NO_THROW(pf.solve_opf("hvdc2ptp", "ieee9", nullptr, true, false, false, false));
		ASSERT_TRUE(pf.opfSolved());
		costs.push_back(pf.totalGenerationCost());
		EXPECT_GT(pf.totalGenerationCost(), 5296.69);
	});
	if (ran == 0) GTEST_SKIP() << "no OPF solver in this build";
	for (double c : costs) EXPECT_NEAR(c, costs.front(), 5e-4 * costs.front());
}

TEST(OpfSolvers, AutoTakesASolverOfTheBuild) {
	if (opf::availableSolvers().empty()) GTEST_SKIP() << "no OPF solver in this build";
	PowerFlow pf;
	EXPECT_EQ(pf.solver(), "auto");
	EXPECT_NO_THROW(pf.solve_opf("", "ieee9", nullptr, false, false, false, false));
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed";
	EXPECT_TRUE(opf::solverAvailable(pf.solverUsed()));
}

// Clarabel is the first solver of the automatic choice (much faster than Ipopt on large cases).
TEST(OpfSolvers, AutoPrefersClarabel) {
	if (!opf::solverAvailable("clarabel")) GTEST_SKIP() << "no Clarabel in this build";
	if (std::getenv("HARMONY_OPF_SOLVER") || !opf::defaultSolver().empty()) GTEST_SKIP() << "a default solver is set";
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("", "ieee9", nullptr, false, false, false, false));
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed";
	EXPECT_EQ(pf.solverUsed(), "clarabel");
}

// Gurobi is loaded at run time; it is listed only when its library was found.
TEST(OpfSolvers, GurobiIsListedOnlyWhenItsLibraryLoads) {
	std::string where;
	const bool found = opf::gurobiLibraryFound(&where);
	EXPECT_FALSE(where.empty());
	EXPECT_EQ(opf::solverAvailable("gurobi"), found);
}

// Bus-pair table of the OPF: only the pairs that were set are stored; a pair that was not set reads as T().
TEST(OpfModel, PairTableHoldsOnlyTheEntriesThatWereSet) {
	opf::PairTable<double> t(4);
	EXPECT_EQ(t.rows(), 4);
	t.ref(2, 3) = 1.5;
	t.ref(2, 0) += 2.0;
	t.ref(2, 3) += 0.5;
	EXPECT_DOUBLE_EQ(t(2, 3), 2.0);
	EXPECT_DOUBLE_EQ(t(2, 0), 2.0);
	EXPECT_DOUBLE_EQ(t(3, 2), 0.0);
	EXPECT_DOUBLE_EQ(t(7, 1), 0.0);   // outside the table
	EXPECT_TRUE(t.has(2, 0));
	EXPECT_FALSE(t.has(0, 2));
	ASSERT_EQ(t.row(2).size(), 2u);   // sorted by column
	EXPECT_EQ(t.row(2)[0].first, 0);
	EXPECT_EQ(t.row(2)[1].first, 3);
	EXPECT_DOUBLE_EQ(t.rowSum(2), 4.0);
	EXPECT_TRUE(t.row(1).empty());
	opf::PairTable<opf::Var> v(2);
	EXPECT_LT(v(0, 1).index(), 0);    // no variable for a pair without a branch
	t.setZero(2);
	EXPECT_EQ(t.rows(), 2);
	EXPECT_TRUE(t.row(1).empty());
}
