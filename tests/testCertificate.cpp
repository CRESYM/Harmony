/**
 * @file testCertificate.cpp
 * @brief Unit tests for decentralized certificate metrics and workflows.
 */
#include <gtest/gtest.h>

#include "Elements/Impedance/Impedance.h"
#include "Elements/Converter/MMC.h"
#include "Solver/Certificate/Device_gate.h"
#include "Solver/Certificate/PnP_library.h"
#include "Solver/Certificate/Stability_certificate.h"

#include <cmath>
#include <complex>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

TEST(CertificateMetrics, PassiveiveAdmittanceIsPassive)
{
	Eigen::MatrixXcd Y(2, 2);
	Y << std::complex<double>(1.0, 0.0), std::complex<double>(0.0, 0.0),
		std::complex<double>(0.0, 0.0), std::complex<double>(2.0, 0.0);
	EXPECT_GT(passivityIndex(Y), 0.0);
	EXPECT_GT(dwHermitianMargin(Y), 0.0);
	EXPECT_LT(maxEigenPhaseDeg(Y), 1.0);
}

TEST(CertificateMetrics, AntiPassiveAdmittanceFails)
{
	Eigen::MatrixXcd Y(2, 2);
	Y << std::complex<double>(-1.0, 0.0), std::complex<double>(0.0, 0.0),
		std::complex<double>(0.0, 0.0), std::complex<double>(-0.5, 0.0);
	EXPECT_LT(passivityIndex(Y), 0.0);
	EXPECT_GT(shiftedPassivityIndex(Y, 2.0), 0.0);
}

TEST(CertificateWorkflows, DeviceGateAllowsPassiveLine)
{
	std::complex<double> Z(2.0, 0.5);
	Impedance line("Z1", "AC1", 3, Z);
	CertificateSpec spec;
	spec.f_min_Hz = 10.0;
	spec.f_max_Hz = 100.0;
	spec.n_points = 10;
	spec.ac_dq_block = false;
	spec.phase_limit_deg = 90.0;
	spec.require_phase = false;
	const DeviceGateResult g = evaluateDeviceGate(line, "Z1", spec);
	EXPECT_TRUE(g.allow);
	EXPECT_TRUE(g.pass_passivity);

	PnPCertificateLibrary lib;
	lib.addFromGate(g, "Impedance");
	EXPECT_TRUE(lib.isAllowed("Z1"));
	std::filesystem::create_directories("files");
	lib.saveJson("files/test_pnp_library.json");
	PnPCertificateLibrary lib2;
	lib2.loadJson("files/test_pnp_library.json");
	EXPECT_TRUE(lib2.isAllowed("Z1"));
	std::filesystem::remove("files/test_pnp_library.json");
}

TEST(CertificateMetrics, SweepDeviceCertificateFillsVectors)
{
	std::complex<double> Z(1.0, 0.2);
	Impedance line("Z2", "AC1", 3, Z);
	CertificateSpec spec;
	spec.n_points = 8;
	spec.ac_dq_block = false;
	const CertificateSweep sw = sweepDeviceCertificate(line, spec);
	EXPECT_EQ(sw.freq_Hz.size(), 8u);
	EXPECT_EQ(sw.passivity_index.size(), 8u);
	EXPECT_EQ(sw.shifted_passivity.size(), 8u);
	EXPECT_EQ(sw.dw_margin.size(), 8u);
	EXPECT_EQ(sw.nr_phase_deg.size(), 8u);
	EXPECT_EQ(sw.small_gain.size(), 8u);
	EXPECT_TRUE(sw.pass_passivity);
}

