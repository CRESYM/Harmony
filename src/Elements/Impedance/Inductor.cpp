/**
 * @file Inductor.cpp
 * @brief Implementation of Inductor element with frequency-domain admittance Y = 1/(sL).
 */
#include "Inductor.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// Frequency-domain constructor (symbolic Y = 1 / (sL))
Inductor::Inductor(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& inductance)
	: Impedance_base(symbol, location, pins, pins), L(inductance)
{
    if (pins <= 0)
        throw std::invalid_argument("[" + symbol + "] invalid number of pins, must be greater than 0.");
    if (L.size() != 1 && L.size() != static_cast<size_t>(pins))
        throw std::invalid_argument("[" + symbol + "] inductor needs 1 or " + std::to_string(pins) + " values, got "
            + std::to_string(L.size()) + ".");
    for (double l : L)
        if (!(l > 0.0) || !std::isfinite(l))
            throw std::invalid_argument("[" + symbol + "] inductance must be finite and positive.");
    if (pins == 1) {
        RCP<const Basic> sL = mul(s, real_double(L[0]));
        RCP<const Basic> Yval = div(one, sL);
        Y_matrix.set(0, 0, Yval);
        Y_matrix.set(0, 1, mul(integer(-1), Yval));
        Y_matrix.set(1, 0, mul(integer(-1), Yval));
        Y_matrix.set(1, 1, Yval);
    }
    else {
        if (L.size() == 1) {
            for (int i = 1; i < pins; ++i) {
                L.push_back(L[0]);  // Fill with the same capacitance value
            }
        }
        for (int i = 0; i < pins; i++) {
            RCP<const Basic> sL = mul(s, real_double(L[i]));
            RCP<const Basic> Yval = div(one, sL);
            int a = i;
            int b = i + pins;
            Y_matrix.set(a, a, Yval);
            Y_matrix.set(a, b, mul(integer(-1), Yval));
            Y_matrix.set(b, a, mul(integer(-1), Yval));
            Y_matrix.set(b, b, Yval);
        }
    } 
}

// MNA matrix writer
void Inductor::writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices, int location,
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

    for (int p = 0; p < input_pins; ++p) {
        int row = location + p;   // branch current row

        RCP<const Basic> il_sym = symbol("Il_" + getElementSymbol() + std::to_string(p));
        symbols.push_back(il_sym);

		matrix.set(row, row, one);  // Set diagonal to 1 for current equation
        if (node1 && (bus_indices.count(node1) != 0)) {
            int r = bus_indices[node1] + p;
            RCP<const Basic> Lsym = real_double(L[p]);
            matrix.set(row, r, div(mul(integer(-1), one), Lsym));
            matrix.set(r, matrix.ncols() - 1, addSym(matrix.get(r, matrix.ncols() - 1), mul(minus_one, il_sym)));
        }
        if (node2 && (bus_indices.count(node2) != 0)) {
            int r = bus_indices[node2] + p;
            RCP<const Basic> Lsym = real_double(L[p]);
            matrix.set(row, r, div(one, Lsym));
            matrix.set(r, matrix.ncols() - 1, addSym(matrix.get(r, matrix.ncols() - 1), il_sym));
        }
    }
    symbol_map[this] = symbols;  // Store the symbols for this element
}

// Access initial value
double Inductor::getInitialCurrent() const {
    return initial_value;
}

// Print values
void Inductor::printElementValues() {
    std::cout << "Inductor symbol: " << getElementSymbol() << std::endl;
    std::cout << "Initial current: " << initial_value << " A" << std::endl;
    std::cout << "Y matrix (symbolic):\n" << Y_matrix.__str__() << std::endl;
}
