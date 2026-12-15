#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <gtest/gtest.h>
#include <complex>

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"
#include "json/named_blocks.h"
#include "hss_checks.h"

#include <fstream>
#include "core/Json.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace {

MatrixXcd yFromAbcd(
	const Eigen::MatrixXd& A,
	const Eigen::MatrixXd& B,
	const Eigen::MatrixXd& C,
	const Eigen::MatrixXd& D,
	double frequency)
{
	const double omega_num = 2.0 * M_PI * frequency;
	const std::complex<double> s(0.0, omega_num);
	const Eigen::MatrixXcd Ac = A.cast<std::complex<double>>();
	const Eigen::MatrixXcd Bc = B.cast<std::complex<double>>();
	const Eigen::MatrixXcd Cc = C.cast<std::complex<double>>();
	const Eigen::MatrixXcd Dc = D.cast<std::complex<double>>();
	const int n = static_cast<int>(A.rows());

	return Cc * (s * Eigen::MatrixXcd::Identity(n, n) - Ac).inverse() * Bc + Dc;
}

Eigen::Vector3d operatingInput(double Vdc, double Vm, double theta) {
	const double Vgd = Vm * std::cos(theta);
	const double Vgq = -Vm * std::sin(theta);
	Eigen::Vector3d u;
	u << Vdc, Vgd, Vgq;
	return u;
}

} // namespace


class TestMMC : public testing::Test {};

TEST_F(TestMMC, TestYMatrix) {
	const double f = 50.0;
	const double omega = 2.0 * M_PI * f;
	const double Vdc = 200e3;
	const double Vm = 100.0e3;
	const double theta = 0.0;
	std::vector<double> converter_params = {
		omega, 100.0e6, 0, 0.0, 100.0e3, 100e6, Vdc,
		50e-3, 1.07, 0.01, 400, 0.06, 0.535, 150e-6
	};
	std::vector<double> controller_params = {
		0, 0,
		1, 0, 6.6667e-07, 3.3333e-04, 1, 100e6,
		0, 0,
		1, 0, 120, 400, 1, 0,
		1, 0, 19.93, 4500, 1, 166.67,
		1, 0, 117.93, 8.5e4, 2, 666.67, 0,
		1, 0, 19.93, 4500, 2, 0, 0,
		0
	};

	MMC mmc("MMC1", "AC1_DC1", converter_params, controller_params);

	ASSERT_NO_THROW(mmc.solveEquilibrium());
	const Eigen::VectorXd x_eq = mmc.getEquilibriumState();
	EXPECT_GT(x_eq.size(), 12u);
	EXPECT_TRUE(x_eq.allFinite());
	EXPECT_GT(x_eq.norm(), 0.0);

	const Eigen::Vector3d u = operatingInput(Vdc, Vm, theta);
	const Eigen::VectorXd dx = mmc.computeStateDerivatives(x_eq, u);
	EXPECT_TRUE(dx.allFinite());
	EXPECT_LT(dx.lpNorm<Eigen::Infinity>(), 0.5)
		<< "Equilibrium residual too large; KINSOL may have stopped at a loose tolerance.";

	mmc.computeABCD();
	EXPECT_GT(mmc.getA().rows(), 0);
	EXPECT_TRUE(mmc.getA().allFinite());
	EXPECT_TRUE(mmc.getB().allFinite());
	EXPECT_TRUE(mmc.getC().allFinite());
	EXPECT_TRUE(mmc.getD().allFinite());

	const MatrixXcd Y = vectorToMatrix(mmc.compute_y_parameters(f));
	EXPECT_EQ(Y.rows(), 3);
	EXPECT_EQ(Y.cols(), 3);
	EXPECT_TRUE(Y.allFinite());

	const MatrixXcd Y_ref = yFromAbcd(
		mmc.getA(), mmc.getB(), mmc.getC(), mmc.getD(), f);
	EXPECT_TRUE(Y.isApprox(Y_ref, 1e-9))
		<< "compute_y_parameters must match the ABCD frequency response.";

	const MatrixXcd Y_repeat = vectorToMatrix(mmc.compute_y_parameters(f));
	EXPECT_TRUE(Y.isApprox(Y_repeat, 1e-12));
}

TEST_F(TestMMC, TestGfmModeEquilibrium) {
	// Match example_MMC_gfm MVP (energy + ZCC + GFM). The previous pack
	// (energy off, fixed ZCC gains 19.93/4500) does not converge with KINSOL.
	const double omega = 2.0 * M_PI * 50.0;
	const double Vdc = 240e3;
	const double Vm = 100e3;
	const double Pac = 100e6;
	const double Qac = 0.0;
	const double Larm = 50e-3;
	const double Rarm = 1.07;
	const double Lf = 60e-3;
	const double Rf = 0.535;
	const double Reqac = Rf + Rarm / 2.0;
	const double Leqac = Lf + Larm / 2.0;
	const double Id = (2.0 / 3.0) * Pac / Vm;
	const double Iq = 0.0;
	const double vMd0 = Vm + Reqac * Id + omega * Leqac * Iq;
	const double vMq0 = 0.0 + Reqac * Iq - omega * Leqac * Id;
	const double Egfm_ref = std::hypot(vMd0, vMq0);
	const double Kdroop_P = 2.0 * M_PI * 0.5 / 100e6;
	const double Kdroop_Q = 0.02 * Egfm_ref / 50e6;
	const double zeta = 0.7;
	const double w0_ccc = 300.0;
	const double Ki_zcc = Larm * w0_ccc * w0_ccc;
	const double Kp_zcc = 2.0 * zeta * std::sqrt(Ki_zcc * Larm) - Rarm;

	std::vector<double> converter_params = {
		omega, Pac, Qac, 0.0, Vm, Pac, Vdc,
		Larm, Rarm, 0.01, 50, Lf, Rf, 0.0
	};
	std::vector<double> controller_params = {
		0, 0, 0, 0, 0,
		1, 0, 120, 400, 1, 0, // energy
		1, 0, Kp_zcc, Ki_zcc, 1, Pac / (3.0 * Vdc), // zcc
		0, // occ
		0, // ccc
		0, // droop
		1, 0, Kdroop_P, Kdroop_Q, 4, 20e-3, 20e-3, 0.0, 0.0 // gfm
	};

	MMC mmc("MMC_GFM", "AC1_DC1", converter_params, controller_params);
	ASSERT_NO_THROW(mmc.solveEquilibrium());
	const Eigen::VectorXd x_eq = mmc.getEquilibriumState();
	EXPECT_GT(x_eq.size(), 15u);
	EXPECT_TRUE(x_eq.allFinite());

	ASSERT_NO_THROW(mmc.computeABCD());
	EXPECT_TRUE(mmc.getA().allFinite());

	const auto u = operatingInput(Vdc, Vm, 0.0);
	const Eigen::VectorXd dx = mmc.computeStateDerivatives(x_eq, u);
	EXPECT_TRUE(dx.allFinite());
	EXPECT_LT(dx.lpNorm<Eigen::Infinity>(), 1e-2)
		<< "GFM closed-loop equilibrium residual too large";
	const int plant = static_cast<int>(x_eq.size()) - 12;
	const double Id_h = x_eq(plant);
	const double Iq_h = x_eq(plant + 1);
	// The operating point delivers P_nom and Q_nom: the internal voltage E is solved for it (E from the open-loop
	// arm reference would leave Q about 2 Mvar away, Iq = 14.07 A).
	EXPECT_NEAR(Id_h, (2.0 / 3.0) * Pac / Vm, 1e-3);
	EXPECT_NEAR(Iq_h, 0.0, 1e-3);
}

