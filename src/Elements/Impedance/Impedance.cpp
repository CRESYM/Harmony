/**
 * @file Impedance.cpp
 * @brief Implementation of the Impedance series branch element.
 */
#include "Impedance.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

/*
 * Impedance Constructor
 *
 * Initializes the impedance element by assigning the admittance matrix (Y_matrix) based on
 * the number of pins and impedance values provided. Depending on whether one value or multiple
 * values are provided, the constructor creates either identical or phase-specific impedance entries.
 */
Impedance::Impedance(const std::string& symbol, const std::string& location, int pins, DenseMatrix values):
    Impedance_base(symbol, location, pins, pins) {
    // Check if impedance values are provided
    if (values.ncols() != 0)  // if there are entries
    {
        if (pins > 0) { // Check for valid number of pins
            // Case 1: Single impedance value provided for all phases
            if (values.ncols() == 1) {
                for (int i = 0; i < pins; i++) {
                    Y_matrix.set(i, i, div(integer(1), values.get(0, 0)));
                }
               
            }
            // Case 2: Multiple values provided for each phase's impedance
            else if (values.ncols() == pins) {
                for (int i = 0; i < pins; i++) {
                    Y_matrix.set(i, i, div(integer(1), values.get(0, i)));
                }
            }
            // Error: The number of impedance values provided doesn't match the number of phases
            else
                throw invalid_argument("Invalid number of admittance vector entries: " + std::to_string(values.ncols()));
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
    }
}

Impedance::Impedance(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values)
	:Impedance_base(symbol, location, pins, pins) {
    // Check if impedance values are provided
    if (values.size() != 0)  // if there are entries
    {
        if (pins > 0) { // Check for valid number of pins
            // Multiple values provided for each phase's impedance
            if (values.size() == pins) {
                for (int i = 0; i < pins; i++) {
                    z_.emplace_back(values[i], 0.0);
                    Y_matrix.set(i, i, div(integer(1), real_double(values[i])));
                }
            }
            // Error: The number of impedance values provided doesn't match the number of phases
            else
                throw invalid_argument("Invalid number of admittance vector entries: " + std::to_string(values.size()));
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
    }

}

Impedance::Impedance(const std::string& symbol, const std::string& location, int pins, const double values)
    :Impedance_base(symbol, location, pins, pins) {
    // Check if impedance values are provided
    if (pins > 0) { // Check for valid number of pins
        // Multiple values provided for each phase's impedance
        for (int i = 0; i < pins; i++) {
            z_.emplace_back(values, 0.0);
            Y_matrix.set(i, i, div(integer(1), real_double(values)));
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
    }

}

Impedance::Impedance(const std::string& symbol, const std::string& location, int pins, const std::vector<complex<double>>& values)
    :Impedance_base(symbol, location, pins, pins) {
    if (pins <= 0)
        throw invalid_argument("Invalid number of pins, must be greater than 0!");
    if (values.size() != static_cast<size_t>(pins))
        throw invalid_argument("Invalid number of admittance vector entries: " + std::to_string(values.size()));
    z_ = values;
    buildNumericY();
}

Impedance::Impedance(const std::string& symbol, const std::string& location, int pins, const complex<double> values)
    :Impedance_base(symbol, location, pins, pins) {
    if (pins <= 0)
        throw invalid_argument("Invalid number of pins, must be greater than 0!");
    z_.assign(static_cast<size_t>(pins), values);
    buildNumericY();
}

// Y(s) of the numeric form, per phase R + sL (X > 0, L = X/omega_0), R + 1/(sC)
// (X < 0, C = -1/(omega_0 X)) or R (X = 0); equal to 1/(R + jX) at omega_0.
void Impedance::buildNumericY() {
    const int pins = input_pins;
    const double w0 = 2.0 * 3.14159265358979323846 * f0_;
    for (int i = 0; i < pins; i++) {
        const double R = z_[static_cast<size_t>(i)].real(), X = z_[static_cast<size_t>(i)].imag();
        RCP<const Basic> Zi;
        if (X > 0.0)
            Zi = add(real_double(R), mul(s, real_double(X / w0)));
        else if (X < 0.0)
            Zi = add(real_double(R), div(integer(1), mul(s, real_double(-1.0 / (w0 * X)))));
        else
            Zi = real_double(R);
        for (int k = 0; k < pins; k++) Y_matrix.set(i, k, zero);
        Y_matrix.set(i, i, div(integer(1), Zi));
    }
    for (int i = 0; i < pins; i++) {
        for (int k = 0; k < pins; k++) {
            Y_matrix.set(pins + i, k, sub(zero, Y_matrix.get(i, k)));
            Y_matrix.set(pins + i, pins + k, Y_matrix.get(i, k));
            Y_matrix.set(i, pins + k, sub(zero, Y_matrix.get(i, k)));
        }
    }
}

void Impedance::setNominalFrequency(double f0) {
    if (!(f0 > 0.0) || f0 == f0_) return;
    f0_ = f0;
    // a real R is the same at every frequency; only an X needs the new omega_0
    bool reactive = false;
    for (const auto& z : z_) reactive = reactive || z.imag() != 0.0;
    if (reactive && static_cast<int>(z_.size()) == input_pins) buildNumericY();
}

bool Impedance::setSwitchedOpen(bool open) {
    if (static_cast<int>(z_.size()) != input_pins) return false;
    if (zClosed_.empty()) zClosed_ = z_;
    // Open: R = 10^6 |Z| in series with the same L (or C). Scaling L with R would keep the time constant L/R and
    // let the inductor current decay with it instead of being interrupted; DQsym sets the current of an opened
    // R-L branch to zero at the switching instant (DQsym.cpp, timed breakers). With the same C an open R-C branch
    // keeps its capacitor voltage (trapped charge).
    for (size_t i = 0; i < z_.size(); ++i)
        z_[i] = open ? std::complex<double>(1e6 * std::abs(zClosed_[i]), zClosed_[i].imag()) : zClosed_[i];
    buildNumericY();
    return true;
}

// Destructor
Impedance::~Impedance() {
    // Clean-up if needed (Smart pointers handle most memory management)
}


// Port state-space model for DQsym (see Impedance.h).
bool Impedance::portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
    Eigen::MatrixXd& Cm, Eigen::MatrixXd& D) const
{
    const int p = input_pins;
    if (p <= 0) return false;
    const double w0 = 2.0 * 3.14159265358979323846 * f0_;
    std::vector<double> R(p), X(p);
    if (static_cast<int>(z_.size()) == p) {
        // numeric form: the same R-L / R-C / R as the frequency-domain Y(s)
        for (int i = 0; i < p; ++i) { R[i] = z_[static_cast<size_t>(i)].real(); X[i] = z_[static_cast<size_t>(i)].imag(); }
    }
    else {
    auto Y1 = const_cast<Impedance*>(this)->evaluateYMatrix(w0);   // raw abc port Y (no dq / DC reduction)
    auto Y2 = const_cast<Impedance*>(this)->evaluateYMatrix(3.7 * w0);
    for (int i = 0; i < p; ++i) {
        for (int j = 0; j < p; ++j)
            if (i != j && std::abs(Y1[i][j]) > 1e-12 * std::abs(Y1[i][i]))
                throw std::runtime_error("[" + element_symbol + "] coupled (non-diagonal) impedance is not supported in the time domain.");
        if (std::abs(Y1[i][i] - Y2[i][i]) > 1e-9 * std::abs(Y1[i][i]))
            throw std::runtime_error("[" + element_symbol + "] impedance given as a frequency expression is not supported in the "
                "time domain; use resistor / inductor / capacitor or a load.");
        if (std::abs(Y1[i][i]) == 0.0)
            throw std::runtime_error("[" + element_symbol + "] open impedance (Y = 0) in the time domain.");
        const std::complex<double> z = 1.0 / Y1[i][i];
        R[i] = z.real(); X[i] = z.imag();
    }
    }
    const double xs = X[0];
    for (int i = 0; i < p; ++i)
        if ((X[i] > 0) != (xs > 0) || (X[i] < 0) != (xs < 0))
            throw std::runtime_error("[" + element_symbol + "] time-domain model needs the same R-L or R-C structure in every phase.");
    const bool hasL = xs > 0.0, hasC = xs < 0.0;
    const int n = (hasL || hasC) ? p : 0, np = 2 * p;
    A = Eigen::MatrixXd::Zero(n, n);
    B = Eigen::MatrixXd::Zero(n, np);
    Cm = Eigen::MatrixXd::Zero(np, n);
    D = Eigen::MatrixXd::Zero(np, np);
    for (int i = 0; i < p; ++i) {
        if (hasL) {
            const double L = X[i] / w0;
            A(i, i) = -R[i] / L;
            B(i, i) = 1.0 / L; B(i, p + i) = -1.0 / L;
            Cm(i, i) = 1.0; Cm(p + i, i) = -1.0;
        }
        else if (hasC) {
            if (!(R[i] > 0.0))
                throw std::runtime_error("[" + element_symbol + "] capacitive impedance needs R > 0 in the time domain.");
            const double C = -1.0 / (w0 * X[i]), g = 1.0 / R[i];
            A(i, i) = -g / C;
            B(i, i) = g / C; B(i, p + i) = -g / C;
            Cm(i, i) = -g; Cm(p + i, i) = g;
            D(i, i) = g; D(i, p + i) = -g; D(p + i, i) = -g; D(p + i, p + i) = g;
        }
        else {
            if (!(R[i] > 0.0))
                throw std::runtime_error("[" + element_symbol + "] zero impedance in the time domain.");
            const double g = 1.0 / R[i];
            D(i, i) = g; D(i, p + i) = -g; D(p + i, i) = -g; D(p + i, p + i) = g;
        }
    }
    return true;
}
