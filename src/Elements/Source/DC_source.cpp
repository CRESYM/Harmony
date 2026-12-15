/**
 * @file DC_source.cpp
 * @brief Implementation of Ideal DC voltage source with optional series impedance.
 */
#include "DC_source.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

DC_source::DC_source(const std::string& symbol, const std::string& location, int pins, double Vi, double Z)
	: Source_base(symbol, location, pins){
	// For a DC source, the Y-parameter matrix is not frequency-dependent and can have resistive conductance entries based on the internal resistance
    if (pins > 0) { // Check for valid number of pins
        for (int i = 0; i < pins; i++) {
            Y_matrix.set(i, i, div(integer(1), real_double(Z)));
			V.push_back(Vi); // Assuming the same voltage for all pins, can be modified for different voltages per pin
			Zsrc.push_back(Z); // Assuming the same internal resistance for all pins, can be modified for different resistances per pin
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
}


DC_source::DC_source(const std::string& symbol, const std::string& location, int pins, const vector<double>& Vi, double Z)
    : Source_base(symbol, location, pins) {
    // For a DC source, the Y-parameter matrix is not frequency-dependent and can be set to zero
    if (Vi.size() != 0)  // if there are entries
    {
        if (pins > 0) { // Check for valid number of pins
            if (Vi.size() == pins) {
                for (int i = 0; i < pins; i++) {
                    Y_matrix.set(i, i, div(integer(1), real_double(Z)));
                    Zsrc.push_back(Z);
                    V.push_back(Vi[i]); // Assuming the same voltage for all pins, can be modified for different voltages per pin
                }
            }
            else
                throw invalid_argument("Invalid number of voltage vector entries: " + std::to_string(Vi.size()));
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
}

DC_source::DC_source(const std::string& symbol, const std::string& location, int pins, double Vi, const vector<double>& Z)
    : Source_base(symbol, location, pins) {
    // For a DC source, the Y-parameter matrix is not frequency-dependent and can be set to zero
    if (Z.size() != 0)  // if there are entries
    {
        if (pins > 0) { // Check for valid number of pins
            if (Z.size() == 1) {
                for (int i = 0; i < pins; i++) {
                    Y_matrix.set(i, i, div(integer(1), real_double(Z[0])));
                    Zsrc.push_back(Z[0]);
                    V.push_back(Vi); // Assuming the same voltage for all pins, can be modified for different voltages per pin
                }
            }
            else if (Z.size() == pins) {
                for (int i = 0; i < pins; i++) {
                    Y_matrix.set(i, i, div(integer(1), real_double(Z[i])));
                    Zsrc.push_back(Z[i]);
                    V.push_back(Vi); // Assuming the same voltage for all pins, can be modified for different voltages per pin
                }
            }
            else
                throw invalid_argument("Invalid number of series impedance vector entries: " + std::to_string(Z.size()));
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
}

DC_source::DC_source(const std::string& symbol, const std::string& location, int pins, const vector<double>& Vi, const vector<double>& Z)
    : Source_base(symbol, location, pins) {
    // For a DC source, the Y-parameter matrix is not frequency-dependent and can be set to zero
    if (Vi.size() != 0 && Z.size() != 0)  // if there are entries
    {
        if (pins > 0) { // Check for valid number of pins
            if (Vi.size() == pins && Z.size() == pins) {
                for (int i = 0; i < pins; i++) {
                    Y_matrix.set(i, i, div(integer(1), real_double(Z[i])));
                    Zsrc.push_back(Z[i]);
                    V.push_back(Vi[i]); // Assuming the same voltage for all pins, can be modified for different voltages per pin
                }
            }
            else
                throw invalid_argument("Invalid number of voltage or series impedance vector entries: " + std::to_string(Vi.size()) + " or " + std::to_string(Z.size()));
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
}

std::vector<std::vector<complex<double>>> DC_source::compute_y_parameters(double /*frequency*/)
{
	auto Y = yFromSeriesResistance();
	if (transformationActive() && isDcLocation())
		return reduceDcY(Y);
	return Y;
}

void DC_source::writeMNAmatrix(SymEngine::DenseMatrix& matrix,
    std::unordered_map<Bus*, int>& bus_indices, int location,
    std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map)
{
    Bus* node1 = nullptr;
    Bus* node2 = nullptr;
    for (auto& [bus, index] : connections) {
        if (index == 1) node1 = bus;
        else if (index == 2) node2 = bus;
    }

    std::vector<RCP<const Basic>> symbols;
    const bool has1 = node1 && (bus_indices.count(node1) != 0);
    const bool has2 = node2 && (bus_indices.count(node2) != 0);

    for (int p = 0; p < input_pins; ++p) {
        int row = location + p;
        RCP<const Basic> v_sym = symbol("V_" + getElementSymbol() + std::to_string(p));
        symbols.push_back(v_sym);

        // Branch equation v1 - v2 - R i = V: the source voltage enters once (as in AC_source). With both
        // terminals on buses the two contributions cancelled before. Only terminal 2 on a bus: -v2 = -V, unchanged.
        if (has1 || has2)
            matrix.set(row, matrix.ncols() - 1,
                addSym(matrix.get(row, matrix.ncols() - 1), has1 ? v_sym : mul(minus_one, v_sym)));
        if (has1) {
            int r = bus_indices[node1] + p;
            matrix.set(row, r, one);
            matrix.set(r, row, one);
        }
        if (has2) {
            int r = bus_indices[node2] + p;
            matrix.set(row, r, mul(integer(-1), one));
            matrix.set(r, row, mul(integer(-1), one));
        }
    }
    // Internal resistance: the same series R as in the frequency-domain Y (yFromSeriesResistance).
    stampSeriesResistance(matrix, location);
    symbol_map[this] = symbols;
}

void DC_source::simulateInputStep(
    const std::vector<MatrixXcd>& /*states*/, int nKeep,
    std::vector<MatrixXcd>& out) const
{
    const int rows = input_pins * 3;
    if (out.size() != 1)
        out.resize(1);
    auto& Vi = out[0];
    if (Vi.rows() != rows || Vi.cols() != nKeep)
        Vi = MatrixXcd::Zero(rows, nKeep);
    else
        Vi.setZero();
    for (int p = 0; p < input_pins; ++p)
        Vi(p * 3 + 2, 0) = complex<double>(V[p], 0.0);
}