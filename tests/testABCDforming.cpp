#include <gtest/gtest.h>
#include "Solver/State_Space_Model/State_Space_Model.h"
#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// isApprox is a relative test: against an all-zero matrix it only passes for exact zeros, and a rounding
// residue of 1e-17 (seen on macOS) failed it. Compare by the norm of the difference instead.
static bool closeTo(const Eigen::MatrixXd& a, const Eigen::MatrixXd& e, double tol = 1e-9) {
	return a.rows() == e.rows() && a.cols() == e.cols() && (a - e).norm() <= tol * std::max(1.0, e.norm());
}

class TestABCDmatrices : public testing::Test {};

// Test network with a single-phase AC source, resistor, and capacitor
TEST_F(TestABCDmatrices, TestSimpleSinglePhase) {

	Network* myNetwork = new Network();

	Bus* bus0 = new Bus("gnd", "AC1", 1);
	Bus* bus1 = new Bus("1", "AC1", 1);
	Bus* bus2 = new Bus("2", "AC1", 1); // Bus for capacitor

	// Add buses to network
	myNetwork->addBus(bus0->getBusName(), bus0);
	myNetwork->addBus(bus1->getBusName(), bus1);
	myNetwork->addBus(bus2->getBusName(), bus2); // Add bus2 for capacitor

	// Create and add elements
	AC_source* ac = new AC_source("AC1", "AC1", 1, 345e3, 0.0);
	myNetwork->addElement(ac);
	myNetwork->connectElementToBus(ac, 1, bus1); // Connect AC source to bus1
	myNetwork->connectElementToBus(ac, 2, bus0); // Connect AC source to ground bus 

	Resistor* r1 = new Resistor("R1", "AC1", 1, { 2.0 });
	myNetwork->addElement(r1);
	myNetwork->connectElementToBus(r1, 1, bus1); // Connect resistor to bus1
	myNetwork->connectElementToBus(r1, 2, bus2); // Connect resistor to ground bus

	// Add capacitor as you showed
	Capacitor* c1 = new Capacitor("C1", "AC1", 1, { 1e-6 }); // Name, pins, capacitance
	myNetwork->addElement(c1);
	myNetwork->connectElementToBus(c1, 2, bus0); // Connect capacitor to ground bus
	myNetwork->connectElementToBus(c1, 1, bus2); // Connect capacitor to bus2

	// Create the StateSpaceModel object
	StateSpaceModel model;
	model.formState(myNetwork, { bus1 });

	Eigen::MatrixXd A = model.getA(), Aexpected = MatrixXd(1, 1);
	Aexpected <<  -500000.00;
	Eigen::MatrixXd B = model.getB(), Bexpected = MatrixXd(1, 1);
	Bexpected << 500000.00;
	Eigen::MatrixXd C = model.getC(), Cexpected = MatrixXd(1, 1);
	Cexpected << 0.0;
	Eigen::MatrixXd D = model.getD(), Dexpected = MatrixXd(1, 1);
	Dexpected <<  1.0;

	EXPECT_TRUE(closeTo(A, Aexpected));
	EXPECT_TRUE(closeTo(B, Bexpected));
	EXPECT_TRUE(closeTo(C, Cexpected));
	EXPECT_TRUE(closeTo(D, Dexpected));

	delete myNetwork;
}

