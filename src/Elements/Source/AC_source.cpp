/**
 * @file AC_source.cpp
 * @brief Implementation of Ideal AC voltage source with series internal impedance.
 */
#include "AC_source.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

AC_source::AC_source(const std::string& symbol, const std::string& location, int pins, double Vi, DenseMatrix Z)
	: Source_base(symbol, location, pins)
{
    if (Z.ncols() != 0)  // if there are entries
    {
        if (pins > 0) { // Check for valid number of pins
            if (Z.ncols() == 1) {
                for (int i = 0; i < pins; i++)
                    Y_matrix.set(i, i, div(integer(1), Z.get(0, 0)));
            }
            else if (Z.ncols() == pins) {
                for (int i = 0; i < pins; i++)
                    Y_matrix.set(i, i, div(integer(1), Z.get(0, i)));
            }
            else
                throw invalid_argument("Invalid number of series impedance vector entries: " + std::to_string(Z.ncols()));
        }
    }
    else
        throw invalid_argument("Invalid number of pins, must be greater than 0!");

    // Fill in the complete Y parameters
    for (int i = 0; i < pins; i++)
        for (int j = 0; j < pins; j++) {
            Y_matrix.set(pins + i, j, sub(zero, Y_matrix.get(i, j)));
            Y_matrix.set(pins + i, pins + j, Y_matrix.get(i, j));
            Y_matrix.set(i, pins + j, sub(zero, Y_matrix.get(i, j)));
        }

	V.push_back(Vi); V.push_back(Vi); V.push_back(Vi); // Assuming the same voltage for all pins, can be modified for different voltages per pin
	// The source models (Y of compute_y_parameters, MNA stamp) use the series resistance only. Take Re(Z) per pin
	// at the network frequency and say so when Z has a reactive or frequency-dependent part (it is dropped).
	const double w_n = nominalAngularFrequency();
	for (int i = 0; i < pins; i++) {
		const RCP<const Basic> Zi = Z.get(0, Z.ncols() == 1 ? 0 : i);
		const std::complex<double> z1 = substitute_symbol(Zi, omega, w_n);
		const std::complex<double> z2 = substitute_symbol(Zi, omega, 2.0 * w_n);
		Zsrc.push_back(z1.real());
		const double tol = 1e-12 * (1.0 + std::abs(z1));
		if (std::abs(z1.imag()) > tol || std::abs(z2 - z1) > tol)
			std::cerr << "[WARN] ac_source " << symbol << ": only the series resistance R = " << z1.real()
			          << " Ohm of the given impedance is modeled (reactive / frequency-dependent part dropped).\n";
	}
}

AC_source::AC_source(const std::string& symbol, const std::string& location, int pins, double Vi, const std::vector<double>& Z)
    : Source_base(symbol, location, pins)
{
    if (Z.size() != 0)  // if there are entries
    {
        if (pins > 0) { // Check for valid number of pins
            if (Z.size() == 1) {
                for (int i = 0; i < pins; i++)
                    Y_matrix.set(i, i, div(integer(1), real_double(Z[0])));
            }
            else if (Z.size() == pins) {
                for (int i = 0; i < pins; i++)
                    Y_matrix.set(i, i, div(integer(1), real_double(Z[i])));
            }
            else
                throw invalid_argument("Invalid number of series impedance vector entries: " + std::to_string(Z.size()));
        }
    }
    else
        throw invalid_argument("Invalid number of pins, must be greater than 0!");

    // Fill in the complete Y parameters
    for (int i = 0; i < pins; i++) {
        for (int j = 0; j < pins; j++) {
            Y_matrix.set(pins + i, j, sub(zero, Y_matrix.get(i, j)));
            Y_matrix.set(pins + i, pins + j, Y_matrix.get(i, j));
            Y_matrix.set(i, pins + j, sub(zero, Y_matrix.get(i, j)));
        }
		Zsrc.push_back(Z.size() == 1 ? Z[0] : Z[i]);   // one value for all pins: Z[i] read past the end
    }
    V.push_back(Vi); V.push_back(Vi); V.push_back(Vi); // Assuming the same voltage for all pins, can be modified for different voltages per pin
}

