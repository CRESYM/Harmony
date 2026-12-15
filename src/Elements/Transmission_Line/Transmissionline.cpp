/**
 * @file Transmissionline.cpp
 * @brief Implementation of Lumped-parameter transmission line model with distributed R, L, G, C.
 */
#include "Transmissionline.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void TransmissionLine::readValues(const std::vector<double>& values)
{
    if (values.size() == 5) {
        R_tl = values[0]; // Resistance per unit length (ohms/m)
        L_tl = values[1]; // Inductance per unit length (H/m)
        G_tl = values[2]; // Conductance per unit length (S/m)
        C_tl = values[3]; // Capacitance per unit length (F/m)
        length = values[4]; // Length of the transmission line (m)
    }
    else {
        throw std::invalid_argument("Invalid number of values, must be 5 (resistance, inductance, conductance, capacitance and length)!");
    }
}

TransmissionLine::TransmissionLine(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values, DataOnly)
    : Element(symbol, location, pins, pins) {
    m_pins = pins;
    readValues(values);
}

TransmissionLine::TransmissionLine(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values)
    : Element(symbol, location, pins, pins){
    m_pins = pins;   // a two-pin DC line is the bipolar loop in the OPF (reduceDcY), as cables and OHLs
    readValues(values);

    RCP<const Basic> R_val = real_double(R_tl);
    RCP<const Basic> L_val = real_double(L_tl);
    RCP<const Basic> G_val = real_double(G_tl);
    RCP<const Basic> C_val = real_double(C_tl);

    RCP<const Basic> omega_L = mul(omega, L_val);
    RCP<const Basic> omega_C = mul(omega, C_val);
    RCP<const Basic> R_plus_i_omega_L = add(R_val, mul(I, omega_L));
    RCP<const Basic> G_plus_i_omega_C = add(G_val, mul(I, omega_C));


    RCP<const Basic> Z0 = sqrt(div(R_plus_i_omega_L, G_plus_i_omega_C));
    RCP<const Basic> gamma = sqrt(mul(R_plus_i_omega_L, G_plus_i_omega_C));

    RCP<const Basic> gamma_l = mul(gamma, real_double(length));
    RCP<const Basic> cosh_gamma_l = cosh(gamma_l);
    RCP<const Basic> sinh_gamma_l = sinh(gamma_l);
    RCP<const Basic> Z0_sinh_gamma_l = mul(Z0, sinh_gamma_l);
    RCP<const Basic> Z0_tanh_gamma_l = div(Z0_sinh_gamma_l, cosh_gamma_l);

    // Compute Y-parameters
    RCP<const Basic> Y11 = div(integer(1), Z0_tanh_gamma_l);
    RCP<const Basic> Y12 = div(real_double(-1), Z0_sinh_gamma_l);
    RCP<const Basic> Y21 = Y12;
    RCP<const Basic> Y22 = Y11;
    for (int i = 0; i < pins; i++) {
        Y_matrix.set(i, i, Y11);  // Y11
        Y_matrix.set(i, pins + i, Y12);  // Y12
        Y_matrix.set(pins + i, i, Y21);  // Y21 (symmetrical to Y12)
        Y_matrix.set(pins + i, pins + i, Y22);  // Y22
    }
    
}

std::vector<std::vector<complex<double>>> TransmissionLine::compute_y_parameters(double frequency)
{
    // As Element::compute_y_parameters, but every evaluation at a finite omega (finiteOmega, as cables and
    // OHLs): with G' = 0 the closed form Z0 = sqrt((R' + jwL')/(G' + jwC')) is 0/0 at w = 0 (a DC scan
    // point, or f = f0 in a dq subnetwork where w - w0 = 0) and returned NaN.
    const double angular_frequency = 2.0 * M_PI * frequency;
    const double omega_0 = nominal_omega_;
    if (transformationActive() && isAcLocation() && !isMmcLocation()) {
        auto Y1 = evaluateYMatrix(finiteOmega(angular_frequency - omega_0));
        auto Y2 = evaluateYMatrix(finiteOmega(angular_frequency + omega_0));
        return apply_transformation(Y1, Y2);
    }
    auto Y = evaluateYMatrix(finiteOmega(angular_frequency));
    if (transformationActive() && isDcLocation())
        return reduceDcY(Y);
    return Y;
}

void TransmissionLine::perUnitLength(Eigen::MatrixXd& Rp, Eigen::MatrixXd& Lp, Eigen::MatrixXd& Gp, Eigen::MatrixXd& Cp) const
{
    const int n = input_pins;
    Rp = R_tl * Eigen::MatrixXd::Identity(n, n);
    Lp = L_tl * Eigen::MatrixXd::Identity(n, n);
    Gp = G_tl * Eigen::MatrixXd::Identity(n, n);
    Cp = C_tl * Eigen::MatrixXd::Identity(n, n);
}

bool TransmissionLine::portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D) const
{
    Eigen::MatrixXd Rp, Lp, Gp, Cp;
    perUnitLength(Rp, Lp, Gp, Cp);
    // constant R', L': the wideband model would add nothing, the plain ladder is used
    const int N = ladder_sections_ > 0 ? ladder_sections_ : autoSections(Lp, Cp, length);
    return ladderStateSpace(Rp, Lp, Gp, Cp, length, N, A, B, C, D);
}

void TransmissionLine::computePowerFlow(std::map<std::string, double>& branchData,
    std::map<std::string, double>& globalParams) const
{
    using cd = std::complex<double>;

    string area = element_location.substr(0, 2); // Extract area code from element_location

    if ((area[0] == 'A' || area[0] == 'a') && (area[1] == 'c' || area[1] == 'C')) {
        // Same positive-sequence pi-branch (r, x, b in per unit) as cables and OHLs.
        const auto Y = const_cast<TransmissionLine*>(this)->evaluateYMatrix(globalParams.at("omega"));
        fillOpfBranchFromY(branchData, globalParams, Y);
    }
    else if ((area[0] == 'D' || area[0] == 'd') && (area[1] == 'c' || area[1] == 'C')) {
        // Series R of the loop (two pins: both poles, Element::reduceDcY), at 1 Hz as for cables so that the
        // shunt C does not dominate; DC impedance base.
        auto Y = const_cast<TransmissionLine*>(this)->evaluateYMatrix(2.0 * M_PI * 1.0);
        if (m_pins == 2)
            Y = reduceDcY(Y);
        fillOpfBranchFromY(branchData, globalParams, Y);
    }
    else {
        throw std::invalid_argument("Invalid area code in element_location, must start with 'AC' or 'DC'!");
	}
}





   

