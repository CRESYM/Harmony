#include <gtest/gtest.h>

#include "Elements/RES/PV_plant.h"
#include "hss_checks.h"

#include <cmath>
#include <complex>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

constexpr double kQ = kPvElectronCharge;
constexpr double kB = kPvBoltzmann;

MatrixXcd yFromAbcd(
    const Eigen::MatrixXd& A,
    const Eigen::MatrixXd& B,
    const Eigen::MatrixXd& C,
    const Eigen::MatrixXd& D,
    double frequency)
{
    const std::complex<double> s(0.0, 2.0 * M_PI * frequency);
    const int n = static_cast<int>(A.rows());
    return C.cast<std::complex<double>>()
        * (s * Eigen::MatrixXcd::Identity(n, n) - A.cast<std::complex<double>>()).inverse()
        * B.cast<std::complex<double>>()
        + D.cast<std::complex<double>>();
}

MatrixXcd toEigen(const std::vector<std::vector<std::complex<double>>>& Y) {
    MatrixXcd out(static_cast<int>(Y.size()), static_cast<int>(Y[0].size()));
    for (int r = 0; r < out.rows(); ++r)
        for (int c = 0; c < out.cols(); ++c)
            out(r, c) = Y[r][c];
    return out;
}

// Ideal-diode slope used by the existing PVplant (Rsr = 0, Rsh open, Ig = Isc).
double harmonyKpv(double Ns, double Np, double n, double Isc, double I0, double I, double T) {
    return -kQ * (Np * I0 + Np * Isc - I) / (Ns * n * kB * T);
}

std::vector<double> demoPlant(double pref) {
    return {
        pref, 0.0,
        100.0, 20.0, 1.3, 8.0, 1e-9,
        1e-3, 400.0, 1e-3, 5e-3,
        200e-6, 0.02, 50e-6, 0.3, 0.0,
        230.0, 50.0, 0.0, 0.0, 0.95, 0.0,
        0.05, 80.0
    };
}

std::vector<double> controlPack(double pref, bool power_boost, bool vdc, bool reactive, bool decoupling) {
    std::vector<double> pack = {
        1, 0, 8.0, 150.0, 1, 0,
        vdc ? 1.0 : 0.0
    };
    if (vdc)
        pack.insert(pack.end(), { 0, 0.4, 30.0, 1, 400.0 });
    pack.push_back(power_boost ? 1.0 : 0.0);
    if (power_boost)
        pack.insert(pack.end(), { 0, 1e-6, 0.05, 1, pref });
    pack.push_back(power_boost ? 0.0 : 1.0);
    if (!power_boost)
        pack.insert(pack.end(), { 0, 1e-6, 0.05, 1, 0.0 });
    pack.push_back(reactive ? 1.0 : 0.0);
    if (reactive)
        pack.insert(pack.end(), { 0, 1e-4, 0.02, 1, 0.0 });
    pack.insert(pack.end(), { 1, 0, 0.4, 60.0, 2, 0, 0, decoupling ? 1.0 : 0.0 });
    return pack;
}

double demoPref() {
    PVarrayParameters pv;
    pv.Ns = 100.0;
    pv.Np = 20.0;
    pv.n = 1.3;
    pv.Isc_ref = 8.0;
    pv.Io_ref = 1e-9;
    pv.Rsr = 0.05;
    pv.Rsh = 80.0;
    const PVarray array(pv);
    const double voltage = 0.94 * array.openCircuitVoltage();
    return voltage * array.terminalCurrent(voltage);
}

void expectYdq(PVplant& plant) {
    ASSERT_NO_THROW(plant.solveEquilibrium());
    const Eigen::VectorXd& x = plant.getEquilibriumState();
    const Eigen::VectorXd& u = plant.operatingInput();
    const Eigen::VectorXd residual = plant.computeStateDerivatives(x, u);
    EXPECT_LT(residual.lpNorm<Eigen::Infinity>(), 1e-4);

    const auto point = plant.operatingPoint();
    EXPECT_NEAR(point.p_conv, plant.parameters().Pref, 1e-4 * std::max(1.0, plant.parameters().Pref));
    EXPECT_NEAR(point.q_pcc, plant.parameters().Qref, 1e-4 * std::max(1.0, std::abs(plant.parameters().Qref) + 1.0));
    EXPECT_NEAR(point.v_pv * point.i_array, plant.parameters().Pref, 1e-4 * std::max(1.0, plant.parameters().Pref));
    EXPECT_GT(point.duty, 0.0);
    EXPECT_LT(point.duty, plant.parameters().Dmax);

    ASSERT_NO_THROW(plant.computeABCD());
    const int v = plant.pvVoltageIndex();
    const int i_L = plant.boostCurrentIndex();
    const double g = point.g_pv;
    EXPECT_NEAR(plant.getA()(v, v), -g / plant.parameters().C_pv, 1e-4 * std::max(1.0, std::abs(g / plant.parameters().C_pv)));
    EXPECT_NEAR(plant.getA()(v, i_L), -1.0 / plant.parameters().C_pv, 1e-4);
    for (int col = 0; col < plant.getA().cols(); ++col) {
        if (col == v || col == i_L)
            continue;
        EXPECT_NEAR(plant.getA()(v, col), 0.0, 1e-5) << "column " << col;
    }

    const double frequency = 50.0;
    const MatrixXcd Y = toEigen(plant.compute_y_parameters(frequency));
    EXPECT_EQ(Y.rows(), 2);
    EXPECT_EQ(Y.cols(), 2);
    EXPECT_TRUE(Y.allFinite());
    MatrixXcd park = MatrixXcd::Identity(2, 2);
    park(1, 1) = -1.0;
    const MatrixXcd Y_ref = park * yFromAbcd(plant.getA(), plant.getB(), plant.getC(), plant.getD(), frequency) * park;
    EXPECT_TRUE(Y.isApprox(Y_ref, 1e-8)) << Y << "\n" << Y_ref;
    const MatrixXcd Y_repeat = toEigen(plant.compute_y_parameters(frequency));
    EXPECT_TRUE(Y.isApprox(Y_repeat, 1e-12));
    EXPECT_TRUE(toEigen(plant.compute_y_parameters(5.0)).allFinite());
}

} // namespace

