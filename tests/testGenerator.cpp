/**
 * @file testGenerator.cpp
 * @brief Synchronous generator (dq machine; exciters ST1A, SEXS, AC1A; governors TGOV1, HYGOV; PSS1A):
 *        data conversion, operating point,
 *        linearization and DQsym against the linearized machine + line.
 */
#include <gtest/gtest.h>

#include <array>

#include "core/Include_components.h"
#include "ui/cli.h"
#include "json/simulation_builder.h"

#include <Eigen/Eigenvalues>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "core/Json.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace fs = std::filesystem;

namespace {
fs::path repoRoot() {
	fs::path p = fs::current_path();
	for (int i = 0; i < 6 && !fs::exists(p / "src" / "examples" / "json"); ++i) p = p.parent_path();
	return p;
}

Generator makeMachine(double P_MW, double Q_MVAr, bool controls = true, bool twoQDampers = false) {
	SgMachineData m;
	m.S = 100e6; m.V_ll = 13.8e3; m.f = 50.0;
	if (twoQDampers) { m.Xq = 0.95; m.Xq_p = 0.5; m.Xq_pp = 0.3; m.Tq0_p = 0.8; m.Tq0_pp = 0.05; }
	SgExciterData ex; ex.type = controls ? "st1a" : "none";
	SgGovernorData gov; gov.type = controls ? "tgov1" : "none";
	SgOperatingPoint op; op.P = P_MW * 1e6; op.Q = Q_MVAr * 1e6; op.Vm = 13.8e3 * std::sqrt(2.0 / 3.0); op.theta = 0.3;
	return Generator("G1", "AC1", 13.8e3, m, ex, gov, op);
}
}

TEST(Generator, StandardDataRoundTrip) {
	for (bool two : { false, true }) {
		Generator g = makeMachine(80, 10, true, two);
		const auto& m = g.machine();
		// operational inductances: Ld(0) = Xd, Ld(inf) = Xd'', Lq(0) = Xq, Lq(inf) = Xq''
		EXPECT_NEAR(g.operationalLd({ 1e-13, 0 }).real(), m.Xd, 1e-6);
		EXPECT_NEAR(std::abs(g.operationalLd({ 0, 1e9 })), m.Xd_pp, 1e-6);
		EXPECT_NEAR(g.operationalLq({ 1e-13, 0 }).real(), m.Xq, 1e-6);
		EXPECT_NEAR(std::abs(g.operationalLq({ 0, 1e9 })), m.Xq_pp, 1e-6);
		EXPECT_EQ(g.circuit().q_dampers, two ? 2 : 1);
		// transient reactance: Xl + Lad || Lfd = Xd' (classical definition)
		const auto& c = g.circuit();
		EXPECT_NEAR(c.Ll + c.Lad * c.Lfd / (c.Lad + c.Lfd), m.Xd_p, 1e-12);
		EXPECT_NEAR(m.Td0_p, (c.Lad + c.Lfd) / (2.0 * M_PI * m.f * c.Rfd), 1e-12);
	}
}

TEST(Generator, EquilibriumDeliversSetpoint) {
	Generator g = makeMachine(80, 10);
	g.solveEquilibrium();
	Eigen::Vector2d port;
	const Eigen::VectorXd f = g.evaluate(g.getEquilibriumState(), g.operatingInput(), &port);
	EXPECT_LT(f.lpNorm<Eigen::Infinity>(), 1e-9);
	const std::complex<double> v(g.operatingInput()(0), g.operatingInput()(1));
	const std::complex<double> i(port(0), port(1));
	const std::complex<double> S = 1.5 * v * std::conj(i);
	EXPECT_NEAR(S.real(), 80e6, 1.0);
	EXPECT_NEAR(S.imag(), 10e6, 1.0);
	EXPECT_NEAR(g.mechanicalPower(), 0.8 + 0.002 * std::norm(i / g.baseCurrent()), 1e-9);   // P + Ra I^2
}

TEST(Generator, OpenCircuitNeedsUnitFieldVoltage) {
	Generator g = makeMachine(0, 0, false);
	g.solveEquilibrium();
	EXPECT_NEAR(g.fieldVoltage(), 1.0, 1e-12);
}

