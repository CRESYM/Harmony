/**
 * @file Transformer_classic.cpp
 * @brief Implementation of Classic two-winding transformer with mutual inductance.
 */
#include "Transformer_classic.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

Transformer_classic::Transformer_classic(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values)
	: Transformer_base(symbol, location, pins, values) {
    if (values.size() == 5) {
        R = { values[0], values[2] };  // Primary and secondary resistances
        L = { values[1], values[3] };  // Primary and secondary inductances
        M = values[4];  // Mutual inductance
    }
    else {
        throw std::invalid_argument("Invalid number of values, must be 5 (R_p, L_p, R_s, L_s, M)!");
    }

    // Define basic components
    RCP<const Basic> Z_p = add(real_double(R[0]), mul(j, mul(omega, real_double(L[0]))));
    RCP<const Basic> Z_s = add(real_double(R[1]), mul(j, mul(omega, real_double(L[1]))));
    RCP<const Basic> Z_m = mul(j, mul(omega, real_double(M)));

    // Denominator
    RCP<const Basic> denominator = sub(mul(Z_p, Z_s), mul(Z_m, Z_m));

    RCP<const Basic> Y_11 = div(Z_s, denominator);
    RCP<const Basic> Y_12 = div(neg(Z_m), denominator);
    RCP<const Basic> Y_21 = Y_12;
    RCP<const Basic> Y_22 = div(Z_p, denominator);

    // Compute Y-parameters
    for (int i = 0; i < pins; i++) {
        Y_matrix.set(i, i, Y_11);  // Y11
        Y_matrix.set(i, pins + i, Y_12);  // Y12
        Y_matrix.set(pins + i, i, Y_21);  // Y21 (symmetrical to Y12)
        Y_matrix.set(pins + i, pins + i, Y_22);  // Y22
    }
}

Transformer_classic::~Transformer_classic() = default;

bool Transformer_classic::windingStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C) const
{
    // Coupled windings per phase: [vp; vs] = R [ip; is] + Lm d/dt [ip; is],  Lm = [Lp M; M Ls].
    const int p = m_pins, n = 2 * p;
    if (std::abs(L[0] * L[1] - M * M) <= 1e-12 * std::abs(L[0] * L[1]) || !(L[0] > 0.0) || !(L[1] > 0.0))
        throw std::runtime_error("[" + element_symbol + "] state-space model needs Lp, Ls > 0 and Lp*Ls > M^2.");
    Eigen::MatrixXd Lf = Eigen::MatrixXd::Zero(n, n), Rf = Eigen::MatrixXd::Zero(n, n);
    for (int i = 0; i < p; ++i) {
        Lf(i, i) = L[0]; Lf(p + i, p + i) = L[1];
        Lf(i, p + i) = M; Lf(p + i, i) = M;
        Rf(i, i) = R[0]; Rf(p + i, p + i) = R[1];
    }
    const Eigen::MatrixXd Linv = Lf.fullPivLu().inverse();
    A = -Linv * Rf;
    B = Linv;                                   // inputs: winding voltages = node voltages (wye-wye)
    C = Eigen::MatrixXd::Identity(n, n);        // port currents = winding currents
    return true;
}