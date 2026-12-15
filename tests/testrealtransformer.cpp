#include <gtest/gtest.h>
#include <array>

#include "Elements/Transformer/Transformer_real.h"
#include "Elements/Transformer/Transformer_Y_Y_real.h"
#include "Elements/Transformer/Transformer_Y_Delta_real.h"
#include "Elements/Transformer/Transformer_Delta_Y_real.h"
#include "Elements/Transformer/Transformer_Delta_Delta_real.h"
#include "Elements/Transformer/Transformer_classic.h"
#include "Elements/Transformer/Transformer_Y_Y.h"
#include "Elements/Transformer/Transformer_Y_Delta.h"
#include "Elements/Transformer/Transformer_Delta_Y.h"
#include "Elements/Transformer/Transformer_Delta_Delta.h"
#include "json/component_builder.h"
#include "core/Constants.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

class TestTransformerReal : public testing::Test {};

namespace {

MatrixXcd toEigenY(const std::vector<std::vector<std::complex<double>>>& y) {
	const int n = static_cast<int>(y.size());
	MatrixXcd M(n, n);
	for (int i = 0; i < n; ++i) {
		for (int j = 0; j < n; ++j) {
			M(i, j) = y[static_cast<size_t>(i)][static_cast<size_t>(j)];
		}
	}
	return M;
}

struct RealParams {
	double Rp = 4.3218;
	double Lp = 0.0;
	double Rs = 0.7938;
	double Ls = 0.084225;
	double Rm = 0.0;
	double Lm = 0.0;
	double a = 2.0;
	double phi = 0.0;
	bool hasMagnetizing = false;

	std::vector<double> values() const {
		if (hasMagnetizing) {
			return { Rp, Lp, Rs, Ls, Rm, Lm, a, phi };
		}
		return { Rp, Lp, Rs, Ls, a, phi };
	}
};

// Physical complex ratio k = a exp(jφ): e_p = k e_s, i_p' = -i_s / conj(k) (power invariant ideal stage).
// Y11 and Y22 use |k|^2 = a^2; Y12 = -k / D, Y21 = -conj(k) / D. (The former k^2 form with Y21 = Y12 is
// not passive for φ != 0.)
void scalarY(const RealParams& p, double freq,
	std::complex<double>& Y11, std::complex<double>& Y12, std::complex<double>& Y21, std::complex<double>& Y22) {
	const std::complex<double> w = 2.0 * M_PI * freq * std::complex<double>(0.0, 1.0);
	const std::complex<double> Zp = p.Rp + p.Lp * w;
	const std::complex<double> Zs = p.Rs + p.Ls * w;
	std::complex<double> Ym = 0.0;
	if (p.hasMagnetizing) {
		Ym = 1.0 / p.Rm + 1.0 / (w * p.Lm);
	}
	const std::complex<double> aval = p.a * std::exp(std::complex<double>(0.0, p.phi));
	const double a2 = p.a * p.a;
	const std::complex<double> a2Zs = a2 * Zs;
	Y11 = 1.0 / (Zp + 1.0 / (Ym + 1.0 / a2Zs));
	Y12 = -aval / (Zp + a2Zs * (Ym * Zp + 1.0));
	Y21 = -std::conj(aval) / (Zp + a2Zs * (Ym * Zp + 1.0));
	Y22 = 1.0 / (Zs + 1.0 / (a2 * (Ym + 1.0 / Zp)));
}

MatrixXcd expectedYY(const RealParams& p, double freq, int pins) {
	std::complex<double> Y11, Y12, Y21, Y22;
	scalarY(p, freq, Y11, Y12, Y21, Y22);
	MatrixXcd Y = MatrixXcd::Zero(2 * pins, 2 * pins);
	for (int i = 0; i < pins; ++i) {
		Y(i, i) = Y11;
		Y(i, pins + i) = Y12;
		Y(pins + i, i) = Y21;
		Y(pins + i, pins + i) = Y22;
	}
	return Y;
}

void paperTvTi(Matrix3cd& Tv, Matrix3cd& Ti) {
	Tv << 1.0, -1.0, 0.0,
		0.0, 1.0, -1.0,
		-1.0, 0.0, 1.0;
	Tv /= std::sqrt(3.0);
	Ti << 1.0, 0.0, -1.0,
		-1.0, 1.0, 0.0,
		0.0, -1.0, 1.0;
	Ti /= std::sqrt(3.0);
}

MatrixXcd connectionTransform(const MatrixXcd& Yyy, bool deltaPrimary, bool deltaSecondary) {
	Matrix3cd Tv, Ti;
	paperTvTi(Tv, Ti);
	const Matrix3cd I = Matrix3cd::Identity();
	MatrixXcd N1 = MatrixXcd::Zero(6, 6);
	MatrixXcd N2 = MatrixXcd::Zero(6, 6);
	N1.block<3, 3>(0, 0) = deltaPrimary ? Ti : I;
	N1.block<3, 3>(3, 3) = deltaSecondary ? Ti : I;
	N2.block<3, 3>(0, 0) = deltaPrimary ? Tv : I;
	N2.block<3, 3>(3, 3) = deltaSecondary ? Tv : I;
	return N1 * Yyy * N2;
}

JSON realTransformerJson(const std::string& type, const RealParams& p, bool magnetizingInJson = false) {
	JSON values = {
		{"R_primary", p.Rp},
		{"L_primary", p.Lp},
		{"R_secondary", p.Rs},
		{"L_secondary", p.Ls},
		{"turns_ratio", p.a},
		{"phase_shift", p.phi}
	};
	if (magnetizingInJson) {
		values["R_magnetizing"] = p.Rm;
		values["L_magnetizing"] = p.Lm;
	}
	return {
		{"id", "T1"},
		{"location", "AC1"},
		{"type", type},
		{"pins", 3},
		{"values", values}
	};
}

}  // namespace