TEST(Generator, LinearizationIsStableWithElectromechanicalMode) {
	Generator g = makeMachine(80, 10);
	g.solveEquilibrium();
	g.computeABCD();
	const Eigen::VectorXcd ev = Eigen::EigenSolver<Eigen::MatrixXd>(g.getA()).eigenvalues();
	int em = 0;
	for (int k = 0; k < ev.size(); ++k) {
		EXPECT_LT(ev(k).real(), 0.0);
		const double fHz = std::abs(ev(k).imag()) / (2.0 * M_PI);
		if (fHz > 0.5 && fHz < 3.0) ++em;
	}
	EXPECT_EQ(em, 2);   // one electromechanical pair (rotor angle against the stiff terminal)
	// Y(s) at high frequency: the subtransient reactance (dq, |Y| ~ 1/(w X''))
	const auto Y = g.compute_y_parameters(1000.0);
	EXPECT_TRUE(std::isfinite(std::abs(Y[0][0])) && std::isfinite(std::abs(Y[1][1])));
}

TEST(Generator, DqsymSmibOscillationMatchesLinearizedModel) {
	// Nonlinear DQsym run (machine + 0.2 pu line + infinite bus) against the eigenvalues of the
	// linearized machine closed with the same line: the electromechanical frequency must agree.
	nlohmann::json config;
	std::ifstream(repoRoot() / "src" / "examples" / "json" / "dqsym_sg_smib.json") >> config;
	const fs::path dir = fs::temp_directory_path() / "harmony_sg_smib";
	fs::remove_all(dir);
	fs::create_directories(dir);
	config["simulation"]["output_directory"] = (dir / "files").string();
	config["computations"][0]["plot"] = false;
	config["computations"][0]["t_end"] = 4.0;
	std::ofstream(dir / "case.json") << config.dump(1);
	ASSERT_EQ(runJsonSimulation(dir / "case.json", false, false), 0);

	std::ifstream in(dir / "files" / "G1_injection.csv");
	std::string line;
	std::getline(in, line);
	std::vector<double> t, P;
	while (std::getline(in, line)) {
		std::array<double, 7> v{};
		char c = 0;
		std::istringstream ss(line);
		for (size_t k = 0; k < v.size(); ++k) { ss >> v.at(k); if (k + 1 < v.size()) ss >> c; }
		t.push_back(v[0]); P.push_back(v[5]);
	}
	ASSERT_GT(t.size(), 1000u);
	EXPECT_NEAR(P.back(), 80e6, 2e6);   // the governor holds the 80 MW set-point
	std::vector<double> zeros;
	const double Pf = 80e6;
	for (size_t k = 1; k < t.size(); ++k)
		if (t[k] > 0.3 && (P[k - 1] - Pf) * (P[k] - Pf) < 0.0) zeros.push_back(t[k]);
	ASSERT_GE(zeros.size(), 5u);
	const double fSim = 1.0 / (2.0 * (zeros[4] - zeros[0]) / 4.0);

	// linearized machine at the same starting point, closed with v = Vinf + Z i + L di/dt
	Generator g = makeMachine(80, 10);
	g.update_operating_point(13.8e3 * std::sqrt(2.0 / 3.0), 0.0, 80e6, 10e6, 0, 0);
	g.solveEquilibrium();
	g.computeABCD();
	const double Zb = 13.8e3 * 13.8e3 / 100e6, w = 2.0 * M_PI * 50.0;
	const double R = 0.01 * Zb, X = 0.2 * Zb, L = X / w;
	Eigen::Matrix2d Z; Z << R, -X, X, R;
	const Eigen::MatrixXd& A = g.getA(); const Eigen::MatrixXd& B = g.getB(); const Eigen::MatrixXd& C = g.getC();
	const Eigen::Matrix2d K = (Eigen::Matrix2d::Identity() - L * C * B).inverse();
	const Eigen::MatrixXd Acl = A + B * K * (Z * C + L * C * A);
	const Eigen::VectorXcd ev = Eigen::EigenSolver<Eigen::MatrixXd>(Acl).eigenvalues();
	double fLin = 0.0;
	for (int k = 0; k < ev.size(); ++k) {
		const double fHz = ev(k).imag() / (2.0 * M_PI);
		if (fHz > 0.5 && fHz < 3.0) fLin = fHz;
		EXPECT_LT(ev(k).real(), 0.0);
	}
	EXPECT_NEAR(fSim, fLin, 0.05 * fLin);
}

