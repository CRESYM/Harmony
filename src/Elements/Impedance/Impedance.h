/**
 * @file Impedance.h
 * @brief Generic multi-phase series impedance element with symbolic or numeric Z values.
 * @ingroup impedance
 */

#ifndef HARMONY_ELEMENTS_IMPEDANCE_IMPEDANCE_H
#define HARMONY_ELEMENTS_IMPEDANCE_IMPEDANCE_H

#include "Impedance_base.h"

/**
 * @class Impedance
 * @brief Series impedance for each phase with diagonal (or matrix) Z entries.
 *
 * Accepts SymEngine @c DenseMatrix, per-phase vectors, scalars, or complex values.
 * Used for AC branches (R+jX) and DC resistive links.
 */
class Impedance : public Impedance_base {
public:
    /**
     * @brief Construct from a symbolic dense impedance matrix.
     * @param symbol Element designator.
     * @param location Grid area tag (e.g. @c AC1, @c DC1).
     * @param pins Number of phases / conductors.
     * @param values SymEngine matrix of impedance entries.
     */
    Impedance(const std::string& symbol, const std::string& location, int pins, DenseMatrix values);

    /**
     * @brief Construct from per-phase real impedance values.
     * @param values One value (all diagonals) or @p pins diagonal entries.
     */
    Impedance(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values);

    /** @brief Single scalar impedance applied to all diagonal entries. */
    Impedance(const std::string& symbol, const std::string& location, int pins, const double values);

    /** @brief Per-phase complex impedance vector. */
    Impedance(const std::string& symbol, const std::string& location, int pins, const std::vector<std::complex<double>>& values);

    /** @brief Single complex impedance for all diagonal entries. */
    Impedance(const std::string& symbol, const std::string& location, int pins, const std::complex<double> values);

    ~Impedance();

    // A numeric impedance R + jX (the "complex" or "values" form) is, per phase, R in
    // series with L = X/omega_0 (X > 0) or with C = -1/(omega_0 X) (X < 0), and R alone for X = 0, in every
    // study: Y(s) = 1/(R + sL) or sC/(1 + sRC). It equals R + jX at the network frequency f_0 (the OPF sees
    // R + jX) and is real-rational, so the frequency scans, the Nyquist count and DQsym see the same
    // network. Impedances given
    // as symbolic expressions keep their expression; they are not supported in the time domain (clear error).
    bool portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
        Eigen::MatrixXd& C, Eigen::MatrixXd& D) const override;
    bool usesPortStateSpace() const override { return true; }
    int getNumberOfPlantStates() const override { return portStateCount(); }
    void writeMNAmatrix(SymEngine::DenseMatrix& m, std::unordered_map<Bus*, int>& idx, int loc,
        std::map<Element*, std::vector<RCP<const Basic>>>& syms) override { stampPortStateSpace(m, idx, loc, syms); }
    /// Network frequency f_0 [Hz] at which L = X/omega_0 (or C) is taken; rebuilds Y(s). Default 50 Hz; the
    /// JSON builder sets it from simulation.omega.
    void setNominalFrequency(double f0);
    double nominalFrequency() const { return f0_; }
    /// DQsym timed breaker: an open impedance is R = 10^6 |Z| with the same L or C (the same R, R-L or R-C
    /// structure, so the network model keeps its states; DQsym interrupts the inductor current at the opening);
    /// closed restores the value. Numeric impedances only.
    bool setSwitchedOpen(bool open) override;

private:
    void buildNumericY();                 ///< Y(s) of the numeric form from z_ and f0_
    double f0_ = 50.0;
    std::vector<std::complex<double>> z_; ///< per-phase R + jX of the numeric form (empty: symbolic)
    std::vector<std::complex<double>> zClosed_;   ///< value when closed (set at the first switching)
};

#endif // HARMONY_ELEMENTS_IMPEDANCE_IMPEDANCE_H