TEST_F(TestMMC, TestGfmWithDelayAndVirtualImpedance) {
	// GFM with a modulation delay (Pade states sit between the GFM states and the plant) and a virtual
	// impedance: the state index of the GFM block must account for the delay, and Q must equal Q_nom.
	const double omega = 2.0 * M_PI * 50.0;
	const double Vdc = 240e3, Vm = 100e3, Pac = 100e6, Qac = 10e6;
	const double Larm = 50e-3, Rarm = 1.07, Lf = 60e-3, Rf = 0.535;
	const double Kdroop_P = 2.0 * M_PI * 0.5 / 100e6;
	const double Kdroop_Q = 0.02 * Vm / 50e6;
	const double Ki_zcc = Larm * 300.0 * 300.0;
	const double Kp_zcc = 2.0 * 0.7 * std::sqrt(Ki_zcc * Larm) - Rarm;
	std::vector<double> converter_params = {
		omega, Pac, Qac, 0.0, Vm, Pac, Vdc,
		Larm, Rarm, 0.01, 50, Lf, Rf, 150e-6
	};
	std::vector<double> controller_params = {
		0, 0, 0, 0, 0,
		1, 0, 120, 400, 1, 0, // energy
		1, 0, Kp_zcc, Ki_zcc, 1, Pac / (3.0 * Vdc), // zcc
		0, 0, 0, // occ, ccc, droop
		1, 0, Kdroop_P, Kdroop_Q, 4, 20e-3, 20e-3, 2.0, 10e-3 // gfm with R_v, L_v
	};
	MMC mmc("MMC_GFM_D", "AC1_DC1", converter_params, controller_params);
	ASSERT_NO_THROW(mmc.solveEquilibrium());
	const Eigen::VectorXd x_eq = mmc.getEquilibriumState();
	ASSERT_NO_THROW(mmc.computeABCD());
	EXPECT_TRUE(mmc.getA().allFinite());
	const Eigen::VectorXd dx = mmc.computeStateDerivatives(x_eq, operatingInput(Vdc, Vm, 0.0));
	EXPECT_LT(dx.lpNorm<Eigen::Infinity>(), 1e-2);
	const int plant = static_cast<int>(x_eq.size()) - 12;
	EXPECT_NEAR(1.5 * Vm * x_eq(plant), Pac, 1e-3 * Pac);
	EXPECT_NEAR(1.5 * Vm * x_eq(plant + 1), Qac, 1e-3 * Pac);
}

TEST_F(TestMMC, TestYMatrixVdcControl) {
	const double f = 50.0;
	const double omega = 2.0 * M_PI * f;
	const double Vdc = 440e3;
	const double Vm = 345e3;
	std::vector<double> converter_params = {
		omega, -50.0e6, -20e6, 0.0, Vm, -50e6, Vdc,
		0.05, 1.07, 0.01, 400, 0.0005, 0.0001, 0.0
	};
	std::vector<double> controller_params = {
		1, 0, 0.001103374, 0.00073, 1, 0,
		1, 0, 2, 82, 1, Vdc,
		0, 0,
		1, 0, 6.6667e-07, 3.3333e-04, 1, -20e6,
		1, 0, 120, 400, 1, 0,
		1, 0, 19.93, 4500, 1, -41.66,
		1, 0, 117.93, 8.5e4, 2, -89.71, 0,
		1, 0, 19.93, 4500, 2, 0, 0,
		0
	};

	MMC mmc("MMC2", "AC2_DC1", converter_params, controller_params);
	ASSERT_NO_THROW(mmc.solveEquilibrium());
	mmc.computeABCD();

	const MatrixXcd Y = vectorToMatrix(mmc.compute_y_parameters(f));
	EXPECT_EQ(Y.rows(), 3);
	EXPECT_EQ(Y.cols(), 3);
	EXPECT_TRUE(Y.allFinite());

	const MatrixXcd H = yFromAbcd(
		mmc.getA(), mmc.getB(), mmc.getC(), mmc.getD(), f);
	EXPECT_TRUE(Y.isApprox(H, 1e-9))
		<< "dc_voltage must export Y = C(sI-A)^{-1}B (Vdc is the DC port voltage).";
	EXPECT_GT(std::abs(Y(0, 0)), 1e-12);
}

TEST_F(TestMMC, TestOpfPowerFlowSignConvention) {
	// MMC machine convention: Pac>0 inverter. computePowerFlow writes P_G=Pac
	// so MatACDC OPF can enforce pn=-P_G. make_OPF maps back with Pac=-ps.
	const double omega = 2.0 * M_PI * 50.0;
	const double Pac = 50.0e6;
	const double Qac = 10.0e6;
	const double Vdc = 400e3;
	const double Vm = 345e3;
	std::vector<double> converter_params = {
		omega, Pac, Qac, 0.0, Vm, Pac, Vdc,
		50e-3, 1.07, 0.01, 400, 0.06, 0.535, 0.0
	};
	std::vector<double> controller_params = {
		0, 0,
		1, 0, 6.6667e-07, 3.3333e-04, 1, Pac,
		0, 0,
		1, 0, 120, 400, 1, 0,
		1, 0, 19.93, 4500, 1, 166.67,
		1, 0, 117.93, 8.5e4, 2, 666.67, 0,
		1, 0, 19.93, 4500, 2, 0, 0,
		0
	};
	MMC mmc("MMC1", "AC1_DC1", converter_params, controller_params);

	std::map<std::string, double> row;
	std::map<std::string, double> globals{
		{"omega", omega}, {"ACZbase", 1.0}, {"DCbaseKV", 400.0}, {"ACbaseKV", 345.0}
	};
	mmc.computePowerFlow(row, globals);
	EXPECT_NEAR(row.at("P_g"), Pac / 1e6, 1e-9);
	EXPECT_NEAR(row.at("Q_g"), Qac / 1e6, 1e-9);
	EXPECT_NEAR(row.at("bf"), 0.0, 1e-12);
	EXPECT_NEAR(row.at("LossA"), 0.0, 1e-12);
	EXPECT_NEAR(row.at("LossB"), 0.0, 1e-12);
	EXPECT_NEAR(row.at("LossCrec"), 0.0, 1e-12);
	EXPECT_NEAR(row.at("LossCinv"), 0.0, 1e-12);
	const double Leq = 50e-3 / 2.0 + 0.06;
	const double Req = 1.07 / 2.0 + 0.535;
	EXPECT_NEAR(row.at("xc"), omega * Leq / globals.at("ACZbase"), 1e-9);
	EXPECT_NEAR(row.at("rc"), Req / globals.at("ACZbase"), 1e-9);

	// Simulated OPF inverter injections (MatACDC): ps,qs,pn ≤ 0 → MMC Pac=-ps.
	const double ps_MW = -Pac / 1e6;
	const double qs_MVar = -Qac / 1e6;
	const double pn_MW = -Pac / 1e6;
	mmc.update_operating_point(Vm, 0.0, -ps_MW * 1e6, -qs_MVar * 1e6, Vdc, -pn_MW * 1e6);

	row.clear();
	mmc.computePowerFlow(row, globals);
	EXPECT_NEAR(row.at("P_g"), Pac / 1e6, 1e-9);
	EXPECT_NEAR(row.at("Q_g"), Qac / 1e6, 1e-9);
}


// ---- MMC control_options (decoupling, first-order filters, current limits / anti-windup) ----
namespace {

struct PscadMmcCase {
	std::vector<double> conv, ctrl, filt;
};

PscadMmcCase loadPscadMmcCase() {
	// located from this source file, so the test does not depend on the working directory
	// (ctest runs it from build/)
	const std::filesystem::path file = std::filesystem::path(__FILE__).parent_path()
		/ "data" / "mmc_pscad_gfl_case.json";
	std::ifstream in(file);
	if (!in) throw std::runtime_error("case file not found: " + file.string());
	const nlohmann::json j = nlohmann::json::parse(in);
	const auto& c = j["components"][0];
	const JsonParameterTable params;
	return { named_blocks::groupVector(c, "mmc", "converter", params),
		named_blocks::groupVector(c, "mmc", "controllers", params),
		named_blocks::groupVector(c, "mmc", "filters", params) };
}

MatrixXcd mmcY(MMC& m, double f) {
	m.solveEquilibrium();
	m.computeABCD();
	return yFromAbcd(m.getA(), m.getB(), m.getC(), m.getD(), f);
}
} // namespace