// Test network with a three-phase AC source, resistor, and capacitor
TEST_F(TestABCDmatrices, TestSimpleThreePhase) {

	Network* myNetwork = new Network();


	Bus* bus0 = new Bus("gnd", "AC1", 3);
	Bus* bus1 = new Bus("1", "AC1", 3);
	Bus* bus2 = new Bus("2", "AC1", 3); // Bus for capacitor

	// Add buses to network
	myNetwork->addBus(bus0->getBusName(), bus0);
	myNetwork->addBus(bus1->getBusName(), bus1);
	myNetwork->addBus(bus2->getBusName(), bus2); // Add bus2 for capacitor

	// Create and add elements
	AC_source* ac = new AC_source("AC1", "AC1", 3, 345e3, 0.0);
	myNetwork->addElement(ac);
	myNetwork->connectElementToBus(ac, 1, bus1); // Connect AC source to bus1
	myNetwork->connectElementToBus(ac, 2, bus0); // Connect AC source to ground bus 

	Resistor* r1 = new Resistor("R1", "AC1", 3, { 2.0 });
	myNetwork->addElement(r1);
	myNetwork->connectElementToBus(r1, 1, bus1); // Connect resistor to bus1
	myNetwork->connectElementToBus(r1, 2, bus2); // Connect resistor to ground bus

	// Add capacitor as you showed
	Capacitor* c1 = new Capacitor("C1", "AC1", 3, { 1e-6 }); // Name, pins, capacitance
	myNetwork->addElement(c1);
	myNetwork->connectElementToBus(c1, 2, bus0); // Connect capacitor to ground bus
	myNetwork->connectElementToBus(c1, 1, bus2); // Connect capacitor to bus2

	// Create the StateSpaceModel object
	StateSpaceModel model;
	model.formState(myNetwork, { bus1 });

	Eigen::MatrixXd A = model.getA(), Aexpected = MatrixXd(3, 3);
	Aexpected << -500000.00, 0, 0, 0, -500000.00, 0, 0, 0, -500000.00;
	Eigen::MatrixXd B = model.getB(), Bexpected = MatrixXd(3, 3);
	Bexpected << 500000.00, 0, 0, 0, 500000.00, 0, 0, 0, 500000.00;
	Eigen::MatrixXd C = model.getC(), Cexpected = MatrixXd(3, 3);
	Cexpected << 0.0, 0, 0, 0, 0.0, 0, 0, 0, 0.0;
	Eigen::MatrixXd D = model.getD(), Dexpected = MatrixXd(3, 3);
	Dexpected << 1.0, 0, 0, 0, 1.0, 0, 0, 0, 1.0;

	EXPECT_TRUE(closeTo(A, Aexpected));
	EXPECT_TRUE(closeTo(B, Bexpected));
	EXPECT_TRUE(closeTo(C, Cexpected));
	EXPECT_TRUE(closeTo(D, Dexpected));

	delete myNetwork;
}

// Test network with a three-phase inductor
TEST_F(TestABCDmatrices, TestThreePhaseInductor) {
	Network* myNetwork = new Network();

	Bus* bus0 = new Bus("gnd", "AC1", 3);
	Bus* bus1 = new Bus("1", "AC1", 3);
	Bus* bus2 = new Bus("2", "AC1", 3); // Bus for capacitor

	// Add buses to network
	myNetwork->addBus(bus0->getBusName(), bus0);
	myNetwork->addBus(bus1->getBusName(), bus1);
	myNetwork->addBus(bus2->getBusName(), bus2); // Add bus2 for capacitor

	// Create and add elements
	AC_source* ac = new AC_source("AC1", "AC1", 3, 345e3, 0.0);
	myNetwork->addElement(ac);
	myNetwork->connectElementToBus(ac, 1, bus1); // Connect AC source to bus1
	myNetwork->connectElementToBus(ac, 2, bus0); // Connect AC source to ground bus 

	Resistor* r1 = new Resistor("R1", "AC1", 3, { 2.0 });
	myNetwork->addElement(r1);
	myNetwork->connectElementToBus(r1, 1, bus1); // Connect resistor to bus1
	myNetwork->connectElementToBus(r1, 2, bus2); // Connect resistor to ground bus

	// Add capacitor as you showed
	Inductor* l1 = new Inductor("L1", "AC1", 3, { 1e-3 }); // Name, pins, capacitance
	myNetwork->addElement(l1);
	myNetwork->connectElementToBus(l1, 2, bus0); // Connect capacitor to ground bus
	myNetwork->connectElementToBus(l1, 1, bus2); // Connect capacitor to bus2

	// Create the StateSpaceModel object
	StateSpaceModel model;
	model.formState(myNetwork, { bus1 });

	Eigen::MatrixXd A = model.getA(), Aexpected = MatrixXd(3, 3);
	Aexpected << -2000.00, 0, 0, 0, -2000.00, 0, 0, 0, -2000.00;
	Eigen::MatrixXd B = model.getB(), Bexpected = MatrixXd(3, 3);
	Bexpected << 1000.00, 0, 0, 0, 1000.00, 0, 0, 0, 1000.00;
	Eigen::MatrixXd C = model.getC(), Cexpected = MatrixXd(3, 3);
	Cexpected << 0.0, 0, 0, 0, 0.0, 0, 0, 0, 0.0;
	Eigen::MatrixXd D = model.getD(), Dexpected = MatrixXd(3, 3);
	Dexpected << 1.0, 0, 0, 0, 1.0, 0, 0, 0, 1.0;

	EXPECT_TRUE(closeTo(A, Aexpected));
	EXPECT_TRUE(closeTo(B, Bexpected));
	EXPECT_TRUE(closeTo(C, Cexpected));
	EXPECT_TRUE(closeTo(D, Dexpected));

	// Cleanup
	delete myNetwork;
}

