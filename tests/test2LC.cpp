#include <gtest/gtest.h>

#include "Elements/Converter/TwoLC.h"
#include "Solver/Helper_Functions/Differential_equations.h"
#include "hss_checks.h"

#include <Eigen/Dense>
#include <cmath>
#include <complex>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

std::vector<double> casePack(bool vdc_control) {
    const double s_va = 100e6;
    const double vll = 220e3;
    const double vdc = 640e3;
    const double vm = vll * std::sqrt(2.0 / 3.0);
    const double zac = vll * vll / s_va;
    const double iac = 2.0 * s_va / (3.0 * vm);
    const double omega = 2.0 * M_PI * 50.0;
    const double zbase = 220.0 * 220.0 / 100.0;
    const double L = 0.08 * zbase / omega;
    const double R = 0.01 * 0.08 * zbase;
    const double P = -70e6;
    const double Q = -20e6;
    std::vector<double> conv = {
        omega, P, Q, 0.0, vm, -P, vdc, L, R, 200e-6, 3.0
    };
    const double kp_pll = 0.397887357729738 * omega / vm;
    const double ki_pll = 7.957747154594767 * omega / vm;
    const double kp_i = 0.254647908947033 * zac;
    const double ki_i = 0.8 * zac;
    const double kp_outer = 0.04 * iac / s_va;
    const double ki_outer = 40.0 * iac / s_va;
    const double kp_v = 5.0 * iac / vdc;
    const double ki_v = 5.0 * iac / vdc;
    std::vector<double> ctrl = { 1, 0, kp_pll, ki_pll, 1, 0 };
    if (vdc_control) {
        ctrl.insert(ctrl.end(), { 1, 0, kp_v, ki_v, 1, vdc, 0 });
    }
    else {
        ctrl.insert(ctrl.end(), { 0, 1, 0, kp_outer, ki_outer, 1, P });
    }
    ctrl.insert(ctrl.end(), { 0, 1, 0, kp_outer, ki_outer, 1, Q, 0, 0 });
    ctrl.insert(ctrl.end(), { 1, 0, kp_i, ki_i, 2, 0.0, 0.0, 0, 0, 0 });
    conv.insert(conv.end(), ctrl.begin(), ctrl.end());
    return conv;
}

TwoLC make(bool vdc_control) {
    const auto packed = casePack(vdc_control);
    const std::vector<double> conv(packed.begin(), packed.begin() + 11);
    const std::vector<double> ctrl(packed.begin() + 11, packed.end());
    return TwoLC("c2lc", "AC1_DC1", conv, ctrl);
}

}

TEST(TwoLC, PqEquilibriumIsConsistent) {
    TwoLC converter = make(false);
    EXPECT_NO_THROW(converter.solveEquilibrium());
    converter.computeABCD();
    const auto Y = converter.compute_y_parameters(50.0);
    EXPECT_EQ(Y.size(), 3u);
    EXPECT_TRUE(std::isfinite(Y[1][1].real()));
    EXPECT_GT(std::abs(Y[1][1]), 0.0);
}

TEST(TwoLC, VdcEquilibriumIsConsistent) {
    TwoLC converter = make(true);
    EXPECT_NO_THROW(converter.solveEquilibrium());
    converter.computeABCD();
    const auto Y = converter.compute_y_parameters(50.0);
    EXPECT_TRUE(std::isfinite(Y[0][0].real()));
}