TEST_F(TestTransformerReal, TestConstructor) {
	RealParams p;
	p.Lp = 0.45856;
	p.Rm = 1.0804e+06;
	p.Lm = 2e-3;
	p.hasMagnetizing = true;
	Transformer_real transformer("T1", "AC1", 1, p.values());

	EXPECT_EQ(transformer.getTurnsRatio(), 2.0);
	EXPECT_EQ(transformer.getPhaseShift(), 0.0);
	EXPECT_EQ(transformer.getPhaseLag(), 0.0);
	EXPECT_EQ(transformer.getResistance(0), 4.3218);
	EXPECT_EQ(transformer.getInductance(0), 0.45856);
	EXPECT_EQ(transformer.getResistance(1), 0.7938);
	EXPECT_EQ(transformer.getInductance(1), 0.084225);
	EXPECT_EQ(transformer.getResistance(2), 1.0804e+06);
	EXPECT_EQ(transformer.getInductance(2), 2e-3);
}

TEST_F(TestTransformerReal, TestTransformerYYConstructor) {
	TransformerYY_real transformerYY("T3", "AC1", 3, RealParams{}.values());

	EXPECT_EQ(transformerYY.getTurnsRatio(), 2.0);
	EXPECT_EQ(transformerYY.getPhaseShift(), 0.0);
	EXPECT_EQ(transformerYY.getResistance(0), 4.3218);
	EXPECT_EQ(transformerYY.getInductance(0), 0.0);
	EXPECT_EQ(transformerYY.getResistance(1), 0.7938);
	EXPECT_EQ(transformerYY.getInductance(1), 0.084225);
}