TEST(GeometricCertificates, PassiveiveHasZeroOutsideNumericalRange)
{
	Eigen::MatrixXcd Y(2, 2);
	Y << std::complex<double>(2.0, 0.0), std::complex<double>(0.0, 0.0),
		std::complex<double>(0.0, 0.0), std::complex<double>(3.0, 0.0);
	const NumericalRangeCertificate nr = certifyNumericalRange(Y, 90.0, 120);
	EXPECT_FALSE(nr.contains_zero);
	EXPECT_GT(nr.zero_margin, 0.0);
	EXPECT_LT(nr.max_phase_deg, 1.0);
	EXPECT_TRUE(nr.pass_phase);
	EXPECT_GT(excessPassivity(Y), 0.0);
	EXPECT_DOUBLE_EQ(shortagePassivity(Y), 0.0);
	EXPECT_TRUE(certifySector(Y, -0.5, 10.0));
}

TEST(GeometricCertificates, AntiPassiveContainsZeroOrLargePhase)
{
	Eigen::MatrixXcd Y(2, 2);
	Y << std::complex<double>(-1.0, 0.5), std::complex<double>(0.0, 0.0),
		std::complex<double>(0.0, 0.0), std::complex<double>(-0.5, -0.2);
	const NumericalRangeCertificate nr = certifyNumericalRange(Y, 90.0, 120);
	// Left-half W: either contains 0 or NR phase is large / passivity fails.
	EXPECT_LT(nr.min_real, 0.0);
	EXPECT_GT(shortagePassivity(Y), 0.0);

	const DwShellCertificate dw = certifyDwShell(Y, 90.0, 10.0, 0.0, 90, 8);
	EXPECT_FALSE(dw.samples.empty());
	EXPECT_GT(dw.max_singular, 0.0);
}

TEST(GeometricCertificates, SmallGainAndDwGateOnPassive)
{
	Eigen::MatrixXcd Y(2, 2);
	Y << std::complex<double>(0.2, 0.0), std::complex<double>(0.0, 0.0),
		std::complex<double>(0.0, 0.0), std::complex<double>(0.3, 0.0);
	EXPECT_LT(spectralNorm(Y), 1.0);
	const DwShellCertificate dw = certifyDwShell(Y, 90.0, 1.0, 0.0, 90, 8);
	EXPECT_TRUE(dw.pass_small_gain);
	EXPECT_TRUE(dw.pass_excess);
	EXPECT_TRUE(dw.nr.pass_phase);
	EXPECT_TRUE(dw.nr.pass_zero_outside);

	// AC Impedance Y is Park-transformed; ν≈0 with 0∈∂W is common, so NR-zero /
	// DW-lite are not reliable gates here. Check passivity + small-gain only.
	std::complex<double> Z(5.0, 0.1);
	Impedance line("Zg", "AC1", 3, Z);
	CertificateSpec spec;
	spec.f_min_Hz = 10.0;
	spec.f_max_Hz = 100.0;
	spec.n_points = 6;
	spec.ac_dq_block = false;
	spec.require_passivity = true;
	spec.require_phase = false;
	spec.require_nr_phase = false;
	spec.require_nr_zero_outside = false;
	spec.require_dw = false;
	spec.require_small_gain = true;
	spec.gain_limit = 2.0;
	const DeviceGateResult g = evaluateDeviceGate(line, "Zg", spec);
	EXPECT_TRUE(g.allow) << g.reason;
	EXPECT_TRUE(g.pass_small_gain);
}