// ---------------------------------------------------------------- extras (LCL, damping, filters, droop, Cf comp.)
namespace {

// EPRI generic PV inverter unit (benchmarking/PSCAD/pscad_2lc_gfl, case l1): 0.25 MVA, 650 V, 60 Hz
const double kW = 376.99111843077515;
std::vector<double> l1Conv(bool lcl, bool damp, double P = 249999.65, double Q = -27765.28) {
    std::vector<double> c = { kW, P, Q, 0.0, 494.77929118486276, P, 1400.0, 0.000448286, 0.0025, 1e-5, 2.0 };
    if (lcl || damp) {
        c.insert(c.end(), { lcl ? 2.002e-05 : 0.0, lcl ? 0.000448286 : 0.0, 0.0 });
        if (damp) c.insert(c.end(), { 14.964, 0.0022414, 1.001e-05 });
    }
    return c;
}
std::vector<double> l1Ctrl(bool droop, bool comp) {
    const double kpo = 0.0006280742930213277, kio = 0.02512297172085311;
    std::vector<double> v = { 1, 0, 0.03768445758127967, 0.3768445758127967, 1, 0,   // pll
             0,                                                     // dc_voltage
             1, 0, kpo, kio, 1, 0,                                  // active_power (ref set by the equilibrium)
             0,                                                     // ac_voltage
             1, 0, kpo, kio, 1, 0,                                  // reactive_power
             0, 0,                                                  // energy, zcc
             1, 0, 0.845, 33.8, 2, 0, 0,                            // occ
             0, 0, 0,                                               // ccc, droop, gfm
             comp ? 1.0 : 0.0 };                                    // cf_compensation
    if (droop)   // frequency_droop (P), before cf_compensation
        v.insert(v.end() - 1, { 1, 1, 19894.367886486918, 1, 0 });
    else
        v.insert(v.end() - 1, 0.0);
    return v;
}
std::vector<double> bw120(int slots) {   // butterworth3 at 120 Hz on the first `slots` filters
    std::vector<double> f;
    for (int k = 0; k < 4; ++k) {
        if (k < slots) f.insert(f.end(), { 1, 0, 0, 120.0, 4 });
        else f.push_back(0);
    }
    return f;
}
Eigen::Matrix2cd acY(TwoLC& c, double f) {
    const auto Y = c.compute_y_parameters(f);
    Eigen::Matrix2cd M;
    M << Y[1][1], Y[1][2], Y[2][1], Y[2][2];
    return M;
}

}  // namespace

TEST(TwoLC, ZeroExtrasLeaveTheModelUnchanged) {
    const auto base = casePack(false);
    std::vector<double> conv(base.begin(), base.begin() + 11);
    const std::vector<double> ctrl(base.begin() + 11, base.end());
    TwoLC a("a", "AC1_DC1", conv, ctrl);
    conv.insert(conv.end(), { 0, 0, 0, 0, 0, 0 });
    std::vector<double> ctrl2 = ctrl;
    ctrl2.insert(ctrl2.end(), { 0, 0 });   // frequency_droop, cf_compensation off
    TwoLC b("b", "AC1_DC1", conv, ctrl2, { 0, 0, 0, 0 });
    a.solveEquilibrium(); a.computeABCD();
    b.solveEquilibrium(); b.computeABCD();
    EXPECT_EQ(a.getNumberOfInternalStates(), b.getNumberOfInternalStates());
    for (double f : { 1.0, 50.0, 700.0 }) {
        const auto ya = a.compute_y_parameters(f), yb = b.compute_y_parameters(f);
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                EXPECT_LT(std::abs(ya[r][k] - yb[r][k]), 1e-12 * (1.0 + std::abs(ya[r][k])));
    }
}

TEST(TwoLC, LclEquilibriumDeliversTheTerminalPower) {
    TwoLC c("c", "AC1_DC1", l1Conv(true, true), l1Ctrl(true, true), bw120(4));
    ASSERT_NO_THROW(c.solveEquilibrium());
    const Eigen::VectorXd x = c.getEquilibriumState();
    const Eigen::Vector3d u(1400.0, 494.77929118486276, 0.0);
    EXPECT_LT(c.computeStateDerivatives(x, u).norm(), 1e-6);
    double id = 0.0, iq = 0.0, isz = 0.0;
    c.equilibriumCurrents(id, iq, isz);
    EXPECT_NEAR(1.5 * 494.77929118486276 * id, 249999.65, 1e-3);
    EXPECT_NEAR(1.5 * 494.77929118486276 * iq, -27765.28, 1e-3);
    c.computeABCD();
    const Eigen::VectorXcd ev = balancedEigenvalues(c.getA());   // badly scaled: states from mA to kV
    for (int k = 0; k < ev.size(); ++k) EXPECT_LT(ev(k).real(), 0.0) << ev(k);
}

