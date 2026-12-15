/**
 * @file example_PV_ydq_compare.cpp
 * @brief One PVplant constructor. Two plants differ only in controller_params.
 *
 * The list is the MMC packing: pll, dc_voltage, boost_power, boost_voltage,
 * reactive_power, occ, decoupling. PV1 selects the power boost, Q and
 * decoupling. PV2 selects the voltage boost and leaves Q and decoupling off.
 * State-space and block Y are the same plant, so they match.
 */
#include "Examples.h"

#include "core/Include_components.h"
#include "core/Constants.h"
#include "core/Output_paths.h"

#include <cmath>
#include <complex>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_PV_ydq_compare(bool plotting_enabled /*=true*/) {
	(void)plotting_enabled;
	// Current-loop gain is Zb. Zhao's published 0.19845 included the 2 that
	// cancelled a half-bridge modulator this plant does not use.
	constexpr double kCurrentKp = 0.099225;
	constexpr double kCurrentKi = 4.96125;
	const std::vector<double> plant = {
		1009603.68, 0.0,
		1044.0, 656.0, 1.9267367660446415, 3.35, 1.7250567519501773e-05,
		7.2e-3, 800.0, 250e-6, 32e-3,
		63e-6, 0.0, 1500e-6, 0.051, 0.0,
		315.0, 50.0, 0.0, 0.0, 0.95, 0.0
	};
	// Same constructor as MMC. The loop set is only the 0/1 selection below.
	// Order: pll, dc_voltage, boost_power, boost_voltage, reactive_power, occ, decoupling.
	const std::vector<double> controller_params = {
		1, 0, 0.732885617235351, 4.88590411490234, 1, 0, // PLL
		1, 0, 16.20032898666123, 324.0065797332246, 1, 800.0, // DC voltage
		1, 0, 0.002 / 60.0, 0.04 / 60.0, 1, 1009603.68, // boost power
		0, // boost voltage
		1, 0, 1.0e-5, 0.02, 1, 0, // reactive power
		1, 0, kCurrentKp, kCurrentKi, 2, 0, 0, // current loop
		1 // decoupling
	};
	// Second plant, same electrical vector, the other legal loop selection.
	const std::vector<double> controller_params2 = {
		1, 0, 0.732885617235351, 4.88590411490234, 1, 0, // PLL
		1, 0, 16.20032898666123, 324.0065797332246, 1, 800.0, // DC voltage
		0, // boost power
		1, 0, 0.002, 0.04, 1, 0, // boost voltage
		0, // reactive power
		1, 0, kCurrentKp, kCurrentKi, 2, 0, 0, // current loop
		0 // decoupling
	};

	PVplant* pv1 = new PVplant("PV1", "AC1", plant, controller_params);
	PVplant* pv2 = new PVplant("PV2", "AC1", plant, controller_params2);
	pv1->solveEquilibrium();
	pv1->computeABCD();
	pv2->solveEquilibrium();
	pv2->computeABCD();

	const auto pscad_point = pv1->operatingPoint();
	const auto zhao_point = pv2->operatingPoint();
	std::cout << "Zhao loops: v_pv=" << zhao_point.v_pv
		<< " V, i_pv=" << zhao_point.i_array << " A, D=" << zhao_point.duty << "\n";
	std::cout << "PSCAD loops: v_pv=" << pscad_point.v_pv
		<< " V, i_pv=" << pscad_point.i_array << " A, D=" << pscad_point.duty << "\n";
	std::cout << "Ydq is in the MMC frame: vq = -Vm sin, generator current.\n";

	std::filesystem::create_directories("files");
	constexpr int kPoints = 120;
	const double f_start = 1.0;
	const double f_end = 1000.0;
	const double gap = std::pow(10.0, (std::log10(f_end) - std::log10(f_start)) / (kPoints - 1));
	std::ofstream zhao_file(harmony_output::file("PV_zhao.csv"));
	std::ofstream ode_file(harmony_output::file("PV_ode.csv"));
	std::ofstream pscad_file(harmony_output::file("PV_pscad.csv"));
	for (auto* f : { &zhao_file, &ode_file, &pscad_file })
		harmony_output::applyCsvPrecision(*f);
	auto write_row = [](std::ofstream& file, double frequency,
		const std::vector<std::vector<std::complex<double>>>& y) {
		file << frequency << ",";
		for (int row = 0; row < 2; ++row)
			for (int col = 0; col < 2; ++col)
				file << y[row][col].real() << "+1i*(" << y[row][col].imag() << "),";
		file << "\n";
	};
	double frequency = f_start;
	for (int point = 0; point < kPoints; ++point) {
		write_row(zhao_file, frequency, pv2->compute_y_parameters(frequency));
		write_row(ode_file, frequency, pv1->compute_y_parameters(frequency));
		write_row(pscad_file, frequency, pv1->admittanceBlock(frequency));
		frequency *= gap;
	}
	std::cout << "Wrote files/PV_zhao.csv, files/PV_ode.csv and files/PV_pscad.csv ("
		<< kPoints << " points).\n";
}
