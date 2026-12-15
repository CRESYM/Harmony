/**
 * @file Pi_line.cpp
 * @brief Nominal pi model of a line (see Pi_line.h).
 */
#include "Pi_line.h"

#include "network/Bus.h"

#include <cmath>
#include <stdexcept>

using namespace std;

PiLine::PiLine(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values)
    : TransmissionLine(symbol, location, pins, values, DataOnly{})
{
    if (pins <= 0)
        throw std::invalid_argument("[" + symbol + "] pi_line needs pins > 0.");
    for (double v : values)
        if (!std::isfinite(v))
            throw std::invalid_argument("[" + symbol + "] pi_line values must be finite.");
    if (!(length > 0.0))
        throw std::invalid_argument("[" + symbol + "] pi_line length must be positive.");
    if (R_tl < 0.0 || L_tl < 0.0 || G_tl < 0.0 || C_tl < 0.0)
        throw std::invalid_argument("[" + symbol + "] pi_line R, L, G and C must not be negative.");
    if (!(R_tl > 0.0) && !(L_tl > 0.0))
        throw std::invalid_argument("[" + symbol + "] pi_line needs R > 0 or L > 0 (zero series impedance).");

    // Y11 = 1/Z + Y/2, Y12 = -1/Z with Z = (R' + sL') l, Y = (G' + sC') l
    const RCP<const Basic> Z = add(real_double(R_tl * length), mul(s, real_double(L_tl * length)));
    const RCP<const Basic> Yhalf = add(real_double(0.5 * G_tl * length), mul(s, real_double(0.5 * C_tl * length)));
    const RCP<const Basic> Yser = div(integer(1), Z);
    const RCP<const Basic> Y11 = add(Yser, Yhalf);
    const RCP<const Basic> Y12 = mul(integer(-1), Yser);
    for (int i = 0; i < pins; i++) {
        for (int k = 0; k < pins; k++) {
            Y_matrix.set(i, k, zero); Y_matrix.set(i, pins + k, zero);
            Y_matrix.set(pins + i, k, zero); Y_matrix.set(pins + i, pins + k, zero);
        }
    }
    for (int i = 0; i < pins; i++) {
        Y_matrix.set(i, i, Y11);
        Y_matrix.set(i, pins + i, Y12);
        Y_matrix.set(pins + i, i, Y12);
        Y_matrix.set(pins + i, pins + i, Y11);
    }
}

bool PiLine::portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& Cm, Eigen::MatrixXd& D) const
{
    const int p = input_pins;
    if (p <= 0) return false;
    const double R = R_tl * length, L = L_tl * length, gHalf = 0.5 * G_tl * length;
    const bool hasL = L > 0.0;
    const int n = hasL ? p : 0, np = 2 * p;
    A = Eigen::MatrixXd::Zero(n, n);
    B = Eigen::MatrixXd::Zero(n, np);
    Cm = Eigen::MatrixXd::Zero(np, n);
    D = Eigen::MatrixXd::Zero(np, np);
    for (int i = 0; i < p; ++i) {
        if (hasL) {
            // series current i: L di/dt = v1 - v2 - R i; it leaves port 1 and enters port 2
            A(i, i) = -R / L;
            B(i, i) = 1.0 / L; B(i, p + i) = -1.0 / L;
            Cm(i, i) = 1.0; Cm(p + i, i) = -1.0;
        }
        else {
            const double g = 1.0 / R;
            D(i, i) += g; D(i, p + i) -= g; D(p + i, i) -= g; D(p + i, p + i) += g;
        }
        D(i, i) += gHalf;
        D(p + i, p + i) += gHalf;
    }
    return true;
}

Bus* PiLine::busAt(int terminal) const
{
    for (const auto& [bus, t] : connections)
        if (t == terminal) return bus;
    return nullptr;
}

bool PiLine::stampsEnd(int terminal) const
{
    const Bus* bus = busAt(terminal);
    return bus && !bus->isGround() && endStampCapacitance(terminal) > 0.0;
}

int PiLine::getNumberOfPlantStates() const
{
    int n = portStateCount();
    for (int t : { 1, 2 })
        if (stampsEnd(t)) n += input_pins;
    return n;
}

void PiLine::writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices, int location,
    std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map)
{
    // series branch (inductor currents, or conductances only for L' = 0) and the end conductances
    const int nSeries = portStateCount();
    stampPortStateSpace(matrix, bus_indices, location, symbol_map);
    std::vector<RCP<const Basic>> xs = symbol_map[this];
    // End capacitors to ground as network states (the Capacitor stamp): v_node = Vc, C dVc/dt leaves the node.
    const int rhs = static_cast<int>(matrix.ncols()) - 1;
    int row = location + nSeries;
    for (int t : { 1, 2 }) {
        if (!stampsEnd(t)) continue;
        Bus* bus = busAt(t);
        const double c = endStampCapacitance(t);
        if (!bus_indices.count(bus)) { row += input_pins; continue; }
        const int base = bus_indices[bus];
        for (int p = 0; p < input_pins; ++p, ++row) {
            xs.push_back(symbol("Vc_" + element_symbol + "_" + std::to_string(t) + "_" + std::to_string(p)));
            matrix.set(row, rhs, xs.back());
            matrix.set(row, base + p, one);
            matrix.set(base + p, row, addSym(matrix.get(base + p, row), real_double(c)));
        }
    }
    symbol_map[this] = xs;
}