TEST(PVarray, IdealDiodeMatchesHarmonySlope) {
    // Operating point of example_PV_plant: the fitted ideal diode passes through (Vmpp, Impp).
    PVarrayParameters p;
    p.Ns = 1044.0;
    p.Np = 656.0;
    p.n = 1.9267367660446415;
    p.Isc_ref = 3.35;
    p.Io_ref = 1.7250567519501773e-05;
    p.Tc = 298.15;
    p.Tc_ref = 298.15;
    p.G = 1000.0;
    p.G_ref = 1000.0;
    p.Rsr = 0.0;
    p.Rsh = 0.0;
    const PVarray array(p);
    const double V = 1009603.68 / 2000.8;
    const double I = array.terminalCurrent(V);
    EXPECT_NEAR(I, 2000.8, 1e-6);
    const double k_pv = harmonyKpv(p.Ns, p.Np, p.n, p.Isc_ref, p.Io_ref, I, p.Tc);
    EXPECT_NEAR(array.dCurrentDVoltage(V), k_pv, 1e-8 * std::max(1.0, std::abs(k_pv)));
    EXPECT_NEAR(array.incrementalConductance(V), -k_pv, 1e-8 * std::max(1.0, std::abs(k_pv)));

    const double dv = 1e-4;
    const double slope = (array.terminalCurrent(V + dv) - array.terminalCurrent(V - dv)) / (2.0 * dv);
    EXPECT_NEAR(array.dCurrentDVoltage(V), slope, 1e-6 * std::max(1.0, std::abs(slope)));
}

TEST(PVarray, SeriesShuntFollowsPscadEquation) {
    PVarrayParameters p;
    p.Ns = 36.0;
    p.Np = 4.0;
    p.n = 1.2;
    p.Isc_ref = 5.2;
    p.Io_ref = 2e-9;
    p.alpha_T = 0.003;
    p.Eg = 1.12;
    p.Tc = 308.15;
    p.Tc_ref = 298.15;
    p.G = 800.0;
    p.G_ref = 1000.0;
    p.Rsr = 0.35;
    p.Rsh = 120.0;
    const PVarray array(p);

    const double Ig = (p.G / p.G_ref) * (p.Isc_ref + p.alpha_T * (p.Tc - p.Tc_ref));
    const double Io = p.Io_ref * std::pow(p.Tc / p.Tc_ref, 3.0)
        * std::exp(kQ * p.Eg / (p.n * kB) * (1.0 / p.Tc_ref - 1.0 / p.Tc));
    EXPECT_NEAR(array.photoCurrent(), Ig, 1e-12);
    EXPECT_NEAR(array.saturationCurrent(), Io, 1e-18 * std::max(1.0, Io));

    const double V = 16.0;
    const double I = array.terminalCurrent(V);
    const double VD = V / p.Ns + I * p.Rsr / p.Np;
    const double thermal = kQ / (p.n * kB * p.Tc);
    const double predicted = p.Np * (Ig - Io * (std::exp(thermal * VD) - 1.0) - VD / p.Rsh);
    EXPECT_NEAR(I, predicted, 1e-8 * std::max(1.0, std::abs(predicted)));

    const double dv = 1e-5;
    const double slope = (array.terminalCurrent(V + dv) - array.terminalCurrent(V - dv)) / (2.0 * dv);
    EXPECT_NEAR(array.dCurrentDVoltage(V), slope, 1e-5 * std::max(1.0, std::abs(slope)));

    const double Gd = thermal * Io * std::exp(thermal * VD);
    const double g = (p.Np / p.Ns) * (Gd + 1.0 / p.Rsh) / (1.0 + p.Rsr * (Gd + 1.0 / p.Rsh));
    EXPECT_NEAR(array.incrementalConductance(V), g, 1e-8 * std::max(1.0, g));

    // Same terminal current fed to the ideal Harmony slope does not reproduce g.
    const double ideal = -harmonyKpv(p.Ns, p.Np, p.n, Ig, Io, I, p.Tc);
    EXPECT_GT(std::abs(g - ideal) / g, 1e-3);
}