// The controls never see the damping branch (they measure at C_f), so it adds its own admittance:
// Y(LCL + damping) = Y(LCL, same current out of L_f2) - Y_damp (generator convention).
TEST(TwoLC, DampingBranchAddsItsAdmittance) {
    TwoLC a("a", "AC1_DC1", l1Conv(true, true), l1Ctrl(true, true), bw120(3));
    a.solveEquilibrium();
    a.computeABCD();
    const Eigen::VectorXd x = a.getEquilibriumState();
    const int n = static_cast<int>(x.size());
    double id = 0.0, iq = 0.0, isz = 0.0;
    a.equilibriumCurrents(id, iq, isz);
    // the same current out of L_f2 without the damping branch: terminal current + steady damping current
    const double vt = 494.77929118486276;
    const std::complex<double> j(0.0, 1.0);
    const double Rd = 14.964, Ld = 0.0022414, Cd = 1.001e-05;
    // mirrored dq as a complex number d + j q: J -> multiplication by j; steady Z_L = j(-ω0 L), Y_C = -jω0C
    const std::complex<double> Zd = 1.0 / (1.0 / Rd + 1.0 / (-j * kW * Ld)) + 1.0 / (-j * kW * Cd);
    const std::complex<double> i2 = std::complex<double>(id, iq) + vt / Zd;
    const double P2 = 1.5 * vt * i2.real(), Q2 = 1.5 * vt * i2.imag();
    TwoLC b("b", "AC1_DC1", l1Conv(true, false, P2, Q2), l1Ctrl(true, true), bw120(3));
    b.solveEquilibrium();
    b.computeABCD();
    EXPECT_EQ(b.getNumberOfInternalStates() + 4, n);
    const Eigen::Matrix2d I2 = Eigen::Matrix2d::Identity();
    Eigen::Matrix2d J;
    J << 0, -1, 1, 0;
    for (double f : { 2.0, 30.0, 100.0, 400.0, 1500.0 }) {
        const std::complex<double> s(0.0, 2.0 * M_PI * f);
        const Eigen::Matrix2cd YL = (s * Ld * I2 - kW * Ld * J.cast<std::complex<double>>()).inverse();
        const Eigen::Matrix2cd YC = s * Cd * I2.cast<std::complex<double>>() - kW * Cd * J.cast<std::complex<double>>();
        const Eigen::Matrix2cd Zdmp = (I2.cast<std::complex<double>>() / Rd + YL).inverse() + YC.inverse();
        const Eigen::Matrix2cd expect = acY(b, f) - Zdmp.inverse();
        const Eigen::Matrix2cd got = acY(a, f);
        EXPECT_LT((got - expect).norm(), 1e-5 * expect.norm()) << f << " Hz\n" << got << "\n" << expect;
    }
}

TEST(TwoLC, FastFilterIsTransparent) {
    // damping branch only (without the feed-forward filter the LCL resonance is unstable; see the benchmark)
    TwoLC a("a", "AC1_DC1", l1Conv(false, true), l1Ctrl(false, false));
    std::vector<double> fast;
    for (int k = 0; k < 4; ++k) fast.insert(fast.end(), { 1, 0, 0, 2e6, 4 });   // the feed-forward cancels v: lag 2 f / f_c
    TwoLC b("b", "AC1_DC1", l1Conv(false, true), l1Ctrl(false, false), fast);
    a.solveEquilibrium(); a.computeABCD();
    b.solveEquilibrium(); b.computeABCD();
    EXPECT_EQ(b.getNumberOfInternalStates(), a.getNumberOfInternalStates() + 18);
    for (double f : { 1.0, 60.0, 300.0 })
        EXPECT_LT((acY(a, f) - acY(b, f)).norm(), 5e-3 * acY(a, f).norm()) << f;
}

TEST(TwoLC, ExtrasRejectInconsistentData) {
    auto conv = l1Conv(true, true);
    conv[12] = 0.0;   // C_f without L_f2
    EXPECT_THROW(TwoLC("c", "AC1_DC1", conv, l1Ctrl(false, false)), std::invalid_argument);
    EXPECT_THROW(TwoLC("c", "AC1_DC1", l1Conv(false, true), l1Ctrl(false, true)), std::invalid_argument);   // comp. without LCL
    auto noPll = l1Ctrl(true, false);
    noPll[0] = 0;
    noPll.erase(noPll.begin() + 1, noPll.begin() + 6);
    EXPECT_THROW(TwoLC("c", "AC1_DC1", l1Conv(true, true), noPll), std::invalid_argument);   // droop without PLL
    EXPECT_THROW(TwoLC("c", "AC1_DC1", l1Conv(true, true), l1Ctrl(false, false), { 1, 0.01, 0.7, 0, 1 }),
        std::invalid_argument);   // high_reject is not a 2LC filter
    std::vector<double> d = l1Conv(true, false);
    d.insert(d.end(), { 0.0, 0.0, 1e-5 });   // C_damp alone
    EXPECT_THROW(TwoLC("c", "AC1_DC1", d, l1Ctrl(false, false)), std::invalid_argument);
    auto vdroop = l1Ctrl(true, true);
    vdroop.insert(vdroop.end(), { 1, 1, 1e-4, 1, 0 });   // Q-V droop with the Q loop: needs ac_voltage
    EXPECT_THROW(TwoLC("c", "AC1_DC1", l1Conv(true, true), vdroop), std::invalid_argument);
}

