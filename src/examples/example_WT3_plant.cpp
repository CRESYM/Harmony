/**
 * @file example_WT3_plant.cpp
 * @brief PSCAD average type-3 turbine: 2 MW, 2.5 MVA, 33 kV, 60 Hz.
 */
#include "Examples.h"

#include "core/Include_components.h"

#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_WT3_plant(bool plotting_enabled /*=true*/) {
	const std::vector<double> plant_params = {
		2.0e6, 0.0, 33000.0, 60.0, 0.0, 1450.0,
		2.5e6, 900.0, 690.0,
		0.0054, 0.00607, 0.298, 4.5, 0.10, 0.11, 0.05, 0.02,
		0.391, 6.0, 0.0001, 1.2, 0.3, 7200.0e-6, 192.0e-6, 631.0e-6,
		300.0, 46.0, 1.225, 11.0, 3.0, 25.0, 0.0, 25.0, 12.0,
		0.025, 0.013, 0.013, 0.005, 1.2, 1.15
	};
	// pll_gsc, pll_rsc, dc_voltage, gsc_q, gsc, active_power, reactive_power,
	// ac_voltage, rsc_d, rsc_q, pitch, decoupling.
	// Ki = Kp/Ti from the PSCAD pages. ac_voltage is off (qmode = 0).
	const std::vector<double> controller_params = {
		1, 0, 500.0, 2000.0, 1, 0,
		1, 0, 200.0, 2000.0, 1, 0,
		1, 0, 2.0, 200.0, 1, 1,
		1, 0, 1.0, 10.0, 1, 0,
		1, 0, 2.0, 200.0, 2, 0, 0,
		1, 0, 2.0, 100.0, 1, 1,
		1, 0, 2.0, 40.0, 1, 0,
		0,
		1, 0, 2.0, 80.0, 1, 0,
		1, 0, 2.0, 200.0, 1, 0,
		1, 0, 400.0, 400000.0, 1, 0,
		1
	};

	WT3plant* wt = new WT3plant("WT3", "AC1", plant_params, controller_params);
	wt->solveEquilibrium();
	wt->computeABCD();
	const double max_re = wt->getA().eigenvalues().real().maxCoeff();
	wt->printElementValues();
	std::cout << "WT3 plant states=" << wt->numberOfStates()
		<< "  max Re(lambda)=" << max_re << std::endl;

	// Same sweep as src/examples/json/wt3_plant.json.
	wt->writeFile(1, 1000, 500);
	if (plotting_enabled)
		wt->plotYParameters(1, 1000, 500);
}