namespace {

/** A small GFM MMC (energy, zcc and gfm loops; no current loop). It is open-loop unstable, which does not matter
 * for the sign test it is used for. */
MMC* makeCertificateTestMmc()
{
	const double omega = 2.0 * M_PI * 50.0, Pac = 100e6, Vm = 100e3, Vdc = 240e3;
	const double Larm = 50e-3, Rarm = 1.07, Lf = 60e-3, Rf = 0.535;
	const double Kdroop_P = 2.0 * M_PI * 0.5 / 100e6;
	const double Reqac = Rf + Rarm / 2.0, Leqac = Lf + Larm / 2.0;
	const double Id = (2.0 / 3.0) * Pac / Vm;
	const double Kdroop_Q = 0.02 * std::hypot(Vm + Reqac * Id, -omega * Leqac * Id) / 50e6;
	const std::vector<double> conv = { omega, Pac, 0.0, 0.0, Vm, Pac, Vdc, Larm, Rarm, 0.01, 50, Lf, Rf, 0.0 };
	const double zeta = 0.7, w0_ccc = 300.0;
	const double Ki_zcc = Larm * w0_ccc * w0_ccc;
	const double Kp_zcc = 2.0 * zeta * std::sqrt(Ki_zcc * Larm) - Rarm;
	const std::vector<double> ctrl = {
		0, 0, 0, 0, 0,
		1, 0, 120, 400, 1, 0,
		1, 0, Kp_zcc, Ki_zcc, 1, Pac / (3.0 * Vdc),
		0, 0, 0,
		1, 0, Kdroop_P, Kdroop_Q, 4, 20e-3, 20e-3, 0.0, 0.0
	};
	MMC* mmc = new MMC("MMC_T", "AC1_DC1", conv, ctrl);
	mmc->solveEquilibrium();
	mmc->computeABCD();
	return mmc;
}

double lambdaMaxHer(const Eigen::MatrixXcd& Y)
{
	Eigen::SelfAdjointEigenSolver<Eigen::MatrixXcd> es(0.5 * (Y + Y.adjoint()));
	return es.eigenvalues().maxCoeff();
}

Eigen::MatrixXcd rawY(Element& e, double f)
{
	const auto v = e.compute_y_parameters(f);
	Eigen::MatrixXcd Y(static_cast<int>(v.size()), static_cast<int>(v.size()));
	for (int i = 0; i < Y.rows(); ++i)
		for (int j = 0; j < Y.cols(); ++j)
			Y(i, j) = v[static_cast<size_t>(i)][static_cast<size_t>(j)];
	return Y;
}

} // namespace

// Audit C1/D1: compute_y_parameters gives the converter's AC rows in generator convention; the
// certificate must test the load-convention admittance, i.e. ν = λ_min(Her(-Y_ac,raw)) = -λ_max(Her Y_ac,raw).
TEST(CertificateConvention, ConverterAcRowsTurnedToLoadConvention)
{
	std::unique_ptr<MMC> mmc(makeCertificateTestMmc());
	for (double f : { 5.0, 120.0, 900.0 }) {
		const Eigen::MatrixXcd Yr = rawY(*mmc, f);
		ASSERT_EQ(Yr.rows(), 3);
		const Eigen::MatrixXcd Yl = loadConventionAdmittance(*mmc, f);
		EXPECT_LT((Yl.row(0) - Yr.row(0)).norm(), 1e-12 * (1.0 + Yr.norm()));        // DC row: load already
		EXPECT_LT((Yl.bottomRows(2) + Yr.bottomRows(2)).norm(), 1e-12 * (1.0 + Yr.norm()));
		const Eigen::MatrixXcd Yac = elementAdmittance(*mmc, f, true);
		ASSERT_EQ(Yac.rows(), 2);
		EXPECT_LT((Yac + Yr.block(1, 1, 2, 2)).norm(), 1e-12 * (1.0 + Yr.norm()));
	}
	CertificateSpec spec;
	spec.f_min_Hz = 1.0;
	spec.f_max_Hz = 1000.0;
	spec.n_points = 25;
	const CertificateSweep sw = sweepDeviceCertificate(*mmc, spec);
	ASSERT_EQ(sw.passivity_index.size(), 25u);
	double worst_grid = std::numeric_limits<double>::infinity();
	for (size_t k = 0; k < sw.freq_Hz.size(); ++k) {
		const double expected = -lambdaMaxHer(rawY(*mmc, sw.freq_Hz[k]).block(1, 1, 2, 2));
		EXPECT_NEAR(sw.passivity_index[k], expected, 1e-9 * (1.0 + std::abs(expected)));
		worst_grid = std::min(worst_grid, expected);
	}
	// the refinement between grid points can only lower the worst value
	EXPECT_LE(sw.worst_passivity, worst_grid + 1e-9 * (1.0 + std::abs(worst_grid)));
}