void expectBlockMatchesStateSpace(const std::vector<double>& plant, const std::vector<double>& control) {
    PVplant model("PV", "AC1", plant, control);
    model.solveEquilibrium();
    model.computeABCD();
    for (double frequency : {1.0, 10.0, 50.0, 147.0, 500.0}) {
        const auto state = model.compute_y_parameters(frequency);
        const auto block = model.admittanceBlock(frequency);
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                EXPECT_NEAR(block[row][col].real(), state[row][col].real(),
                    1e-4 * std::max(1.0, std::abs(state[row][col])));
                EXPECT_NEAR(block[row][col].imag(), state[row][col].imag(),
                    1e-4 * std::max(1.0, std::abs(state[row][col])));
            }
        }
    }
    EXPECT_LT(model.compute_y_parameters(1.0)[0][0].real(), 0.0);
}

TEST(PVplant, EquilibriumProducesYdq) {
    const double pref = demoPref();
    PVplant plant("PV", "AC1", demoPlant(pref), controlPack(pref, true, true, true, true));
    expectYdq(plant);
    EXPECT_EQ(plant.numberOfStates(), 14);
}

TEST(PVplant, BlockMatchesStateSpaceForBothLoopSets) {
    const double pref = demoPref();
    expectBlockMatchesStateSpace(demoPlant(pref), controlPack(pref, true, true, true, true));
    expectBlockMatchesStateSpace(demoPlant(pref), controlPack(pref, false, true, false, false));
    expectBlockMatchesStateSpace(demoPlant(pref), controlPack(pref, true, false, false, true));
    auto feedforward = demoPlant(pref);
    feedforward[21] = 1.0;
    expectBlockMatchesStateSpace(feedforward, controlPack(pref, true, true, true, true));
}

TEST(PVplant, ScheduledPowerIsNotTheDiodePeak) {
    const double pref = demoPref();
    PVplant plant("PV", "AC1", demoPlant(pref), controlPack(pref, true, true, true, true));
    plant.solveEquilibrium();
    const double peak_power = plant.pvArray().openCircuitVoltage();
    EXPECT_LT(plant.operatingPoint().v_pv, peak_power);
    EXPECT_NEAR(plant.operatingPoint().v_pv * plant.operatingPoint().i_array, pref,
        1e-6 * std::max(1.0, pref));
}

TEST(PVplant, LclAngleAndPowerFilterProduceYdq) {
    const double pref = demoPref();
    auto plant_params = demoPlant(pref);
    plant_params[1] = 400.0;
    plant_params[14] = 0.05;
    plant_params[15] = 150e-6;
    plant_params[18] = 0.35;
    plant_params[19] = 0.02;
    plant_params[21] = 1.0;
    PVplant plant("PV", "AC1", plant_params, controlPack(pref, true, true, true, true));
    expectYdq(plant);
    EXPECT_EQ(plant.numberOfStates(), 17);
}

// A 1 MW array given by module data (series resistance, current by bisection) with a 1 ms power filter:
// the equilibrium test must not divide the tolerance of the array current by tau_boost.
TEST(PVplant, SmallPowerFilterWithModuleData) {
    const double pref = 1009603.68;
    const std::vector<double> plant_params = {
        pref, 0.0,
        0.0, 0.0, 0.0, 0.0, 0.0,
        7.2e-3, 800.0, 0.25e-3, 32e-3,
        63e-6, 0.0, 1.5e-3, 0.051, 0.0,
        315.0, 50.0, 0.0, 1e-3, 0.95, 0.0,
        18.0, 300.0, 54.0, 32.9, 8.21, 26.3, 7.61,
        0.05, -0.29, 45.0, 800.0, 30.7, 25.0, 1000.0, 1.4
    };
    const std::vector<double> control = {
        1, 0, 0.732885617235351, 4.88590411490234, 1, 0,
        1, 0, 16.20032898666123, 324.0065797332246, 1, 800.0,
        1, 0, 3.3333333333333335e-05, 0.0006666666666666666, 1, pref,
        0,
        1, 0, 1e-05, 0.02, 1, 0.0,
        1, 0, 0.099225, 4.96125, 2, 0, 0, 1
    };
    PVplant plant("PV", "AC1", plant_params, control);
    ASSERT_NO_THROW(plant.solveEquilibrium());
    const auto point = plant.operatingPoint();
    EXPECT_NEAR(point.v_pv * point.i_array, pref, 1e-6 * pref);
    ASSERT_NO_THROW(plant.computeABCD());
    EXPECT_TRUE(toEigen(plant.compute_y_parameters(50.0)).allFinite());
}


TEST(PVplant, PeriodicLinearisation) {
    const double pref = demoPref();
    PVplant plant("PV", "AC1", demoPlant(pref), controlPack(pref, true, true, true, true));
    ASSERT_NO_THROW(plant.solveEquilibrium());
    plant.computeABCD();
    const double v = std::hypot(plant.operatingInput()(0), plant.operatingInput()(1));
    hssChecks(plant, 0.03 * v, 1e-8);
}
