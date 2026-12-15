#include <gtest/gtest.h>

#include "core/Include_components.h"
#include "hss_checks.h"

#include <cmath>
#include <complex>
#include <limits>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

// Data of src/examples/json/wt4_plant.json (33 plant parameters).
std::vector<double> basePlant() {
	return {
		2.14e6, 0.0, 690.0, 50.0, 0.0, 1200.0,
		0.0, 0.000106,
		0.002, 0.0002, 2.988837738062426, 150.0, 1.2566370614359172,
		0.03, 0.0,
		50.0, 1.225, 11.0, 4.0, 25.0, 0.0, 28.0, 1.355171e7, 0.0,
		0.005974, 0.4212, 0.00053, 0.002987, 360.0,
		1.0, 1440.0, 1.5, 1.15
	};
}

std::vector<double> baseControls() {
	return {
		1, 0, 0.05325027336821547, 0.3550018224547698, 1, 0,
		1, 0, 2.0, 40.0, 1, 1200.0,
		1, 0, 0.01, 0.5, 1, 2.14e6,
		1, 0, 2.0e4, 5.0e4, 1, 0,
		1, 0, 1.0e-4, 0.02, 1, 0,
		1, 0, 20.0, 200.0, 1, 0,
		1, 0, 0.19044, 9.522, 2, 0, 0,
		1, 0, 0.19044, 9.522, 2, 0, 0,
		1, 0, 40.0, 4.0, 1, 0,
		1
	};
}

// Optional tail: Lq, L_mr, V_msc_max, i_feedback, L_ls, R_kd, L_kd, R_kq, L_kq, T_dc_source
std::vector<double> withTail(std::vector<double> tail) {
	std::vector<double> p = basePlant();
	p.insert(p.end(), tail.begin(), tail.end());
	return p;
}

}  // namespace

// An all-zero optional tail is the 33-parameter model.
TEST(WT4plantOptions, ZeroTailMatchesBaseModel) {
	WT4plant a("A", "AC1", basePlant(), baseControls());
	WT4plant b("B", "AC1", withTail(std::vector<double>(9, 0.0)), baseControls());
	a.solveEquilibrium();
	a.computeABCD();
	b.solveEquilibrium();
	b.computeABCD();
	ASSERT_EQ(a.numberOfStates(), b.numberOfStates());
	for (double f : { 1.0, 20.0, 150.0, 900.0 }) {
		const auto ya = a.compute_y_parameters(f);
		const auto yb = b.compute_y_parameters(f);
		for (int r = 0; r < 2; ++r)
			for (int c = 0; c < 2; ++c)
				EXPECT_NEAR(std::abs(ya[r][c] - yb[r][c]), 0.0, 1e-9 * (1.0 + std::abs(ya[r][c]))) << f;
	}
}

// Filters, as in the PSCAD example (filter_params, one slot per filter: 0 or 1, T, zeta, f, shape)
std::vector<double> pscadFilters() {
	return {
		0,                                  // pll_voltage: raw
		1, 0, 0.5, 600, 1,                  // ff_voltage_d: high-reject 600 Hz
		1, 0, 0.9, 600, 1,                  // ff_voltage_q
		1, 0, 0.9, 360, 1,                  // grid_current: high-reject 360 Hz
		1, 0.02, 0, 0, 0,                   // power_meter: first order 20 ms
		1, 1.0 / 50.0, 0, 0, 2,             // voltage_meter: one-cycle moving average
		1, 0.01, 0.005, 0, 3,               // dc_voltage: lead-lag
		1, 0.002, 0, 0, 0,                  // modulation_dc
		1, 0, 0.7071, 540, 0,               // machine_voltage: 2nd-order low-pass
		1, 0, 0.7071, 540, 0                // machine_current
	};
}

