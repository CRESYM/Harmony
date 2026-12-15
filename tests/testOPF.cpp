#include <gtest/gtest.h>

#include <array>
#include <iostream>
#include <sstream>

#include "Solver/OPF/Powerflow.h"
#include "Solver/OPF/Opf_model.h"
#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


TEST(OPFSmoke, LoadCaseDataDoesNotCrash) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.create_ac("ac9ac14"));
	EXPECT_NO_THROW(pf.create_dc("mtdc3slack_a"));
}

TEST(OPFSmoke, SolveAcOnlyOpfFromCsvDoesNotCrash) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("", "ac5", nullptr, false, false, false, false));
	if (!pf.opfSolved()) {
		GTEST_SKIP() << "AC-only OPF did not succeed (no OPF solver in this build, or no Gurobi licence)";
	}
}

TEST(OPFSmoke, SolveHybridOpfFromCsvDoesNotCrash) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("mtdc3", "ac5", nullptr, false, false, false, false));
	if (!pf.opfSolved()) {
		GTEST_SKIP() << "Hybrid OPF did not succeed (no OPF solver in this build, or no Gurobi licence)";
	}
}

TEST(OPFSmoke, LoadIeeeBenchmarkCaseDataDoesNotCrash) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.create_ac("ieee9"));
	EXPECT_NO_THROW(pf.create_ac("ieee39"));
	EXPECT_NO_THROW(pf.create_ac("ieee39hvdc"));
	EXPECT_NO_THROW(pf.create_ac("rts24hvdc"));
	EXPECT_NO_THROW(pf.create_dc("hvdc2ptp"));
	EXPECT_NO_THROW(pf.create_dc("ieee39hvdc"));
	EXPECT_NO_THROW(pf.create_dc("rts24hvdc"));
}

// MATPOWER reports 5296.69 $/h for case9; Harmony's second-order-cone
// relaxation is a lower bound on that optimum.
TEST(OPFBenchmark, Ieee9MatchesMatpowerOptimum) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("", "ieee9", nullptr, false, false, false, false));
	if (!pf.opfSolved()) {
		GTEST_SKIP() << "IEEE 9-bus OPF did not succeed (no OPF solver in this build, or no Gurobi licence)";
	}
	EXPECT_NEAR(pf.totalGenerationCost(), 5296.69, 1.0);
}

// MATPOWER reports 41864.18 $/h for case39.
TEST(OPFBenchmark, Ieee39MatchesMatpowerOptimum) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("", "ieee39", nullptr, false, false, false, false));
	if (!pf.opfSolved()) {
		GTEST_SKIP() << "IEEE 39-bus OPF did not succeed (no OPF solver in this build, or no Gurobi licence)";
	}
	EXPECT_NEAR(pf.totalGenerationCost(), 41864.18, 20.0);
}

TEST(OPFBenchmark, Ieee9WithTwoHvdcLinksSolves) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("hvdc2ptp", "ieee9", nullptr, true, false, false, false));
	if (!pf.opfSolved()) {
		GTEST_SKIP() << "IEEE 9-bus HVDC OPF did not succeed (no OPF solver in this build, or no Gurobi licence)";
	}
	// Routing power through converters costs more than the AC-only dispatch.
	EXPECT_GT(pf.totalGenerationCost(), 5296.69);
}

// The reported branch flows include tap, phase shift and line charging: summed over the branches of a bus they
// give the net injection of the bus (no bus shunts in these cases). The bus-pair expression used before had no
// charging and no 1/t^2 term (ieee9: charging; ieee39: charging and taps).
TEST(OPFBranchFlows, BranchFlowsSumToBusInjection) {
	for (const char* acCase : { "ieee9", "ieee39" }) {
		SCOPED_TRACE(acCase);
		PowerFlow pf;
		EXPECT_NO_THROW(pf.solve_opf("", acCase, nullptr, false, false, false, false));
		if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
		const auto& P = pf.acPairFlowP(0);
		const auto& Q = pf.acPairFlowQ(0);
		const Eigen::VectorXd& pn = pf.acBusInjectionP(0);
		const Eigen::VectorXd& qn = pf.acBusInjectionQ(0);
		ASSERT_EQ(P.rows(), pn.size());
		for (int i = 0; i < pn.size(); ++i) {
			EXPECT_NEAR(P.rowSum(i), pn(i), 1e-5) << "bus " << i + 1;
			EXPECT_NEAR(Q.rowSum(i), qn(i), 1e-5) << "bus " << i + 1;
		}
	}
}

// IEEE 39 is meshed: the relaxed point does not close around the loops and is no power-flow solution (audit:
// 3.9 deg, about 2000 MW). The run measures and reports it instead of passing it on silently.
TEST(OPFExactness, Ieee39RelaxationIsReportedInexact) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("", "ieee39", nullptr, false, false, false, false));
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const OpfExactness& ex = pf.exactness();
	EXPECT_FALSE(ex.exact);
	EXPECT_GT(ex.angleClosureDeg, 0.5);
	EXPECT_GT(ex.maxPMismatchMW, 1.0);
	EXPECT_EQ(ex.unreachedBuses, 0);
	EXPECT_NEAR(ex.relaxationCost, pf.totalGenerationCost(), 1e-6);
	EXPECT_FALSE(ex.polishRun);
}

