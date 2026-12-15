#include <gtest/gtest.h>
#include <array>
#include <memory>
#include "Elements/Load/Load.h"
#include "Elements/Source/DC_source.h"
#include "network/Bus.h"
#include "Solver/Helper_Functions/Standard_functions.h"
#include "utils.h"

#include <algorithm>
#include <filesystem>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

class TestElement : public testing::Test {};

// Test cases for getInputPins
TEST_F(TestElement, TestInputPins) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Case 1
    Load l1("l1", "AC1", 1, { 1, 1, 7 });
    EXPECT_EQ(l1.getInputPins(), 1);

    // Case 2
    Load l2("l2", "AC1", 3, { 7, 8, 9 });
    EXPECT_EQ(l2.getInputPins(), 3);

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// Test cases for getOutputPins
TEST_F(TestElement, TestOutputPins) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Case 1
    Load l1("l1", "AC1", 1, { 1, 1, 7 });
    EXPECT_EQ(l1.getOutputPins(), 1);

    // Case 2
    Load l2("l2", "AC1", 3, { 7, 8, 9 });
    EXPECT_EQ(l2.getOutputPins(), 3);

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// Test cases for getElementSymbol
TEST_F(TestElement, TestElementSymbol) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Case 1
    Load l1("l1", "AC1", 1, { 1, 1, 7 });
    EXPECT_EQ(l1.getElementSymbol(), "l1");

    // Case 2
    Load l2("l2", "AC1", 3, { 7, 8, 9 });
    EXPECT_EQ(l2.getElementSymbol(), "l2");

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// Test cases for printElementInfo
TEST_F(TestElement, TestPrintElementInfo) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();
    // Capture the output of std::cout to check for expected msgs
    testing::internal::CaptureStdout();

    // Case 1
    Load l1("l1", "AC1", 1, { 1, 1, 7 });
    l1.printElementInfo();
    std::string expected1 = "Element Symbol: l1, Input Pins: 1, Output Pins: 1";
    
    // Case 2
    Load l2("l2", "AC1", 3, { 7, 8, 9 });
    l2.printElementInfo();
    std::string expected2 = "Element Symbol: l2, Input Pins: 3, Output Pins: 3";
   
    // Stop GTest capturing Harmony's output to std::cout; save output to str    
    std::string coutoutput = testing::internal::GetCapturedStdout();

    // Check coutoutput contains the expected msgs
    EXPECT_FALSE(coutoutput.find(expected1) == std::string::npos);
    EXPECT_FALSE(coutoutput.find(expected2) == std::string::npos);

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// Test cases for printElementValues
TEST_F(TestElement, TestPrintElementValues) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();
    // Capture the output of std::cout to check for expected msgs
    testing::internal::CaptureStdout();

    // Case 1
    Load l1("l1", "AC1", 1, { 1, 1, 1 });
    l1.printElementValues();
    std::string expected = "Element : l1\n";
    expected += "Y matrix symbolic entries: \n";
    expected += "1.0/(1.0 + (0.0 + 1.0*I)*w + (-0.0 - 1.0*I)*w**(-1)) -1.0/(1.0 + (0.0 + 1.0*I)*w + (-0.0 - 1.0*I)*w**(-1)) \n";
    expected += "-1.0/(1.0 + (0.0 + 1.0*I)*w + (-0.0 - 1.0*I)*w**(-1)) 1.0/(1.0 + (0.0 + 1.0*I)*w + (-0.0 - 1.0*I)*w**(-1)) \n";

    // Stop GTest capturing Harmony's output to std::cout; save output to str    
    std::string coutoutput = testing::internal::GetCapturedStdout();

    // Check coutoutput contains the expected msgs
    EXPECT_FALSE(coutoutput.find(expected) == std::string::npos);
    
    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// Test cases for writeFile