// Without filter_params (or with every slot off) the model is the f_meas model.
TEST(WT4plantOptions, FiltersOffIsTheOriginalModel) {
	WT4plant a("A", "AC1", basePlant(), baseControls());
	WT4plant b("B", "AC1", basePlant(), baseControls(), std::vector<double>(10, 0.0));
	a.solveEquilibrium();
	a.computeABCD();
	b.solveEquilibrium();
	b.computeABCD();
	ASSERT_EQ(a.numberOfStates(), b.numberOfStates());
	const auto ya = a.compute_y_parameters(100.0);
	const auto yb = b.compute_y_parameters(100.0);
	EXPECT_NEAR(std::abs(ya[0][0] - yb[0][0]), 0.0, 1e-9 * std::abs(ya[0][0]));
}

// Every option on (salient machine with damper windings, reactor, terminal-current loop, all filter shapes):
// the equilibrium solves (ODE residual check inside), the state count adds up, the admittance is finite.
TEST(WT4plantOptions, AllOptionsSolve) {
	std::vector<double> plant = withTail({ 0.0003, 0.00005, 900.0, 1, 0.00002, 0.013, 0.0004, 0.044, 0.0007 });
	plant[14] = 1.0;   // k_ff on
	WT4plant wt("B", "AC1", plant, baseControls(), pscadFilters());
	ASSERT_NO_THROW(wt.solveEquilibrium());
	ASSERT_NO_THROW(wt.computeABCD());
	// base 19 + damper branch 4; filters: ff 2+2, current 4x2, PQ 2, RMS 96 (48 delay sections), DC 1, mod 1, machine 2x2 + 2x2;
	// damper windings 2; the f_meas filters are replaced
	WT4plant base("A", "AC1", basePlant(), baseControls(), std::vector<double>(10, 0.0));
	EXPECT_EQ(wt.numberOfStates(), base.numberOfStates() - 10 + 4 + 8 + 2 + 96 + 1 + 1 + 8 + 2);
	for (double f : { 1.0, 60.0, 500.0 }) {
		const auto y = wt.compute_y_parameters(f);
		for (const auto& row : y)
			for (const auto& v : row)
				EXPECT_TRUE(std::isfinite(v.real()) && std::isfinite(v.imag())) << f;
	}
}

TEST(WT4plantOptions, RejectsBadFilters) {
	std::vector<double> f = pscadFilters();
	f[1 + 3] = 0.0;   // ff_voltage_d high-reject without a frequency
	EXPECT_THROW(WT4plant("C", "AC1", basePlant(), baseControls(), f), std::invalid_argument);
	std::vector<double> plant = withTail({ 0, 0, 0, 1, 0, 0, 0, 0, 0 });   // terminal-current loop
	EXPECT_THROW(WT4plant("C", "AC1", plant, baseControls(), { 1, 0.01, 0, 0, 0 }), std::invalid_argument);
}

TEST(WT4plantOptions, RejectsTooManyParameters) {
	std::vector<double> p = withTail(std::vector<double>(16, 0.0));
	p.insert(p.end(), { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 });   // 55 values, 54 is the most (pitch_speed_gain, P_aero_max_pu, pitch_rate_deg_s, R_mr, S_rated_VA)
	EXPECT_THROW(WT4plant("C", "AC1", p, baseControls()), std::invalid_argument);
}

TEST(WT4plantOptions, MachineSideResistanceNeedsMscMode1) {
	std::vector<double> p = withTail(std::vector<double>(16, 0.0));
	p.insert(p.end(), { 0.0, 0.0, 0.0, 0.0005 });   // R_mr with msc_mode 0
	EXPECT_THROW(WT4plant("C", "AC1", p, baseControls()), std::invalid_argument);
}

TEST(WT4plantOptions, RejectsNegativeOptions) {
	EXPECT_THROW(WT4plant("D", "AC1", withTail({ -1e-4, 0, 0, 0, 0, 0, 0, 0, 0 }), baseControls()), std::invalid_argument);
}

