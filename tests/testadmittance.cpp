#include <gtest/gtest.h>
#include "Elements/Impedance/Admittance.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

class TestAdmittance : public testing::Test {};

// Test constructor 
TEST_F(TestAdmittance, TestConstructor) {
	Admittance* y = new Admittance("y1", "AC1", 1, DenseMatrix(1, 1, { mul(j, omega) }));

    EXPECT_EQ(y->getInputPins(), 1);
    EXPECT_EQ(y->getOutputPins(), 1);
	EXPECT_EQ(y->getElementSymbol(), "y1");
}

// Test cases for YMatrx
TEST_F(TestAdmittance, TestYMatrix) {
    // Optional: Let GTest capture Harmony's output to std::cerr so
    // it is not displayed in the test log
    testing::internal::CaptureStderr();

    // Case 1
    Admittance y("y1", "AC1", 1, DenseMatrix(1, 1, { mul(j, omega) }));
    MatrixXcd y1 = vectorToMatrix(y.compute_y_parameters(1000));
    MatrixXcd y1expected(2, 2);
    y1expected(0, 0) = std::complex<double>(0, 1000 * 2 * M_PI);
    y1expected(0, 1) = std::complex<double>(0, -1000 * 2 * M_PI);
    y1expected(1, 0) = std::complex<double>(0, -1000 * 2 * M_PI);
    y1expected(1, 1) = std::complex<double>(0, 1000 * 2 * M_PI);
    EXPECT_TRUE(y1.isApprox(y1expected, 1e-9));

    // Full n x n matrix, row-major: values[i * n + j] = Y_ij (audit P6: values[i + j] was read)
    std::vector<RCP<const Basic>> v;
    for (int k = 1; k <= 9; ++k) v.push_back(real_double(static_cast<double>(k)));
    Admittance y9("y9", "AC1", 3, DenseMatrix(1, 9, v));
    MatrixXcd y9m = vectorToMatrix(y9.compute_y_parameters(50));
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            EXPECT_NEAR(y9m(r, c).real(), 3.0 * r + c + 1.0, 1e-12) << r << c;
            EXPECT_NEAR(y9m(r, 3 + c).real(), -(3.0 * r + c + 1.0), 1e-12) << r << c;
            EXPECT_NEAR(y9m(3 + r, 3 + c).real(), 3.0 * r + c + 1.0, 1e-12) << r << c;
        }


    // Stop GTest capturing Harmony's output to std::cerr
    testing::internal::GetCapturedStderr();
}