TEST_F(TestTransformerReal, YMatrixMatchesPaperEq2) {
	RealParams p;
	p.phi = M_PI / 6.0;
	TransformerYY_real transformer("Tyy", "AC1", 3, p.values());
	const double freq = 1500.0;
	const MatrixXcd y = toEigenY(transformer.compute_y_parameters(freq));
	// Three phases: the shift is made by the windings. The positive sequence is the paper's two-port with
	// k = a exp(jφ), the negative sequence has -φ, the zero sequence no shift; the 6x6 matrix is reciprocal.
	std::complex<double> Y11, Y12, Y21, Y22;
	scalarY(p, freq, Y11, Y12, Y21, Y22);
	RealParams p0 = p;
	p0.phi = 0.0;
	std::complex<double> Z11, Z12, Z21, Z22;
	scalarY(p0, freq, Z11, Z12, Z21, Z22);
	const std::complex<double> al = std::polar(1.0, 2.0 * M_PI / 3.0);
	Vector3cd ePos, eNeg, eZero;
	ePos << 1.0, al * al, al;
	eNeg << 1.0, al, al * al;
	eZero << 1.0, 1.0, 1.0;
	auto seq = [&](const Vector3cd& e, int r0, int c0) {
		return (e.adjoint() * y.block<3, 3>(r0, c0) * e)(0, 0) / 3.0;
	};
	const double tol = 1e-9 * std::abs(Y12);
	EXPECT_NEAR(std::abs(seq(ePos, 0, 0) - Y11), 0.0, tol);
	EXPECT_NEAR(std::abs(seq(ePos, 0, 3) - Y12), 0.0, tol);
	EXPECT_NEAR(std::abs(seq(ePos, 3, 0) - Y21), 0.0, tol);
	EXPECT_NEAR(std::abs(seq(ePos, 3, 3) - Y22), 0.0, tol);
	EXPECT_NEAR(std::abs(seq(eNeg, 0, 3) - Y21), 0.0, tol);    // -φ: Y12(-) = -a exp(-jφ) / D
	EXPECT_NEAR(std::abs(seq(eNeg, 3, 0) - Y12), 0.0, tol);
	EXPECT_NEAR(std::abs(seq(eZero, 0, 3) - Z12), 0.0, tol);   // zero sequence: ratio a, no shift
	EXPECT_NEAR(std::abs(seq(eZero, 3, 0) - Z21), 0.0, tol);
	EXPECT_LT((y - y.transpose()).norm(), 1e-9 * y.norm());
	// without a shift: the per-phase matrix of eq. (2)
	TransformerYY_real plain("Tyy0", "AC1", 3, p0.values());
	EXPECT_TRUE(toEigenY(plain.compute_y_parameters(freq)).isApprox(expectedYY(p0, freq, 3), 1e-9));
}

// A phase-shifting transformer of R, L windings is passive: Hermitian part of Y positive semidefinite,
// Y11 independent of φ, |Y12| = |Y21|.
TEST_F(TestTransformerReal, PhaseShiftModelIsPassive) {
	RealParams p;
	p.Lp = 0.05;
	p.Rm = 2.0e4;
	p.Lm = 30.0;
	p.hasMagnetizing = true;
	RealParams p0 = p;
	p.phi = M_PI / 6.0;
	Transformer_real t("Tps", "AC1", 1, p.values());
	Transformer_real t0("T0", "AC1", 1, p0.values());
	for (double freq : { 1.0, 55.0, 1500.0 }) {
		const MatrixXcd y = toEigenY(t.compute_y_parameters(freq));
		const MatrixXcd y0 = toEigenY(t0.compute_y_parameters(freq));
		const MatrixXcd H = 0.5 * (y + y.adjoint());
		const double minEig = Eigen::SelfAdjointEigenSolver<MatrixXcd>(H).eigenvalues().minCoeff();
		EXPECT_GE(minEig, -1e-12 * y.norm()) << freq;
		EXPECT_NEAR(std::abs(y(0, 0) - y0(0, 0)), 0.0, 1e-12 * std::abs(y0(0, 0))) << freq;
		EXPECT_NEAR(std::abs(y(0, 1)), std::abs(y(1, 0)), 1e-12 * std::abs(y(0, 1))) << freq;
		// Y12 is the φ = 0 value turned by +φ
		EXPECT_NEAR(std::abs(y(0, 1) - y0(0, 1) * std::polar(1.0, p.phi)), 0.0, 1e-12 * std::abs(y0(0, 1))) << freq;
	}
}

TEST_F(TestTransformerReal, MagnetizingBranchMatchesPaperYm) {
	RealParams p;
	p.Rm = 1.0e4;
	p.Lm = 0.1;
	p.hasMagnetizing = true;
	Transformer_real transformer("Tm", "AC1", 1, p.values());
	const double freq = 50.0;
	const MatrixXcd y = toEigenY(transformer.compute_y_parameters(freq));
	EXPECT_TRUE(y.isApprox(expectedYY(p, freq, 1), 1e-9));

	RealParams openMagnetizing = p;
	openMagnetizing.hasMagnetizing = false;
	Transformer_real noYm("T0", "AC1", 1, openMagnetizing.values());
	const MatrixXcd yOpen = toEigenY(noYm.compute_y_parameters(freq));
	EXPECT_FALSE(y.isApprox(yOpen, 1e-6));
}

