#include <gtest/gtest.h>
#include <memory>
#include "Elements/Impedance/Capacitor.h"
#include "network/Bus.h"
#include <symengine/basic.h>  

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


using namespace SymEngine;

class TestCapacitor : public testing::Test {};


TEST_F(TestCapacitor, TestConstructorSinglePhase) {
    Bus* bus0 = new Bus("bus0", "AC1", 1);
    Bus* bus1 = new Bus("bus1", "AC1", 1);

    // Single-phase capacitor constructor: 1 node pair, single capacitance
    Capacitor C1("C1", "AC1", 1, { 1e-6 });
	C1.attachBus(bus0, 1); // Attach first bus
	C1.attachBus(bus1, 2); // Attach second bus

    EXPECT_EQ(C1.getInputPins(), 1); 
    EXPECT_EQ(C1.getOutputPins(), 1);
    EXPECT_EQ(C1.getElementSymbol(), "C1");

    delete bus0;
    delete bus1;
}

TEST_F(TestCapacitor, TestConstructorMultiPhase) {
    const auto a1Owned = std::make_unique<Bus>("a1", "AC1", 3);
    const auto a2Owned = std::make_unique<Bus>("a2", "AC1", 3);
    Bus* a1 = a1Owned.get();
    Bus* a2 = a2Owned.get();

    // Multi-phase capacitor constructor: 3 node pairs, single capacitance
    Capacitor C3("C3", "AC1", 3, { 2e-6 });
	C3.attachBus(a1, 1); // Attach first bus
	C3.attachBus(a2, 2); // Attach second bus

    EXPECT_EQ(C3.getInputPins(), 3);
    EXPECT_EQ(C3.getOutputPins(), 3);
    EXPECT_EQ(C3.getElementSymbol(), "C3");

    C3.setTransformation(false);
    const auto Y = C3.compute_y_parameters(50.0);
    ASSERT_EQ(Y.size(), 6u);
    ASSERT_EQ(Y[0].size(), 6u);
    const double wC = 2.0 * M_PI * 50.0 * 2e-6;
    EXPECT_NEAR(Y[0][0].imag(), wC, 1e-12);
    EXPECT_NEAR(Y[0][3].imag(), -wC, 1e-12);
    EXPECT_NEAR(Y[3][0].imag(), -wC, 1e-12);
    EXPECT_NEAR(Y[3][3].imag(), wC, 1e-12);
    EXPECT_NEAR(std::abs(Y[0][1]), 0.0, 1e-12);
}

// Invalid data is an error (audit finding 10)
TEST_F(TestCapacitor, InvalidValuesThrow) {
    EXPECT_THROW(Capacitor("C", "AC1", 1, { 0.0 }), std::invalid_argument);
    EXPECT_THROW(Capacitor("C", "AC1", 1, { -1e-6 }), std::invalid_argument);
    EXPECT_THROW(Capacitor("C", "AC1", 3, { 1e-6, 1e-6 }), std::invalid_argument);
    EXPECT_THROW(Capacitor("C", "AC1", 1, std::vector<double>{}), std::invalid_argument);
}

