/**
 * @file example_PV_plant.cpp
 * @brief PV plant with the same constructor shape as MMC.
 */
#include "Examples.h"

#include "core/Include_components.h"
#include "core/Constants.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_PV_plant(bool plotting_enabled /*=true*/) {
	const std::vector<double> plant_params = {
		1009603.68, 0.0,
		0, 0, 0, 0, 0, // unused legacy cell slots in Source 2 mode
		7.2e-3, 800.0, 250e-6, 32e-3,
		63e-6, 0.0, 1500e-6, 0.051, 0.0,
		315.0, 50.0, 0.0, 0.0, 0.95, 0.0,
        // Source 2: module layout, STC datasheet, coefficients, NOCT, operating T/G.
        18, 300, 54, 32.9, 8.21, 26.3, 7.61, 0.05, -0.29,
        45, 800, 30.7, 25, 1000
	};
	// Controller list, same packing as MMC: enable, type 0, Kp, Ki, nref, refs.
	// Order: pll, dc_voltage, boost_power, boost_voltage, reactive_power, occ, decoupling.
	// A disabled slot is 0. The commented tail is the other legal choice of that slot.
	const std::vector<double> controller_params = {
		1, 0, 0.732885617235351, 4.88590411490234, 1, 0, // PLL
		1, 0, 16.20032898666123, 324.0065797332246, 1, 800.0, // DC voltage
		0, //1, 0, 0.002/60.0, 0.04/60.0, 1, 1009603.68, // boost power
		1, 0, 0.002, 0.04, 1, 0, // boost voltage
		0, //1, 0, 1.0e-5, 0.02, 1, 0, // reactive power
		1, 0, 0.099225, 4.96125, 2, 0, 0, // occ
		0 //1 // decoupling
	};

	PVplant* pv = new PVplant("PV1", "AC1", plant_params, controller_params);
	pv->solveEquilibrium();
	pv->computeABCD();
	cout << "PV plant model initialized successfully." << endl;

	// Same sweep as src/examples/json/pv_plant.json.
	pv->writeFile(1, 10000, 1000);
	if (plotting_enabled) {
		pv->plotYParameters(1, 10000, 1000);
	}
}
