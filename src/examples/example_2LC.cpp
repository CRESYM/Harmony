/**
 * @file example_2LC.cpp
 * @brief C++ twin of src/examples/json/2lc.json: two-level VSC with PLL, P, Q and current loops.
 *
 * The JSON file uses the named blocks ("converter", "controllers"); this twin passes the same data
 * as the vectors.
 */
#include "Examples.h"
#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include <memory>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_2LC(bool plotting_enabled) {
	static std::unique_ptr<Network> net;
	net = std::make_unique<Network>();
	Bus* ac = new Bus("ac", "AC1", 3);
	Bus* dc = new Bus("dc", "DC1", 2);
	net->addBus(ac);
	net->addBus(dc);
	// omega_0, P_nom, Q_nom, theta_nom, V_ac, P_dc, V_dc, L_reactor, R_reactor, t_delay, pade_order
	const std::vector<double> converter_params = {
		314.1592653589793, -70000000.0, -20000000.0, 0.0, 179629.24780409972, -70000000.0, 640000.0,
		0.12324958793036374, 0.38720000000000004, 0.0002, 3.0 };
	// controller_list: pll, dc_voltage, active_power, ac_voltage, reactive_power, energy, zcc, occ, ccc, droop, gfm
	const std::vector<double> controller_params = {
		1, 0, 0.0006958777678361295, 0.013917555356722603, 1, 0,       // pll
		0,                                                             // dc_voltage
		1, 0, 1.4845392380504108e-07, 0.0001484539238050411, 1, -70000000.0,   // active_power
		0,                                                             // ac_voltage
		1, 0, 1.4845392380504108e-07, 0.0001484539238050411, 1, -20000000.0,   // reactive_power
		0, 0,                                                          // energy, zcc
		1, 0, 123.24958793036396, 387.20000000000005, 2, 0.0, 0.0,     // occ
		0, 0, 0 };                                                     // ccc, droop, gfm
	TwoLC* c = new TwoLC("c2lc", "AC1_DC1", converter_params, controller_params);
	net->addElement(c);
	net->connectElementToBus(c, 1, ac);
	net->connectElementToBus(c, 2, dc);
	c->solveEquilibrium();
	c->computeABCD();
	// Same sweep as src/examples/json/2lc.json.
	c->writeFile(1.0, 1000.0, 300);
	if (plotting_enabled)
		c->plotYParameters(1.0, 1000.0, 300);
}
