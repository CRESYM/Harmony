/**
 * @file example_WT4_plant_pscad.cpp
 * @brief C++ twin of src/examples/json/wt4_plant_pscad.json: the type-4 plant with the control structure
 *        and values of the MHI PSCAD example Type4_Ave_Nov_2018 (W1 point, 11 m/s, 2 MW), grid side and
 *        machine side (msc_mode 1).
 *
 * The JSON file uses the named blocks ("plant", "controllers", "filters"); this twin passes the same
 * data as the three vectors.
 */
#include "Examples.h"
#include "core/Include_components.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_WT4_plant_pscad(bool plotting_enabled) {
	const std::vector<double> plant_params = {
		2000000.0, -49141.0, 690, 60, 0, 1450.0, 0.001, 0.000335,
		0.000404685, 0.000694592, 2.98884, 150, 1.25664, 0.015, 1, 50,
		1.225, 11, 3, 25, 0, 28, 5066060.0, 12665.0,
		9.33492e-05, 5.99056, 0.001675, 4.66746e-05, 540, 1.39, 1667.5, 1.1,
		2.041,
		// Lq, L_mr, V_msc_max, i_feedback, L_ls, R_kd, L_kd, R_kq, L_kq, T_dc_source, msc_mode, Cf_m, Rdamp_m, Ldamp_m, Cdamp_m, L_dec_m, pitch_speed_gain, P_aero_max_pu, pitch_rate_deg_s, R_mr
		0.00140181, 0.00075, 837.158, 1, 4.59694e-05, 0.0130927, 0.000134372, 0.0435631, 0.000128057, 0.0, 1, 4.1696e-05, 13.412, 0.00375, 2.0848e-05, 0.000335, 0.0, 0.0, 0.0, 0.0005
	};
	// enable, type (PI), kp, ki, n_ref, refs; decoupling: enable only
	const std::vector<double> controller_params = {
		1, 0, 0.0887496, 0.177499, 1, 0,          // pll
		1, 0, 1.63218, 81.6089, 1, 1450.0,        // dc_voltage
		1, 0, 0.000295832, 0.0473331, 1, 2000000.0,// active_power
		1, 0, 2662.49, 35499.9, 1, 0,             // ac_voltage
		1, 0, 0.00118333, 0.0591664, 1, 0,        // reactive_power
		1, 0, 4.2008, 21.004, 1, 0,               // machine_voltage
		1, 0, 0.119025, 4.761, 2, 0, 0,           // occ
		1, 0, 0.23805, 11.9025, 2, 0, 0,          // msc
		1, 0, 10.0, 100.0, 1, 0,                  // pitch
		1,                                        // decoupling
		1, 0, 50, 700, 1, 0,                      // pll_machine
		1, 0, 0.23805, 23.805, 1, 0               // msc_q
	};
	// one slot per filter: 0, or 1, T, zeta, f, shape (0 low-pass, 1 high-reject, 2 moving average, 3 lead-lag)
	const std::vector<double> filter_params = {
		0,                                        // pll_voltage
		1, 0.0, 0.5, 600, 1,                      // ff_voltage_d
		1, 0.0, 0.9, 600, 1,                      // ff_voltage_q
		1, 0.0, 0.9, 360, 1,                      // grid_current
		1, 0.02, 0.0, 0.0, 0,                     // power_meter
		1, 0.0166667, 0.0, 0.0, 2,                // voltage_meter
		1, 0.01, 0.005, 0.0, 3,                   // dc_voltage
		1, 0.002, 0.0, 0.0, 0,                    // modulation_dc
		1, 0.0, 0.5, 300, 1,                      // machine_voltage
		1, 0.0, 0.9, 180, 1,                      // machine_current
		1, 0.0, 0.9, 300, 1,                      // machine_voltage_q
		1, 0.0333333, 0.0, 0.0, 2                 // machine_voltage_meter
	};

	WT4plant* wt = new WT4plant("WT4", "AC1", plant_params, controller_params, filter_params);
	wt->solveEquilibrium();
	wt->computeABCD();
	std::cout << "WT4 plant (PSCAD structure) states=" << wt->numberOfStates()
		<< "  pitch=" << wt->pitchDegrees() << " deg" << std::endl;

	// Same sweep as src/examples/json/wt4_plant_pscad.json.
	wt->writeFile(0.5, 2000, 300);
	if (plotting_enabled)
		wt->plotYParameters(0.5, 2000, 300);
}