// ---- Controls in one class (Sg_controls): sexs, ac1a, hygov, pss1a --------------------------------
namespace {
Generator makeControlled(const std::string& exciter, const std::string& governor, const std::string& pss,
                         double P_MW = 80.0, double Q_MVAr = 10.0) {
	SgMachineData m;
	m.S = 100e6; m.V_ll = 13.8e3; m.f = 50.0;
	SgExciterData ex; ex.type = exciter;
	if (exciter == "ac1a") { ex.TR = 0.0; ex.TB = 0.0; ex.TC = 0.0; ex.KA = 400.0; }
	if (exciter == "sexs") { ex.TC = 1.0; ex.TB = 10.0; ex.KA = 100.0; ex.TE = 0.1; }
	SgGovernorData gov; gov.type = governor;
	SgPssData ps; ps.type = pss;
	if (pss == "pss2b") { ps.Tw1 = 10.0; ps.Tw2 = 0.0; ps.Tw3 = 10.0; ps.T7 = 10.0; ps.Ks2 = ps.T7 / (2.0 * m.H); }
	SgOperatingPoint op; op.P = P_MW * 1e6; op.Q = Q_MVAr * 1e6; op.Vm = 13.8e3 * std::sqrt(2.0 / 3.0); op.theta = 0.1;
	return Generator("G1", "AC1", 13.8e3, m, ex, gov, op, ps);
}

/// Electromechanical mode (0.5..3 Hz) of the machine on an infinite bus through R + jX (pu): damping ratio.
double smibDamping(Generator& g, double Xpu) {
	const double Zb = 13.8e3 * 13.8e3 / 100e6, w = 2.0 * M_PI * 50.0;
	const double R = 0.01 * Zb, X = Xpu * Zb, L = X / w;
	Eigen::Matrix2d Z; Z << R, -X, X, R;
	const Eigen::MatrixXd& A = g.getA(); const Eigen::MatrixXd& B = g.getB(); const Eigen::MatrixXd& C = g.getC();
	const Eigen::Matrix2d K = (Eigen::Matrix2d::Identity() - L * C * B).inverse();
	const Eigen::MatrixXd Acl = A + B * K * (Z * C + L * C * A);
	const Eigen::VectorXcd ev = Eigen::EigenSolver<Eigen::MatrixXd>(Acl).eigenvalues();
	double zeta = std::nan("");
	for (int k = 0; k < ev.size(); ++k) {
		const double fHz = ev(k).imag() / (2.0 * M_PI);
		if (fHz > 0.5 && fHz < 3.0) {   // the least damped mode in the band (control modes can fall in it too)
			const double z = -ev(k).real() / std::abs(ev(k));
			if (!(zeta <= z)) zeta = z;
		}
	}
	return zeta;
}
}

TEST(Generator, ControlTypesHoldTheOperatingPoint) {
	for (const char* ex : { "none", "st1a", "sexs", "ac1a" })
		for (const char* gov : { "none", "tgov1", "hygov" })
			for (const char* pss : { "none", "pss1a", "pss2b" }) {
				if (std::string(ex) == "none" && std::string(pss) != "none") continue;
				SCOPED_TRACE(std::string(ex) + "/" + gov + "/" + pss);
				Generator g = makeControlled(ex, gov, pss);
				ASSERT_NO_THROW(g.solveEquilibrium());   // throws when the ODE residual is not zero
				g.computeABCD();
				Eigen::Vector2d port;
				const Eigen::VectorXd F = g.evaluate(g.getEquilibriumState(), g.operatingInput(), &port);
				EXPECT_LT(F.lpNorm<Eigen::Infinity>(), 1e-7);
				const Eigen::VectorXcd ev = Eigen::EigenSolver<Eigen::MatrixXd>(g.getA()).eigenvalues();
				for (int k = 0; k < ev.size(); ++k) EXPECT_LT(ev(k).real(), 1e-9) << "eigenvalue " << ev(k);
				const auto labels = g.stateLabels();
				for (const auto& l : labels) EXPECT_FALSE(l.empty());
			}
}

TEST(Generator, Ac1aRectifierRegulationAndSaturation) {
	EXPECT_DOUBLE_EQ(SgControls::fex(0.0), 1.0);
	EXPECT_NEAR(SgControls::fex(0.4), 1.0 - 0.577 * 0.4, 1e-12);
	EXPECT_NEAR(SgControls::fex(0.6), std::sqrt(0.75 - 0.36), 1e-12);
	EXPECT_NEAR(SgControls::fex(0.9), 1.732 * 0.1, 1e-12);
	EXPECT_DOUBLE_EQ(SgControls::fex(1.2), 0.0);
	SgExciterData ex; ex.type = "ac1a";
	const SgControls c(ex, SgGovernorData{}, SgPssData{});
	EXPECT_NEAR(c.saturation(ex.E1), ex.SE1, 1e-12);
	EXPECT_NEAR(c.saturation(ex.E2), ex.SE2, 1e-12);
	// Efd = VE FEX(KC IFD / VE) at the equilibrium: the field voltage the machine needs
	Generator g = makeControlled("ac1a", "none", "none");
	g.solveEquilibrium();
	EXPECT_GT(g.fieldVoltage(), 1.0);
}