TEST_F(TestTransformerReal, PhaseShiftUsesPaperSign) {
	RealParams p;
	p.phi = M_PI / 3.0;
	Transformer_real transformer("Tphi", "AC1", 1, p.values());
	const double freq = 50.0;
	const MatrixXcd y = toEigenY(transformer.compute_y_parameters(freq));
	EXPECT_TRUE(y.isApprox(expectedYY(p, freq, 1), 1e-9));

	RealParams flipped = p;
	flipped.phi = -p.phi;
	EXPECT_FALSE(y.isApprox(expectedYY(flipped, freq, 1), 1e-6));
}

TEST_F(TestTransformerReal, YDeltaMatchesPaperEq9) {
	const RealParams p;
	const double freq = 1500.0;
	TransformerYY_real yy("Tyy", "AC1", 3, p.values());
	TransformerYDelta_real yd("Tyd", "AC1", 3, p.values());
	const MatrixXcd yyy = toEigenY(yy.compute_y_parameters(freq));
	const MatrixXcd yyd = toEigenY(yd.compute_y_parameters(freq));
	EXPECT_TRUE(yyd.isApprox(connectionTransform(yyy, false, true), 1e-9));
}

TEST_F(TestTransformerReal, DeltaYMatchesPaperEq11) {
	const RealParams p;
	const double freq = 1500.0;
	TransformerYY_real yy("Tyy", "AC1", 3, p.values());
	TransformerDeltaY_real dy("Tdy", "AC1", 3, p.values());
	const MatrixXcd yyy = toEigenY(yy.compute_y_parameters(freq));
	const MatrixXcd ydy = toEigenY(dy.compute_y_parameters(freq));
	EXPECT_TRUE(ydy.isApprox(connectionTransform(yyy, true, false), 1e-9));
}

TEST_F(TestTransformerReal, DeltaDeltaMatchesPaperEq12) {
	const RealParams p;
	const double freq = 1500.0;
	TransformerYY_real yy("Tyy", "AC1", 3, p.values());
	TransformerDeltaDelta_real dd("Tdd", "AC1", 3, p.values());
	const MatrixXcd yyy = toEigenY(yy.compute_y_parameters(freq));
	const MatrixXcd ydd = toEigenY(dd.compute_y_parameters(freq));
	EXPECT_TRUE(ydd.isApprox(connectionTransform(yyy, true, true), 1e-9));
}

TEST_F(TestTransformerReal, ClassicConnectionsUseSameTvTi) {
	const std::vector<double> values = { 1.0, 1.0e-3, 2.0, 2.0e-3, 0.5e-3 };
	const double freq = 1500.0;
	TransformerYY yy("Tyy", "AC1", 3, values);
	TransformerYDelta yd("Tyd", "AC1", 3, values);
	TransformerDeltaY dy("Tdy", "AC1", 3, values);
	TransformerDeltaDelta dd("Tdd", "AC1", 3, values);
	const MatrixXcd yyy = toEigenY(yy.compute_y_parameters(freq));
	EXPECT_TRUE(toEigenY(yd.compute_y_parameters(freq)).isApprox(connectionTransform(yyy, false, true), 1e-9));
	EXPECT_TRUE(toEigenY(dy.compute_y_parameters(freq)).isApprox(connectionTransform(yyy, true, false), 1e-9));
	EXPECT_TRUE(toEigenY(dd.compute_y_parameters(freq)).isApprox(connectionTransform(yyy, true, true), 1e-9));
}