// With the AC power flow at the dispatch the reported point is a power-flow solution, and the branch flows still
// sum to the bus injections.
TEST(OPFExactness, AcPowerFlowAtDispatchIsApplied) {
	PowerFlow pf;
	pf.setAcPolish(true);
	EXPECT_NO_THROW(pf.solve_opf("", "ieee39", nullptr, false, false, false, false));
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const OpfExactness& ex = pf.exactness();
	ASSERT_TRUE(ex.polishRun);
	EXPECT_TRUE(ex.polishConverged);
	ASSERT_TRUE(ex.polishApplied);
	EXPECT_NEAR(pf.totalGenerationCost(), ex.polishCost, 1e-6);
	// only the reference generator changes its P (the losses of the power flow): the cost moves little. It is no
	// bound either way: the power flow does not hold the limits of the bus voltages.
	EXPECT_NEAR(pf.totalGenerationCost(), ex.relaxationCost, 1e-3 * ex.relaxationCost);
	// A generator bus that would leave the reactive range of its unit is a PQ bus at the limit (one bus here), so
	// only the generator of the reference bus, which takes the balance, can be outside its limits. (With every
	// generator bus holding its voltage, 277 of the 378 generators of a 415-bus case left their Q limits.)
	EXPECT_GE(ex.polishQLimitBuses, 1);
	EXPECT_LE(ex.polishLimitViolations, 1);
	const auto& P = pf.acPairFlowP(0);
	const Eigen::VectorXd& pn = pf.acBusInjectionP(0);
	for (int i = 0; i < pn.size(); ++i) EXPECT_NEAR(P.rowSum(i), pn(i), 1e-6) << "bus " << i + 1;
}

// Exact AC OPF after the relaxation: the reported point is an AC power-flow solution and its cost is the optimum
// that MATPOWER reports (case9: 5296.69 $/h, case39: 41864.18 $/h); the relaxation cost stays below it.
TEST(OPFExactAc, ReachesTheMatpowerOptimum) {
	if (!opf::solverAvailable("ipopt")) GTEST_SKIP() << "no Ipopt in this build";
	struct ExactCase { const char* name; double optimum; };
	const std::array<ExactCase, 2> cases = { { { "ieee9", 5296.69 }, { "ieee39", 41864.18 } } };
	for (const auto& c : cases) {
		SCOPED_TRACE(c.name);
		PowerFlow pf;
		pf.setExactAc(true);
		EXPECT_NO_THROW(pf.solve_opf("", c.name, nullptr, false, false, false, false));
		if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
		const OpfExactness& ex = pf.exactness();
		ASSERT_TRUE(ex.exactRun);
		ASSERT_TRUE(ex.exactApplied);
		EXPECT_NEAR(ex.exactCost, c.optimum, 0.02);
		EXPECT_NEAR(pf.totalGenerationCost(), ex.exactCost, 1e-9);
		EXPECT_LE(ex.relaxationCost, ex.exactCost + 1e-6);
		EXPECT_GE(ex.exactGapPercent, -1e-8);
		EXPECT_LT(ex.exactGapPercent, 0.05);
		EXPECT_LT(ex.exactMaxPMismatchMW, 1e-4);
		EXPECT_LT(ex.exactMaxQMismatchMvar, 1e-4);
		// voltages inside their limits and branch flows that sum to the injections
		const Eigen::VectorXd& v2 = pf.acBusVoltageSquared(0);
		for (int i = 0; i < v2.size(); ++i) {
			EXPECT_LE(std::sqrt(v2(i)), 1.1 + 1e-6) << "bus " << i + 1;
			EXPECT_GE(std::sqrt(v2(i)), 0.9 - 1e-6) << "bus " << i + 1;
		}
		const auto& P = pf.acPairFlowP(0);
		const Eigen::VectorXd& pn = pf.acBusInjectionP(0);
		for (int i = 0; i < pn.size(); ++i) EXPECT_NEAR(P.rowSum(i), pn(i), 1e-6) << "bus " << i + 1;
	}
}

// With converters and a DC grid: the exact stage solves, the converter loss is a + b I + c I^2 at the converter
// current, and the cost is not below the relaxation.
TEST(OPFExactAc, HvdcCaseIsAcFeasible) {
	if (!opf::solverAvailable("ipopt")) GTEST_SKIP() << "no Ipopt in this build";
	// rts24hvdc and ieee39hvdc with the converters free and with the converters holding their set-points. The control
	// columns of the two data sets are Harmony's (the pglib files have placeholders, which had no AC/DC solution): in
	// ieee39hvdc converter 1 holds the DC voltage and the others a balanced set of DC powers; in rts24hvdc converter 3,
	// alone with one generator in a two-bus grid, controls the AC voltage instead of injecting a fixed 130 Mvar.
	struct HvdcCase { const char* dc; const char* ac; bool vscControl; };
	const std::array<HvdcCase, 5> cases = { {
		{ "hvdc2ptp", "ieee9", true }, { "ieee39hvdc", "ieee39hvdc", false }, { "rts24hvdc", "rts24hvdc", false },
		{ "ieee39hvdc", "ieee39hvdc", true }, { "rts24hvdc", "rts24hvdc", true } } };
	for (const auto& c : cases) {
		SCOPED_TRACE(std::string(c.ac) + (c.vscControl ? ", converter control" : ", converters free"));
		PowerFlow pf;
		pf.setExactAc(true);
		EXPECT_NO_THROW(pf.solve_opf(c.dc, c.ac, nullptr, c.vscControl, false, false, false));
		if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
		const OpfExactness& ex = pf.exactness();
		ASSERT_TRUE(ex.exactApplied);
		EXPECT_GE(ex.exactCost, ex.relaxationCost * (1.0 - 1e-7));
		EXPECT_LT(ex.exactMaxPMismatchMW, 1e-4);
		EXPECT_LT(ex.exactMaxQMismatchMvar, 1e-4);
	}
}

// ac5 + mtdc3 with the converters holding their set-points: the reference generator covers the losses (its active
// power has the range of the public 5-bus file; with Pmin = Pmax at both generators the case had no AC solution).
TEST(OPFExactAc, Ac5Mtdc3WithConverterControlIsAcFeasible) {
	if (!opf::solverAvailable("ipopt")) GTEST_SKIP() << "no Ipopt in this build";
	PowerFlow pf;
	pf.setExactAc(true);
	EXPECT_NO_THROW(pf.solve_opf("mtdc3", "ac5", nullptr, true, false, false, false));
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const OpfExactness& ex = pf.exactness();
	ASSERT_TRUE(ex.exactApplied);
	EXPECT_GE(ex.exactCost, ex.relaxationCost * (1.0 - 1e-7));
	EXPECT_LT(ex.exactGapPercent, 0.1);
	EXPECT_LT(ex.exactMaxPMismatchMW, 1e-4);
	EXPECT_LT(ex.exactMaxQMismatchMvar, 1e-4);
}