TEST(TwoLC, VoltageDroopActsInTheVoltageLoop) {
    // M1 structure (EPRI PLL-based GFM): ac_voltage instead of reactive_power, Q-V droop inside the voltage error.
    // The droop is a proportional Q feedback into the voltage loop: it changes the low-frequency admittance and the
    // equilibrium still holds (the reference takes the droop term at the operating Q).
    auto ctrl = l1Ctrl(true, true);
    const size_t q = 14;   // reactive_power slot (1, 0, kp, ki, 1, ref) -> off; ac_voltage slot (index 13) -> on
    ctrl.erase(ctrl.begin() + q, ctrl.begin() + q + 6);
    ctrl.insert(ctrl.begin() + q, 0.0);
    ctrl.erase(ctrl.begin() + 13);
    ctrl.insert(ctrl.begin() + 13, { 1, 0, 0.29585798816568054, 59.1715976331361, 1, 530.72 });
    auto withDroop = ctrl;
    withDroop.insert(withDroop.end(), { 1, 1, 9.553965393393734e-05, 1, 0 });
    TwoLC a("a", "AC1_DC1", l1Conv(true, true, 249999.62, 11385.35), ctrl, bw120(4));
    TwoLC b("b", "AC1_DC1", l1Conv(true, true, 249999.62, 11385.35), withDroop, bw120(4));
    a.solveEquilibrium(); a.computeABCD();
    EXPECT_NO_THROW(b.solveEquilibrium());
    b.computeABCD();
    const double lowDiff = (acY(a, 1.0) - acY(b, 1.0)).norm() / acY(a, 1.0).norm();
    const double highDiff = (acY(a, 1000.0) - acY(b, 1000.0)).norm() / acY(a, 1000.0).norm();
    EXPECT_GT(lowDiff, 0.05);
    EXPECT_LT(highDiff, 0.01);
}

namespace {
// EPRI inverter (L1 plant with LCL and damping) with the voltage-source GFM: type 1 droop, 2 VSM, 3 dVOC.
std::vector<double> gfmCtrl(int type, double tau_f = 0.005, double damping = 0.0, bool pll = false, bool pLoop = false,
    bool vLoop = true) {
    const double S = 250e3, Vb = 530.7227776, Ib = 314.0371465, w0 = 2.0 * M_PI * 60.0;
    std::vector<double> c;
    if (pll) c.insert(c.end(), { 1, 0, 0.03768445758127967, 0.3768445758127967, 1, 0 }); else c.push_back(0);
    c.push_back(0);                                                             // dc_voltage
    if (pLoop) c.insert(c.end(), { 1, 0, 6.28e-4, 0.0251, 1, 250e3 }); else c.push_back(0);   // active_power
    if (vLoop) c.insert(c.end(), { 1, 0, 3.0 * Ib / Vb, 10.0 * Ib / Vb, 1, Vb }); else c.push_back(0);   // ac_voltage
    c.insert(c.end(), { 0, 0, 0 });                                             // reactive_power, energy, zcc
    c.insert(c.end(), { 1, 0, 0.845, 33.8, 2, 0, 0 });                          // occ
    c.insert(c.end(), { 0, 0 });                                                // ccc, droop
    c.insert(c.end(), { 1, 0, w0 / 30.0 / S, Vb / 22.22 / S, 6,                 // gfm: P-f 30 pu, Q-V 22.22 pu
        double(type), 0.005, type == 2 ? tau_f : 0.0, damping, type == 3 ? 0.4154 : 0.0, type == 3 ? 1.0 / w0 : 0.0 });
    c.insert(c.end(), { 0, 1, 0 });                                             // frequency_droop, cf_compensation, voltage_droop
    return c;
}
}