TEST(Generator, Pss1aDampsTheElectromechanicalMode) {
	// high-gain static exciter on a weak line: the classic case for a PSS
	Generator a = makeControlled("st1a", "tgov1", "none");
	a.solveEquilibrium(); a.computeABCD();
	Generator b = makeControlled("st1a", "tgov1", "pss1a");
	b.solveEquilibrium(); b.computeABCD();
	const double z0 = smibDamping(a, 0.4), z1 = smibDamping(b, 0.4);
	ASSERT_TRUE(std::isfinite(z0) && std::isfinite(z1));
	EXPECT_GT(z1, z0 + 0.03) << "without PSS " << z0 << ", with PSS " << z1;
}

TEST(Generator, Pss2bDampsLikeTheSpeedPss) {
	// Integral of accelerating power: with Ks2 = T7/(2H) the signal behind Ks1 is the speed deviation built from
	// the speed and the electrical power, so at the electromechanical mode the PSS2B acts as the PSS1A with the same
	// gain, washout and lead-lags (the ramp-tracking filter and the governor make the small difference).
	Generator a = makeControlled("st1a", "tgov1", "none");
	a.solveEquilibrium(); a.computeABCD();
	Generator b = makeControlled("st1a", "tgov1", "pss1a");
	b.solveEquilibrium(); b.computeABCD();
	Generator c = makeControlled("st1a", "tgov1", "pss2b");
	c.solveEquilibrium(); c.computeABCD();
	const double z0 = smibDamping(a, 0.4), z1 = smibDamping(b, 0.4), z2 = smibDamping(c, 0.4);
	ASSERT_TRUE(std::isfinite(z0) && std::isfinite(z1) && std::isfinite(z2));
	EXPECT_GT(z2, z0 + 0.03) << "without PSS " << z0 << ", PSS2B " << z2;
	EXPECT_NEAR(z2, z1, 0.25 * z1) << "PSS1A " << z1 << ", PSS2B " << z2;
	// 1 + Tw2 + T6 speed states, 2 + Tw4 power states, M N ramp states, three lead-lags at most
	EXPECT_EQ(c.getA().rows(), a.getA().rows() + 1 + 2 + 5 + 2);
	SgPssData bad; bad.type = "pss2b"; bad.T7 = 0.0;
	SgExciterData ex; ex.type = "st1a";
	EXPECT_THROW(SgControls(ex, SgGovernorData{}, bad).validate("g"), std::invalid_argument);
}

TEST(Generator, HydroGovernorHasTheNonMinimumPhaseTurbine) {
	// HYGOV: a gate step first lowers the power (water inertia), Pm = At h (q - qNL)
	Generator g = makeControlled("none", "hygov", "none");
	g.solveEquilibrium();
	Eigen::VectorXd x = g.getEquilibriumState();
	const auto labels = g.stateLabels();
	int gate = -1;
	for (size_t i = 0; i < labels.size(); ++i) if (labels[i] == "gov_gate") gate = static_cast<int>(i);
	ASSERT_GE(gate, 0);
	const Eigen::VectorXd u = g.operatingInput();
	const Eigen::VectorXd F0 = g.evaluate(x, u, nullptr);
	x(gate) += 0.01;
	const Eigen::VectorXd F1 = g.evaluate(x, u, nullptr);
	int w = -1;
	for (size_t i = 0; i < labels.size(); ++i) if (labels[i] == "omega_r") w = static_cast<int>(i);
	EXPECT_LT(F1(w), F0(w));   // more gate, h drops at once: less torque before the water accelerates
}

