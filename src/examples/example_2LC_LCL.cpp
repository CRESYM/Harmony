/**
 * @file example_2LC_LCL.cpp
 * @brief C++ twin of src/examples/json/2lc_lcl.json: two-level VSC with the extras (LCL filter and
 *        damping branch, 120 Hz third-order Butterworth measurement filters, P-f droop, C_f current
 *        compensation), the EPRI generic PV inverter unit of benchmarking/PSCAD/pscad_2lc_gfl (case l1).
 *
 * The JSON file uses the named blocks ("converter", "controllers", "filters"); this twin passes the
 * same data as the vectors.
 */
#include "Examples.h"
#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include <memory>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_2LC_LCL(bool plotting_enabled) {
	static std::unique_ptr<Network> net;
	net = std::make_unique<Network>();
	Bus* ac = new Bus("pcc", "AC1", 3);
	Bus* dc = new Bus("dc", "DC1", 2);
	net->addBus(ac);
	net->addBus(dc);
	// omega_0, P_nom, Q_nom, theta_nom, V_ac, P_dc, V_dc, L_reactor, R_reactor, t_delay, pade_order,
	// C_f, L_f2, R_f2, R_damp, L_damp, C_damp
	const std::vector<double> converter_params = {
		376.99111843077515, 249999.6501, -27765.2757, 0.0, 494.7793, 249999.6501, 1400.0,
		0.000448286, 0.0025, 1e-05, 2.0,
		2.002e-05, 0.000448286, 0.0, 14.964, 0.0022414, 1.001e-05 };
	// TwoLC::controllerNames(): pll, dc_voltage, active_power, ac_voltage, reactive_power, energy, zcc,
	// occ, ccc, droop, gfm, frequency_droop, cf_compensation
	const std::vector<double> controller_params = {
		1, 0, 0.03768445758127967, 0.3768445758127967, 1, 0,               // pll
		0,                                                                 // dc_voltage
		1, 0, 0.0006280742930213277, 0.02512297172085311, 1, 249999.6501,  // active_power
		0,                                                                 // ac_voltage
		1, 0, 0.0006280742930213277, 0.02512297172085311, 1, 0.0,          // reactive_power
		0, 0,                                                              // energy, zcc
		1, 0, 0.8449999999999999, 33.8, 2, 0.0, 0.0,                       // occ
		0, 0, 0,                                                           // ccc, droop, gfm
		1, 1, 19894.367886486918, 1, 0.0,                                  // frequency_droop (P, W per rad/s)
		1 };                                                               // cf_compensation
	// TwoLC::filterNames(): pll_voltage, ff_voltage, power_meter, voltage_meter; 1, T, zeta, f, shape (4 = butterworth3)
	const std::vector<double> filter_params = {
		1, 0.0, 0.0, 120.0, 4,
		1, 0.0, 0.0, 120.0, 4,
		1, 0.0, 0.0, 120.0, 4,
		0 };
	TwoLC* c = new TwoLC("c2lc", "AC1_DC1", converter_params, controller_params, filter_params);
	net->addElement(c);
	net->connectElementToBus(c, 1, ac);
	net->connectElementToBus(c, 2, dc);
	c->solveEquilibrium();
	c->computeABCD();
	// Same sweep as src/examples/json/2lc_lcl.json.
	c->writeFile(0.5, 2000.0, 300);
	if (plotting_enabled)
		c->plotYParameters(0.5, 2000.0, 300);
}