// The linear converter loss b I no longer vanishes in the cone model: the loss of the model is close to
// a + b I + c I^2 at the converter current (audit: 0.137 MW short on this case before).
TEST(OPFExactness, ConverterLossKeepsLinearTerm) {
	PowerFlow pf;
	EXPECT_NO_THROW(pf.solve_opf("hvdc2ptp", "ieee9", nullptr, true, false, false, false));
	if (!pf.opfSolved()) GTEST_SKIP() << "IEEE 9-bus HVDC OPF did not succeed (no OPF solver in this build)";
	EXPECT_LT(pf.exactness().maxDcLossResidualMW, 0.05);
}

namespace {
// Three buses in a row: cheap AC source at bus 1 (reference), load of 100 MW at bus 2, dear AC source at bus 3.
// rate12 < 0: line 1-2 without a rating in its opf_info; otherwise rateA = rate12 MVA (0: no limit).
// p1Fixed, p3Fixed >= 0: active power of the source held at that value in MW (Pmin = Pmax).
double solveThreeBusCase(double rate12, PowerFlow& pf, double p1Fixed = -1.0, double p3Fixed = -1.0) {
	Network net;
	Bus* b1 = new Bus("ACBUS01", "AC1", 3);
	Bus* b2 = new Bus("ACBUS02", "AC1", 3);
	Bus* b3 = new Bus("ACBUS03", "AC1", 3);
	Load* load = new Load("LOAD02", "AC1", 3, std::vector<double>{ 1190.25, 0.01, 0.0 });   // 100 MW at 345 kV
	net.connectElementToBus(load, 1, b2);
	Impedance* l12 = new Impedance("L12", "AC1", 3, std::complex<double>(1.25, 35.0));
	net.connectElementToBus(l12, 1, b1);
	net.connectElementToBus(l12, 2, b2);
	if (rate12 >= 0.0) {
		std::map<std::string, double> r = { {"rateA", rate12} };
		l12->setOPFInfo(r);
	}
	Impedance* l23 = new Impedance("L23", "AC1", 3, std::complex<double>(1.25, 35.0));
	net.connectElementToBus(l23, 1, b2);
	net.connectElementToBus(l23, 2, b3);
	const double vg = 345e3 * std::sqrt(2.0 / 3.0);
	AC_source* g1 = new AC_source("G1", "AC1", 3, vg, 0.025);
	net.connectElementToBus(g1, 1, b1);
	std::map<std::string, double> i1 = { {"Pmax", 250.0}, {"Pmin", 0.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
		{"c2", 0.0}, {"c1", 10.0}, {"c0", 0.0}, {"Vg", 345.0}, {"Ref", 1.0} };
	if (p1Fixed >= 0.0) i1["Pmax"] = i1["Pmin"] = p1Fixed;
	g1->setOPFInfo(i1);
	AC_source* g3 = new AC_source("G3", "AC1", 3, vg, 0.025);
	net.connectElementToBus(g3, 1, b3);
	std::map<std::string, double> i3 = { {"Pmax", 250.0}, {"Pmin", 0.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
		{"c2", 0.0}, {"c1", 30.0}, {"c0", 0.0}, {"Vg", 345.0}, {"Ref", 0.0} };
	if (p3Fixed >= 0.0) i3["Pmax"] = i3["Pmin"] = p3Fixed;
	g3->setOPFInfo(i3);

	std::map<std::string, double> gp;
	gp["omega"] = 314.1592653589793;
	gp["baseMVA"] = 100;
	gp["ACbaseKV"] = 345.0;
	gp["DCbaseKV"] = 500.0;
	gp["ACZbase"] = 345.0 * 345.0 / 100.0;
	gp["DCZbase"] = 500.0 * 500.0 / 100.0;
	gp["Z_base"] = gp["ACZbase"];
	pf.make_AC_OPF(&net, gp, false, false, false);
	return pf.totalGenerationCost();
}
} // namespace

// A dispatch held at both sources that exceeds the load by 5 MW: the two lines cannot lose that much at any voltage
// and reactive power inside the limits, so the AC equations have no solution, which the relaxation hides (its
// losses are free upwards). The exact stage reports it and the relaxed point is kept.
TEST(OPFExactAc, FixedDispatchWithoutAcSolutionKeepsTheRelaxedPoint) {
	if (!opf::solverAvailable("ipopt")) GTEST_SKIP() << "no Ipopt in this build";
	PowerFlow pf;
	pf.setExactAc(true);
	solveThreeBusCase(-1.0, pf, 60.0, 45.0);
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const OpfExactness& ex = pf.exactness();
	EXPECT_TRUE(ex.exactRun);
	EXPECT_FALSE(ex.exactApplied);
	EXPECT_NEAR(pf.totalGenerationCost(), ex.relaxationCost, 1e-9);
}

// A rating that binds: line 1-2 carries what the cheap source can send up to its rating, the dear source supplies
// the rest; the flow sits at the rating and the cost rises.
TEST(OPFBranchLimits, ThermalLimitBinds) {
	PowerFlow pfFree, pfLimited;
	const double costFree = solveThreeBusCase(-1.0, pfFree);
	if (!pfFree.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const double costLimited = solveThreeBusCase(60.0, pfLimited);
	ASSERT_TRUE(pfLimited.opfSolved());
	EXPECT_EQ(pfFree.exactness().thermalLimits, 0);
	EXPECT_EQ(pfLimited.exactness().thermalLimits, 1);
	EXPECT_EQ(pfLimited.exactness().bindingThermalLimits, 1);
	EXPECT_EQ(pfLimited.exactness().violatedThermalLimits, 0);
	const double sFrom = std::hypot(pfLimited.acPairFlowP(0)(0, 1), pfLimited.acPairFlowQ(0)(0, 1)) * 100.0;
	const double sTo = std::hypot(pfLimited.acPairFlowP(0)(1, 0), pfLimited.acPairFlowQ(0)(1, 0)) * 100.0;
	EXPECT_LE(std::max(sFrom, sTo), 60.0 * (1.0 + 1e-4));
	EXPECT_GE(std::max(sFrom, sTo), 60.0 * (1.0 - 1e-3));
	const double sFree = std::hypot(pfFree.acPairFlowP(0)(0, 1), pfFree.acPairFlowQ(0)(0, 1)) * 100.0;
	EXPECT_GT(sFree, 90.0);   // unlimited: the cheap source carries the load
	EXPECT_GT(costLimited, costFree + 500.0);   // about 40 MW moved from 10 to 30 $/MWh
}

// rateA = 0 means no limit (MATPOWER): the same optimum as without a rating, and as with a rating far above the flow.
TEST(OPFBranchLimits, ZeroRatingChangesNothing) {
	PowerFlow none, zero, wide;
	const double costNone = solveThreeBusCase(-1.0, none);
	if (!none.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const double costZero = solveThreeBusCase(0.0, zero);
	const double costWide = solveThreeBusCase(1000.0, wide);
	ASSERT_TRUE(zero.opfSolved());
	ASSERT_TRUE(wide.opfSolved());
	EXPECT_EQ(zero.exactness().thermalLimits, 0);
	EXPECT_EQ(wide.exactness().thermalLimits, 1);
	EXPECT_EQ(wide.exactness().bindingThermalLimits, 0);
	EXPECT_NEAR(costZero, costNone, 1e-6 * costNone);
	EXPECT_NEAR(costWide, costNone, 1e-5 * costNone);
}

// An AC source (grid equivalent, as in opf_pv) feeding a load over a line: a radial case. The source is a generator
// at its terminal bus; before, its impedance was a lossless branch to an extra bus, and the relaxation produced Mvar
// there that no reactance consumes (opf_pv: 54.75 Mvar), so the point was no power-flow solution.
TEST(OPFExactness, AcSourceCaseIsExact) {
	Network net;
	Bus* b1 = new Bus("ACBUS01", "AC1", 3);
	Bus* b2 = new Bus("ACBUS02", "AC1", 3);
	Load* load = new Load("LOAD01", "AC1", 3, std::vector<double>{ 1190.25, 0.01, 0.0 });   // 100 MW, 0.26 Mvar at 345 kV
	net.connectElementToBus(load, 1, b2);
	Impedance* line = new Impedance("LINE12", "AC1", 3, std::complex<double>(1.25, 35.0));
	net.connectElementToBus(line, 1, b1);
	net.connectElementToBus(line, 2, b2);
	AC_source* grid = new AC_source("GRID1", "AC1", 3, 345e3 * std::sqrt(2.0 / 3.0), 0.025);
	net.connectElementToBus(grid, 1, b1);
	std::map<std::string, double> info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
		{"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1.0} };
	grid->setOPFInfo(info);

	std::map<std::string, double> gp;
	gp["omega"] = 314.1592653589793;
	gp["baseMVA"] = 100;
	gp["ACbaseKV"] = 345.0;
	gp["DCbaseKV"] = 500.0;
	gp["ACZbase"] = 345.0 * 345.0 / 100.0;
	gp["DCZbase"] = 500.0 * 500.0 / 100.0;
	gp["Z_base"] = gp["ACZbase"];

	PowerFlow pf;
	EXPECT_NO_THROW(pf.make_AC_OPF(&net, gp, false, false, false));
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	EXPECT_EQ(pf.acBusVoltageSquared(0).size(), 2);   // no extra bus behind the source
	const OpfExactness& ex = pf.exactness();
	EXPECT_TRUE(ex.exact);
	EXPECT_LT(ex.maxPMismatchMW, 0.1);
	EXPECT_LT(ex.maxQMismatchMvar, 0.1);
}

// Two AC islands in one grid that no AC branch joins (as the far end of an HVDC link given in the same grid): each
// island has its own angle reference. Before, only the island of the grid reference had angles; the two buses of
// the other island were counted as "without angle" and their devices were given NaN voltages. Both islands are
// radial, so the relaxation is exact, and the AC power flow at the dispatch runs with one slack per island.
TEST(OPFExactness, EveryAcIslandOfAGridHasAngles) {
	for (bool polish : { false, true }) {
		SCOPED_TRACE(polish ? "with the AC power flow at the dispatch" : "relaxed point");
		Network net;
		const double vg = 345e3 * std::sqrt(2.0 / 3.0);
		struct Island { const char* srcBus; const char* loadBus; const char* load; const char* line; const char* grid; double ref; };
		const std::array<Island, 2> islands = { { { "ACBUS01", "ACBUS02", "LOAD_A", "LINE_A", "GRID_A", 1.0 },
			{ "ACBUS03", "ACBUS04", "LOAD_B", "LINE_B", "GRID_B", 0.0 } } };
		for (const Island& is : islands) {
			Bus* src = new Bus(is.srcBus, "AC1", 3);
			Bus* ld = new Bus(is.loadBus, "AC1", 3);
			Load* load = new Load(is.load, "AC1", 3, std::vector<double>{ 1190.25, 0.01, 0.0 });   // 100 MW at 345 kV
			net.connectElementToBus(load, 1, ld);
			Impedance* line = new Impedance(is.line, "AC1", 3, std::complex<double>(1.25, 35.0));
			net.connectElementToBus(line, 1, src);
			net.connectElementToBus(line, 2, ld);
			AC_source* grid = new AC_source(is.grid, "AC1", 3, vg, 0.025);
			net.connectElementToBus(grid, 1, src);
			std::map<std::string, double> info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
				{"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", is.ref} };
			grid->setOPFInfo(info);
		}

		std::map<std::string, double> gp;
		gp["omega"] = 314.1592653589793;
		gp["baseMVA"] = 100;
		gp["ACbaseKV"] = 345.0;
		gp["DCbaseKV"] = 500.0;
		gp["ACZbase"] = 345.0 * 345.0 / 100.0;
		gp["DCZbase"] = 500.0 * 500.0 / 100.0;
		gp["Z_base"] = gp["ACZbase"];

		PowerFlow pf;
		pf.setAcPolish(polish);
		EXPECT_NO_THROW(pf.make_AC_OPF(&net, gp, false, false, false));
		if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
		ASSERT_EQ(pf.acBusVoltageSquared(0).size(), 4);   // one grid with both islands
		const OpfExactness& ex = pf.exactness();
		EXPECT_EQ(ex.unreachedBuses, 0);
		EXPECT_TRUE(ex.exact);
		EXPECT_LT(ex.maxPMismatchMW, 0.1);
		EXPECT_LT(ex.maxQMismatchMvar, 0.1);
		if (polish) {
			ASSERT_TRUE(ex.polishRun);
			EXPECT_TRUE(ex.polishConverged);
			EXPECT_TRUE(ex.polishApplied);
			EXPECT_NEAR(ex.polishCost, ex.relaxationCost, 1e-4 * ex.relaxationCost);
		}
	}
}

// A component transformer enters the OPF with its ratio at the from side (MATPOWER pi model). Transformer_real
// without magnetizing branch: Y11 = 1/D, Y12 = -a/D, Y22 = a^2/D with D = Zp + a^2 Zs, so ratio = a and the series
// impedance referred to the secondary is Zp/a^2 + Zs. A 1:1 transformer leaves the column at 0 (= 1).
TEST(OPFTransformerRatio, ComponentRatioEntersBranch) {
	const double w = 314.1592653589793, zb = 1190.25;
	std::map<std::string, double> global{ {"omega", w}, {"ACZbase", zb} };
	const std::complex<double> zp(0.5, w * 0.05), zs(0.4, w * 0.04);
	for (double a : { 1.05, 0.97 }) {
		SCOPED_TRACE(a);
		Transformer_real t("T", "AC1", 1, { 0.5, 0.05, 0.4, 0.04, a, 0.0 });
		std::map<std::string, double> branch;
		t.computePowerFlow(branch, global);
		const std::complex<double> z = (zp / (a * a) + zs) / zb;
		EXPECT_NEAR(branch["ratio"], a, 1e-12);
		EXPECT_NEAR(branch["r"], z.real(), 1e-12 * std::abs(z));
		EXPECT_NEAR(branch["x"], z.imag(), 1e-12 * std::abs(z));
	}
	Transformer_real unit("T1", "AC1", 1, { 0.5, 0.05, 0.4, 0.04, 1.0, 0.0 });
	std::map<std::string, double> branch;
	unit.computePowerFlow(branch, global);
	EXPECT_EQ(branch["ratio"], 0.0);
	// the ratio and the angle are those of the windings: as OPF data they are refused
	Transformer_real given("T2", "AC1", 1, { 0.5, 0.05, 0.4, 0.04, 1.05, 0.0 });
	for (const char* key : { "ratio", "angle" }) {
		std::map<std::string, double> info = { {key, 0.985}, {"rateA", 100.0} };
		EXPECT_THROW(given.setOPFInfo(info), std::invalid_argument) << key;
	}
	// no in-service flag in the OPF data: an element is in the network or it is not (JSON "enabled")
	std::map<std::string, double> off = { {"status", 0.0}, {"rateA", 100.0} };
	EXPECT_THROW(given.setOPFInfo(off), std::invalid_argument);
	std::map<std::string, double> info = { {"rateA", 100.0} };
	EXPECT_NO_THROW(given.setOPFInfo(info));
	std::map<std::string, double> branch2;
	given.computePowerFlow(branch2, global);
	EXPECT_NEAR(branch2["ratio"], 1.05, 1e-12);

	// coupled windings (Transformer_classic) with the ratio t at the primary: primary values x t^2, M x t
	const double t = 0.978, lm = 500.0 * zb / w, lk = 0.2 * zb / w, rw = 0.005 * zb;
	Transformer_classic cl("T3", "AC1", 3, { t * t * rw, t * t * (lm + lk / 2), rw, lm + lk / 2, t * lm });
	Transformer_classic one("T4", "AC1", 3, { rw, lm + lk / 2, rw, lm + lk / 2, lm });
	std::map<std::string, double> bc, b1;
	cl.computePowerFlow(bc, global);
	one.computePowerFlow(b1, global);
	EXPECT_NEAR(bc["ratio"], t, 1e-9);
	EXPECT_EQ(b1["ratio"], 0.0);
	EXPECT_NEAR(bc["r"], b1["r"], 1e-9 * std::abs(b1["x"]));
	EXPECT_NEAR(bc["x"], b1["x"], 1e-9 * std::abs(b1["x"]));
}

// Warned, once per transformer, is only what the OPF does not represent: a phase shift, and a ratio that joins two
// voltage levels (one AC voltage base). An off-nominal tap gives no warning.
TEST(OPFTransformerRatio, OnlyUnmodeledPartsAreWarned) {
	std::map<std::string, double> global{ {"omega", 314.1592653589793}, {"ACZbase", 1190.25} };
	auto count = [&](Transformer_real& t, const std::string& what) {
		std::ostringstream captured;
		std::streambuf* old = std::cerr.rdbuf(captured.rdbuf());
		for (int k = 0; k < 2; ++k) {
			std::map<std::string, double> branch;
			t.computePowerFlow(branch, global);
		}
		std::cerr.rdbuf(old);
		const std::string text = captured.str();
		int n = 0;
		for (size_t pos = text.find(what); pos != std::string::npos; pos = text.find(what, pos + 1)) ++n;
		return n;
	};
	Transformer_real tap("T105", "AC1", 1, { 0.5, 0.05, 0.5, 0.05, 1.05, 0.0 });
	EXPECT_EQ(count(tap, "[WARN]"), 0);
	Transformer_real levels("T4", "AC1", 1, { 0.5, 0.05, 0.5, 0.05, 4.0, 0.0 });
	EXPECT_EQ(count(levels, "voltage ratio"), 1);
	Transformer_real shifted("TPS", "AC1", 1, { 0.5, 0.05, 0.5, 0.05, 1.0, 0.1 });
	EXPECT_EQ(count(shifted, "[WARN]"), 0);                     // the shift is the branch angle, no longer warned
	std::map<std::string, double> branch;
	shifted.computePowerFlow(branch, global);
	EXPECT_NEAR(branch.at("angle"), 0.1 * 180.0 / 3.14159265358979323846, 1e-9);
}

namespace {
// A source at bus 1 (reference) feeds a 100 MW load at bus 2 through a transformer of ratio a (Transformer_real,
// windings 0.6 ohm + 50 mH each, 345 kV base), or through an impedance equal to its series impedance.
double solveTransformerCase(double a, bool asImpedance, PowerFlow& pf) {
	Network net;
	Bus* b1 = new Bus("ACBUS01", "AC1", 3);
	Bus* b2 = new Bus("ACBUS02", "AC1", 3);
	Load* load = new Load("LOAD02", "AC1", 3, std::vector<double>{ 1190.25, 0.01, 0.0 });
	net.connectElementToBus(load, 1, b2);
	const double w = 314.1592653589793;
	if (asImpedance) {
		const std::complex<double> z = std::complex<double>(0.6, w * 0.05) / (a * a) + std::complex<double>(0.6, w * 0.05);
		Impedance* br = new Impedance("BR12", "AC1", 3, z);
		net.connectElementToBus(br, 1, b1);
		net.connectElementToBus(br, 2, b2);
	}
	else {
		Transformer_real* tr = new Transformer_real("TR12", "AC1", 3, { 0.6, 0.05, 0.6, 0.05, a, 0.0 });
		net.connectElementToBus(tr, 1, b1);
		net.connectElementToBus(tr, 2, b2);
	}
	AC_source* grid = new AC_source("GRID1", "AC1", 3, 345e3 * std::sqrt(2.0 / 3.0), 0.025);
	net.connectElementToBus(grid, 1, b1);
	std::map<std::string, double> info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
		{"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1.0} };
	grid->setOPFInfo(info);
	std::map<std::string, double> gp;
	gp["omega"] = w;
	gp["baseMVA"] = 100;
	gp["ACbaseKV"] = 345.0;
	gp["DCbaseKV"] = 500.0;
	gp["ACZbase"] = 345.0 * 345.0 / 100.0;
	gp["DCZbase"] = 500.0 * 500.0 / 100.0;
	gp["Z_base"] = gp["ACZbase"];
	pf.make_AC_OPF(&net, gp, false, false, false);
	return pf.totalGenerationCost();
}
} // namespace

// Hand formula of a series branch with the ratio a at the from side: the series current is I = Ys (V1/a - V2), so
// S_f = (V1/a) conj(I) and S_t = -V2 conj(I) give |I|^2 = |S_f|^2 a^2 / V1^2 = |S_t|^2 / V2^2 and the series loss
// S_f + S_t = |I|^2 z. With a = 1 in the model (ratio not used) these relations fail by a^2 (6 % here).
TEST(OPFTransformerRatio, TwoBusCaseMatchesHandFormula) {
	const double a = 0.97, w = 314.1592653589793;
	PowerFlow pf;
	solveTransformerCase(a, false, pf);
	if (!pf.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const std::complex<double> z = (std::complex<double>(0.6, w * 0.05) / (a * a) + std::complex<double>(0.6, w * 0.05)) / 1190.25;
	const double v1sq = pf.acBusVoltageSquared(0)(0), v2sq = pf.acBusVoltageSquared(0)(1);
	const std::complex<double> sf(pf.acPairFlowP(0)(0, 1), pf.acPairFlowQ(0)(0, 1));
	const std::complex<double> st(pf.acPairFlowP(0)(1, 0), pf.acPairFlowQ(0)(1, 0));
	const double i2 = std::norm(sf) * a * a / v1sq;
	EXPECT_NEAR(std::norm(st) / v2sq, i2, 1e-5 * i2);
	EXPECT_NEAR((sf + st).real(), i2 * z.real(), 1e-6 + 1e-4 * i2 * z.real());
	EXPECT_NEAR((sf + st).imag(), i2 * z.imag(), 1e-6 + 1e-4 * i2 * z.imag());
	EXPECT_NEAR(sf.real(), 1.0, 0.05);   // the 100 MW load and a small loss
	EXPECT_TRUE(pf.exactness().exact);   // radial: the relaxation is exact
}

// Ratio 1: the transformer is the impedance Zp + Zs (column "ratio" left at 0), so the optimum is that of the
// impedance branch to solver tolerance.
TEST(OPFTransformerRatio, UnitRatioEqualsImpedance) {
	PowerFlow tr, imp;
	const double costTr = solveTransformerCase(1.0, false, tr);
	if (!tr.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const double costImp = solveTransformerCase(1.0, true, imp);
	ASSERT_TRUE(imp.opfSolved());
	EXPECT_NEAR(costTr, costImp, 1e-6 * costImp);
	EXPECT_NEAR(tr.acPairFlowQ(0)(0, 1), imp.acPairFlowQ(0)(0, 1), 1e-5);
}

namespace {
// A 345 kV source at bus 1 (reference) feeds a 100 MW load at bus 2 through a transformer. levels = false: ratio 1,
// both buses on 345 kV. levels = true: the same per-unit data as a 345 / 115 kV transformer with the load at 115 kV
// (secondary winding and load impedance / 9); bus 2 then has its own voltage base (opf_info baseKV) unless
// withBase is false.
double solveVoltageLevelCase(bool levels, bool withBase, PowerFlow& pf) {
	Network net;
	const double w = 314.1592653589793, a = levels ? 3.0 : 1.0, s = a * a;
	Bus* b1 = new Bus("ACBUS01", "AC1", 3);
	Bus* b2 = new Bus("ACBUS02", "AC1", 3);
	if (levels && withBase) b2->setOPFInfo({ {"baseKV", 345.0 / a} });
	Load* load = new Load("LOAD02", "AC1", 3, std::vector<double>{ 1190.25 / s, 0.01 / s, 0.0 });
	net.connectElementToBus(load, 1, b2);
	Transformer_real* tr = new Transformer_real("TR12", "AC1", 3, { 0.6, 0.05, 0.6 / s, 0.05 / s, a, 0.0 });
	net.connectElementToBus(tr, 1, b1);
	net.connectElementToBus(tr, 2, b2);
	AC_source* grid = new AC_source("GRID1", "AC1", 3, 345e3 * std::sqrt(2.0 / 3.0), 0.025);
	net.connectElementToBus(grid, 1, b1);
	std::map<std::string, double> info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
		{"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1.0} };
	grid->setOPFInfo(info);
	std::map<std::string, double> gp;
	gp["omega"] = w;
	gp["baseMVA"] = 100;
	gp["ACbaseKV"] = 345.0;
	gp["DCbaseKV"] = 500.0;
	gp["ACZbase"] = 345.0 * 345.0 / 100.0;
	gp["DCZbase"] = 500.0 * 500.0 / 100.0;
	gp["Z_base"] = gp["ACZbase"];
	pf.make_AC_OPF(&net, gp, false, false, false);
	return pf.totalGenerationCost();
}
} // namespace

// Voltage base per bus (bus opf_info baseKV): a 345 / 115 kV transformer with the load at 115 kV is the one-level
// case in per unit, so cost, voltage (pu of each bus's own base) and flows are the same. Without the base of bus 2
// its voltage is 1/3 pu of 345 kV, outside the voltage limits: no solution.
TEST(OPFVoltageLevels, BusBaseGivesTheOneLevelResult) {
	PowerFlow one, two, noBase;
	const double costOne = solveVoltageLevelCase(false, true, one);
	if (!one.opfSolved()) GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build)";
	const double costTwo = solveVoltageLevelCase(true, true, two);
	ASSERT_TRUE(two.opfSolved());
	EXPECT_NEAR(costTwo, costOne, 1e-7 * costOne);
	EXPECT_NEAR(two.acBusVoltageSquared(0)(1), one.acBusVoltageSquared(0)(1), 1e-6);
	EXPECT_GT(two.acBusVoltageSquared(0)(1), 0.81);
	EXPECT_NEAR(two.acPairFlowP(0)(0, 1), one.acPairFlowP(0)(0, 1), 1e-6);
	EXPECT_NEAR(two.acPairFlowQ(0)(0, 1), one.acPairFlowQ(0)(0, 1), 1e-6);
	solveVoltageLevelCase(true, false, noBase);
	EXPECT_FALSE(noBase.opfSolved());
}

// Only a transformer joins two voltage levels: a line between buses of different bases is refused with a message.
TEST(OPFVoltageLevels, LineBetweenTwoBasesIsRefused) {
	Network net;
	Bus* b1 = new Bus("ACBUS01", "AC1", 3);
	Bus* b2 = new Bus("ACBUS02", "AC1", 3);
	b2->setOPFInfo({ {"baseKV", 115.0} });
	Load* load = new Load("LOAD02", "AC1", 3, std::vector<double>{ 132.25, 0.001, 0.0 });
	net.connectElementToBus(load, 1, b2);
	Impedance* br = new Impedance("BR12", "AC1", 3, std::complex<double>(1.0, 10.0));
	net.connectElementToBus(br, 1, b1);
	net.connectElementToBus(br, 2, b2);
	AC_source* grid = new AC_source("GRID1", "AC1", 3, 345e3 * std::sqrt(2.0 / 3.0), 0.025);
	net.connectElementToBus(grid, 1, b1);
	std::map<std::string, double> info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0}, {"c1", 5.0}, {"Ref", 1.0} };
	grid->setOPFInfo(info);
	std::map<std::string, double> gp = { {"omega", 314.1592653589793}, {"baseMVA", 100.0}, {"ACbaseKV", 345.0},
		{"DCbaseKV", 500.0}, {"ACZbase", 1190.25}, {"DCZbase", 2500.0} };
	PowerFlow pf;
	try {
		pf.make_AC_OPF(&net, gp, false, false, false);
		FAIL() << "a line between two voltage bases was accepted";
	}
	catch (const std::runtime_error& e) {
		EXPECT_NE(std::string(e.what()).find("only a transformer joins two voltage levels"), std::string::npos) << e.what();
	}
}

// A source feeds a 100 MW load over one line rated 50 MVA: no point satisfies the model. Every solver, and the
// automatic choice, must end without a solution and report no cost (before: with auto, Gurobi's "suboptimal"
// point with a constraint violation of 62 was taken as the result of an infeasible case).
TEST(OPFBranchLimits, InfeasibleCaseFailsWithEverySolver) {
	std::vector<std::string> solvers = opf::availableSolvers();
	if (solvers.empty()) GTEST_SKIP() << "no OPF solver in this build";
	solvers.push_back("auto");
	for (const std::string& solver : solvers) {
		SCOPED_TRACE(solver);
		Network net;
		Bus* b1 = new Bus("ACBUS01", "AC1", 3);
		Bus* b2 = new Bus("ACBUS02", "AC1", 3);
		Load* load = new Load("LOAD01", "AC1", 3, std::vector<double>{ 1190.25, 0.01, 0.0 });   // 100 MW at 345 kV
		net.connectElementToBus(load, 1, b2);
		Impedance* line = new Impedance("LINE12", "AC1", 3, std::complex<double>(1.25, 35.0));
		net.connectElementToBus(line, 1, b1);
		net.connectElementToBus(line, 2, b2);
		std::map<std::string, double> rate = { {"rateA", 50.0} };
		line->setOPFInfo(rate);
		AC_source* grid = new AC_source("GRID1", "AC1", 3, 345e3 * std::sqrt(2.0 / 3.0), 0.025);
		net.connectElementToBus(grid, 1, b1);
		std::map<std::string, double> info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
			{"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1.0} };
		grid->setOPFInfo(info);
		std::map<std::string, double> gp;
		gp["omega"] = 314.1592653589793;
		gp["baseMVA"] = 100;
		gp["ACbaseKV"] = 345.0;
		gp["DCbaseKV"] = 500.0;
		gp["ACZbase"] = 345.0 * 345.0 / 100.0;
		gp["DCZbase"] = 500.0 * 500.0 / 100.0;
		gp["Z_base"] = gp["ACZbase"];
		PowerFlow pf;
		pf.setSolver(solver);
		pf.make_AC_OPF(&net, gp, false, false, false);
		EXPECT_FALSE(pf.opfSolved());
		EXPECT_EQ(pf.totalGenerationCost(), 0.0);
	}
}

// A bus shunt is an element to ground: the OPF reads Gs and Bs (MW and Mvar at 1 pu) from it, and the dynamic
// studies have the same element. Gs and Bs as OPF data of a bus are refused.
TEST(OPFBusShunt, GroundedElementsAreTheBusShunt) {
	const double w = 314.1592653589793, vn = 345.0;
	Network net;
	Bus* b1 = new Bus("ACBUS01", "AC1", 3);
	Bus* b2 = new Bus("ACBUS02", "AC1", 3);
	Bus* b3 = new Bus("ACBUS03", "AC1", 3);
	Load* load = new Load("LOAD01", "AC1", 3, std::vector<double>{ 1190.25, 0.01, 0.0 });
	net.connectElementToBus(load, 1, b2);
	Impedance* line = new Impedance("LINE12", "AC1", 3, std::complex<double>(1.25, 35.0));
	net.connectElementToBus(line, 1, b1);
	net.connectElementToBus(line, 2, b2);
	Impedance* line2 = new Impedance("LINE23", "AC1", 3, std::complex<double>(1.25, 35.0));
	net.connectElementToBus(line2, 1, b2);
	net.connectElementToBus(line2, 2, b3);
	// 19 Mvar capacitor and 4 MW resistor at bus 2, 40 Mvar reactor at bus 3
	Capacitor* cap = new Capacitor("SHC2", "AC1", 3, std::vector<double>{ 19.0 / (w * vn * vn) });
	net.connectElementToBus(cap, 1, b2);
	Resistor* res = new Resistor("SHR2", "AC1", 3, std::vector<double>{ vn * vn / 4.0 });
	net.connectElementToBus(res, 1, b2);
	Inductor* ind = new Inductor("SHL3", "AC1", 3, std::vector<double>{ vn * vn / (w * 40.0) });
	net.connectElementToBus(ind, 1, b3);
	AC_source* grid = new AC_source("GRID1", "AC1", 3, 345e3 * std::sqrt(2.0 / 3.0), 0.025);
	net.connectElementToBus(grid, 1, b1);
	std::map<std::string, double> info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
		{"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1.0} };
	grid->setOPFInfo(info);

	std::map<std::string, double> gp;
	gp["omega"] = w;
	gp["baseMVA"] = 100;
	gp["ACbaseKV"] = vn;
	gp["DCbaseKV"] = 500.0;
	gp["ACZbase"] = vn * vn / 100.0;
	gp["DCZbase"] = 500.0 * 500.0 / 100.0;
	gp["Z_base"] = gp["ACZbase"];

	PowerFlow pf;
	EXPECT_NO_THROW(pf.make_AC_OPF(&net, gp, false, false, false));
	const auto& buses = pf.getNetData().at("busAC");
	ASSERT_EQ(buses.size(), 3u);
	double gs = 0.0, bcap = 0.0, bind = 0.0;
	for (const auto& [key, row] : buses) {
		gs += row.at("Gs");
		if (row.at("Bs") > 0.0) bcap += row.at("Bs");
		else bind += row.at("Bs");
	}
	EXPECT_NEAR(gs, 4.0, 1e-9);
	EXPECT_NEAR(bcap, 19.0, 1e-9);
	EXPECT_NEAR(bind, -40.0, 1e-9);

	for (const char* key : { "Gs", "Bs" }) {
		Bus bus("ACBUS09", "AC1", 3);
		EXPECT_THROW(bus.setOPFInfo({ {"Vmax", 1.06}, {key, 10.0} }), std::invalid_argument) << key;
	}
	Bus bus("ACBUS09", "AC1", 3);
	EXPECT_NO_THROW(bus.setOPFInfo({ {"Vmax", 1.06}, {"Vmin", 0.94} }));
}

// The rating and the operating point of a machine are data of the element, not OPF data: mBase, Pg and Qg are
// refused. Without machine data the rating is 1.1 x the largest OPF limit, and setDispatch gives the operating
// point of the studies run without an OPF.
TEST(OPFGeneratorData, RatingAndDispatchAreNotOpfData) {
	Generator gen("G1", "AC1", 3, 345.0e3, std::vector<double>{ 0.02, 0.3, 0.05 });
	for (const char* key : { "Pg", "Qg", "mBase" }) {
		std::map<std::string, double> info = { {"Pmax", 400.0}, {key, 100.0} };
		EXPECT_THROW(gen.setOPFInfo(info), std::invalid_argument) << key;
	}
	std::map<std::string, double> info = { {"Pmax", 400.0}, {"Pmin", 0.0}, {"Qmax", 300.0}, {"Qmin", -300.0} };
	EXPECT_NO_THROW(gen.setOPFInfo(info));
	gen.setDispatch(300e6, 50e6);
	EXPECT_NO_THROW(gen.solveEquilibrium());
}
