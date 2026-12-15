/**
 * @file example_generator.cpp
 * @brief Runnable example: synchronous generator (dq machine, ST1A exciter, TGOV1 governor).
 */
#include "Examples.h"

#include "network/network.h"
#include "core/Include_components.h"

#include <Eigen/Eigenvalues>
#include <cmath>
#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_generator(bool plotting_enabled /*=true*/) {
	// Same machine and operating point as src/examples/json/generator.json.
	SgMachineData m;
	m.S = 100e6; m.V_ll = 13.8e3; m.f = 50.0;
	SgExciterData ex; ex.type = "st1a";
	SgGovernorData gov; gov.type = "tgov1";
	SgOperatingPoint op; op.P = 80e6; op.Q = 10e6; op.Vm = 13.8e3 * std::sqrt(2.0 / 3.0);
	Generator* gen = new Generator("G1", "AC1", 13.8e3, m, ex, gov, op);
	gen->solveEquilibrium();
	gen->computeABCD();
	gen->printElementValues();

	const Eigen::VectorXcd ev = Eigen::EigenSolver<Eigen::MatrixXd>(gen->getA()).eigenvalues();
	std::cout << "Eigenvalues (1/s, Hz):\n";
	for (int i = 0; i < ev.size(); ++i)
		if (ev(i).imag() >= 0.0)
			std::cout << "  " << ev(i).real() << "  " << ev(i).imag() / (2.0 * M_PI) << "\n";

	gen->writeFile(0.1, 1000.0, 400);
	if (plotting_enabled) {
		gen->plotYParameters(0.1, 1000.0, 400);
	}
	delete gen;
}