TEST_F(TestElement, TestWriteFile) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Case 1
    Load l1("l1", "AC1", 1, { 1, 1, 1 });
    l1.writeFile(1000, 2000, 100);

    // Read expected data
    std::string expected = readFile(
        (std::filesystem::path(__FILE__).parent_path() / "data" / "l1.csv").string());

    // Check file was created in the exepcted path and with the expected name
    std::string actual;
    try {
        actual = readFile("files/l1.csv");
        if (actual.empty()) {
            throw std::runtime_error("File is empty");
        }
    }
    catch (std::runtime_error err) {
        FAIL() << "Element::writeFile did not produce the expected file";
    }

    // Check the file contains the expected content
    EXPECT_EQ(actual, expected);


    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// writeFile after the Park transformation: the dq matrix is smaller than the abc Y_matrix (audit P4: the
// loops ran over the abc size and read past the end).
TEST_F(TestElement, WriteFileUsesEvaluatedSizeAfterPark) {
    Load l3("l3dq", "AC1", 3, { 1, 1, 1 });
    l3.setTransformation(true);
    const auto Y = l3.compute_y_parameters(1000);
    ASSERT_FALSE(Y.empty());
    ASSERT_LT(Y.size(), static_cast<size_t>(6));
    l3.writeFile(1000, 2000, 3);
    l3.writeFile(std::vector<double>{ 1000.0, 1500.0 });
    const std::string text = readFile("files/l3dq.csv");
    ASSERT_FALSE(text.empty());
    const std::string firstLine = text.substr(0, text.find('\n'));
    const size_t commas = static_cast<size_t>(std::count(firstLine.begin(), firstLine.end(), ','));
    EXPECT_EQ(commas, 1 + Y.size() * Y[0].size());
}

// Test cases for compute_y_parameters
TEST_F(TestElement, TestComputeYParameters) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
 // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Case 1
    Load l1("l1", "AC1", 1, { 1, 1, 1 });
    std::vector<std::vector<complex<double>>> actual = l1.compute_y_parameters(1000);

    // Expected value
    std::vector<std::vector<complex<double>>> expected = {
        { {2.5330296552224018e-08, -0.0001591549430918953}, {-2.5330296552224018e-08, 0.0001591549430918953} },
        { {-2.5330296552224018e-08, 0.0001591549430918953}, {2.5330296552224018e-08, -0.0001591549430918953} }
    };

    // Check values match
    for (unsigned int i = 0; i < actual.size(); i++) {
        for (unsigned int j = 0; j < actual[i].size(); j++) {
            EXPECT_DOUBLE_EQ(actual[i][j].real(), expected[i][j].real());
            EXPECT_DOUBLE_EQ(actual[i][j].imag(), expected[i][j].imag());
        }
    }

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// Test cases for attachBus and getConnections
TEST_F(TestElement, TestBusConnections) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();
    testing::internal::CaptureStdout();

    // Create Bus objects
    Bus* bus1 = new Bus("bus1", "AC1", 1);
    Bus* bus2 = new Bus("bus2", "AC1", 7);
    
    Load l1("l1", "AC1", 1, { 1, 1, 1 });
    l1.attachBus(bus1, 1);
    l1.attachBus(bus2, 7);
   
    std::map<Bus*, int> connections = l1.getConnections();

    // connections map has 2 elements
    EXPECT_EQ(connections.size(), 2);
    
    // look for bus1 in connections
    EXPECT_NE(connections.find(bus1), connections.end());
    EXPECT_EQ(connections.find(bus1)->second, 1);
    
    // look for bus2 in connections
    EXPECT_NE(connections.find(bus2), connections.end());
    EXPECT_EQ(connections.find(bus2)->second, 7);

    // Cleanup
    delete bus1;
    delete bus2;

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
    testing::internal::GetCapturedStdout();
}