// T_dc_source: the machine side is replaced in the DC link by a lagged constant-power source (PSCAD W1d).
// Same operating point; the admittance changes only where the machine side and the DC loop act.
TEST(WT4plantOptions, DcSourceMode) {
	WT4plant a("A", "AC1", basePlant(), baseControls());
	WT4plant b("B", "AC1", withTail({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.5 }), baseControls());
	a.solveEquilibrium();
	a.computeABCD();
	b.solveEquilibrium();
	b.computeABCD();
	EXPECT_EQ(b.numberOfStates(), a.numberOfStates() + 1);
	EXPECT_NEAR(a.pitchDegrees(), b.pitchDegrees(), 1e-9);
	const auto y_lo_a = a.compute_y_parameters(2.0);
	const auto y_lo_b = b.compute_y_parameters(2.0);
	EXPECT_GT(std::abs(y_lo_a[0][0] - y_lo_b[0][0]), 1e-3 * std::abs(y_lo_a[0][0]));
	const auto y_hi_a = a.compute_y_parameters(1500.0);
	const auto y_hi_b = b.compute_y_parameters(1500.0);
	for (int r = 0; r < 2; ++r)
		for (int c = 0; c < 2; ++c)
			EXPECT_NEAR(std::abs(y_hi_a[r][c] - y_hi_b[r][c]), 0.0, 0.02 * std::abs(y_hi_a[r][c]));
	EXPECT_THROW(WT4plant("C", "AC1", withTail({ 0, 0, 0, 0, 0, 0, 0, 0, 0, -1 }), baseControls()), std::invalid_argument);
}

// msc_mode 1 (PSCAD Machin_Side_Ctrl): stator-voltage PLL frame, machine-side filter, separate q gains.
// The equilibrium solves (ODE residual check inside), the terminal voltage sits at its reference and the
// admittance is finite; a wrong configuration is rejected.
TEST(WT4plantOptions, PscadMachineSide) {
	// tail: Lq .. L_kq (9), T_dc_source, msc_mode, Cf_m, Rdamp_m, Ldamp_m, Cdamp_m, L_dec_m
	std::vector<double> plant = withTail({ 0.0003, 0.00075, 900.0, 1, 0.00002, 0.013, 0.0004, 0.044, 0.0007,
		0.0, 1.0, 41.696e-6, 13.412, 3.75e-3, 20.848e-6, 0.335e-3 });
	plant[14] = 1.0;   // k_ff on
	std::vector<double> ctrl = baseControls();
	const std::vector<double> extra = { 1, 0, 50.0, 700.0, 1, 0,     // pll_machine (rad/s per rad)
		1, 0, 0.19044, 19.0, 1, 0 };                                // msc_q
	ctrl.insert(ctrl.end(), extra.begin(), extra.end());
	std::vector<double> filters = pscadFilters();
	// machine_voltage_q (high-reject 300 Hz), machine_voltage_meter (moving average over one machine cycle)
	const std::vector<double> mf = { 1, 0, 0.9, 300, 1, 1, 1.0 / 30.0, 0, 0, 2 };
	filters.insert(filters.end(), mf.begin(), mf.end());
	WT4plant wt("P", "AC1", plant, ctrl, filters);
	ASSERT_NO_THROW(wt.solveEquilibrium());
	ASSERT_NO_THROW(wt.computeABCD());
	WT4plant mode0("M", "AC1", withTail({ 0.0003, 0.00075, 900.0, 1, 0.00002, 0.013, 0.0004, 0.044, 0.0007 }),
		baseControls(), pscadFilters());
	// + PLL angle and integrator, terminal voltage and reactor current (4), filter damper (4),
	// machine_voltage_q (2), RMS meter (96)
	EXPECT_EQ(wt.numberOfStates(), mode0.numberOfStates() + 2 + 4 + 4 + 2 + 96);
	for (double f : { 1.0, 7.0, 60.0, 500.0 }) {
		const auto y = wt.compute_y_parameters(f);
		for (const auto& row : y)
			for (const auto& v : row)
				EXPECT_TRUE(std::isfinite(v.real()) && std::isfinite(v.imag())) << f;
	}
	// configuration errors
	std::vector<double> no_cf = plant;
	no_cf[44] = 0.0;   // Cf_m
	EXPECT_THROW(WT4plant("A", "AC1", no_cf, ctrl, filters), std::invalid_argument);
	EXPECT_THROW(WT4plant("B", "AC1", plant, baseControls(), filters), std::invalid_argument);   // no pll_machine
	std::vector<double> mode0_plant = plant;
	mode0_plant[43] = 0.0;
	EXPECT_THROW(WT4plant("C", "AC1", mode0_plant, ctrl, filters), std::invalid_argument);   // msc_mode 0 with mode-1 parts
	mode0_plant[43] = 2.0;
	EXPECT_THROW(WT4plant("D", "AC1", mode0_plant, ctrl, filters), std::invalid_argument);   // msc_mode 0 or 1
}