TEST(Generator, CriticalModeOfTheCutMatchesTheSmibEigenvalue) {
	// The damping estimate of the stability study (zero of det(I+H) continued from the jw axis) against
	// the eigenvalue of the linearized machine closed with the same line: sg_pss_tuning at Ks = 10.
	nlohmann::json config;
	std::ifstream(repoRoot() / "src" / "examples" / "json" / "sg_pss_tuning.json") >> config;
	const fs::path dir = fs::temp_directory_path() / "harmony_sg_pss";
	fs::remove_all(dir);
	config["simulation"]["output_directory"] = (dir / "files").string();
	config["computations"] = nlohmann::json::array({ config["computations"][0] });
	config["computations"][0]["plot"] = false;
	Network net;
	SimulationBuilder builder;
	builder.buildFromJSON(config, net);
	ASSERT_EQ(builder.runComputationsWithStatus(config, net, false), 0);
	Generator* g = dynamic_cast<Generator*>(net.getElements().at("G1"));
	ASSERT_NE(g, nullptr);
	// closed loop with v = Vs + R i + L di/dt (line of the case, SI)
	const double R = 0.019044, L = 0.006061, w = 2.0 * M_PI * 50.0, X = w * L;
	Eigen::Matrix2d Z; Z << R, -X, X, R;
	const Eigen::MatrixXd& A = g->getA(); const Eigen::MatrixXd& B = g->getB(); const Eigen::MatrixXd& C = g->getC();
	const Eigen::Matrix2d K = (Eigen::Matrix2d::Identity() - L * C * B).inverse();
	const Eigen::MatrixXd Acl = A + B * K * (Z * C + L * C * A);
	const Eigen::VectorXcd ev = Eigen::EigenSolver<Eigen::MatrixXd>(Acl).eigenvalues();
	std::complex<double> em(0.0, 0.0);
	for (int k = 0; k < ev.size(); ++k) {
		const double fHz = ev(k).imag() / (2.0 * M_PI);
		if (fHz > 0.3 && fHz < 2.0) em = ev(k);
	}
	ASSERT_GT(em.imag(), 0.0);
	nlohmann::json margins;
	std::ifstream(dir / "files" / "G1_AC_margins.json") >> margins;
	ASSERT_TRUE(margins["critical_mode_damping_ratio"].is_number());
	EXPECT_NEAR(margins["critical_mode_frequency_hz"].get<double>(), em.imag() / (2.0 * M_PI), 0.01 * em.imag() / (2.0 * M_PI));
	EXPECT_NEAR(margins["critical_mode_damping_ratio"].get<double>(), -em.real() / std::abs(em), 0.005);
}

TEST(Generator, PowerSetpointEventMovesThePowerByTheStepForEveryGovernor) {
	// A "P" event of dP must lead to the equilibrium at P + dP. The governor reference is a torque ("none"), a
	// power ("tgov1") or the speed reference R * gate ("hygov", Pm = At (gate - qNL)): the reference of the machine
	// solved at P + dP is the target (the stator loss changes the mechanical power by 0.3 % more than dP).
	for (const char* gov : { "none", "tgov1", "hygov" }) {
		SCOPED_TRACE(gov);
		Generator a = makeControlled("st1a", gov, "none", 80.0);
		a.solveEquilibrium();
		Generator b = makeControlled("st1a", gov, "none", 81.0);
		b.solveEquilibrium();
		const double before = a.operatingInput()(3);
		ASSERT_TRUE(a.dqSetReference("P", 81e6));
		const double step = a.operatingInput()(3) - before;
		const double target = b.operatingInput()(3) - before;
		EXPECT_NEAR(step, target, 0.01 * std::abs(target));
		const SgGovernorData& d = a.governor();
		EXPECT_NEAR(step, std::string(gov) == "hygov" ? d.R * 0.01 / d.At : 0.01, 1e-12);
	}
}

TEST(Generator, OpfVoltageSetpointIsReferredToTheBusOfTheUnitTransformer) {
	Generator g = makeMachine(80, 10);
	std::map<std::string, double> row, global{ { "ACbaseKV", 345.0 } };
	g.setGridVoltage(345e3);   // 13.8 kV machine on a 345 kV bus
	g.computePowerFlow(row, global);
	EXPECT_NEAR(row["Vg"], 1.0, 1e-12);
	Generator h = makeMachine(80, 10);   // no transformer: the terminal is the bus
	std::map<std::string, double> row2, global2{ { "ACbaseKV", 13.8 } };
	h.computePowerFlow(row2, global2);
	EXPECT_NEAR(row2["Vg"], 1.0, 1e-12);
}

TEST(Generator, IgnoredLeadTimeConstantsAreReported) {
	SgExciterData ex; ex.type = "st1a"; ex.TB = 0.0; ex.TC = 1.0;
	SgGovernorData gov; gov.type = "tgov1"; gov.T3 = 0.0; gov.T2 = 3.0;
	testing::internal::CaptureStderr();
	SgControls(ex, gov, SgPssData{}).validate("g");
	const std::string err = testing::internal::GetCapturedStderr();
	EXPECT_NE(err.find("TC"), std::string::npos) << err;
	EXPECT_NE(err.find("T2"), std::string::npos) << err;
	ex.TC = 0.0; gov.T2 = 0.0;   // nothing ignored: no message
	testing::internal::CaptureStderr();
	SgControls(ex, gov, SgPssData{}).validate("g");
	EXPECT_TRUE(testing::internal::GetCapturedStderr().empty());
}