// Test cases for getBuses
TEST_F(TestElement, TestGetBuses) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();
    testing::internal::CaptureStdout();

    // Create Bus objects
    Bus* bus1 = new Bus("bus1", "AC1", 1);
    Bus* bus2 = new Bus("bus2", "AC1", 7);

    Load l1("l1", "AC1", 1, { 1, 1, 1 });
    // attached in the reverse order of the terminals: getBuses returns them by terminal, whatever the
    // order of the Bus* keys (heap addresses) is
    l1.attachBus(bus2, 7);
    l1.attachBus(bus1, 1);
    std::vector<Bus*> actual = l1.getBuses();

    ASSERT_EQ(actual.size(), 2);
    EXPECT_EQ(actual[0], bus1);
    EXPECT_EQ(actual[1], bus2);

    delete bus1;
    delete bus2;

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
    testing::internal::GetCapturedStdout();
}

// Test cases for getOtherBus
TEST_F(TestElement, TestGetOtherBuses) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();
    testing::internal::CaptureStdout();

    // Create Bus objects
    Bus* bus1 = new Bus("bus1", "AC1", 1);
    Bus* bus2 = new Bus("bus2", "AC1", 7);

    Load l1("l1", "AC1", 1, { 1, 1, 1 });
    l1.attachBus(bus1, 1);
    l1.attachBus(bus2, 7);

    EXPECT_EQ(l1.getOtherBus(bus1), bus2);
    EXPECT_EQ(l1.getOtherBus(bus2), bus1);

    delete bus1;
    delete bus2;

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
    testing::internal::GetCapturedStdout();
}

// A DC source between two non-ground buses: the branch equation v1 - v2 - R i = V carries V once (audit P5:
// the two terminal contributions cancelled and the source voltage vanished).
TEST_F(TestElement, DcSourceBetweenTwoBusesKeepsItsVoltage) {
    const auto bus1Owned = std::make_unique<Bus>("bus1", "DC1", 1);
    const auto bus2Owned = std::make_unique<Bus>("bus2", "DC1", 1);
    Bus* bus1 = bus1Owned.get();
    Bus* bus2 = bus2Owned.get();
    {
        DC_source src("src", "DC1", 1, 200.0, 1.0);
        src.attachBus(bus1, 1);
        src.attachBus(bus2, 2);
        std::unordered_map<Bus*, int> idx{ {bus1, 0}, {bus2, 1} };
        std::map<Element*, std::vector<RCP<const Basic>>> syms;
        SymEngine::DenseMatrix m = createZeroMatrix(3, 4);
        src.writeMNAmatrix(m, idx, 2, syms);
        EXPECT_TRUE(SymEngine::eq(*m.get(2, 3), *SymEngine::symbol("V_src0"))) << m.get(2, 3)->__str__();
    }
    {
        // only terminal 2 on a bus: unchanged (-v2 = -V)
        DC_source src("src", "DC1", 1, 200.0, 1.0);
        src.attachBus(bus2, 2);
        std::unordered_map<Bus*, int> idx{ {bus2, 0} };
        std::map<Element*, std::vector<RCP<const Basic>>> syms;
        SymEngine::DenseMatrix m = createZeroMatrix(2, 3);
        src.writeMNAmatrix(m, idx, 1, syms);
        EXPECT_TRUE(SymEngine::eq(*m.get(1, 2), *SymEngine::mul(SymEngine::minus_one, SymEngine::symbol("V_src0"))))
            << m.get(1, 2)->__str__();
    }
}

// Two uncoupled DC conductors reduce to a loop two-port: Z_loop = 2 Z.
TEST_F(TestElement, ReduceDcYBipolarLoop) {
    DC_source src("src", "DC1", 2, 800e3, 10.0);
    src.setTransformation(true);
    const auto Y = src.compute_y_parameters(50.0);
    ASSERT_EQ(Y.size(), 2u);
    ASSERT_EQ(Y[0].size(), 2u);
    EXPECT_NEAR(Y[0][0].real(), 0.05, 1e-12);
    EXPECT_NEAR(Y[0][1].real(), -0.05, 1e-12);
    EXPECT_NEAR(Y[1][0].real(), -0.05, 1e-12);
    EXPECT_NEAR(Y[1][1].real(), 0.05, 1e-12);
    EXPECT_NEAR(Y[0][0].imag(), 0.0, 1e-12);
}

