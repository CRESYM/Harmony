#include <gtest/gtest.h>
#include <memory>
#include "Elements/Impedance/Resistor.h"
#include "network/Bus.h"
#include "core/Constants.h"

#include <symengine/basic.h>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

using namespace SymEngine;         // gives integer(), div(), mul(), zero, eq()

class TestResistor : public ::testing::Test {};

// Test cases for Resistor class
/*
    // Single-phase resistor with R=10 Ohms
    std::cout << "Resistor Testing=" << '\n';
    Resistor* r1 = new Resistor("R1", 1, 10.0);
    r1->printElementValues();

    // Three-phase resistor with same R=5 Ohms for all phases
    Resistor* r2 = new Resistor("R2", 3, 5.0);
    r2->printElementValues();

    // Three-phase resistor with different values
    std::vector<double> Rs = { 1.0, 2.0, 3.0 };
    Resistor* r3 = new Resistor("R3", 3, Rs);
    r3->printElementValues();
*/

TEST_F(TestResistor, ConstructorSinglePhase) {
    Resistor R1("R1", "AC1", 1, { 10.0 });
    const auto& Y = R1.get_y_parameters();
    ASSERT_EQ(Y.nrows(), 2);         // 2x2 matrix
    ASSERT_EQ(Y.ncols(), 2);

    EXPECT_NEAR(eval_basic(Y.get(0,0)), 0.1, 1e-9);
    EXPECT_NEAR(eval_basic(Y.get(1,1)), 0.1, 1e-9);
}

TEST_F(TestResistor, ConstructorThreePhaseSameR) {
    Resistor R2("R2", "AC1", 3, { 5.0 });
    const auto& Y = R2.get_y_parameters();
    ASSERT_EQ(Y.nrows(), 6);         // 3 phases → 6x6
    ASSERT_EQ(Y.ncols(), 6);

    for (int p = 0; p < 3; ++p) {
        EXPECT_NEAR(eval_basic(Y.get(p,p)), 0.2, 1e-9);           // top-left
        EXPECT_NEAR(eval_basic(Y.get(p + 3,p + 3)), 0.2, 1e-9);   // bottom-right
    }
}

TEST_F(TestResistor, ConstructorThreePhaseDifferentR) {
    std::vector<double> Rs = { 1.0, 2.0, 4.0 };
    Resistor R3("R3", "AC1", 3, Rs);
    const auto& Y = R3.get_y_parameters();
    ASSERT_EQ(Y.nrows(), 6);
    ASSERT_EQ(Y.ncols(), 6);

    EXPECT_NEAR(eval_basic(Y.get(0,0)), 1.0, 1e-9);
    EXPECT_NEAR(eval_basic(Y.get(1,1)), 0.5, 1e-9);
    EXPECT_NEAR(eval_basic(Y.get(2,2)), 0.25, 1e-9);
    EXPECT_NEAR(eval_basic(Y.get(3,3)), 1.0, 1e-9);
    EXPECT_NEAR(eval_basic(Y.get(4,4)), 0.5, 1e-9);
    EXPECT_NEAR(eval_basic(Y.get(5,5)), 0.25, 1e-9);
}

// OPF of unequal phases: positive-sequence value (AC), pole mean (DC), not phase a (audit finding 10)
TEST_F(TestResistor, PowerFlowUsesPositiveSequence) {
    std::map<std::string, double> g{ {"omega", 2.0 * M_PI * 50.0}, {"ACZbase", 10.0}, {"DCZbase", 4.0} };
    Resistor R3("R3", "AC1", 3, { 1.0, 2.0, 4.0 });
    std::map<std::string, double> row;
    R3.computePowerFlow(row, g);
    EXPECT_NEAR(row.at("r"), 3.0 / (1.0 + 0.5 + 0.25) / 10.0, 1e-12);
    EXPECT_NEAR(row.at("x"), 0.0, 1e-12);
    Resistor Rdc("Rdc", "DC1", 2, { 1.0, 3.0 });
    std::map<std::string, double> rowDc;
    Rdc.computePowerFlow(rowDc, g);
    EXPECT_NEAR(rowDc.at("r"), 2.0 / 4.0, 1e-12);   // series: mean(R), the builder doubles it to R+ + R-

    // DC shunt to ground with unequal poles: mean of the pole conductances, 1 / mean(1/R) = 1.5 ohm
    const auto bOwned = std::make_unique<Bus>("b", "DC1", 2);
    const auto gndOwned = std::make_unique<Bus>("gnd", "GND", 1);
    Bus* b = bOwned.get();
    Bus* gnd = gndOwned.get();
    {
        Resistor Rsh("Rsh", "DC1", 2, { 1.0, 3.0 });
        Rsh.attachBus(b, 1);
        Rsh.attachBus(gnd, 2);
        std::map<std::string, double> rowSh;
        Rsh.computePowerFlow(rowSh, g);
        EXPECT_NEAR(rowSh.at("r"), 1.5 / 4.0, 1e-12);
        // equal poles: unchanged (R)
        Resistor Req("Req", "DC1", 2, { 2.0 });
        Req.attachBus(b, 1);
        Req.attachBus(gnd, 2);
        std::map<std::string, double> rowEq;
        Req.computePowerFlow(rowEq, g);
        EXPECT_NEAR(rowEq.at("r"), 2.0 / 4.0, 1e-12);
    }
}