TEST(TwoLC, VoltageSourceGfmHoldsTheOperatingPoint) {
    for (int type = 1; type <= 3; ++type) {
        TwoLC c("c", "AC1_DC1", l1Conv(true, true, 249999.62, 11385.35), gfmCtrl(type), bw120(4));
        ASSERT_NO_THROW(c.solveEquilibrium()) << "type " << type;
        const Eigen::VectorXd x = c.getEquilibriumState();
        const Eigen::Vector3d u(1400.0, 494.77929118486276, 0.0);
        EXPECT_LT(c.computeStateDerivatives(x, u).norm(), 1e-6) << "type " << type;
        double id = 0.0, iq = 0.0, isz = 0.0;
        c.equilibriumCurrents(id, iq, isz);
        EXPECT_NEAR(1.5 * 494.77929118486276 * id, 249999.62, 1e-2) << "type " << type;
        c.computeABCD();
        EXPECT_TRUE(c.getA().allFinite());
    }
}

TEST(TwoLC, VoltageSourceGfmTypesAgreeWhereTheyMust) {
    auto mk = [](int type, double tau_f) {
        auto c = std::make_unique<TwoLC>("c", "AC1_DC1", l1Conv(true, true, 249999.62, 11385.35), gfmCtrl(type, tau_f), bw120(4));
        c->solveEquilibrium(); c->computeABCD();
        return c;
    };
    auto pd = mk(1, 0.0), pf = mk(2, 1e-6), pv = mk(2, 0.05), po = mk(3, 0.0);
    TwoLC& droop = *pd; TwoLC& vsmFast = *pf; TwoLC& vsm = *pv; TwoLC& dvoc = *po;
    auto rel = [](TwoLC& a, TwoLC& b, double f) { return (acY(a, f) - acY(b, f)).norm() / acY(a, f).norm(); };
    // a VSM without inertia is the droop control
    for (double f : { 1.0, 10.0, 100.0 }) EXPECT_LT(rel(droop, vsmFast, f), 1e-3) << f;
    // inertia changes the admittance around the synchronising dynamics, not at high frequency
    EXPECT_GT(rel(droop, vsm, 5.0), 0.02);
    for (TwoLC* o : { &vsm, &dvoc }) EXPECT_LT(rel(droop, *o, 1500.0), 0.01);
    // the dVOC voltage dynamics differ from the droop at low frequency
    EXPECT_GT(rel(droop, dvoc, 5.0), 1e-3);
}

TEST(TwoLC, VoltageSourceGfmRejectsInconsistentData) {
    const auto conv = l1Conv(true, true, 249999.62, 11385.35);
    EXPECT_THROW(TwoLC("c", "AC1_DC1", conv, gfmCtrl(1, 0.005, 0.0, false, true), bw120(4)), std::invalid_argument);   // + P loop
    EXPECT_THROW(TwoLC("c", "AC1_DC1", conv, gfmCtrl(1, 0.005, 0.0, false, false, false), bw120(4)), std::invalid_argument);   // no voltage PI
    EXPECT_THROW(TwoLC("c", "AC1_DC1", conv, gfmCtrl(2, 0.005, 0.1, false), bw120(4)), std::invalid_argument);   // damping without PLL
    EXPECT_THROW(TwoLC("c", "AC1_DC1", conv, gfmCtrl(2, 0.0), bw120(4)), std::invalid_argument);                   // VSM without tau_f
    TwoLC damped("c", "AC1_DC1", conv, gfmCtrl(2, 0.005, 0.0037, true), bw120(4));
    EXPECT_NO_THROW(damped.solveEquilibrium());
}

// ---------------------------------------------------------------- audit fixes (Dec 2026)
TEST(TwoLC, WithoutControllersStopsWithAMessage) {
    // converter_params only (C++; JSON without "controllers" is refused by the builder): a clear error, no crash
    TwoLC c("c", "AC1_DC1", l1Conv(false, false));
    EXPECT_THROW(c.solveEquilibrium(), std::runtime_error);
    const Eigen::VectorXd x = Eigen::VectorXd::Zero(c.getNumberOfInternalStates());
    EXPECT_THROW(c.computeStateDerivatives(x, Eigen::Vector3d(1400.0, 494.77929118486276, 0.0)), std::runtime_error);
}

namespace {
std::vector<double> withDroopOffset(std::vector<double> ctrl, double dw0) {   // l1Ctrl(true, ...): ref of frequency_droop
    ctrl[ctrl.size() - 2] = dw0;
    return ctrl;
}
}

