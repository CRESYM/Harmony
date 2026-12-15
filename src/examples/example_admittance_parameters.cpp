/**
 * @file example_admittance_parameters.cpp
 * @brief Runnable example: Equivalent admittance parameter utilities.
 */
#include "Examples.h"

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

/**
 * @brief Example function to demonstrate the calculation of admittance parameters for a PI section.
 *
 * This function creates a simple circuit with a PI section element, computes its
 * Y-parameters over a frequency range, and plots the results.
 */
void example_admittance_parameters() {
	Inductor* ind = new Inductor("IND1", "AC1", 3, { 1.0 });

	cout << "Inductor Y-parameters without transformation: " << endl;
	vector<vector<complex<double>>> Y_ind = ind->compute_y_parameters(20.0);
	for (const auto& row : Y_ind) {
		for (const auto& val : row) {
			cout << val << " ";
		}
		cout << endl;
	}

	ind->setTransformation(true);
	cout << "Inductor Y-parameters with transformation: " << endl;
	Y_ind = ind->compute_y_parameters(20.0);
	for (const auto& row : Y_ind) {
		for (const auto& val : row) {
			cout << val << " ";
		}
		cout << endl;
	}

}