// PowerImpedance frame (vq = −V sin): a shunt inductor has Z_dq = +ω0 L and Z_qd = −ω0 L.
TEST_F(TestElement, ParkA0ShuntInductorHasDesignReportCrossCoupling) {
    const double L = 0.05;
    const double f0 = 50.0;
    const double f = 10.0;
    const double w0 = 2.0 * M_PI * f0;
    auto y_at = [&](double freq) {
        const std::complex<double> y(0.0, -1.0 / (2.0 * M_PI * freq * L));
        std::vector<std::vector<std::complex<double>>> Y(
            3, std::vector<std::complex<double>>(3, { 0.0, 0.0 }));
        Y[0][0] = Y[1][1] = Y[2][2] = y;
        return Y;
    };
    const auto Ydq = apply_park_A0(y_at(f - f0), y_at(f + f0));
    ASSERT_EQ(Ydq.size(), 2u);
    const auto a = Ydq[0][0];
    const auto b = Ydq[0][1];
    const auto c = Ydq[1][0];
    const auto d = Ydq[1][1];
    const auto det = a * d - b * c;
    const auto zdd = d / det;
    const auto zdq = -b / det;
    const auto zqd = -c / det;
    const auto zqq = a / det;
    const double x = 2.0 * M_PI * f * L;
    EXPECT_NEAR(zdd.real(), 0.0, 1e-6);
    EXPECT_NEAR(zdd.imag(), x, 1e-6);
    EXPECT_NEAR(zqq.real(), 0.0, 1e-6);
    EXPECT_NEAR(zqq.imag(), x, 1e-6);
    EXPECT_NEAR(zdq.real(), w0 * L, 1e-6);
    EXPECT_NEAR(zdq.imag(), 0.0, 1e-6);
    EXPECT_NEAR(zqd.real(), -w0 * L, 1e-6);
    EXPECT_NEAR(zqd.imag(), 0.0, 1e-6);
}

TEST_F(TestElement, ParkA0BalancedShuntIsScaledIdentity) {
    const std::complex<double> y(0.5, -0.1);
    std::vector<std::vector<std::complex<double>>> Yabc(
        3, std::vector<std::complex<double>>(3, { 0.0, 0.0 }));
    Yabc[0][0] = Yabc[1][1] = Yabc[2][2] = y;
    const auto Ydq = apply_park_A0(Yabc, Yabc);
    ASSERT_EQ(Ydq.size(), 2u);
    ASSERT_EQ(Ydq[0].size(), 2u);
    EXPECT_NEAR(Ydq[0][0].real(), y.real(), 1e-12);
    EXPECT_NEAR(Ydq[0][0].imag(), y.imag(), 1e-12);
    EXPECT_NEAR(Ydq[1][1].real(), y.real(), 1e-12);
    EXPECT_NEAR(Ydq[1][1].imag(), y.imag(), 1e-12);
    EXPECT_NEAR(std::abs(Ydq[0][1]), 0.0, 1e-12);
    EXPECT_NEAR(std::abs(Ydq[1][0]), 0.0, 1e-12);
}

TEST_F(TestElement, ParkYeffBalancedMatchesA0AndCCouplingVanishes) {
    const std::complex<double> y(0.4, 0.2);
    std::vector<std::vector<std::complex<double>>> Yabc(
        3, std::vector<std::complex<double>>(3, { 0.0, 0.0 }));
    Yabc[0][0] = Yabc[1][1] = Yabc[2][2] = y;

    const auto Cm = apply_park_C_minus(Yabc);
    const auto Cp = apply_park_C_plus(Yabc);
    ASSERT_EQ(Cm.size(), 2u);
    ASSERT_EQ(Cp.size(), 2u);
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            EXPECT_NEAR(std::abs(Cm[i][j]), 0.0, 1e-12) << "C-(" << i << "," << j << ")";
            EXPECT_NEAR(std::abs(Cp[i][j]), 0.0, 1e-12) << "C+(" << i << "," << j << ")";
        }

    const auto Ya0 = apply_park_A0(Yabc, Yabc);
    const auto Yeff = apply_park_Yeff(Yabc, Yabc, Yabc, Yabc);
    ASSERT_EQ(Yeff.size(), 2u);
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            EXPECT_NEAR(Yeff[i][j].real(), Ya0[i][j].real(), 1e-12);
            EXPECT_NEAR(Yeff[i][j].imag(), Ya0[i][j].imag(), 1e-12);
        }
}

