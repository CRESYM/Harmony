/**
 * @file Load.cpp
 * @brief Implementation of the Load series R-L-C element.
 */
// Load.cpp
#include "Load.h"
#include <algorithm>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

/*
 * Load Constructor
 *
 * Initializes the load element based on the number of pins and the provided R, L, and C values.
 * Depending on the input vector size, the constructor either initializes all phases with uniform values,
 * or with phase-specific values for R, L, and C.
 */
Load::Load(const std::string& symbol, const std::string& location, int pins, std::vector<double> values) : Load_base(symbol, location, pins, pins) {
    if (pins <= 0) {
        throw std::invalid_argument("Invalid number of pins, must be greater than 0!");
    }

    const size_t capacity = values.size();

    // Case 1: Uniform R, L, C across all phases (3 values)
    if (capacity == 3) {
        R = std::vector<double>(pins, values[0]);
        L = std::vector<double>(pins, values[1]);
        C = std::vector<double>(pins, values[2]);
    }
    // Case 2: Phase-specific R, L, C values (3 * pins values)
    else if (capacity == 3 * static_cast<size_t>(pins)) {
        for (int i = 0; i < pins; i++) {
            R.push_back(values[i]);
            L.push_back(values[pins + i]);
            C.push_back(values[2 * pins + i]);
        }
    }
    else
        throw std::invalid_argument("Invalid number of values, it should be equal to the number pins, or 3 x number of pins.");

    // Check for initialization (a zero Y-matrix would be a silent open circuit)
    for (int i = 0; i < pins; ++i) {
        if (R[i] == 0 && L[i] == 0 && C[i] == 0)
            throw std::invalid_argument("[" + symbol + "] load parameters of phase " + std::to_string(i + 1)
                + ": R = L = C = 0 (short circuit).");
        if (R[i] < 0 || L[i] < 0 || C[i] < 0 || !std::isfinite(R[i]) || !std::isfinite(L[i]) || !std::isfinite(C[i]))
            throw std::invalid_argument("[" + symbol + "] load parameters of phase " + std::to_string(i + 1)
                + ": R, L, C must be finite and >= 0.");
    }

    // Loop over phases to compute Y-parameters
    for (int i = 0; i < input_pins; ++i) {
        RCP<const Basic> R_val = real_double(R[i]);
        RCP<const Basic> L_val = real_double(L[i]);
        RCP<const Basic> C_val = real_double(C[i]);


        // Calculate the impedance part from inductance: jωL
        RCP<const Basic> j_omega_L = mul(j, mul(omega, L_val));
        // Calculate the capacitive impedance: j/(ωC)
        RCP<const Basic> j_omega_C;
        if (C[i] != 0) {
            j_omega_C = mul(j, div(real_double(-1), mul(omega, C_val)));
		}
        else {
			j_omega_C = real_double(0);  // No capacitive effect if C is zero
        }
        

        // Impedance
        RCP<const Basic> Z_RLC = add(add(R_val, j_omega_L), j_omega_C);

        // Admittance
        Y_matrix.set(i, i, div(real_double(1), Z_RLC));
    }
 
    // Fill in the complete Y parameters (for symmetrical matrix representation)
    for (int i = 0; i < pins; i++)
        for (int j = 0; j < pins; j++) {
            Y_matrix.set(pins + i, j, sub(zero, Y_matrix.get(i, j)));
            Y_matrix.set(pins + i, pins + j, Y_matrix.get(i, j));
            Y_matrix.set(i, pins + j, sub(zero, Y_matrix.get(i, j)));
        }
}