TEST_F(TestTransformerReal, PowerFlowWritesPhaseShift) {
	RealParams p;
	p.phi = 0.25;
	Transformer_real transformer("T1", "AC1", 1, p.values());
	std::map<std::string, double> branch;
	std::map<std::string, double> global{ {"omega", 2.0 * M_PI * 50.0}, {"ACZbase", 1.0} };
	transformer.computePowerFlow(branch, global);
	EXPECT_NEAR(branch.at("shift"), p.phi, 1e-12);
	EXPECT_NEAR(branch.at("angle"), p.phi * 180.0 / M_PI, 1e-9);   // the OPF branch angle, degrees
}

TEST_F(TestTransformerReal, ConnectionRequiresThreePins) {
	EXPECT_THROW(
		TransformerYDelta_real("Tyd", "AC1", 1, RealParams{}.values()),
		std::invalid_argument);
}

TEST_F(TestTransformerReal, JsonBuildsRealConnectionsAndMagnetizing) {
	RealParams p;
	auto yy = ComponentBuilder::buildFromJSON(realTransformerJson("transformer_yy_real", p), 0);
	auto yd = ComponentBuilder::buildFromJSON(realTransformerJson("transformer_ydelta_real", p), 0);
	auto dy = ComponentBuilder::buildFromJSON(realTransformerJson("transformer_deltay_real", p), 0);
	auto dd = ComponentBuilder::buildFromJSON(realTransformerJson("transformer_deltadelta_real", p), 0);
	EXPECT_NE(dynamic_cast<TransformerYY_real*>(yy.get()), nullptr);
	EXPECT_NE(dynamic_cast<TransformerYDelta_real*>(yd.get()), nullptr);
	EXPECT_NE(dynamic_cast<TransformerDeltaY_real*>(dy.get()), nullptr);
	EXPECT_NE(dynamic_cast<TransformerDeltaDelta_real*>(dd.get()), nullptr);

	RealParams mag = p;
	mag.Rm = 1.0804e6;
	mag.Lm = 2e-3;
	mag.hasMagnetizing = true;
	auto withYm = ComponentBuilder::buildFromJSON(
		realTransformerJson("transformer_real", mag, true), 0);
	auto* real = dynamic_cast<Transformer_real*>(withYm.get());
	ASSERT_NE(real, nullptr);
	EXPECT_EQ(real->getResistance(2), mag.Rm);
	EXPECT_EQ(real->getInductance(2), mag.Lm);

	JSON incomplete = realTransformerJson("transformer_real", p);
	incomplete["values"]["R_magnetizing"] = mag.Rm;
	EXPECT_THROW(ComponentBuilder::buildFromJSON(incomplete, 0), std::invalid_argument);
}

namespace {

// Kron reduction of the neutral node of the primary star: Y - Y u (u^T Y u)^-1 u^T Y, u = [1 1 1 0 0 0]
// (no current into the neutral). Independent of the P Y P form used by the model.
MatrixXcd floatPrimaryNeutral(const MatrixXcd& Y) {
	VectorXcd u = VectorXcd::Zero(6);
	u.head(3).setOnes();
	const std::complex<double> s = (u.transpose() * Y * u)(0, 0);
	return Y - (Y * u) * (u.transpose() * Y) / s;
}

MatrixXcd portStateSpaceY(const Element& e, double freq) {
	MatrixXd A, B, C, D;
	EXPECT_TRUE(e.portStateSpace(A, B, C, D));
	const std::complex<double> s(0.0, 2.0 * M_PI * freq);
	const MatrixXcd M = s * MatrixXcd::Identity(A.rows(), A.cols()) - A.cast<std::complex<double>>();
	return C.cast<std::complex<double>>() * M.partialPivLu().solve(B.cast<std::complex<double>>()) + D.cast<std::complex<double>>();
}

}  // namespace