TEST(WT4plantOptions, PeriodicLinearisation) {
	WT4plant wt("A", "AC1", basePlant(), baseControls(), std::vector<double>(10, 0.0));
	ASSERT_NO_THROW(wt.solveEquilibrium());
	wt.computeABCD();
	// the harmonic balance of this plant converges up to about 1 % ripple
	// 0.5 % ripple: the harmonic balance of this plant does not converge at 3 %
	hssChecks(wt, 0.005 * 690.0 * std::sqrt(2.0 / 3.0), 1e-8);
}

// The rating stays the input's; a dispatch above it and a JSON reference that the plant overrides are reported.
TEST(WT4plantOptions, RatingAndIgnoredReferenceWarn) {
	std::vector<double> ctrl = baseControls();
	ctrl[11] = 1000.0;   // dc_voltage ref; the plant uses Vdc = 1200 V
	testing::internal::CaptureStderr();
	WT4plant wt("A", "AC1", basePlant(), ctrl);
	const std::string construct = testing::internal::GetCapturedStderr();
	EXPECT_NE(construct.find("dc_voltage"), std::string::npos) << construct;
	EXPECT_DOUBLE_EQ(wt.parameters().Vdc, 1200.0);
	testing::internal::CaptureStderr();
	wt.update_operating_point(690.0 * std::sqrt(2.0 / 3.0), 0.0, 1.2 * 2.14e6, 0.0, 0.0, 0.0);
	const std::string dispatch = testing::internal::GetCapturedStderr();
	EXPECT_NE(dispatch.find("[WARN]"), std::string::npos) << dispatch;
}

// S_rated_VA (index 53): base of the current limit, independent of Pref and Qref; absent or equal to
// hypot(Pref, Qref) gives the same model.
TEST(WT4plantOptions, RatedPowerParameter) {
	auto withRating = [](double s_rated) {
		std::vector<double> p = withTail(std::vector<double>(20, 0.0));
		p.push_back(s_rated);
		return p;
	};
	EXPECT_EQ(withRating(0.0).size(), 54u);
	WT4plant a("A", "AC1", basePlant(), baseControls());
	WT4plant b("B", "AC1", withRating(2.14e6), baseControls());
	WT4plant z("Z", "AC1", withRating(0.0), baseControls());
	for (WT4plant* wt : { &a, &b, &z }) {
		ASSERT_NO_THROW(wt->solveEquilibrium());
		wt->computeABCD();
	}
	for (double f : { 1.0, 50.0, 500.0 }) {
		const auto ya = a.compute_y_parameters(f);
		for (WT4plant* wt : { &b, &z }) {
			const auto y = wt->compute_y_parameters(f);
			for (int r = 0; r < 2; ++r)
				for (int c = 0; c < 2; ++c)
					EXPECT_NEAR(std::abs(y[r][c] - ya[r][c]), 0.0, 1e-9 * (1.0 + std::abs(ya[r][c]))) << f;
		}
	}
	// 2.14 MW on a 1 MVA rating: 2.14 pu current above the 1.5 pu limit
	WT4plant small("S", "AC1", withRating(1.0e6), baseControls());
	EXPECT_THROW(small.solveEquilibrium(), std::runtime_error);
	EXPECT_THROW(WT4plant("N", "AC1", withRating(-1.0), baseControls()), std::invalid_argument);
	// the over-rating warning compares with S_rated_VA, not with the input Pref
	WT4plant big("G", "AC1", withRating(3.0e6), baseControls());
	const double vm = 690.0 * std::sqrt(2.0 / 3.0);
	testing::internal::CaptureStderr();
	big.update_operating_point(vm, 0.0, 2.9e6, 0.0, 0.0, 0.0);
	EXPECT_EQ(testing::internal::GetCapturedStderr().find("[WARN]"), std::string::npos);
	testing::internal::CaptureStderr();
	big.update_operating_point(vm, 0.0, 3.1e6, 0.0, 0.0, 0.0);
	EXPECT_NE(testing::internal::GetCapturedStderr().find("[WARN]"), std::string::npos);
}

