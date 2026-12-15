// OPF pi-branch of multi-conductor lines: positive sequence, per unit.
#include <gtest/gtest.h>

#include <Eigen/Dense>
#include <complex>
#include <map>
#include <vector>

#include "Elements/Element.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {
using cd = std::complex<double>;
using Mat = Eigen::MatrixXcd;

struct ProbeLine : Element {
	explicit ProbeLine(int p) : Element("probe", "AC1", p, p) {}
	void fill(std::map<std::string, double>& br, std::map<std::string, double>& g,
		const std::vector<std::vector<cd>>& Y) const { fillOpfBranchFromY(br, g, Y); }
};

// Two-port of a pi line with series Z and total shunt Ysh (each end Ysh/2).
std::vector<std::vector<cd>> piTwoPort(const Mat& Z, const Mat& Ysh) {
	const int p = static_cast<int>(Z.rows());
	const Mat Yser = Z.inverse();
	Mat Y(2 * p, 2 * p);
	Y << Yser + Ysh / 2.0, -Yser, -Yser, Yser + Ysh / 2.0;
	const size_t n = 2 * static_cast<size_t>(p);
	std::vector<std::vector<cd>> out(n, std::vector<cd>(n));
	for (int r = 0; r < 2 * p; ++r)
		for (int c = 0; c < 2 * p; ++c) out[r][c] = Y(r, c);
	return out;
}

Mat symmetric(int n, cd self, cd mutual) {
	Mat M = Mat::Constant(n, n, mutual);
	M.diagonal().setConstant(self);
	return M;
}
}  // namespace

TEST(OpfBranch, ThreePhaseLineUsesPositiveSequence) {
	const cd zs(2.0, 40.0), zm(0.5, 15.0), ys(0, 4e-4), ym(0, -1e-4);
	std::map<std::string, double> br, g{ {"ACZbase", 529.0}, {"omega", 314.159} };
	ProbeLine(3).fill(br, g, piTwoPort(symmetric(3, zs, zm), symmetric(3, ys, ym)));
	const cd z1 = (zs - zm) / 529.0;
	EXPECT_NEAR(br.at("r"), z1.real(), 1e-12);
	EXPECT_NEAR(br.at("x"), z1.imag(), 1e-12);
	EXPECT_NEAR(br.at("b"), (ys - ym).imag() * 529.0, 1e-12);
	EXPECT_NEAR(br.at("b_fr"), (ys - ym).imag() / 2.0 * 529.0, 1e-12);  // per unit, half per end
}

TEST(OpfBranch, ParallelCircuitsAddUp) {
	// Two identical uncoupled circuits = half the series impedance, twice the shunt.
	const cd zs(1.0, 30.0), zm(0.2, 10.0), ys(0, 3e-4);
	Mat Z = Mat::Zero(6, 6), Ysh = Mat::Zero(6, 6);
	Z.block(0, 0, 3, 3) = Z.block(3, 3, 3, 3) = symmetric(3, zs, zm);
	Ysh.block(0, 0, 3, 3) = Ysh.block(3, 3, 3, 3) = symmetric(3, ys, 0.0);
	Z.block(0, 3, 3, 3) = Z.block(3, 0, 3, 3) = Mat::Zero(3, 3);
	std::map<std::string, double> br, g{ {"ACZbase", 1.0}, {"omega", 314.159} };
	ProbeLine(6).fill(br, g, piTwoPort(Z, Ysh));
	EXPECT_NEAR(br.at("r"), ((zs - zm) / 2.0).real(), 1e-12);
	EXPECT_NEAR(br.at("x"), ((zs - zm) / 2.0).imag(), 1e-12);
	EXPECT_NEAR(br.at("b"), 2.0 * ys.imag(), 1e-12);
}

TEST(OpfBranch, SingleConductorUnchanged) {
	Mat Z(1, 1), Ysh(1, 1);
	Z << cd(3.0, 20.0);
	Ysh << cd(0, 2e-4);
	std::map<std::string, double> br, g{ {"ACZbase", 10.0}, {"omega", 314.159} };
	ProbeLine(1).fill(br, g, piTwoPort(Z, Ysh));
	EXPECT_NEAR(br.at("r"), 0.3, 1e-12);
	EXPECT_NEAR(br.at("x"), 2.0, 1e-12);
	EXPECT_NEAR(br.at("b"), 2e-3, 1e-12);
}