TEST_F(TestTransformerReal, FloatingNeutralIsKronReducedNeutral) {
	RealParams p;
	p.Lp = 0.05;
	p.Rm = 2.0e5;
	p.Lm = 60.0;
	p.hasMagnetizing = true;
	for (double freq : { 1.25, 30.0, 80.0, 1500.0 }) {
		TransformerYDelta_real grounded("Tg", "AC1", 3, p.values());
		TransformerYDelta_real floating("Tf", "AC1", 3, p.values());
		floating.setFloatingNeutral(true, false);
		const MatrixXcd yg = toEigenY(grounded.compute_y_parameters(freq));
		const MatrixXcd yf = toEigenY(floating.compute_y_parameters(freq));
		EXPECT_TRUE(yf.isApprox(floatPrimaryNeutral(yg), 1e-9)) << freq;
		// no zero-sequence current into the primary for any applied voltage
		EXPECT_LT((RowVectorXcd::Ones(3) * yf.topRows(3)).norm(), 1e-12 * yf.norm()) << freq;
		// the state-space port model (DQsym, MNA) gives the same admittance
		EXPECT_TRUE(portStateSpaceY(floating, freq).isApprox(yf, 1e-8)) << freq;
	}
	// positive sequence and OPF branch data unchanged
	TransformerYDelta_real grounded("Tg", "AC1", 3, p.values());
	TransformerYDelta_real floating("Tf", "AC1", 3, p.values());
	floating.setFloatingNeutral(true, false);
	std::map<std::string, double> bg, bf;
	std::map<std::string, double> global{ {"omega", 2.0 * M_PI * 50.0}, {"ACZbase", 1.0} };
	grounded.computePowerFlow(bg, global);
	floating.computePowerFlow(bf, global);
	for (const char* k : { "tap", "r", "x", "g_fr", "b_fr" })
		EXPECT_NEAR(bf.at(k), bg.at(k), 1e-9 * std::max(1.0, std::abs(bg.at(k)))) << k;
	// a delta winding has no neutral
	EXPECT_THROW(floating.setFloatingNeutral(false, true), std::invalid_argument);
}

// Y-Y with the primary neutral floating and the secondary grounded: the secondary still carries zero
// sequence through the magnetizing branch, so P Y P is not the Kron reduction (audit P3).
TEST_F(TestTransformerReal, FloatingNeutralYYIsKronReduced) {
	RealParams p;
	p.Lp = 0.05;
	p.Rm = 2.0e5;
	p.Lm = 60.0;
	p.hasMagnetizing = true;
	for (double freq : { 1.25, 55.0, 1500.0 }) {
		TransformerYY_real grounded("Tg", "AC1", 3, p.values());
		TransformerYY_real floating("Tf", "AC1", 3, p.values());
		floating.setFloatingNeutral(true, false);
		const MatrixXcd yg = toEigenY(grounded.compute_y_parameters(freq));
		const MatrixXcd yf = toEigenY(floating.compute_y_parameters(freq));
		EXPECT_TRUE(yf.isApprox(floatPrimaryNeutral(yg), 1e-9)) << freq;
		EXPECT_LT((RowVectorXcd::Ones(3) * yf.topRows(3)).norm(), 1e-12 * yf.norm()) << freq;
		// zero-sequence admittance seen from the secondary = magnetizing branch in series with Zs
		const std::complex<double> s(0.0, 2.0 * M_PI * freq);
		const std::complex<double> y0 = 1.0 / (p.Rs + s * p.Ls + 1.0 / (p.a * p.a * (1.0 / p.Rm + 1.0 / (s * p.Lm))));
		const std::complex<double> got = (RowVectorXcd::Ones(3) * yf.block(3, 3, 3, 3) * VectorXcd::Ones(3))(0, 0) / 3.0;
		EXPECT_NEAR(std::abs(got - y0), 0.0, 1e-9 * std::abs(y0)) << freq;
		EXPECT_TRUE(portStateSpaceY(floating, freq).isApprox(yf, 1e-8)) << freq;
	}
	// both neutrals floating: no zero sequence on either side
	TransformerYY_real both("Tb", "AC1", 3, p.values());
	both.setFloatingNeutral(true, false);
	both.setFloatingNeutral(false, true);
	const MatrixXcd yb = toEigenY(both.compute_y_parameters(55.0));
	EXPECT_LT((RowVectorXcd::Ones(3) * yb.bottomRows(3)).norm(), 1e-12 * yb.norm());
	EXPECT_LT((RowVectorXcd::Ones(3) * yb.topRows(3)).norm(), 1e-12 * yb.norm());
	EXPECT_TRUE(portStateSpaceY(both, 55.0).isApprox(yb, 1e-8));
}