// Data of src/examples/example_WT3_plant.cpp (2 MW, 33 kV, 60 Hz).
static std::vector<double> wt3Plant() {
	return {
		2.0e6, 0.0, 33000.0, 60.0, 0.0, 1450.0,
		2.5e6, 900.0, 690.0,
		0.0054, 0.00607, 0.298, 4.5, 0.10, 0.11, 0.05, 0.02,
		0.391, 6.0, 0.0001, 1.2, 0.3, 7200.0e-6, 192.0e-6, 631.0e-6,
		300.0, 46.0, 1.225, 11.0, 3.0, 25.0, 0.0, 25.0, 12.0,
		0.025, 0.013, 0.013, 0.005, 1.2, 1.15
	};
}

static std::vector<double> wt3Controls() {
	return {
		1, 0, 500.0, 2000.0, 1, 0,
		1, 0, 200.0, 2000.0, 1, 0,
		1, 0, 2.0, 200.0, 1, 1,
		1, 0, 1.0, 10.0, 1, 0,
		1, 0, 2.0, 200.0, 2, 0, 0,
		1, 0, 2.0, 100.0, 1, 1,
		1, 0, 2.0, 40.0, 1, 0,
		0,
		1, 0, 2.0, 80.0, 1, 0,
		1, 0, 2.0, 200.0, 1, 0,
		1, 0, 400.0, 400000.0, 1, 0,
		1
	};
}

// The convergence target of WT3plant::solveEquilibrium: |F_i| <= 1e-6 max(1, |x_i|), or the round-off of row i
// (4 eps times its largest term |A_ij| max(1, |x_j|)) where that is larger.
static void expectWt3Converged(const Eigen::VectorXd& F, const Eigen::VectorXd& x, const Eigen::MatrixXd& A) {
	const Eigen::VectorXd size = x.cwiseAbs().cwiseMax(1.0);
	for (int i = 0; i < F.size(); ++i) {
		const double floor_i = 4.0 * std::numeric_limits<double>::epsilon()
			* (A.row(i).cwiseAbs().transpose().cwiseProduct(size)).maxCoeff();
		EXPECT_LE(std::abs(F(i)), std::max(1e-6 * size(i), floor_i)) << "state " << i;
	}
}