TEST(TwoLC, FrequencyDroopOffsetKeepsTheOperatingPoint) {
    // The loop regulates P + k (dw - dw0); at dw = 0 the reference holds -k dw0, so the converter delivers the
    // operating-point P for any offset and the linearisation does not depend on it.
    const double vt = 494.77929118486276;
    TwoLC a("a", "AC1_DC1", l1Conv(true, true), l1Ctrl(true, true), bw120(4));
    TwoLC b("b", "AC1_DC1", l1Conv(true, true), withDroopOffset(l1Ctrl(true, true), 0.1), bw120(4));
    a.solveEquilibrium(); a.computeABCD();
    ASSERT_NO_THROW(b.solveEquilibrium());
    b.computeABCD();
    double id = 0.0, iq = 0.0, isz = 0.0;
    b.equilibriumCurrents(id, iq, isz);
    EXPECT_NEAR(1.5 * vt * id, 249999.65, 1e-3);
    for (double f : { 1.0, 60.0, 700.0 })
        EXPECT_LT((acY(a, f) - acY(b, f)).norm(), 1e-6 * acY(a, f).norm()) << f;
    // L filter: the reference comes from update_operating_point (OPF); a P event is the power at dw = 0
    TwoLC c("c", "AC1_DC1", l1Conv(false, false), withDroopOffset(l1Ctrl(true, false), 0.5));
    c.update_operating_point(vt, 0.0, 249999.65, -27765.28, 1400.0, 249999.65);
    EXPECT_NO_THROW(c.solveEquilibrium());
    double p = 0.0;
    ASSERT_TRUE(c.dqReference("P", p));
    EXPECT_NEAR(p, 249999.65, 1e-6);
    // without it the given reference (0) cannot hold the operating point: a clear error
    TwoLC d("d", "AC1_DC1", l1Conv(false, false), withDroopOffset(l1Ctrl(true, false), 0.5));
    EXPECT_THROW(d.solveEquilibrium(), std::runtime_error);
}

TEST(TwoLC, LclReferenceOverwriteIsReported) {
    TwoLC c("c", "AC1_DC1", l1Conv(true, true), l1Ctrl(true, true), bw120(4));   // P and Q refs 0: not used
    testing::internal::CaptureStderr();
    c.solveEquilibrium();
    EXPECT_NE(testing::internal::GetCapturedStderr().find("[WARN]"), std::string::npos);
    testing::internal::CaptureStderr();
    c.solveEquilibrium();   // the references it set itself: no warning
    TwoLC d("d", "AC1_DC1", l1Conv(true, true), l1Ctrl(true, true), bw120(4));
    d.update_operating_point(494.77929118486276, 0.0, 249999.65, -27765.28, 1400.0, 249999.65);   // terminal values
    d.solveEquilibrium();
    EXPECT_EQ(testing::internal::GetCapturedStderr().find("[WARN]"), std::string::npos);
}

TEST(TwoLC, GfmSetPointEventsAndEvaluateKeepTheReferences) {
    TwoLC c("c", "AC1_DC1", l1Conv(true, true, 249999.62, 11385.35), gfmCtrl(1), bw120(4));
    c.solveEquilibrium();
    const Eigen::VectorXd x = c.getEquilibriumState();
    const Eigen::Vector3d u(1400.0, 494.77929118486276, 0.0);
    double v0 = 0.0, p0 = 0.0, v1 = 0.0;
    ASSERT_TRUE(c.dqReference("V", v0));
    ASSERT_TRUE(c.dqReference("P", p0));
    EXPECT_GT(v0, 400.0);   // V_nom at C_f (peak phase), not the zero the q-axis loop left behind
    EXPECT_GT(p0, 2e5);
    EXPECT_LT(c.computeStateDerivatives(x, u).norm(), 1e-6);
    ASSERT_TRUE(c.dqReference("V", v1));
    EXPECT_EQ(v1, v0);      // evaluate leaves the reference
    ASSERT_TRUE(c.dqSetReference("V", 1.01 * v0));
    EXPECT_GT(c.computeStateDerivatives(x, u).norm(), 1.0);   // the voltage loop sees the new set-point
    ASSERT_TRUE(c.dqReference("V", v1));
    EXPECT_DOUBLE_EQ(v1, 1.01 * v0);
    ASSERT_TRUE(c.dqSetReference("V", v0));
    ASSERT_TRUE(c.dqSetReference("P", p0 + 1000.0));
    EXPECT_GT(c.computeStateDerivatives(x, u).norm(), 1e-3);  // the angle turns: k_f 1000 W
}