bool Load::portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
    Eigen::MatrixXd& Cm, Eigen::MatrixXd& D) const
{
    const int p = input_pins;
    if (p <= 0 || static_cast<int>(R.size()) < p) return false;
    const bool hasL = L[0] > 0.0, hasC = C[0] > 0.0;
    for (int i = 0; i < p; ++i)
        if ((L[i] > 0.0) != hasL || (C[i] > 0.0) != hasC)
            throw std::runtime_error("[" + element_symbol + "] state-space model needs the same R-L-C structure in every phase.");
    if (!hasL && hasC) {
        for (int i = 0; i < p; ++i)
            if (!(R[i] > 0.0))
                throw std::runtime_error("[" + element_symbol + "] series R-C load needs R > 0 in the state-space model.");
    }
    if (!hasL && !hasC) {
        for (int i = 0; i < p; ++i)
            if (!(R[i] > 0.0))
                throw std::runtime_error("[" + element_symbol + "] resistive load needs R > 0.");
    }
    const int nL = hasL ? p : 0, nC = hasC ? p : 0, n = nL + nC, np = 2 * p;
    A = Eigen::MatrixXd::Zero(n, n);
    B = Eigen::MatrixXd::Zero(n, np);
    Cm = Eigen::MatrixXd::Zero(np, n);
    D = Eigen::MatrixXd::Zero(np, np);
    for (int i = 0; i < p; ++i) {
        // branch voltage u = v1 - v2, branch current i leaves node 1 and enters node 2
        if (hasL) {
            const int k = i;                       // inductor current
            A(k, k) = -R[i] / L[i];
            if (hasC) A(k, nL + i) = -1.0 / L[i];
            B(k, i) = 1.0 / L[i];
            B(k, p + i) = -1.0 / L[i];
            Cm(i, k) = 1.0;
            Cm(p + i, k) = -1.0;
            if (hasC) A(nL + i, k) = 1.0 / C[i];   // dvC/dt = i / C
        }
        else if (hasC) {
            // i = (u - vC) / R,  dvC/dt = i / C
            const int k = i;
            const double g = 1.0 / R[i];
            A(k, k) = -g / C[i];
            B(k, i) = g / C[i];
            B(k, p + i) = -g / C[i];
            Cm(i, k) = -g;
            Cm(p + i, k) = g;
            D(i, i) = g; D(i, p + i) = -g; D(p + i, i) = -g; D(p + i, p + i) = g;
        }
        else {
            const double g = 1.0 / R[i];
            D(i, i) = g; D(i, p + i) = -g; D(p + i, i) = -g; D(p + i, p + i) = g;
        }
    }
    return true;
}

// Power flow computation for AC networks
void Load::computePowerFlow(std::map<std::string, double>& busAC,
    std::map<std::string, double>& global_params) const {

    std::string area = element_location.substr(0, 2);
    if ((area[0] == 'A' || area[0] == 'a') && (area[1] == 'c' || area[1] == 'C')) {

        // --- Retrieve basic parameters ---
        double V_LL = global_params["ACbaseKV"] * 1e3;   // convert kV → V
        double omega = global_params["omega"];           // rad/s
        double V_phase = V_LL / std::sqrt(3.0);          // phase voltage (V)

        // --- Series RLC model, power of each phase at the balanced phase voltage (unequal phases: the
        //     positive-sequence value, 3 x the mean over the phases; equal phases: 3 x phase a as before) ---
        double Pd_W = 0.0, Qd_var = 0.0;
        const size_t nph = R.size();
        for (size_t i = 0; i < nph; ++i) {
            double Rl = (R[i] == 0.0) ? 1e-12 : R[i];
            double Xl = (L[i] == 0.0) ? 0.0 : omega * L[i];
            double Xc = (C[i] == 0.0) ? 0.0 : -1.0 / (omega * C[i]);
            double X = Xl + Xc;
            double Z_mag2 = Rl * Rl + X * X;
            Pd_W += 3.0 * V_phase * V_phase * Rl / Z_mag2 / static_cast<double>(nph);
            Qd_var += 3.0 * V_phase * V_phase * X / Z_mag2 / static_cast<double>(nph);
        }

        // --- Convert to MW / Mvar for storage ---
        double Pd = Pd_W / 1e6;
        double Qd = Qd_var / 1e6;

        busAC["Pd"] += Pd;
        busAC["Qd"] += Qd;

    }
    else if ((area[0] == 'D' || area[0] == 'd') && (area[1] == 'C' || area[1] == 'c')) {
        // DC network: the series R-L-C load is a conductance (no current with a capacitor). As in its
        // circuit model, each pin has R to ground: on a two-pin bus (+-V/2) it takes V^2 / (2 R), the power
        // of the time-domain and frequency-domain models.
        if (!C.empty() && C[0] != 0.0) return;
        if (R.empty() || R[0] <= 0.0)
            throw std::runtime_error("Load " + getElementSymbol() + " on a DC network needs a resistance > 0.");
        const double pins = std::max(1, getInputPins());
        double invR = 0.0;   // unequal poles: mean of 1/R (each pole R to ground at +-V/2)
        for (double r : R) {
            if (!(r > 0.0))
                throw std::runtime_error("Load " + getElementSymbol() + " on a DC network needs a resistance > 0.");
            invR += 1.0 / r;
        }
        invR /= static_cast<double>(R.size());
        busAC["Gs"] += global_params["DCZbase"] * invR / pins * global_params["baseMVA"];   // MW at 1 pu
    }
    else {
        throw std::runtime_error("Invalid network type specified in global parameters.");
    }
}