// Part load on the pitch stop: benchmarking/PSCAD/pscad_wt3/harmony/t2.json (0.92 MW of 2 MW, 7.28 m/s, control_mode 1).
// At speed_pu the wind is short of the shaft power at pitch 0, so the pitch PI sits on its lower stop and the
// rotor speed settles below speed_pu. The equilibrium must be fully converged (no warning).
TEST(WT3plant, PartLoadOnPitchStopConverges) {
	const std::vector<double> plant = {
		923540.46, -66498.03, 33000.0, 60.0, -1.5707963267948966, 1450.0,
		2500000.0, 900.0, 690.0,
		0.0054, 0.00607, 0.298, 4.5, 0.1, 0.11, 0.05, 0.02,
		0.391, 6.0, 0.0001, 0.9275243, 0.3, 0.0075, 0.000192, 0.0,
		300.0, 46.0, 1.225, 7.28, 3.0, 25.0, 0.0, 25.0, 12.0,
		0.025, 0.013, 0.013, 0.005, 1.2, 1.15,
		0.0005, 0.02, 0.002, 1071428.5714285716, 1.0, 0.001, 2000000.0, 2000000.0, 0.0, 1e-05
	};
	const std::vector<double> controls = {
		1, 0, 500.0, 2000.0, 1, 0,      // pll_gsc
		1, 0, 200.0, 2000.0, 1, 0,      // pll_rsc
		1, 0, 2.0, 100.0, 1, 1,         // dc_voltage
		1, 0, 1.0, 10.0, 1, 0,          // gsc_q
		1, 0, 2.0, 100.0, 2, 0, 0,      // gsc
		1, 0, 2.0, 50.0, 1, 1,          // active_power
		1, 0, 2.0, 20.0, 1, 0,          // reactive_power
		1, 0, 0.5, 20.0, 1, 1,          // ac_voltage
		1, 0, 2.0, 40.0, 1, 0,          // rsc_d
		1, 0, 2.0, 100.0, 1, 0,         // rsc_q
		1, 0, 400.0, 1000.0, 1, 0,      // pitch
		1                               // decoupling
	};
	const std::vector<double> filters = {
		1, 0.0, 1.0, 600, 0,            // gsc_voltage
		1, 0.0, 1.0, 600, 0,            // gsc_current
		1, 0.0, 1.0, 500, 0,            // rotor_current
		1, 0.02, 0, 0, 0,               // gsc_reactive_power
		0,                              // dc_voltage
		1, 0.002, 0, 0, 0,              // modulation_dc
		1, 0.02, 0, 0, 0,               // rsc_power
		1, 1.0 / 60.0, 0, 0, 2          // rsc_voltage
	};
	WT3plant wt("WT3", "AC1", plant, controls, filters);
	testing::internal::CaptureStderr();
	ASSERT_NO_THROW(wt.solveEquilibrium());
	const std::string err = testing::internal::GetCapturedStderr();
	EXPECT_EQ(err.find("[WARN]"), std::string::npos) << err;
	EXPECT_DOUBLE_EQ(wt.pitchDegrees(), 0.0);
	const Eigen::VectorXd& x = wt.getEquilibriumState();
	const double vm = 33000.0 * std::sqrt(2.0 / 3.0);
	const Eigen::VectorXd u = (Eigen::VectorXd(2) << vm * std::cos(-1.5707963267948966), vm * std::sin(-1.5707963267948966)).finished();
	const Eigen::VectorXd F = wt.computeStateDerivatives(x, u);
	ASSERT_NO_THROW(wt.computeABCD());
	expectWt3Converged(F, x, wt.getA());
	for (double f : { 1.0, 55.0, 500.0 }) {
		const auto y = wt.compute_y_parameters(f);
		for (const auto& row : y)
			for (const auto& v : row)
				EXPECT_TRUE(std::isfinite(v.real()) && std::isfinite(v.imag())) << f;
	}
}

// A power-flow voltage away from Vll_rms moves the terminal voltage only: the unit transformer keeps its
// nominal ratios, and the equilibrium at that voltage is a steady state of the model.
TEST(WT3plant, OperatingVoltageKeepsTransformerRatio) {
	WT3plant wt("WT3", "AC1", wt3Plant(), wt3Controls());
	const double n2 = wt.parameters().n2;
	const double n3 = wt.parameters().n3;
	EXPECT_NEAR(n2, 33000.0 / 690.0, 1e-12 * n2);
	EXPECT_NEAR(n3, 33000.0 / 900.0, 1e-12 * n3);
	const double vm = 0.98 * 33000.0 * std::sqrt(2.0 / 3.0);
	wt.update_operating_point(vm, 0.0, 2.0e6, 0.0, 0.0, 0.0);
	EXPECT_DOUBLE_EQ(wt.parameters().n2, n2);
	EXPECT_DOUBLE_EQ(wt.parameters().n3, n3);
	EXPECT_DOUBLE_EQ(wt.parameters().Vhv, 33000.0);
	EXPECT_DOUBLE_EQ(wt.parameters().Vm, vm);
	ASSERT_NO_THROW(wt.solveEquilibrium());
	const Eigen::VectorXd& x = wt.getEquilibriumState();
	const Eigen::VectorXd u = (Eigen::VectorXd(2) << vm, 0.0).finished();
	const Eigen::VectorXd F = wt.computeStateDerivatives(x, u);
	ASSERT_NO_THROW(wt.computeABCD());
	expectWt3Converged(F, x, wt.getA());
	for (double f : { 1.0, 50.0, 500.0 }) {
		const auto y = wt.compute_y_parameters(f);
		for (const auto& row : y)
			for (const auto& v : row)
				EXPECT_TRUE(std::isfinite(v.real()) && std::isfinite(v.imag())) << f;
	}
}
