/**
 * @file Load_PQ.cpp
 * @brief Implementation of Constant active and reactive power (PQ) load model.
 */
#include "Load_PQ.h"
#include "network/Bus.h"
#include "Solver/Helper_Functions/Symbolic_functions.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

LoadPQ::LoadPQ(const std::string& symbol, const std::string& location, int pins, vector<double> values) : Load_base(symbol, location, pins, pins) {
    if (pins <= 0) {
        throw std::invalid_argument("Invalid number of pins, must be greater than 0!");
    }
    if (values.size() != 2 && !(values.size() == 3 && onDcNetwork())) {
        throw std::invalid_argument("LoadPQ requires 2 values, P and Q (on a DC network optionally a third, the operating voltage V0).");
	}
    if (onDcNetwork() && pins > 2)
        throw std::invalid_argument("A DC load_pq has one or two pins.");

    // Initialize active and reactive power
    P = values[0];
    Q = values[1];
    if (values.size() == 3) {
        if (!(values[2] > 0.0))
            throw std::invalid_argument("LoadPQ operating voltage V0 must be positive.");
        setDcOperatingVoltage(values[2]);
    }
}

bool LoadPQ::onDcNetwork() const {
    return element_location.size() >= 2 && (element_location[0] == 'D' || element_location[0] == 'd')
        && (element_location[1] == 'C' || element_location[1] == 'c');
}

double LoadPQ::dcConductance() const {
    return (onDcNetwork() && v0_ > 0.0) ? -P / (v0_ * v0_) : 0.0;
}

double LoadPQ::dcNortonCurrent() const {
    return (onDcNetwork() && v0_ > 0.0) ? 2.0 * P / v0_ : 0.0;
}

void LoadPQ::setDcOperatingVoltage(double v0) {
    if (!onDcNetwork())
        return;
    v0_ = v0;
    // Two-port (terminal 1 = bus, terminal 2 = ground). Rows 0 and 1 are the two poles of terminal 1 with two
    // pins (the load between the poles), or terminal 1 and terminal 2 with one pin (the load to ground).
    const int p = input_pins;
    Y_matrix = createZeroMatrix(2 * p, 2 * p);
    const RCP<const Basic> g = real_double(dcConductance());
    Y_matrix.set(0, 0, g);
    Y_matrix.set(1, 1, g);
    Y_matrix.set(0, 1, neg(g));
    Y_matrix.set(1, 0, neg(g));
}

std::vector<RCP<const Basic>> LoadPQ::getVirtualInputSymbols() const {
    std::vector<RCP<const Basic>> syms;
    if (dcNortonCurrent() == 0.0)
        return syms;
    for (int k = 0; k < 3; ++k)   // three equal copies (zero sequence) of the Norton current
        syms.push_back(symbol("u_cpl_" + element_symbol + "_" + std::to_string(k)));
    return syms;
}

void LoadPQ::writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices,
    int /*location*/, std::map<Element*, std::vector<RCP<const Basic>>>& /*symbol_map*/)
{
    if (dcNortonCurrent() == 0.0)
        return;
    Bus* bus = nullptr;
    for (auto& [b, terminal] : connections)
        if (terminal == 1) bus = b;
    if (!bus || bus->isGround() || bus_indices.count(bus) == 0)
        return;
    const int n0 = bus_indices[bus];
    const bool twoPins = input_pins == 2 && bus->getPinNumber() >= 2;
    const int rhs = static_cast<int>(matrix.ncols()) - 1;
    const auto u = getVirtualInputSymbols();
    // the load current leaves pole + (and returns at pole -): g v plus the Norton current
    const RCP<const Basic> i0 = div(add(add(u[0], u[1]), u[2]), integer(3));
    const RCP<const Basic> g = real_double(dcConductance());
    matrix.set(n0, n0, addSym(matrix.get(n0, n0), g));
    matrix.set(n0, rhs, addSym(matrix.get(n0, rhs), neg(i0)));
    if (twoPins) {
        const int n1 = n0 + 1;
        matrix.set(n1, n1, addSym(matrix.get(n1, n1), g));
        matrix.set(n0, n1, addSym(matrix.get(n0, n1), neg(g)));
        matrix.set(n1, n0, addSym(matrix.get(n1, n0), neg(g)));
        matrix.set(n1, rhs, addSym(matrix.get(n1, rhs), i0));
    }
}

void LoadPQ::simulateInputStep(const std::vector<MatrixXcd>& /*states*/, int nKeep,
    std::vector<MatrixXcd>& out) const
{
    if (out.size() != 1) out.resize(1);
    MatrixXcd& M = out[0];
    if (M.rows() != 3 || M.cols() != nKeep) M = MatrixXcd::Zero(3, nKeep);
    else M.setZero();
    if (nKeep > 0) M(2, 0) = dcNortonCurrent();   // zero sequence, harmonic 0 (DC)
}

void LoadPQ::computePowerFlow(std::map<std::string, double>& busAC,
    std::map<std::string, double>& global_params) const {
    string area = element_location.substr(0, 2); // Extract area code from element_location
    if ((area[0] == 'D' || area[0] == 'd') && (area[1] == 'C' || area[1] == 'c')) { // DC network
        busAC["Pd"] += P / 1e6;   // DC load in MW (Q has no meaning on a DC network)
    }
    else if ((area[0] == 'A' || area[0] == 'a') && (area[1] == 'c' || area[1] == 'C')) { // AC network
        double Pd = P ;
        double Qd = Q ;
        busAC["Pd"] += Pd/1e6;
        busAC["Qd"] += Qd/1e6;
    }
    else {
        throw std::runtime_error("Invalid network type specified in global parameters.");
    }
}
