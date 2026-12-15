/**
 * @file example_WT4_plant.cpp
 * @brief PSCAD type-4 plant: 2.14 MVA filter example, 50 m rotor, 12 rpm, 30 Hz machine.
 */
#include "Examples.h"

#include "core/Include_components.h"

#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_WT4_plant(bool plotting_enabled /*=true*/) {
	// Same data as src/examples/json/wt4_plant.json (Vdc 1200 V, cut-in 4 m/s,
	// chopper 1440 V, current limit 1.5 pu).
	const std::vector<double> plant_params = {
		2.14e6, 0.0, 690.0, 50.0, 0.0, 1200.0,
		0.0, 0.000106,
		0.002, 0.0002, 2.988837738062426, 150.0, 1.2566370614359172,
		0.03, 0.0,
		50.0, 1.225, 11.0, 4.0, 25.0, 0.0, 28.0, 1.355171e7, 0.0,
		0.005974, 0.4212, 0.00053, 0.002987, 360.0,
		1.0, 1440.0, 1.5, 1.15
	};
	// pll, dc_voltage, active_power, ac_voltage, reactive_power,
	// machine_voltage, occ, msc, pitch, decoupling.
	// ac_voltage and reactive_power are both on: voltage adds to Qref.
	const std::vector<double> controller_params = {
		1, 0, 0.05325027336821547, 0.3550018224547698, 1, 0,
		1, 0, 2.0, 40.0, 1, 1200.0,
		1, 0, 0.01, 0.5, 1, 2.14e6,
		1, 0, 2.0e4, 5.0e4, 1, 0,
		1, 0, 1.0e-4, 0.02, 1, 0,
		1, 0, 20.0, 200.0, 1, 0,
		1, 0, 0.19044, 9.522, 2, 0, 0,
		1, 0, 0.19044, 9.522, 2, 0, 0,
		1, 0, 40.0, 4.0, 1, 0,
		1
	};

	WT4plant* wt = new WT4plant("WT4", "AC1", plant_params, controller_params);
	wt->solveEquilibrium();
	wt->computeABCD();
	const double max_re = wt->getA().eigenvalues().real().maxCoeff();
	std::cout << "WT4 plant states=" << wt->numberOfStates()
		<< "  pitch=" << wt->pitchDegrees() << " deg"
		<< "  max Re(lambda)=" << max_re << std::endl;

	// Same sweep as src/examples/json/wt4_plant.json.
	wt->writeFile(1, 1000, 500);
	if (plotting_enabled)
		wt->plotYParameters(1, 1000, 500);
}