TEST_F(TestElement, ParkYeffUnbalancedDiffersFromA0) {
    std::vector<std::vector<std::complex<double>>> Yabc(
        3, std::vector<std::complex<double>>(3, { 0.0, 0.0 }));
    Yabc[0][0] = { 0.5, 0.0 };
    Yabc[1][1] = { 0.5, 0.0 };
    Yabc[2][2] = { 0.2, 0.0 };

    const auto Ya0 = apply_park_A0(Yabc, Yabc);
    const auto Yeff = apply_park_Yeff(Yabc, Yabc, Yabc, Yabc);
    const auto Cm = apply_park_C_minus(Yabc);
    double cnorm = 0.0;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j)
            cnorm += std::norm(Cm[i][j]);
    EXPECT_GT(cnorm, 1e-8);

    double diff = 0.0;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j)
            diff += std::norm(Yeff[i][j] - Ya0[i][j]);
    EXPECT_GT(std::sqrt(diff), 1e-8);
}

TEST_F(TestElement, ParkYeffOrderRecursion) {
    // Unbalanced series R-L per phase: Yabc(F) at the odd multiples F = f + (2j - 1) f0.
    const double f = 23.0, f0 = 50.0;
    auto Yabc = [](double F) {
        std::vector<std::vector<std::complex<double>>> Y(3, std::vector<std::complex<double>>(3, { 0.0, 0.0 }));
        const std::array<double, 3> R = { 1.0, 1.3, 0.7 }, L = { 0.05, 0.08, 0.03 };
        for (int k = 0; k < 3; ++k)
            Y[k][k] = 1.0 / std::complex<double>(R.at(k), 2.0 * M_PI * F * L.at(k));
        Y[0][1] = Y[1][0] = 0.1 * Y[0][0];
        return Y;
    };
    auto stack = [&](int N) {
        std::vector<std::vector<std::vector<std::complex<double>>>> v;
        for (int j = -N; j <= N + 1; ++j) v.push_back(Yabc(f + (2.0 * j - 1.0) * f0));
        return v;
    };
    // order 1 is apply_park_Yeff
    const auto y1 = apply_park_Yeff_order(stack(1), 1);
    const auto ref = apply_park_Yeff(Yabc(f - 3 * f0), Yabc(f - f0), Yabc(f + f0), Yabc(f + 3 * f0));
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j)
            EXPECT_NEAR(std::abs(y1[i][j] - ref[i][j]), 0.0, 1e-14 * std::abs(ref[0][0]));
    // order 2 and 3: same equations, larger chain (the dq chain of an abc-LTI element converges at once)
    const auto y2 = apply_park_Yeff_order(stack(2), 2);
    const auto y3 = apply_park_Yeff_order(stack(3), 3);
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            EXPECT_TRUE(std::isfinite(std::abs(y2[i][j])));
            EXPECT_NEAR(std::abs(y3[i][j] - y2[i][j]), 0.0, 1e-9 * std::abs(y2[0][0]));
        }
    EXPECT_THROW(apply_park_Yeff_order(stack(1), 2), std::invalid_argument);
}