AC_source::AC_source(const std::string& symbol, const std::string& location, int pins, double Vi, const double Z)
    : Source_base(symbol, location, pins)
{
    if (pins > 0) { // Check for valid number of pins
        for (int i = 0; i < pins; i++)
            Y_matrix.set(i, i, div(integer(1), real_double(Z)));
    }
    else
        throw invalid_argument("Invalid number of pins, must be greater than 0!");

    // Fill in the complete Y parameters
    for (int i = 0; i < pins; i++)
        for (int j = 0; j < pins; j++) {
            Y_matrix.set(pins + i, j, sub(zero, Y_matrix.get(i, j)));
            Y_matrix.set(pins + i, pins + j, Y_matrix.get(i, j));
            Y_matrix.set(i, pins + j, sub(zero, Y_matrix.get(i, j)));
        }
    V.push_back(Vi); V.push_back(Vi); V.push_back(Vi); // Assuming the same voltage for all pins, can be modified for different voltages per pin
    Zsrc.push_back(Z); // Assuming 50 Hz for AC source
}

// Destructor
AC_source::~AC_source() {
    // No need for manual memory management for DenseMatrix or other standard library components
    // std::cout << "AC source object for " << getElementSymbol() << " destroyed." << std::endl;
}


void AC_source::writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices, int location,
    std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map)
{
    Bus* node1 = nullptr;
    Bus* node2 = nullptr;
    for (auto& [bus, index] : connections) {
        if (index == 1) {
            node1 = bus;  // First bus connected to the element
        }
        else if (index == 2) {
            node2 = bus;  // Second bus connected to the element
        }
    }

    std::vector<RCP<const Basic>> symbols;
    const bool has1 = node1 && (bus_indices.count(node1) != 0);
    const bool has2 = node2 && (bus_indices.count(node2) != 0);

    for (int p = 0; p < input_pins; ++p) {
        int row = location + p;   // branch current row

        RCP<const Basic> v_sym = symbol("V_" + getElementSymbol() + std::to_string(p));
		symbols.push_back(v_sym);

        // Branch equation v1 - v2 - R i = V: the source voltage enters once. A source with only terminal 2 on a
        // bus (terminal 1 grounded) keeps its voltage at that bus (-v2 = -V); a source between two buses is a
        // series EMF.
        if (has1 || has2)
            matrix.set(row, matrix.ncols() - 1, addSym(matrix.get(row, matrix.ncols() - 1), has1 ? v_sym : mul(minus_one, v_sym)));
        if (has1) {
            int r = bus_indices[node1]+p;
            matrix.set(row, r, one);
            matrix.set(r, row, one);
        }
        if (has2) {
            int r = bus_indices[node2]+p;
            matrix.set(row, r, mul(integer(-1), one));
            matrix.set(r, row, mul(integer(-1), one));
        }
    }
    // Internal resistance: the same series R as in the frequency-domain Y (yFromSeriesResistance).
    stampSeriesResistance(matrix, location);
	symbol_map[this] = symbols;  // Store the symbols for this element
}

void AC_source::printElementValues() {
	printElementInfo();
}

std::vector<std::vector<complex<double>>> AC_source::compute_y_parameters(double /*frequency*/)
{
	auto Y1 = yFromSeriesResistance();
	if (transformationActive() && input_pins == 3) {
		auto Y2 = Y1;
		return apply_transformation(Y1, Y2);
	}
	return Y1;
}

void AC_source::simulateInputStep(
    const std::vector<MatrixXcd>& /*states*/, int nKeep,
    std::vector<MatrixXcd>& out) const
{
    if (out.size() != 1)
        out.resize(1);
    auto& Vi = out[0];
    if (Vi.rows() != 3 || Vi.cols() != nKeep)
        Vi = MatrixXcd::Zero(3, nKeep);
    else
        Vi.setZero();
    if (nKeep > 1)
        Vi(0, 1) = std::polar(V[0], angle_);   // positive-sequence phasor of the fundamental
}