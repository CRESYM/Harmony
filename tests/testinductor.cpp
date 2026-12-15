#include <gtest/gtest.h>
#include <memory>
#include "Elements/Impedance/Inductor.h"
#include "network/Bus.h"
#include <symengine/basic.h>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


class TestInductor : public testing::Test {};


TEST_F(TestInductor, ConstructorSinglePhase)
{
    Bus* n1 = new Bus("n1", "AC1", 1);
    Bus* n2 = new Bus("n2", "AC1", 1);

    Inductor L1("L1", "AC1", 1, { 10e-3 });      // 10 mH
	L1.attachBus(n1, 1);               // attach to n1
	L1.attachBus(n2, 2);               // attach to n2

    EXPECT_EQ(L1.getElementSymbol(), "L1");
    EXPECT_EQ(L1.getInputPins(), 1);
    EXPECT_EQ(L1.getOutputPins(), 1);

    delete n1; delete n2;
}

TEST_F(TestInductor, ConstructorThreePhase)
{
    // three line‑to‑line pairs
    const auto a1Owned = std::make_unique<Bus>("a1", "AC1", 3);
    const auto a2Owned = std::make_unique<Bus>("a2", "AC1", 3);
    Bus* a1 = a1Owned.get();
    Bus* a2 = a2Owned.get();

    Inductor L3("L3", "AC1", 3, { 5e-3 });         // 5 mH / phase
	L3.attachBus(a1, 1);               // attach to a1
	L3.attachBus(a2, 2);               // attach to a2

    EXPECT_EQ(L3.getInputPins(), 3);
    EXPECT_EQ(L3.getOutputPins(), 3);
    EXPECT_EQ(L3.getElementSymbol(), "L3");
}

// Invalid data is an error (audit finding 10: no validation, out-of-range read with too few values)
TEST_F(TestInductor, InvalidValuesThrow)
{
    EXPECT_THROW(Inductor("L", "AC1", 1, { 0.0 }), std::invalid_argument);
    EXPECT_THROW(Inductor("L", "AC1", 3, { 1e-3, -1e-3, 1e-3 }), std::invalid_argument);
    EXPECT_THROW(Inductor("L", "AC1", 3, { 1e-3, 1e-3 }), std::invalid_argument);
    EXPECT_THROW(Inductor("L", "AC1", 1, std::vector<double>{}), std::invalid_argument);
}