TEST(CertificateConvention, PassiveElementUnchangedAndWhole)
{
	Impedance line("Zc", "AC1", 3, std::complex<double>(2.0, 0.5));
	const Eigen::MatrixXcd Yr = rawY(line, 50.0);
	const Eigen::MatrixXcd Yl = loadConventionAdmittance(line, 50.0);
	EXPECT_LT((Yl - Yr).norm(), 1e-15 * (1.0 + Yr.norm()));
	// ac_dq_block applies to a converter's [dc, d, q] Y only: a passive element is used whole (audit D8)
	const Eigen::MatrixXcd Yb = elementAdmittance(line, 50.0, true);
	EXPECT_EQ(Yb.rows(), Yr.rows());
	EXPECT_THROW(extractAcDqBlock(Eigen::MatrixXcd::Identity(6, 6)), std::invalid_argument);
}

// Audit D2: the NR phase must be an upper bound. W of [[1, 1.6], [0, 1]] is the disk |z - 1| ≤ 0.8,
// max |arg z| = asin(0.8) = 53.130 deg.
TEST(GeometricCertificates, NumericalRangePhaseIsUpperBound)
{
	Eigen::MatrixXcd A(2, 2);
	A << 1.0, 1.6, 0.0, 1.0;
	const double exact = std::asin(0.8) * 180.0 / M_PI;
	for (int n : { 8, 30, 120 }) {
		const NumericalRangeCertificate nr = certifyNumericalRange(A, 90.0, n);
		EXPECT_FALSE(nr.contains_zero);
		EXPECT_GE(nr.max_phase_deg, exact - 1e-9) << n;
		if (n == 120)
			EXPECT_LT(nr.max_phase_deg, exact + 0.1);
	}
	// W = segment from -1+0.1i to -1-0.1i: 0 ∉ W, but W crosses the negative real axis -> 180 deg
	Eigen::MatrixXcd B = Eigen::MatrixXcd::Zero(2, 2);
	B(0, 0) = std::complex<double>(-1.0, 0.1);
	B(1, 1) = std::complex<double>(-1.0, -0.1);
	const NumericalRangeCertificate nb = certifyNumericalRange(B, 90.0, 120);
	EXPECT_FALSE(nb.contains_zero);
	EXPECT_DOUBLE_EQ(nb.max_phase_deg, 180.0);
}

// Audit D9: a zero eigenvalue of a singular passive Y has no phase.
TEST(CertificateMetrics, SingularPassiveYHasNoSpuriousPhase)
{
	Eigen::MatrixXcd Y(2, 2);
	Y << 1.0, -1.0, -1.0, 1.0;
	EXPECT_LT(maxEigenPhaseDeg(Y), 1.0);
	EXPECT_GE(passivityIndex(Y), -1e-12);
}

// Audit D6: a non-finite admittance is a failing point, never skipped.
TEST(CertificateWorkflows, NonFiniteAdmittanceBlocks)
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	std::unique_ptr<Impedance> badp;
	try {
		badp = std::make_unique<Impedance>("Zn", "AC1", 3, std::complex<double>(nan, 0.0));
	}
	catch (const std::exception&) {
		GTEST_SKIP() << "Impedance rejects a NaN value at construction (loud already)";
	}
	Impedance& bad = *badp;
	CertificateSpec spec;
	spec.f_min_Hz = 10.0;
	spec.f_max_Hz = 100.0;
	spec.n_points = 5;
	spec.ac_dq_block = false;
	spec.require_phase = false;
	spec.require_passivity = false;   // even with no check required
	const DeviceGateResult g = evaluateDeviceGate(bad, "Zn", spec);
	EXPECT_FALSE(g.allow) << g.reason;
	EXPECT_EQ(g.sweep.n_nonfinite, 5);
	EXPECT_FALSE(g.sweep.note.empty());
}