// Test network with a three-phase switch
TEST_F(TestABCDmatrices, TestThreePhaseSwitch) {
	Network* myNetwork = new Network();


	Bus* bus0 = new Bus("gnd", "AC1", 3);
	Bus* bus1 = new Bus("1", "AC1", 3);
	Bus* bus2 = new Bus("2", "AC1", 3);
	Bus* bus3 = new Bus("3", "AC1", 3); // Additional bus for testing

	// Add buses to network
	myNetwork->addBus(bus0->getBusName(), bus0);
	myNetwork->addBus(bus1->getBusName(), bus1);
	myNetwork->addBus(bus2->getBusName(), bus2);
	myNetwork->addBus(bus3->getBusName(), bus3); // Add bus3 for additional testing

	// Create and add elements
	AC_source* ac = new AC_source("AC1", "AC1", 3, 345e3, 0.0);
	myNetwork->addElement(ac);
	myNetwork->connectElementToBus(ac, 1, bus1); // Connect AC source to bus1
	myNetwork->connectElementToBus(ac, 2, bus0); // Connect AC source to ground bus 

	Resistor* r1 = new Resistor("R1", "AC1", 3, { 2.0 });
	myNetwork->addElement(r1);
	myNetwork->connectElementToBus(r1, 1, bus1); // Connect resistor to bus1
	myNetwork->connectElementToBus(r1, 2, bus2); // Connect resistor to ground bus

	Switch* switch1 = new Switch("SW1", "AC1", 3, { true });
	myNetwork->addElement(switch1);
	myNetwork->connectElementToBus(switch1, 1, bus2); // Connect switch to bus2
	myNetwork->connectElementToBus(switch1, 2, bus3); // Connect switch to bus3

	// Add capacitor as you showed
	Capacitor* c1 = new Capacitor("C1", "AC1", 3, { 1e-3 }); // Name, pins, capacitance
	myNetwork->addElement(c1);
	myNetwork->connectElementToBus(c1, 2, bus0); // Connect capacitor to ground bus
	myNetwork->connectElementToBus(c1, 1, bus3); // Connect capacitor to bus2

	// Create the StateSpaceModel object
	StateSpaceModel model;
	model.formState(myNetwork, { bus1 });

	Eigen::MatrixXd A = model.getA(), Aexpected = MatrixXd(3, 3);
	Aexpected << -500.00, 0, 0, 0, -500.00, 0, 0, 0, -500.00;
	Eigen::MatrixXd B = model.getB(), Bexpected = MatrixXd(3, 3);
	Bexpected << 500.00, 0, 0, 0, 500.00, 0, 0, 0, 500.00;
	Eigen::MatrixXd C = model.getC(), Cexpected = MatrixXd(3, 3);
	Cexpected << 0.0, 0, 0, 0, 0.0, 0, 0, 0, 0.0;
	Eigen::MatrixXd D = model.getD(), Dexpected = MatrixXd(3, 3);
	Dexpected << 1.0, 0, 0, 0, 1.0, 0, 0, 0, 1.0;

	EXPECT_TRUE(closeTo(A, Aexpected));
	EXPECT_TRUE(closeTo(B, Bexpected));
	EXPECT_TRUE(closeTo(C, Cexpected));
	EXPECT_TRUE(closeTo(D, Dexpected));

	// Test for another bus
	model.formState(myNetwork, { bus2 });

	A = model.getA(); // Recompute A matrix
	EXPECT_TRUE(closeTo(A, Aexpected));
	B = model.getB(); // Recompute B matrix
	EXPECT_TRUE(closeTo(B, Bexpected));
	C = model.getC(); // Recompute C matrix
	EXPECT_TRUE(closeTo(C, Dexpected));
	D = model.getD(); // Recompute D matrix
	EXPECT_TRUE(closeTo(D, Cexpected));


	// Open switch and recompute
	switch1->setOpen(); // Open the switch
	model.formState(myNetwork, { bus2 });

	A = model.getA(); // Recompute A matrix
	EXPECT_TRUE(closeTo(A, Cexpected));
	B = model.getB(); // Recompute B matrix
	EXPECT_TRUE(closeTo(B, Cexpected));
	C = model.getC(); // Recompute C matrix
	EXPECT_TRUE(closeTo(C, Cexpected));
	D = model.getD(); // Recompute D matrix
	EXPECT_TRUE(closeTo(D, Dexpected));


	delete myNetwork;

}