#include <gtest/gtest.h>
#include "Elements/Impedance/Impedance.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

class TestImpedance : public testing::Test {};

// Test cases for Impedance constructor
TEST_F(TestImpedance, TestConstructor) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Test excepction for invalid number of pins(
    // Pins must be > 0
    //EXPECT_THROW(Impedance("z", 0, DenseMatrix(1, 1, { div(integer(1), mul(j, omega)) })), std::invalid_argument);
    //EXPECT_THROW(Impedance("z", -1, DenseMatrix(1, 1, { div(integer(1), mul(j, omega)) })), std::invalid_argument);

    // Test exception for invalid number of values
    // values.ncols() = 1, or values.ncols() = num pins
    // case: pins = 1 & values.ncols = 2
    EXPECT_THROW(Impedance("z", "AC1", 1, DenseMatrix(1, 2, { div(integer(1), mul(j, omega)), mul(j, omega) })), std::invalid_argument);
    // case: pins = 3 & values.ncols = 2
    EXPECT_THROW(Impedance("z", "AC1", 3, DenseMatrix(1, 2, { div(integer(1), mul(j, omega)), mul(j, omega) })), std::invalid_argument);
    // case: pins = 2 & values.ncols = 2
    EXPECT_NO_THROW(Impedance("z", "AC1", 2, DenseMatrix(1, 2, { div(integer(1), mul(j, omega)), mul(j, omega) })));

    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// Test cases for YMatrx
TEST_F(TestImpedance, TestYMatrix) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Case 1
    Impedance z1("z1", "AC1", 1, DenseMatrix(1, 1, { div(integer(1), mul(j, omega)) })); // 1/wi
    MatrixXcd y1 = vectorToMatrix(z1.compute_y_parameters(10000));
    MatrixXcd y1expected(2, 2);
    y1expected(0, 0) = std::complex<double>(0, 2*M_PI*10000);
    y1expected(0, 1) = std::complex<double>(0, -2 * M_PI * 10000);
    y1expected(1, 0) = std::complex<double>(0, -2 * M_PI * 10000);
    y1expected(1, 1) = std::complex<double>(0, 2 * M_PI * 10000);
    EXPECT_TRUE(y1.isApprox(y1expected, 1e-5));

    // Case 2
    Impedance z2("z2", "AC1", 2, DenseMatrix(1, 2, { div(integer(1), mul(j, omega)), mul(integer(2), mul(j, omega))})); // 1/wi, 2*(wi)
    MatrixXcd y2 = vectorToMatrix(z2.compute_y_parameters(1500));    
    MatrixXcd y2expected(4, 4);
    std::complex<double> i1500(0, 2 * M_PI * 1500);
    std::complex<double> i0(0, 0);
    std::complex<double> i33(0, 0.000333333/2/M_PI);
    y2expected << i1500, i0, -i1500, i0,
        i0, -i33, i0, i33,
        -i1500, i0, i1500, i0,
        i0, i33, i0, -i33;
    EXPECT_TRUE(y2.isApprox(y2expected, 1e-5));
    
 
    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}

// A numeric R + jX is R + L (X > 0) or R + C (X < 0) in the frequency domain, equal to 1/(R + jX) at
// the network frequency and the same as the DQsym port model.
TEST_F(TestImpedance, ComplexIsRLorRCEqualAtTheNetworkFrequency) {
    const std::complex<double> zL(2.0, 30.0), zC(5.0, -80.0);
    Impedance a("a", "AC1", 1, zL), c("c", "AC1", 1, zC);
    auto y00 = [](Impedance& z, double f) { return vectorToMatrix(z.compute_y_parameters(f))(0, 0); };
    EXPECT_NEAR(std::abs(y00(a, 50.0) - 1.0 / zL), 0.0, 1e-12);
    EXPECT_NEAR(std::abs(y00(c, 50.0) - 1.0 / zC), 0.0, 1e-12);
    const double w0 = 2.0 * M_PI * 50.0, f = 437.0, w = 2.0 * M_PI * f;
    const std::complex<double> jw(0.0, w);
    EXPECT_NEAR(std::abs(y00(a, f) - 1.0 / (zL.real() + jw * (zL.imag() / w0))), 0.0, 1e-12);
    EXPECT_NEAR(std::abs(y00(c, f) - 1.0 / (zC.real() + 1.0 / (jw * (-1.0 / (w0 * zC.imag()))))), 0.0, 1e-12);
    // 60 Hz network: L = X/(2 pi 60), equal to 1/(R + jX) at 60 Hz
    a.setNominalFrequency(60.0);
    EXPECT_NEAR(std::abs(y00(a, 60.0) - 1.0 / zL), 0.0, 1e-12);
    EXPECT_GT(std::abs(y00(a, 50.0) - 1.0 / zL), 1e-4);
    // the port model has the same Y(s)
    Eigen::MatrixXd A, B, C, D;
    ASSERT_TRUE(a.portStateSpace(A, B, C, D));
    const Eigen::MatrixXcd Yp = C.cast<std::complex<double>>()
        * (jw * Eigen::MatrixXcd::Identity(A.rows(), A.cols()) - A.cast<std::complex<double>>()).inverse()
        * B.cast<std::complex<double>>() + D.cast<std::complex<double>>();
    EXPECT_NEAR(std::abs(Yp(0, 0) - y00(a, f)), 0.0, 1e-12);
}