TEST_F(TestElement, ParkYeffOrderMatchesTruncatedHtm) {
    // Independent reference: the dq harmonic transfer matrix of an unbalanced abc element from the Park transform
    // sampled over one period (amplitude invariant, vd from cos, vq from +sin: Harmony's q axis, the reverse of
    // PSCAD's), bands w + 2k wo for |k| <= N, reduced onto band 0 by one Schur complement (sideband currents zero).
    using cd = std::complex<double>;
    const double f = 23.0, f0 = 50.0;
    auto Yabc = [](double F) {
        Eigen::Matrix3cd Y = Eigen::Matrix3cd::Zero();
        const std::array<double, 3> R = { 1.0, 1.3, 0.7 }, L = { 0.05, 0.08, 0.03 }, C = { 2e-6, 1e-6, 3e-6 };
        const cd s(0.0, 2.0 * M_PI * F);
        for (int k = 0; k < 3; ++k)
            Y(k, k) = 1.0 / (R.at(k) + s * L.at(k)) + s * C.at(k);
        Y(0, 1) = Y(1, 0) = 0.1 / (0.5 + s * 0.02);
        Y(1, 2) = Y(2, 1) = -s * 0.5e-6;
        return Y;
    };
    auto vec = [](const Eigen::Matrix3cd& Y) {
        std::vector<std::vector<cd>> v(3, std::vector<cd>(3));
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) v[i][j] = Y(i, j);
        return v;
    };
    // Fourier coefficients of T(th) (2x3) and T^-1(th) (3x2) at e^{+j th} (p) and e^{-j th} (m)
    Eigen::Matrix<cd, 2, 3> Sp = Eigen::Matrix<cd, 2, 3>::Zero(), Sm = Sp;
    Eigen::Matrix<cd, 3, 2> Tp = Eigen::Matrix<cd, 3, 2>::Zero(), Tm = Tp;
    const int M = 720;
    for (int m = 0; m < M; ++m) {
        const double th = 2.0 * M_PI * m / M;
        Eigen::Matrix<cd, 2, 3> T;
        Eigen::Matrix<cd, 3, 2> Ti;
        for (int i = 0; i < 3; ++i) {
            const double a = th - 2.0 * M_PI * i / 3.0;
            T(0, i) = 2.0 / 3.0 * std::cos(a);
            T(1, i) = 2.0 / 3.0 * std::sin(a);
            Ti(i, 0) = std::cos(a);
            Ti(i, 1) = std::sin(a);
        }
        const cd ep = std::exp(cd(0.0, -th)) / double(M), em = std::exp(cd(0.0, th)) / double(M);
        Sp += T * ep; Sm += T * em; Tp += Ti * ep; Tm += Ti * em;
    }
    for (int N = 1; N <= 6; ++N) {
        const Eigen::Index nb = 2 * N + 1;
        const Eigen::Index n0 = 2 * static_cast<Eigen::Index>(N);   // first row of band 0
        Eigen::MatrixXcd H = Eigen::MatrixXcd::Zero(2 * nb, 2 * nb);
        for (int l = -N; l <= N; ++l) {
            const double wl = f + 2.0 * l * f0;
            const Eigen::Matrix3cd Yp = Yabc(wl + f0), Ym = Yabc(wl - f0);
            const int c = 2 * (l + N);
            H.block(c, c, 2, 2) = Sp * Ym * Tm + Sm * Yp * Tp;
            if (l + 1 <= N) H.block(c + 2, c, 2, 2) = Sp * Yp * Tp;      // to band l + 1
            if (l - 1 >= -N) H.block(c - 2, c, 2, 2) = Sm * Ym * Tm;     // to band l - 1
        }
        if (N == 1) {   // band 0 alone is the block A0
            const auto A0 = apply_park_A0(vec(Yabc(f - f0)), vec(Yabc(f + f0)));
            for (int i = 0; i < 2; ++i)
                for (int j = 0; j < 2; ++j)
                    EXPECT_NEAR(std::abs(A0[i][j] - H(n0 + i, n0 + j)), 0.0, 1e-12 * H.block(n0, n0, 2, 2).norm());
        }
        std::vector<int> side;
        for (int r = 0; r < 2 * nb; ++r)
            if (r / 2 != N) side.push_back(r);
        Eigen::MatrixXcd H00 = H.block(n0, n0, 2, 2), H0s(2, side.size()), Hs0(side.size(), 2), Hss(side.size(), side.size());
        const auto ns = static_cast<Eigen::Index>(side.size());
        for (Eigen::Index a = 0; a < ns; ++a) {
            const int sa = side.at(static_cast<size_t>(a));
            for (int i = 0; i < 2; ++i) {
                H0s(i, a) = H(n0 + i, sa);
                Hs0(a, i) = H(sa, n0 + i);
            }
            for (Eigen::Index b = 0; b < ns; ++b) Hss(a, b) = H(sa, side.at(static_cast<size_t>(b)));
        }
        const Eigen::MatrixXcd ref = H00 - H0s * Hss.fullPivLu().solve(Hs0);
        std::vector<std::vector<std::vector<cd>>> st;
        for (int j = -N; j <= N + 1; ++j) st.push_back(vec(Yabc(f + (2.0 * j - 1.0) * f0)));
        const auto y = apply_park_Yeff_order(st, N);
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j)
                EXPECT_NEAR(std::abs(y[i][j] - ref(i, j)), 0.0, 1e-11 * ref.norm()) << "order " << N;
    }
}