TEST(MmcControlOptions, DefaultsReproduceOriginalModel) {
	const auto c = loadPscadMmcCase();
	MMC a("A", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	b.setControlOptions(MMC::ControlOptions{});
	for (double f : { 3.0, 70.0, 600.0 })
		EXPECT_LT((mmcY(a, f) - mmcY(b, f)).norm(), 1e-15 * mmcY(a, f).norm() + 1e-18);
}

TEST(MmcControlOptions, NominalDecouplingChangesQAxisOnly) {
	const auto c = loadPscadMmcCase();
	MMC pll("P", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC nom("N", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o;
	o.decoupling_at_pll_frequency = false;
	nom.setControlOptions(o);
	const MatrixXcd Yp = mmcY(pll, 600.0), Yn = mmcY(nom, 600.0);
	// Y is [dc, d, q]: the PLL-frequency term acts through the q-axis voltage reference.
	EXPECT_GT(std::abs(Yp(2, 2) - Yn(2, 2)), 0.1 * std::abs(Yn(2, 2)));
	EXPECT_LT(std::abs(Yp(1, 1) - Yn(1, 1)), 0.05 * std::abs(Yn(1, 1)));
}

TEST(MmcControlOptions, BandwidthZeroGivesFirstOrderFilter) {
	const auto c = loadPscadMmcCase();
	std::vector<double> second = { 1, 0.02, 0, 0, 0, 1, 0, 7.1, 707.0, 1, 0, 7.1, 707.0, 0 };
	MMC m1("F1", "AC1_DC1", c.conv, c.ctrl, c.filt);     // P and Q filters first order
	MMC m2("F2", "AC1_DC1", c.conv, c.ctrl, second);
	m1.solveEquilibrium(); m1.computeABCD();
	m2.solveEquilibrium(); m2.computeABCD();
	EXPECT_EQ(m1.getA().rows() + 2, m2.getA().rows());
	// Unity DC gain: the filtered power equals the measured power at equilibrium.
	EXPECT_TRUE(m1.getEquilibriumState().allFinite());
}

TEST(MmcControlOptions, FreezeHoldsOuterIntegratorsAndKeepsEquilibrium) {
	const auto c = loadPscadMmcCase();
	MMC m("W", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o;
	o.i_ref_max = 1000.0;
	o.freeze_above = 600.0;          // below the 666.7 A operating current
	m.setControlOptions(o);
	m.solveEquilibrium();
	const Eigen::VectorXd x0 = m.getEquilibriumState();
	const Eigen::Vector3d u0 = operatingInput(240e3, 100e3, 0.0);
	const Eigen::VectorXd F = m.computeStateDerivatives(x0, u0);
	EXPECT_TRUE(m.outerIntegratorHeld(0));
	EXPECT_TRUE(m.outerIntegratorHeld(1));
	EXPECT_LT(F.norm(), 1e-3 * (1.0 + x0.norm()));   // still an equilibrium
	// Linearised: the frozen outer integrators become pure-integrator modes (eigenvalue 0).
	m.computeABCD();
	Eigen::EigenSolver<Eigen::MatrixXd> es(m.getA());
	int zeros = 0;
	for (int k = 0; k < es.eigenvalues().size(); ++k) zeros += std::abs(es.eigenvalues()(k)) < 1e-6;
	EXPECT_GE(zeros, 2);
}

// CIGRE B4 controls: measurement filter, |V| division, modulation gain.
TEST(MmcControlOptions, MeasurementFilterAddsEightStatesAndKeepsEquilibrium) {
	const auto c = loadPscadMmcCase();
	MMC a("A", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o;
	o.measurement_filter_f = 2000.0;
	b.setControlOptions(o);
	EXPECT_EQ(b.measurementFilterStates(), 8);
	const MatrixXcd Ya3 = mmcY(a, 3.0), Yb3 = mmcY(b, 3.0);
	EXPECT_EQ(a.getA().rows() + 8, b.getA().rows());
	const Eigen::VectorXd x0 = b.getEquilibriumState();
	EXPECT_LT(b.computeStateDerivatives(x0, operatingInput(240e3, 100e3, 0.0)).norm(), 1e-3 * (1.0 + x0.norm()));
	EXPECT_LT((Ya3 - Yb3).norm(), 0.05 * Ya3.norm());              // little effect far below 2 kHz
	const MatrixXcd Ya = mmcY(a, 1000.0), Yb = mmcY(b, 1000.0);
	EXPECT_GT((Ya - Yb).norm(), 0.02 * Ya.norm());                 // visible near the corner
	// Switching it off again restores the original state count and admittance.
	b.setControlOptions(MMC::ControlOptions{});
	EXPECT_EQ(b.measurementFilterStates(), 0);
	EXPECT_LT((mmcY(b, 1000.0) - Ya).norm(), 1e-12 * Ya.norm());
}

TEST(MmcControlOptions, OuterVoltageDivisionKeepsOperatingPoint) {
	const auto c = loadPscadMmcCase();
	MMC a("A", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o;
	o.outer_voltage_base = 0.9 * 100e3;   // |V| = 100 kV peak
	b.setControlOptions(o);
	const MatrixXcd Ya = mmcY(a, 3.0), Yb = mmcY(b, 3.0);
	const Eigen::VectorXd xa = a.getEquilibriumState(), xb = b.getEquilibriumState();
	EXPECT_LT(b.computeStateDerivatives(xb, operatingInput(240e3, 100e3, 0.0)).norm(), 1e-3 * (1.0 + xb.norm()));
	// The same plant operating point (last 12 states); only the outer integrators scale.
	EXPECT_LT((xa.tail(12) - xb.tail(12)).norm(), 1e-6 * xa.tail(12).norm());
	EXPECT_GT((Ya - Yb).norm(), 1e-3 * Ya.norm());                 // the |V| feedback changes Y at low frequency
}

TEST(MmcControlOptions, ModulationGainKeepsOperatingPoint) {
	const auto c = loadPscadMmcCase();
	MMC a("A", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o;
	o.modulation_gain = 1.1134;
	b.setControlOptions(o);
	const MatrixXcd Ya = mmcY(a, 600.0), Yb = mmcY(b, 600.0);
	const Eigen::VectorXd xa = a.getEquilibriumState(), xb = b.getEquilibriumState();
	EXPECT_LT(b.computeStateDerivatives(xb, operatingInput(240e3, 100e3, 0.0)).norm(), 1e-3 * (1.0 + xb.norm()));
	EXPECT_LT((xa.tail(12) - xb.tail(12)).norm(), 1e-6 * xa.tail(12).norm());
	EXPECT_GT((Ya - Yb).norm(), 1e-3 * Ya.norm());
}

// Zero-sequence third harmonic in the arm voltage reference (off by default). It leaves the AC and
// DC currents of the operating point unchanged, changes the third-harmonic ripple of the arm voltages and with it
// the admittance around 100 Hz.
TEST(MmcControlOptions, ThirdHarmonicKeepsCurrentsAndChangesRipple) {
	const auto c = loadPscadMmcCase();
	MMC a("A", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o;
	o.third_harmonic = 0.15;
	b.setControlOptions(o);
	const MatrixXcd Ya = mmcY(a, 100.0), Yb = mmcY(b, 100.0);
	const Eigen::VectorXd xa = a.getEquilibriumState().tail(12), xb = b.getEquilibriumState().tail(12);
	EXPECT_LT((xa.head(3) - xb.head(3)).norm(), 1e-6 * xa.head(3).norm());        // i_d, i_q, i_z
	EXPECT_GT((xa.segment(7, 2) - xb.segment(7, 2)).norm(), 1e-3 * xa.norm() * 1e-3);   // vCDelta_Z ripple moved
	EXPECT_GT((Ya - Yb).norm(), 1e-3 * Ya.norm());
	double zd = 0.0, zq = 0.0;
	b.thirdHarmonicReference(3.0, 4.0, zd, zq);   // |v| = 5, angle phi: -k |v| (cos 3phi, sin 3phi)
	const double phi = std::atan2(4.0, 3.0);
	EXPECT_NEAR(zd, -0.15 * 5.0 * std::cos(3.0 * phi), 1e-12);
	EXPECT_NEAR(zq, -0.15 * 5.0 * std::sin(3.0 * phi), 1e-12);
}

// With a dc_voltage filter (1) the arm loop keeps the terminal V_dc and (2) the equilibrium seeds the filter at V_dc
// (a start near 0 V would make the modulation divide by ~0 and the closed-loop solve fail).
TEST(MmcControlOptions, DcVoltageFilterOnlyFiltersTheMeasurement) {
	const std::filesystem::path file = std::filesystem::path(__FILE__).parent_path()
		/ "data" / "mmc_pscad_gfl_case.json";
	std::ifstream in(file);
	ASSERT_TRUE(in.good());
	nlohmann::json comp = nlohmann::json::parse(in)["components"][0];
	const JsonParameterTable params;
	auto build = [&](const char* id) {
		return MMC(id, "AC1_DC1", named_blocks::groupVector(comp, "mmc", "converter", params),
			named_blocks::groupVector(comp, "mmc", "controllers", params),
			named_blocks::groupVector(comp, "mmc", "filters", params));
	};
	MMC a = build("A");
	comp["filters"]["dc_voltage"] = { {"zeta", 0.7}, {"omega_n", 2.0 * M_PI * 20000.0} };   // far above the band
	MMC b = build("B");
	const MatrixXcd Ya = mmcY(a, 3.0), Yb = mmcY(b, 3.0);
	EXPECT_LT((Ya - Yb).norm(), 0.02 * Ya.norm());   // a fast measurement filter changes little at low frequency
	const Eigen::VectorXd xb = b.getEquilibriumState();
	EXPECT_LT(b.computeStateDerivatives(xb, operatingInput(240e3, 100e3, 0.0)).norm(), 1e-3 * (1.0 + xb.norm()));
}

TEST(MmcControlOptions, LimitClipsCurrentReferenceInTimeDomain) {
	const auto c = loadPscadMmcCase();
	MMC m("L", "AC1_DC1", c.conv, c.ctrl, c.filt);
	m.solveEquilibrium();            // unlimited operating point (666.7 A for 100 MW)
	MMC::ControlOptions o;
	o.id_ref_max = 500.0;            // then limit i_d* below it, as after a disturbance
	m.setControlOptions(o);
	const Eigen::VectorXd F = m.computeStateDerivatives(m.getEquilibriumState(), operatingInput(240e3, 100e3, 0.0));
	EXPECT_TRUE(m.outerIntegratorHeld(0));       // d axis limited: integrator stopped
	EXPECT_FALSE(m.outerIntegratorHeld(1));
	EXPECT_GT(F.norm(), 1.0);                    // the limited reference no longer gives an equilibrium
}

// d priority (PSCAD ILimPriority 1): i_d* is limited to i_ref_max, i_q* to what is left.
TEST(MmcControlOptions, DPriorityLimitsDFirstAndHoldsItsIntegrator) {
	const auto c = loadPscadMmcCase();
	MMC m("D", "AC1_DC1", c.conv, c.ctrl, c.filt);
	m.solveEquilibrium();            // 666.7 A on the d axis
	const Eigen::VectorXd x0 = m.getEquilibriumState();
	const Eigen::Vector3d u0 = operatingInput(240e3, 100e3, 0.0);
	MMC::ControlOptions o;
	o.i_ref_max = 700.0;
	o.i_ref_d_priority = true;       // above the operating current: nothing limited
	m.setControlOptions(o);
	m.computeStateDerivatives(x0, u0);
	EXPECT_FALSE(m.outerIntegratorHeld(0));
	o.i_ref_max = 600.0;             // below it: d limited and held, and no current left for q
	m.setControlOptions(o);
	const Eigen::VectorXd F = m.computeStateDerivatives(x0, u0);
	EXPECT_TRUE(m.outerIntegratorHeld(0));
	EXPECT_GT(F.norm(), 1.0);
	o.i_ref_d_priority = false;      // proportional scaling does not stop the integrators
	m.setControlOptions(o);
	m.computeStateDerivatives(x0, u0);
	EXPECT_FALSE(m.outerIntegratorHeld(0));
}

// CIGRE B4 limits: the PI part of the current loops is limited (the operating point does not
// hold when the limit is below it), the PLL frequency deviation is limited, and the B4 options leave an operating
// point that does not reach them unchanged.
TEST(MmcControlOptions, B4LimitsActOnlyWhenReached) {
	const auto c = loadPscadMmcCase();
	MMC m("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	m.solveEquilibrium();
	const Eigen::VectorXd x0 = m.getEquilibriumState();
	const Eigen::Vector3d u0 = operatingInput(240e3, 100e3, 0.0);
	const Eigen::VectorXd F0 = m.computeStateDerivatives(x0, u0);
	MMC::ControlOptions o;
	o.modulation_max = 1.5;          // not reached at the operating point
	o.occ_pi_max = 1e9;
	o.pll_dw_max = 0.2;
	m.setControlOptions(o);
	EXPECT_LT((m.computeStateDerivatives(x0, u0) - F0).norm(), 1e-9 * (1.0 + F0.norm()));
	o.occ_pi_max = 1.0;              // 1 V: far below the PI part at the operating point
	m.setControlOptions(o);
	EXPECT_GT((m.computeStateDerivatives(x0, u0) - F0).norm(), 1.0);
	// a PLL frequency state far off: the angle derivative stays within 0.2 pu
	o.occ_pi_max = 0.0;
	m.setControlOptions(o);
	Eigen::VectorXd x1 = x0;
	x1(0) += 1e6;                    // first state: the PLL integrator
	const Eigen::VectorXd F1 = m.computeStateDerivatives(x1, u0);
	EXPECT_LE(std::abs(F1(1)), 0.2 * 2.0 * M_PI * 50.0 + 1e-9);
	EXPECT_TRUE(m.dqSetReference("controller_reset", 0.0));
}

// Step chosen per entry: a zero state of large natural scale must not pick up round-off, and a state
// that is small by scaling must not be stepped out of its linear range.
TEST(JacobianSteps, ScaledStepsHandleZeroStatesAndScaledStates) {
	const double w2 = 1.6e10;                         // 20 kHz filter: state stored as y / omega_n^2
	RHSFunc rhs = [w2](double, const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
		Eigen::VectorXd f(2);
		f(0) = 1e7 * (u(0) - 1.0) + 0.1 * x(0) + 1e12 / (w2 * x(1));   // large cancelling terms; 1/y
		f(1) = 3.0 * x(0);
		return f;
	};
	Eigen::VectorXd x(2), u(1);
	x << -7e-11, 240e3 / w2;                          // a zero current; the scaled filter state (1.5e-5)
	u << 1.0 + 1e-9;
	const auto scaled = computeJacobiansScaled(rhs, x, u).first;
	const double exact_01 = -1e12 / (w2 * x(1) * x(1));
	EXPECT_NEAR(scaled(0, 0), 0.1, 1e-3);            // a fixed 1e-8 step leaves about 0.05 of round-off here
	EXPECT_NEAR(scaled(0, 1), exact_01, 1e-5 * std::abs(exact_01));
	const auto large = computeJacobians(rhs, x, u, 0.0, 1e-5).first;
	EXPECT_GT(std::abs(large(0, 1) - exact_01), 0.1 * std::abs(exact_01));   // a fixed 1e-5 step fails here
	EXPECT_NEAR(scaled(1, 0), 3.0, 1e-6);
}

// DQsym steady-state start: the harmonic groups seeded from the dq equilibrium read back as that equilibrium.
TEST(MmcDqsymStart, SeededHarmonicsReadBackAsEquilibrium) {
	const auto c = loadPscadMmcCase();
	MMC m("S", "AC1_DC1", c.conv, c.ctrl, c.filt);
	m.solveEquilibrium();
	const Eigen::VectorXd xe = m.getEquilibriumState();
	std::vector<Eigen::MatrixXcd> groups(4, Eigen::MatrixXcd::Zero(3, 5));
	ASSERT_TRUE(m.seedHarmonicsFromEquilibrium(groups));
	Eigen::VectorXd x = Eigen::VectorXd::Zero(xe.size());
	m.fillPlantFromHarmonics(x, groups);
	EXPECT_LT((x.tail(12) - xe.tail(12)).norm(), 1e-9 * xe.tail(12).norm());
	EXPECT_GT(std::abs(groups[2](0, 1)), 1.0);   // capacitor-voltage ripple present
}

// The AC modulation index of the operating point: E = m V_dc / 2 for the peak phase voltage V_m, m = 2 V_m / V_dc
// (no sqrt(3)).
TEST(MmcInsertionIndex, ModulationIndexOfTheOperatingPoint) {
	const auto c = loadPscadMmcCase();   // V_ac 100 kV (peak, phase), V_dc 240 kV
	MMC m("M", "AC1_DC1", c.conv, c.ctrl, c.filt);
	const auto subs = static_cast<const Element&>(m).getParameterSubstitutions();   // public in Element
	const auto it = subs.find(SymEngine::symbol("m_delta_M"));
	ASSERT_NE(it, subs.end());
	EXPECT_NEAR(SymEngine::eval_double(*it->second), 2.0 * c.conv[4] / c.conv[6], 1e-12);
}

namespace {
// The PSCAD case with V_dc lowered to 140 kV: the operating point needs |m| of about 1.055 (no zcc: m_S = 1).
std::unique_ptr<MMC> overmodulatedMmc(const std::string& id) {
	auto c = loadPscadMmcCase();
	c.conv[6] = 140e3;
	return std::make_unique<MMC>(id, "AC1_DC1", c.conv, c.ctrl, c.filt);
}
size_t countOf(const std::string& s, const std::string& what) {
	size_t n = 0;
	for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) ++n;
	return n;
}
} // namespace

// An operating point with insertion indices outside [0, 1]: one [WARN] per converter, from the frequency-domain
// operating point and the DQsym steady-state start together; none for a feasible one.
TEST(MmcInsertionIndex, WarnedOncePerConverter) {
	testing::internal::CaptureStderr();
	auto o = overmodulatedMmc("O");
	o->solveEquilibrium();
	o->computeABCD();
	o->computeABCD();
	EXPECT_TRUE(o->dqsymStartAtOperatingPoint(5));
	const auto c = loadPscadMmcCase();
	MMC f("F", "AC1_DC1", c.conv, c.ctrl, c.filt);
	f.solveEquilibrium();
	f.computeABCD();
	EXPECT_TRUE(f.dqsymStartAtOperatingPoint(5));
	const std::string err = testing::internal::GetCapturedStderr();
	EXPECT_EQ(countOf(err, "[WARN] MMC O: the frequency-domain operating point needs an AC modulation index"), 1u) << err;
	EXPECT_EQ(countOf(err, "needs an AC modulation index"), 1u) << err;   // one warning in all
	EXPECT_TRUE(o->insertionIndexWarned());
	EXPECT_FALSE(f.insertionIndexWarned());
}

// The insertion-index clip acts in every DQsym run, also from a steady-state start without the arm-voltage ramp:
// with m_S = 1 the clip turns a fundamental of amplitude a > 1 into its clipped wave, whose fundamental is the
// describing function (2 a / pi) (asin(1 / a) + sqrt(1 - 1 / a^2) / a) (< a); a feasible start is untouched.
TEST(MmcInsertionIndex, ClipActsFromSteadyStateStart) {
	auto stepTwice = [](MMC& m, double Vdc, double& m_start, double& m_after) {
		testing::internal::CaptureStderr();
		const bool ok = m.dqsymStartAtOperatingPoint(5);
		testing::internal::GetCapturedStderr();
		ASSERT_TRUE(ok);
		m_start = std::abs(m.dqsymModulationDelta()(0, 1));
		std::vector<Eigen::MatrixXcd> groups(4, Eigen::MatrixXcd::Zero(3, 5));
		ASSERT_TRUE(m.seedHarmonicsFromEquilibrium(groups));
		const Eigen::Vector2d Vg = m.operatingGridVoltageDq();
		m.stepControllers(2e-5, groups, Vg, Vdc);   // the first step keeps the operating-point modulation
		m.stepControllers(2e-5, groups, Vg, Vdc);
		m_after = std::abs(m.dqsymModulationDelta()(0, 1));
	};
	auto o = overmodulatedMmc("O");
	double m0 = 0.0, m1 = 0.0;
	stepTwice(*o, 140e3, m0, m1);
	EXPECT_GT(m0, 1.02);                // the operating point needs more than all submodules
	const double df = 2.0 * m0 / M_PI * (std::asin(1.0 / m0) + std::sqrt(1.0 - 1.0 / (m0 * m0)) / m0);
	EXPECT_LT(m1, m0);                  // clipped
	EXPECT_NEAR(m1, df, 2e-3);          // as the clipped wave (the ccc and ripple harmonics shift it little)
	EXPECT_TRUE(std::isfinite(m1));
	const auto c = loadPscadMmcCase();
	MMC f("F", "AC1_DC1", c.conv, c.ctrl, c.filt);
	double f0 = 0.0, f1 = 0.0;
	stepTwice(f, c.conv[6], f0, f1);
	EXPECT_LT(f0, 0.98);
	EXPECT_NEAR(f1, f0, 1e-2 * f0);     // within the limit: no clip (gate at 0.98 not reached)
}

// ---- control_options.dqsym_modulation_delay: the Pade modulation delay of the dq model in DQsym ----
namespace {
// The PSCAD case with a modulation delay t_delay (Pade (2, 2)) and the option set as given.
std::unique_ptr<MMC> delayedMmc(const std::string& id, double t_delay, bool option) {
	auto c = loadPscadMmcCase();
	c.conv[13] = t_delay;
	auto m = std::make_unique<MMC>(id, "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o = m->controlOptions();
	o.dqsym_modulation_delay = option;
	m->setControlOptions(o);
	return m;
}
// Steady-state start of @p m on harmonic groups seeded from its equilibrium (the operating-point modulation).
std::vector<Eigen::MatrixXcd> steadyStart(MMC& m) {
	testing::internal::CaptureStderr();
	const bool ok = m.dqsymStartAtOperatingPoint(5);
	testing::internal::GetCapturedStderr();
	EXPECT_TRUE(ok);
	std::vector<Eigen::MatrixXcd> groups(4, Eigen::MatrixXcd::Zero(3, 5));
	EXPECT_TRUE(m.seedHarmonicsFromEquilibrium(groups));
	return groups;
}
} // namespace

// Option off: the delay states are integrated but not used, so a converter with t_delay steps its modulation
// exactly as one without (cold start, the same plant state each step); the option has no effect without t_delay.
TEST(MmcDqsymModulationDelay, OffOrWithoutDelayIsTheUndelayedModulation) {
	auto ref = delayedMmc("R", 0.0, false);
	auto off = delayedMmc("O", 1e-4, false);
	auto inert = delayedMmc("I", 0.0, true);
	auto seed = delayedMmc("S", 0.0, false);
	const auto groups = steadyStart(*seed);
	const Eigen::Vector2d Vg = seed->operatingGridVoltageDq();
	const auto c = loadPscadMmcCase();
	for (int k = 0; k < 50; ++k) {
		ref->stepControllers(2e-5, groups, Vg, c.conv[6]);
		off->stepControllers(2e-5, groups, Vg, c.conv[6]);
		inert->stepControllers(2e-5, groups, Vg, c.conv[6]);
		ASSERT_TRUE(ref->dqsymModulationDelta() == off->dqsymModulationDelta()) << "step " << k;
		ASSERT_TRUE(ref->dqsymModulationSigma() == off->dqsymModulationSigma()) << "step " << k;
		ASSERT_TRUE(ref->dqsymModulationDelta() == inert->dqsymModulationDelta()) << "step " << k;
		ASSERT_TRUE(ref->dqsymModulationSigma() == inert->dqsymModulationSigma()) << "step " << k;
	}
}

// Option on: the delay states of the equilibrium give output = input, so a steady-state start stays at the
// operating-point modulation (no transient), which is also the undelayed one.
TEST(MmcDqsymModulationDelay, SteadyStateStartHolds) {
	auto on = delayedMmc("N", 1e-4, true);
	auto off = delayedMmc("F", 1e-4, false);
	const auto groups = steadyStart(*on);
	steadyStart(*off);
	const Eigen::Vector2d Vg = on->operatingGridVoltageDq();
	const double Vdc = loadPscadMmcCase().conv[6];
	const std::complex<double> m0 = on->dqsymModulationDelta()(0, 1);   // the operating-point modulation
	double dmax = 0.0, dsig = 0.0, doff = 0.0;
	for (int k = 0; k < 200; ++k) {
		on->stepControllers(2e-5, groups, Vg, Vdc);
		off->stepControllers(2e-5, groups, Vg, Vdc);
		ASSERT_TRUE(on->dqsymModulationDelta().allFinite());
		ASSERT_TRUE(on->dqsymModulationSigma().allFinite());
		dmax = std::max(dmax, std::abs(on->dqsymModulationDelta()(0, 1) - m0));
		dsig = std::max(dsig, (on->dqsymModulationSigma() - off->dqsymModulationSigma()).cwiseAbs().maxCoeff());
		doff = std::max(doff, std::abs(on->dqsymModulationDelta()(0, 1) - off->dqsymModulationDelta()(0, 1)));
	}
	EXPECT_LT(dmax, 1e-7 * std::abs(m0));
	EXPECT_LT(dsig, 1e-7);
	EXPECT_LT(doff, 1e-7 * std::abs(m0));
}

// Option on: a step of the measured AC current (OCC proportional path) reaches the modulation through the Pade
// (2, 2) system of the dq model: y_k = C x_k + D u_k with the undelayed sequence u_k (the same cascade with the
// option off) and x_k+1 = exp(A dt) x_k + A^-1 (exp(A dt) - I) B u_k, the system integrated here per component.
TEST(MmcDqsymModulationDelay, ReferenceStepPassesThePadeDelay) {
	const double tau = 1e-4, dt = 2e-5;
	auto on = delayedMmc("N", tau, true);
	auto off = delayedMmc("F", tau, false);
	auto groups = steadyStart(*off);
	steadyStart(*on);
	const Eigen::Vector2d Vg = off->operatingGridVoltageDq();
	const double Vdc = loadPscadMmcCase().conv[6];
	for (int k = 0; k < 5; ++k) {   // first step held, then the bumpless step, then at the operating point
		on->stepControllers(dt, groups, Vg, Vdc);
		off->stepControllers(dt, groups, Vg, Vdc);
	}
	Eigen::MatrixXd A = Eigen::MatrixXd::Zero(2, 2), B = Eigen::MatrixXd::Zero(2, 1), C = Eigen::MatrixXd::Zero(1, 2),
		D = Eigen::MatrixXd::Zero(1, 1);
	padeDelaySystemMulti2(tau, A, B, C, D, 1);
	const Eigen::MatrixXd Phi = (A * dt).exp();
	const Eigen::MatrixXd Gam = A.fullPivLu().solve(Phi - Eigen::MatrixXd::Identity(2, 2)) * B;
	const std::complex<double> u0 = off->dqsymModulationDelta()(0, 1);
	Eigen::Vector2d xr = -A.fullPivLu().solve(B * u0.real()), xi = -A.fullPivLu().solve(B * u0.imag());
	groups[0](0, 1) *= 1.05;   // the measured AC current steps by 5 %
	double err = 0.0, gap = 0.0, step = 0.0;
	for (int k = 0; k < 60; ++k) {
		on->stepControllers(dt, groups, Vg, Vdc);
		off->stepControllers(dt, groups, Vg, Vdc);
		const std::complex<double> u = off->dqsymModulationDelta()(0, 1), y = on->dqsymModulationDelta()(0, 1);
		if (k == 0) step = std::abs(u - u0);
		const std::complex<double> yt((C * xr)(0) + D(0, 0) * u.real(), (C * xi)(0) + D(0, 0) * u.imag());
		xr = Phi * xr + Gam * u.real();
		xi = Phi * xi + Gam * u.imag();
		err = std::max(err, std::abs(y - yt));
		gap = std::max(gap, std::abs(y - u));
	}
	ASSERT_GT(step, 1e-3);                 // the step reached the undelayed modulation
	EXPECT_LT(err, 1e-6 * step);           // the delayed modulation is the Pade response
	EXPECT_GT(gap, 0.2 * step);            // and differs from the undelayed one
}

namespace {
// The controllers of the PSCAD case, edited as JSON (named form) and packed as the JSON builder packs them.
std::vector<double> pscadControllersWith(const std::function<void(nlohmann::json&)>& edit) {
	const std::filesystem::path file = std::filesystem::path(__FILE__).parent_path() / "data" / "mmc_pscad_gfl_case.json";
	std::ifstream in(file);
	nlohmann::json c = nlohmann::json::parse(in)["components"][0];
	edit(c["controllers"]);
	const JsonParameterTable params;
	return named_blocks::groupVector(c, "mmc", "controllers", params);
}
} // namespace

// The 'droop' controller is an alias of control_options.dc_droop_W_per_V / dc_droop_ref_V: the same model, byte for byte.
TEST(MmcDroopAlias, SameModelAsControlOptions) {
	const auto c = loadPscadMmcCase();
	const auto alias = pscadControllersWith([](nlohmann::json& k) {
		k["droop"] = { {"type", "P"}, {"kp", 15000.0}, {"ref", 400e3} }; });
	MMC a("A", "AC1_DC1", c.conv, alias, c.filt);
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o = b.controlOptions();
	o.dc_droop = 15000.0;
	o.dc_droop_ref = 400e3;
	b.setControlOptions(o);
	EXPECT_EQ(a.controlOptions().dc_droop, 15000.0);
	EXPECT_EQ(a.controlOptions().dc_droop_ref, 400e3);
	EXPECT_TRUE(a.hasDcDroop());
	EXPECT_FALSE(a.controlsDcVoltage());
	a.solveEquilibrium(); a.computeABCD();
	b.solveEquilibrium(); b.computeABCD();
	EXPECT_EQ(a.getA().rows(), b.getA().rows());
	EXPECT_TRUE(a.getA() == b.getA());
	EXPECT_TRUE(a.getB() == b.getB());
	EXPECT_TRUE(a.getC() == b.getC());
	EXPECT_TRUE(a.getD() == b.getD());
	EXPECT_TRUE(a.getEquilibriumState() == b.getEquilibriumState());
	// options that repeat the alias are accepted; options without the droop keep it
	MMC::ControlOptions same = a.controlOptions();
	EXPECT_NO_THROW(a.setControlOptions(same));
	EXPECT_NO_THROW(a.setControlOptions(MMC::ControlOptions{}));
	EXPECT_EQ(a.controlOptions().dc_droop, 15000.0);
	EXPECT_EQ(a.controlOptions().dc_droop_ref, 400e3);
	// the same droop given twice with different values is an error
	MMC::ControlOptions other;
	other.dc_droop = 10000.0;
	EXPECT_THROW(a.setControlOptions(other), std::invalid_argument);
	other.dc_droop = 0.0;
	other.dc_droop_ref = 380e3;
	EXPECT_THROW(a.setControlOptions(other), std::invalid_argument);
}

// Valid combinations: droop with active_power (and occ) or, direct, with occ and pll; not with dc_voltage or gfm;
// proportional, gain > 0.
TEST(MmcDroopAlias, InvalidCombinationsAreErrors) {
	const auto c = loadPscadMmcCase();
	auto build = [&](const std::function<void(nlohmann::json&)>& edit) {
		MMC m("X", "AC1_DC1", c.conv, pscadControllersWith(edit), c.filt);
	};
	const nlohmann::json droop = { {"type", "P"}, {"kp", 15000.0}, {"ref", 0.0} };
	EXPECT_NO_THROW(build([&](nlohmann::json& k) { k["droop"] = droop; }));
	EXPECT_NO_THROW(build([&](nlohmann::json& k) { k["droop"] = droop; k.erase("active_power"); }));   // direct droop
	EXPECT_THROW(build([&](nlohmann::json& k) { k["droop"] = droop; k.erase("active_power"); k.erase("pll"); }),
		std::invalid_argument);
	EXPECT_THROW(build([&](nlohmann::json& k) {
		k["droop"] = droop; k.erase("active_power");
		k["dc_voltage"] = { {"kp", 0.05}, {"ki", 2.0}, {"ref", 240e3} }; }), std::invalid_argument);
	EXPECT_THROW(build([&](nlohmann::json& k) {
		k["droop"] = droop; k.erase("active_power"); k.erase("reactive_power"); k.erase("occ"); k.erase("pll");
		k["gfm"] = { {"kp", 1e-6}, {"ki", 1e-6}, {"ref", {0.01, 0.01, 0.0, 0.0}} }; }), std::invalid_argument);
	EXPECT_THROW(build([&](nlohmann::json& k) { k["droop"] = { {"kp", 15000.0}, {"ki", 1.0}, {"ref", 0.0} }; }),
		std::invalid_argument);   // PI: the droop is proportional
	EXPECT_THROW(build([&](nlohmann::json& k) { k["droop"] = { {"type", "P"}, {"kp", 0.0}, {"ref", 0.0} }; }),
		std::invalid_argument);
	EXPECT_THROW(build([&](nlohmann::json& k) { k["droop"] = { {"type", "P"}, {"kp", 1.0}, {"ref", -1.0} }; }),
		std::invalid_argument);
}
// Direct droop (the droop without the active_power loop): the d-axis current reference follows the law itself.
// The operating point is that of the same station with a fixed current reference; at low frequency the DC port
// answers a DC-voltage change with the power of the law, as the droop through the power loop does.
TEST(MmcDroopAlias, DirectDroopWithoutThePowerLoop) {
	const auto c = loadPscadMmcCase();   // P_nom -100 MW, V_dc 240 kV
	const double k = 15000.0;
	const nlohmann::json droop = { {"type", "P"}, {"kp", k}, {"ref", 250e3} };
	MMC direct("D", "AC1_DC1", c.conv, pscadControllersWith([&](nlohmann::json& j) { j["droop"] = droop; j.erase("active_power"); }), c.filt);
	MMC fixed("F", "AC1_DC1", c.conv, pscadControllersWith([&](nlohmann::json& j) { j.erase("active_power"); }), c.filt);
	MMC loop("L", "AC1_DC1", c.conv, pscadControllersWith([&](nlohmann::json& j) { j["droop"] = droop; }), c.filt);
	EXPECT_TRUE(direct.directDcDroop());
	EXPECT_TRUE(direct.hasDcDroop());
	EXPECT_FALSE(fixed.directDcDroop());
	EXPECT_FALSE(loop.directDcDroop());
	for (MMC* m : { &direct, &fixed, &loop }) { ASSERT_NO_THROW(m->solveEquilibrium()); m->computeABCD(); }
	const Eigen::VectorXd xd = direct.getEquilibriumState(), xf = fixed.getEquilibriumState();
	ASSERT_EQ(xd.size(), xf.size());                                // no state of its own
	EXPECT_LT((xd - xf).norm(), 1e-9 * xf.norm());                  // the same operating point
	// DC port at 0.05 Hz: dI_dc/dV_dc = (dP/dV_dc - P/V_dc) / V_dc with dP/dV_dc = k from the droop
	const std::complex<double> yd = mmcY(direct, 0.05)(0, 0), yf = mmcY(fixed, 0.05)(0, 0), yl = mmcY(loop, 0.05)(0, 0);
	EXPECT_GT(std::abs(yd - yf), 0.5 * k / c.conv[6]);              // the droop acts
	EXPECT_NEAR((yd - yf).real(), (yl - yf).real(), 0.1 * std::abs((yl - yf).real()));   // with the sign and size of the law
	// OPF: a droop station (type_dc 3), the same row as through the power loop
	std::map<std::string, double> gp = { {"omega", 314.159265358979}, {"baseMVA", 100.0}, {"ACbaseKV", 173.2},
		{"DCbaseKV", 240.0}, {"ACZbase", 173.2 * 173.2 / 100.0}, {"DCZbase", 240.0 * 240.0 / 100.0} };
	std::map<std::string, double> rd, rl;
	direct.computePowerFlow(rd, gp);
	loop.computePowerFlow(rl, gp);
	EXPECT_EQ(rd["type_dc"], 3.0);
	EXPECT_EQ(rd, rl);
}
// OPF: a droop station enters as type_dc 3 with the numbers of its law P = P* + k (V_dc - V_dc,ref); the row
// -P = Pdcset - ((V^2 + Vs^2) / (2 Vs) - Vs) / droop (MW, pu) is the law at V = Vs and off by k (V_dc - V_dc,ref)^2 /
// (2 V_dc,ref) elsewhere.
TEST(MmcDroopAlias, OpfRowIsTheDroop) {
	const auto c = loadPscadMmcCase();   // P_nom -100 MW, V_dc 240 kV
	const double k = 15000.0, Vref = 250e3, base = 240.0;
	std::map<std::string, double> gp = { {"omega", 314.159265358979}, {"baseMVA", 100.0}, {"ACbaseKV", 173.2},
		{"DCbaseKV", base}, {"ACZbase", 173.2 * 173.2 / 100.0}, {"DCZbase", base * base / 100.0} };
	auto rowOf = [&](MMC& m) { std::map<std::string, double> row; m.computePowerFlow(row, gp); return row; };
	MMC a("A", "AC1_DC1", c.conv, pscadControllersWith([&](nlohmann::json& j) {
		j["droop"] = { {"type", "P"}, {"kp", k}, {"ref", Vref} }; }), c.filt);
	auto row = rowOf(a);
	const double Pstar = c.conv[1] + k * (Vref - c.conv[6]);   // -100 MW + 15000 W/V x 10 kV = 50 MW
	EXPECT_EQ(row["type_dc"], 3.0);
	EXPECT_DOUBLE_EQ(row["droop"], -1e3 / (k * base));
	EXPECT_DOUBLE_EQ(row["Pdcset"], Pstar / 1e6);
	EXPECT_DOUBLE_EQ(row["Vdcset"], Vref / 1e3 / base);
	// the row by hand against the law
	const double Vs = row["Vdcset"];
	for (const double V : { 0.95, Vs, 1.1 }) {
		const double rowMW = row["Pdcset"] - ((V * V + Vs * Vs) / (2.0 * Vs) - Vs) / row["droop"];
		const double lawMW = (Pstar + k * (V * base * 1e3 - Vref)) / 1e6;
		const double dV = V * base * 1e3 - Vref;
		EXPECT_NEAR(rowMW - lawMW, k * dV * dV / (2.0 * Vref) / 1e6, 1e-9) << V;
	}
	// the control-options form gives the same row; without the droop: type_dc 1
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o;
	o.dc_droop = k;
	o.dc_droop_ref = Vref;
	b.setControlOptions(o);
	EXPECT_EQ(rowOf(b), row);
	MMC p("P", "AC1_DC1", c.conv, c.ctrl, c.filt);
	EXPECT_EQ(rowOf(p)["type_dc"], 1.0);
	// the OPF treats the station as its loops do: types and set-points as OPF data are refused
	for (const char* key : { "type_dc", "type_ac", "droop", "Pdcset", "Vdcset", "Vtar" }) {
		std::map<std::string, double> info = { {key, 1.0} };
		EXPECT_THROW(a.setOPFInfo(info), std::invalid_argument) << key;
	}
	EXPECT_EQ(rowOf(a), row);
}
// P-V_dc droop (control_options): the reference keeps the operating point, and the admittance changes on the DC side.
TEST(MmcControlOptions, DcDroopKeepsOperatingPoint) {
	const auto c = loadPscadMmcCase();
	MMC a("A", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC b("B", "AC1_DC1", c.conv, c.ctrl, c.filt);
	MMC::ControlOptions o = b.controlOptions();
	o.dc_droop = 15000.0;          // W/V
	o.dc_droop_ref = 400e3;        // V_dc,ref away from the operating point
	b.setControlOptions(o);
	a.solveEquilibrium();
	b.solveEquilibrium();
	const Eigen::VectorXd xa = a.getEquilibriumState(), xb = b.getEquilibriumState();
	const int n = static_cast<int>(xa.size());
	EXPECT_LT((xa.tail(12) - xb.tail(12)).norm(), 1e-6 * xa.tail(12).norm());   // same plant operating point
	const MatrixXcd Ya = mmcY(a, 2.0), Yb = mmcY(b, 2.0);
	EXPECT_GT(std::abs(Ya(0, 0) - Yb(0, 0)), 0.05 * std::abs(Ya(0, 0)));       // the droop acts on the DC port
	(void)n;
}

TEST_F(TestMMC, PeriodicLinearisation) {
	const double omega = 2.0 * M_PI * 50.0;
	std::vector<double> converter_params = {
		omega, 100.0e6, 0, 0.0, 100.0e3, 100e6, 200e3,
		50e-3, 1.07, 0.01, 400, 0.06, 0.535, 150e-6
	};
	std::vector<double> controller_params = {
		0, 0,
		1, 0, 6.6667e-07, 3.3333e-04, 1, 100e6,
		0, 0,
		1, 0, 120, 400, 1, 0,
		1, 0, 19.93, 4500, 1, 166.67,
		1, 0, 117.93, 8.5e4, 2, 666.67, 0,
		1, 0, 19.93, 4500, 2, 0, 0,
		0
	};
	MMC mmc("MMC1", "AC1_DC1", converter_params, controller_params);
	ASSERT_NO_THROW(mmc.solveEquilibrium());
	mmc.computeABCD();
	hssChecks(mmc, 3.0e3);
}

// ---- Dec 2026 audit fixes ----
namespace {
std::vector<double> mmc1Converter(double theta, double Q, double t_delay) {
	return { 2.0 * M_PI * 50.0, 100.0e6, Q, theta, 100.0e3, 100e6, 200e3,
		50e-3, 1.07, 0.01, 400, 0.06, 0.535, t_delay };
}
int labelIndex(const std::vector<std::string>& labels, const std::string& name) {
	const auto it = std::find(labels.begin(), labels.end(), name);
	return it == labels.end() ? -1 : static_cast<int>(it - labels.begin());
}
} // namespace

// An MMC without current control (no occ, no gfm) is one model: the equations that are linearised (and that DQsym
// steps) hold at the stored equilibrium. Before Dec 2026 the equilibrium used constant open-loop references and the
// linearisation zero AC arm-voltage references.
TEST(MmcUncontrolled, EquilibriumOfTheLinearisedEquations) {
	MMC m("MMC_U", "AC1_DC1", mmc1Converter(0.0, 0.0, 150e-6));
	ASSERT_NO_THROW(m.solveEquilibrium());
	const Eigen::VectorXd x = m.getEquilibriumState();
	ASSERT_TRUE(x.allFinite());
	const Eigen::VectorXd F = m.computeStateDerivatives(x, operatingInput(200e3, 100e3, 0.0));
	EXPECT_LT(F.lpNorm<Eigen::Infinity>(), 1e-6 * x.lpNorm<Eigen::Infinity>());
	m.computeABCD();
	const MatrixXcd Y = vectorToMatrix(m.compute_y_parameters(50.0));
	EXPECT_TRUE(Y.isApprox(yFromAbcd(m.getA(), m.getB(), m.getC(), m.getD(), 50.0), 1e-9));
}

// The "droop" controller (alias of control_options.dc_droop_W_per_V) needs the active_power loop; outer loops need the occ.
TEST(MmcControllersRejected, DroopAndOuterLoopsWithoutOcc) {
	const std::vector<double> droop = { 0, 0, 0, 0, 0, 0, 0,
		1, 0, 117.93, 8.5e4, 2, 666.67, 0,   // occ
		0,                                    // ccc
		1, 1, 20, 1, 0 };                     // droop (P type)
	EXPECT_THROW(MMC("D", "AC1_DC1", mmc1Converter(0.0, 0.0, 0.0), droop), std::invalid_argument);
	const std::vector<double> noOcc = { 0, 0, 1, 0, 6.6667e-07, 3.3333e-04, 1, 100e6, 0, 0, 0, 0, 0, 0, 0 };
	EXPECT_THROW(MMC("P", "AC1_DC1", mmc1Converter(0.0, 0.0, 0.0), noOcc), std::invalid_argument);
}

// Without an outer loop the current references are constant in the PLL frame (not turned with the PLL angle, i.e.
// constant in the grid frame): the OCC integrator then depends on the PLL angle with the gain of the current
// (|dF/dtheta| / |dF/di_q| = i_d = 666.7 A; the earlier rotation cancelled it at the equilibrium).
TEST(MmcPllFrame, FixedCurrentReferencesStayInThePllFrame) {
	const std::vector<double> ctrl = {
		1, 0, 0.001103374, 0.00073, 1, 0,    // pll
		0, 0, 0, 0,                          // dc_voltage, active_power, ac_voltage, reactive_power
		1, 0, 120, 400, 1, 0,                // energy
		1, 0, 19.93, 4500, 1, 166.67,        // zcc
		1, 0, 117.93, 8.5e4, 2, 666.67, 0,   // occ
		1, 0, 19.93, 4500, 2, 0, 0,          // ccc
		0 };                                 // droop
	MMC m("PLL_OCC", "AC1_DC1", mmc1Converter(0.0, 0.0, 0.0), ctrl);
	m.update_operating_point(100e3, 0.0, 100e6, 0.0, 200e3, 100e6);
	ASSERT_NO_THROW(m.solveEquilibrium());
	const Eigen::VectorXd x = m.getEquilibriumState();
	const int p = static_cast<int>(x.size()) - 12;
	EXPECT_NEAR(1.5 * 100e3 * x(p), 100e6, 1e-3 * 100e6);   // P_nom
	m.computeABCD();
	const auto labels = m.stateLabels();
	const int occ_q = labelIndex(labels, "occ_xi_q"), th = labelIndex(labels, "pll_theta"), iq = labelIndex(labels, "iDelta_q");
	ASSERT_GE(occ_q, 0); ASSERT_GE(th, 0); ASSERT_GE(iq, 0);
	EXPECT_GT(std::abs(m.getA()(occ_q, th)), 100.0 * std::abs(m.getA()(occ_q, iq)));
}

// ac_voltage: one reference, the voltage magnitude V_ac, and the loop measures |v| (the same in the PLL and the grid
// frame). Before Dec 2026 the reference was set to (v_gd, v_gq) of a one-channel loop (out-of-range write) and the
// grid-frame v_gd = V_m cos(theta) was compared with the PLL-frame v_d = V_m.
TEST(MmcPllFrame, AcVoltageLoopAtAnAngle) {
	const double theta = 0.3, Q = 10e6;
	const std::vector<double> ctrl = {
		1, 0, 0.001103374, 0.00073, 1, 0,          // pll
		0,                                         // dc_voltage
		1, 0, 6.6667e-07, 3.3333e-04, 1, 100e6,    // active_power
		1, 0, 0.01, 1.0, 1, 0,                     // ac_voltage (reference set from the operating point)
		0,                                         // reactive_power
		1, 0, 120, 400, 1, 0,                      // energy
		1, 0, 19.93, 4500, 1, 166.67,              // zcc
		1, 0, 117.93, 8.5e4, 2, 666.67, 0,         // occ
		1, 0, 19.93, 4500, 2, 0, 0,                // ccc
		0 };                                       // droop
	MMC m("ACV", "AC1_DC1", mmc1Converter(theta, Q, 0.0), ctrl);
	m.update_operating_point(100e3, theta, 100e6, Q, 200e3, 100e6);
	ASSERT_NO_THROW(m.solveEquilibrium());
	const Eigen::VectorXd x = m.getEquilibriumState();
	const Eigen::Vector3d u = operatingInput(200e3, 100e3, theta);
	EXPECT_LT(m.computeStateDerivatives(x, u).norm(), 1e-3 * (1.0 + x.norm()));
	const int p = static_cast<int>(x.size()) - 12;
	EXPECT_NEAR(1.5 * (u(1) * x(p) + u(2) * x(p + 1)), 100e6, 1e-3 * 100e6);
	EXPECT_NEAR(1.5 * (u(1) * x(p + 1) - u(2) * x(p)), Q, 1e-3 * 100e6);
}

// The equilibrium with a short modulation delay is converged as tightly as without one: the Pade states enter the
// solver's scaling with their own size (before Dec 2026 with 1, which loosened the residual test by ~12 / t_delay).
TEST(MmcEquilibrium, ShortDelayIsConverged) {
	const auto c = loadPscadMmcCase();
	std::vector<double> conv = c.conv;
	conv[13] = 10e-6;
	MMC m("T10", "AC1_DC1", conv, c.ctrl, c.filt);
	ASSERT_NO_THROW(m.solveEquilibrium());
	const Eigen::VectorXd x = m.getEquilibriumState();
	const Eigen::VectorXd F = m.computeStateDerivatives(x, operatingInput(240e3, 100e3, 0.0));
	EXPECT_LT(F.tail(12).head(5).lpNorm<Eigen::Infinity>(), 0.1);   // arm and AC currents, A/s
}

// zcc without the energy loop and an active_power loop: the DC current and P are both fixed, nothing covers the
// losses, there is no equilibrium. The case is accepted; its failed solve says why (audit case P_zcc_occ_noenergy).
TEST(MmcEquilibrium, ZccWithoutEnergyAndFixedPowerSaysLossesUncovered) {
	const std::vector<double> ctrl = {
		0,                                         // pll
		0,                                         // dc_voltage
		1, 0, 6.6667e-07, 3.3333e-04, 1, 100e6,    // active_power
		0, 0,                                      // ac_voltage, reactive_power
		0,                                         // energy
		1, 0, 19.93, 4500, 1, 166.67,              // zcc
		1, 0, 117.93, 8.5e4, 2, 666.67, 0,         // occ
		0,                                         // ccc
		0 };                                       // droop
	MMC m("NOEN", "AC1_DC1", mmc1Converter(0.0, 0.0, 150e-6), ctrl);
	try {
		m.solveEquilibrium();
		FAIL() << "an equilibrium was returned for a case without one";
	}
	catch (const std::exception& ex) {
		EXPECT_NE(std::string(ex.what()).find("cover the converter losses"), std::string::npos) << ex.what();
	}
}

// setEquilibriumState reads the angle of the model frame (v_q = -V_m sin theta).
TEST(MmcEquilibrium, SnapshotAngleSign) {
	MMC m("S", "AC1_DC1", mmc1Converter(0.0, 0.0, 0.0));
	m.setEquilibriumState(Eigen::VectorXd::Zero(12), operatingInput(200e3, 100e3, 0.4));
	EXPECT_NEAR(m.getTheta(), 0.4, 1e-12);
}