// OPF branch: positive-sequence two-port, so all winding connections of the same data give the same
// series impedance and ratio; the shift is the vector group (audit P1).
TEST_F(TestTransformerReal, PowerFlowBranchSameForAllConnections) {
	RealParams p;
	p.Rp = 0.5; p.Lp = 0.05; p.Rs = 0.125; p.Ls = 0.0125; p.a = 2.0;
	std::map<std::string, double> global{ {"omega", 2.0 * M_PI * 50.0}, {"ACZbase", 1190.25} };
	TransformerYY_real yy("Tyy", "AC1", 3, p.values());
	TransformerYDelta_real yd("Tyd", "AC1", 3, p.values());
	TransformerDeltaY_real dy("Tdy", "AC1", 3, p.values());
	TransformerDeltaDelta_real dd("Tdd", "AC1", 3, p.values());
	std::array<std::map<std::string, double>, 4> b;
	yy.computePowerFlow(b[0], global);
	yd.computePowerFlow(b[1], global);
	dy.computePowerFlow(b[2], global);
	dd.computePowerFlow(b[3], global);
	// series impedance referred to the secondary: (Zp / a^2 + Zs) / Zbase
	const std::complex<double> zs = (std::complex<double>(p.Rp, 2.0 * M_PI * 50.0 * p.Lp) / (p.a * p.a)
		+ std::complex<double>(p.Rs, 2.0 * M_PI * 50.0 * p.Ls)) / 1190.25;
	for (size_t k = 0; k < b.size(); ++k) {
		EXPECT_NEAR(b.at(k).at("r"), zs.real(), 1e-9 * std::abs(zs)) << k;
		EXPECT_NEAR(b.at(k).at("x"), zs.imag(), 1e-9 * std::abs(zs)) << k;
		EXPECT_NEAR(b.at(k).at("tap"), p.a, 1e-9) << k;
	}
	EXPECT_NEAR(b[0].at("shift"), 0.0, 1e-9);
	EXPECT_NEAR(b[1].at("shift"), M_PI / 6.0, 1e-9);
	EXPECT_NEAR(b[2].at("shift"), -M_PI / 6.0, 1e-9);
	EXPECT_NEAR(b[3].at("shift"), 0.0, 1e-9);
	EXPECT_EQ(b[0].count("angle"), 0u);                  // no shift: the column keeps its 0
	EXPECT_NEAR(b[1].at("angle"), 30.0, 1e-7);
	EXPECT_NEAR(b[2].at("angle"), -30.0, 1e-7);
}

TEST_F(TestTransformerReal, PowerFlowDcBranchUsesDcBase) {
	RealParams p;
	Transformer_real t("Tdc", "DC1", 1, p.values());
	std::map<std::string, double> branch;
	std::map<std::string, double> global{ {"omega", 2.0 * M_PI * 50.0}, {"ACZbase", 1000.0}, {"DCZbase", 2.0} };
	t.computePowerFlow(branch, global);
	EXPECT_NEAR(branch.at("r"), (p.Rp + p.a * p.a * p.Rs) / p.a / 2.0, 1e-9);
}

TEST_F(TestTransformerReal, ZeroWindingDataThrows) {
	RealParams p;
	p.Rs = 0.0;
	p.Ls = 0.0;
	EXPECT_THROW(Transformer_real("Tz", "AC1", 1, p.values()), std::invalid_argument);
}

TEST_F(TestTransformerReal, JsonFloatingNeutral) {
	RealParams p;
	JSON j = realTransformerJson("transformer_ydelta_real", p);
	j["neutral_primary"] = "floating";
	auto e = ComponentBuilder::buildFromJSON(j, 0);
	auto* t = dynamic_cast<Transformer_base*>(e.get());
	ASSERT_NE(t, nullptr);
	EXPECT_TRUE(t->floatingNeutralPrimary());
	EXPECT_FALSE(t->floatingNeutralSecondary());
	j["neutral_primary"] = "isolated";
	EXPECT_THROW(ComponentBuilder::buildFromJSON(j, 0), std::invalid_argument);
	JSON d = realTransformerJson("transformer_ydelta_real", p);
	d["neutral_secondary"] = "floating";
	EXPECT_THROW(ComponentBuilder::buildFromJSON(d, 0), std::invalid_argument);
}