TEST_F(TestElement, ParkYclosedOrder) {
    // The grid's sidebands closed by a device: no device = Y_eff to that order; a stiff device in the sidebands
    // = A0; a device without coupling blocks = A0 - C-(A0(w - 2wo) + Yd)^-1 C+ - C+(A0(w + 2wo) + Yd)^-1 C-.
    using cd = std::complex<double>;
    const double f = 23.0, f0 = 50.0;
    auto Yabc = [](double F) {
        std::vector<std::vector<cd>> Y(3, std::vector<cd>(3, { 0.0, 0.0 }));
        const std::array<double, 3> R = { 1.0, 1.3, 0.7 }, L = { 0.05, 0.08, 0.03 };
        for (int k = 0; k < 3; ++k)
            Y[k][k] = 1.0 / cd(R.at(k), 2.0 * M_PI * F * L.at(k));
        Y[0][1] = Y[1][0] = 0.1 * Y[0][0];
        return Y;
    };
    auto mat = [](const std::vector<std::vector<cd>>& v) {
        Eigen::MatrixXcd M(v.size(), v.size());
        for (size_t i = 0; i < v.size(); ++i)
            for (size_t j = 0; j < v.size(); ++j) M(static_cast<Eigen::Index>(i), static_cast<Eigen::Index>(j)) = v[i][j];
        return M;
    };
    auto vec = [](const Eigen::MatrixXcd& M) {
        std::vector<std::vector<cd>> v(M.rows(), std::vector<cd>(M.cols()));
        for (int i = 0; i < M.rows(); ++i)
            for (int j = 0; j < M.cols(); ++j) v[i][j] = M(i, j);
        return v;
    };
    for (int N = 1; N <= 3; ++N) {
        std::vector<std::vector<std::vector<cd>>> st;
        for (int j = -N; j <= N + 1; ++j) st.push_back(Yabc(f + (2.0 * j - 1.0) * f0));
        const Eigen::Index nb = 2 * N + 1;
        const Eigen::Index n0 = 2 * static_cast<Eigen::Index>(N);   // first row of band 0
        const Eigen::MatrixXcd A0 = mat(apply_park_A0(Yabc(f - f0), Yabc(f + f0)));
        const Eigen::MatrixXcd G = mat(park_lifted_grid(st, N));
        ASSERT_EQ(G.rows(), 2 * nb);
        EXPECT_LT((G.block(n0, n0, 2, 2) - A0).norm(), 1e-14 * A0.norm());

        Eigen::MatrixXcd H = Eigen::MatrixXcd::Zero(2 * nb, 2 * nb);
        const Eigen::MatrixXcd yeff = mat(apply_park_Yeff_order(st, N));
        EXPECT_LT((mat(apply_park_Yclosed_order(st, N, vec(H))) - yeff).norm(), 1e-12 * yeff.norm()) << "order " << N;

        for (Eigen::Index k = 0; k < nb; ++k)
            if (k != N) H.block(2 * k, 2 * k, 2, 2) = 1e9 * Eigen::Matrix2cd::Identity();
        EXPECT_LT((mat(apply_park_Yclosed_order(st, N, vec(H))) - A0).norm(), 1e-6 * A0.norm()) << "order " << N;
    }
    {   // order 1, a device without coupling blocks; its block (0, 0) does not enter
        std::vector<std::vector<std::vector<cd>>> st;
        for (int j = -1; j <= 2; ++j) st.push_back(Yabc(f + (2.0 * j - 1.0) * f0));
        Eigen::Matrix2cd Ym, Yp;
        Ym << cd(0.3, 0.1), cd(-0.05, 0.2), cd(0.07, -0.1), cd(0.25, 0.3);
        Yp << cd(0.1, -0.2), cd(0.02, 0.01), cd(-0.03, 0.04), cd(0.15, -0.1);
        Eigen::MatrixXcd H = Eigen::MatrixXcd::Zero(6, 6);
        H.block(0, 0, 2, 2) = Ym;
        H.block(2, 2, 2, 2) = 5.0 * Eigen::Matrix2cd::Identity();
        H.block(4, 4, 2, 2) = Yp;
        const Eigen::MatrixXcd A0 = mat(apply_park_A0(st[1], st[2]));
        const Eigen::MatrixXcd ref = A0
            - mat(apply_park_C_minus(st[1])) * (mat(apply_park_A0(st[0], st[1])) + Ym).inverse() * mat(apply_park_C_plus(st[1]))
            - mat(apply_park_C_plus(st[2])) * (mat(apply_park_A0(st[2], st[3])) + Yp).inverse() * mat(apply_park_C_minus(st[2]));
        EXPECT_LT((mat(apply_park_Yclosed_order(st, 1, vec(H))) - ref).norm(), 1e-12 * ref.norm());
        // coupling blocks of the device change the result
        H.block(0, 2, 2, 2) = 0.05 * Eigen::Matrix2cd::Identity();
        H.block(2, 0, 2, 2) = 0.05 * Eigen::Matrix2cd::Identity();
        EXPECT_GT((mat(apply_park_Yclosed_order(st, 1, vec(H))) - ref).norm(), 1e-6 * ref.norm());
        EXPECT_THROW(apply_park_Yclosed_order(st, 1, vec(Eigen::MatrixXcd::Zero(4, 4))), std::invalid_argument);
    }
    for (int N = 1; N <= 2; ++N) {   // a balanced grid does not couple the bands: A0 whatever closes the sidebands
        auto Ybal = [](double F) {
            const cd y = 1.0 / cd(1.0, 2.0 * M_PI * F * 0.05);
            std::vector<std::vector<cd>> Y(3, std::vector<cd>(3, 0.1 * y));
            for (int k = 0; k < 3; ++k) Y[k][k] = y;
            return Y;
        };
        std::vector<std::vector<std::vector<cd>>> st;
        for (int j = -N; j <= N + 1; ++j) st.push_back(Ybal(f + (2.0 * j - 1.0) * f0));
        const Eigen::Index nb = 2 * N + 1;
        const Eigen::MatrixXcd A0 = mat(apply_park_A0(Ybal(f - f0), Ybal(f + f0)));
        Eigen::MatrixXcd H = Eigen::MatrixXcd::Zero(2 * nb, 2 * nb);
        for (Eigen::Index k = 0; k < nb; ++k) H.block(2 * k, 2 * k, 2, 2) << cd(0.3, 0.1 * static_cast<double>(k)), cd(-0.05, 0.2), cd(0.07, -0.1), cd(0.25, 0.3);
        EXPECT_LT((mat(apply_park_Yclosed_order(st, N, vec(H))) - A0).norm(), 1e-12 * A0.norm()) << "order " << N;
    }
}