TEST(TwoLC, GfmSensorPllUsesItsFilter) {
    // VSM with PLL damping: the pll_voltage filter acts on the v_q of the sensor PLL (it had no effect)
    auto filters = [](double f_pll) {
        return std::vector<double>{ 1, 0, 0, f_pll, 4, 1, 0, 0, 120.0, 4, 1, 0, 0, 120.0, 4, 1, 0, 0, 120.0, 4 };
    };
    const auto conv = l1Conv(true, true, 249999.62, 11385.35);
    TwoLC a("a", "AC1_DC1", conv, gfmCtrl(2, 0.05, 0.5, true), filters(120.0));
    TwoLC b("b", "AC1_DC1", conv, gfmCtrl(2, 0.05, 0.5, true), filters(5.0));
    a.solveEquilibrium(); a.computeABCD();
    b.solveEquilibrium(); b.computeABCD();
    EXPECT_GT((acY(a, 2.0) - acY(b, 2.0)).norm(), 1e-6 * acY(a, 2.0).norm());
}

TEST(TwoLC, ControllerReferenceBoundsAndCurrentLoopChannels) {
    ProportionalIntegralController pi("pi", { 1.0, 1.0 }, 1);
    EXPECT_THROW(pi.setReference({ 1.0, 2.0 }), std::out_of_range);
    EXPECT_THROW(pi.setReference(1.0, 1), std::out_of_range);
    EXPECT_NO_THROW(pi.setReference({ 3.0 }));
    auto ctrl = l1Ctrl(false, false);
    ctrl[26] = 1;                          // occ with one channel (n = 1, one reference)
    ctrl.erase(ctrl.begin() + 28);
    EXPECT_THROW(TwoLC("c", "AC1_DC1", l1Conv(false, false), ctrl), std::invalid_argument);
}

TEST(TwoLC, EquilibriumCurrentsDoNotDependOnLaterEvaluations) {
    TwoLC c = make(false);
    c.solveEquilibrium();
    double id0 = 0.0, iq0 = 0.0, isz0 = 0.0, id1 = 0.0, iq1 = 0.0, isz1 = 0.0;
    c.equilibriumCurrents(id0, iq0, isz0);
    c.computeABCD();   // evaluates at perturbed points
    Eigen::VectorXd x = c.getEquilibriumState();
    x.array() += 1.0;
    c.computeStateDerivatives(x, Eigen::Vector3d(640e3, 2e5, 1e4));
    c.equilibriumCurrents(id1, iq1, isz1);
    EXPECT_EQ(isz0, isz1);
    EXPECT_NEAR(3.0 * isz0 * 640e3, -70e6, 0.02 * 70e6);   // DC power = AC power + reactor losses
}

TEST(TwoLC, PeriodicLinearisation) {
    for (bool vdc_control : { false, true }) {
        TwoLC converter = make(vdc_control);
        ASSERT_NO_THROW(converter.solveEquilibrium());
        converter.computeABCD();
        // outputs by central differences with step 1e-5 (computeABCD): 1e-3 between point counts
        hssChecks(converter, 0.03 * 220e3 * std::sqrt(2.0 / 3.0), 1e-9, 2e-3);
    }
}

TEST(TwoLC, ModulationIndexWarnedOncePerConverter) {
    const double vm = 220e3 * std::sqrt(2.0 / 3.0);
    TwoLC ok = make(false);
    ok.solveEquilibrium();
    ok.computeABCD();
    ok.compute_y_parameters(50.0);
    EXPECT_NEAR(ok.modulationIndex(), 2.0 * vm / 640e3, 0.03);       // 0.561 and the reactor drop
    EXPECT_FALSE(ok.modulationWarned());

    TwoLC low = make(false);                                         // the same converter on half the DC voltage
    low.update_operating_point(vm, 0.0, -70e6, -20e6, 320e3, 70e6);
    low.solveEquilibrium();
    low.computeABCD();
    EXPECT_GT(low.modulationIndex(), 1.0);
    testing::internal::CaptureStderr();
    low.compute_y_parameters(50.0);
    low.compute_y_parameters(60.0);
    const std::string err = testing::internal::GetCapturedStderr();
    EXPECT_TRUE(low.modulationWarned());
    const size_t first = err.find("[WARN] 2LC");
    ASSERT_NE(first, std::string::npos);
    EXPECT_EQ(err.find("[WARN] 2LC", first + 1), std::string::npos);
}
