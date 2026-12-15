#include <gtest/gtest.h>
#include "Elements/Switch/Switch.h"
#include "network/Bus.h"
#include <symengine/basic.h>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

using namespace SymEngine;   

class TestSwitch : public ::testing::Test {};

// One state per pin or one for all; anything else is an error (audit finding 10: phaseState was read
// past its end in the MNA stamp).
TEST_F(TestSwitch, StateCountIsValidated) {
    EXPECT_NO_THROW(Switch("S", "AC1", 3, std::vector<bool>{ true }));
    EXPECT_NO_THROW(Switch("S", "AC1", 3, std::vector<bool>{ true, false, true }));
    EXPECT_THROW(Switch("S", "AC1", 3, std::vector<bool>{ true, false }), std::invalid_argument);
    EXPECT_THROW(Switch("S", "AC1", 3, std::vector<bool>{}), std::invalid_argument);
}


