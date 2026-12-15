#ifndef HARMONY_ELEMENTS_SOURCE_AC_SOURCE_H
#define HARMONY_ELEMENTS_SOURCE_AC_SOURCE_H

/**
 * @file AC_source.h
 * @brief Ideal AC voltage source with series internal impedance.
 */

#include "Source_base.h"

/**
 * @class AC_source
 * @brief Ideal AC voltage source with added series impedance.
 * @ingroup source
 *
 * Supports single- or multi-phase configuration. Power-flow data (voltage magnitude,
 * phase shift, P/Q limits) is supplied after construction.
 */
class AC_source : public Source_base {
public:
    /**
     * @brief Construct an AC source with a dense impedance matrix.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param V Voltage magnitude.
     * @param Z Series impedance matrix.
     */
    AC_source(const std::string& symbol, const std::string& location, int pins, double V, DenseMatrix Z);
    /**
     * @brief Construct an AC source with a vector of per-phase impedances.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param V Voltage magnitude.
     * @param Z Series impedance values in ohms.
     */
	AC_source(const std::string& symbol, const std::string& location, int pins, double V, const std::vector<double>& Z);
    /**
     * @brief Construct an AC source with a scalar series impedance.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param V Voltage magnitude.
     * @param Z Series impedance in ohms.
     */
	AC_source(const std::string& symbol, const std::string& location, int pins, double V, const double Z);

    // Destructor
    ~AC_source();

    void writeMNAmatrix(SymEngine::DenseMatrix&, std::unordered_map<Bus*, int>&, int, std::map<Element*, std::vector<RCP<const Basic>>>&) override;

    std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;

    void simulateInputStep(
        const std::vector<Eigen::MatrixXcd>& states, int nKeep,
        std::vector<Eigen::MatrixXcd>& out) const override;

    // Function to print AC source values
    void printElementValues() override;

    /// Phase angle of the source voltage in DQsym [rad] (JSON "angle" in degrees).
    /// Phase a is V sin(w t + angle); 90 degrees starts phase a at its peak at t = 0 (PSCAD Ph = 90).
    void setAngle(double radians) { angle_ = radians; }
    /// DQsym set-point event "V": the source voltage (same unit as its `V`), e.g. a grid-voltage step.
    bool dqSetReference(const std::string& quantity, double value) override {
        if (quantity != "V" || V.empty()) return false;
        V[0] = value;
        return true;
    }
    bool dqReference(const std::string& quantity, double& value) const override {
        if (quantity != "V" || V.empty()) return false;
        value = V[0];
        return true;
    }
    double angle() const { return angle_; }

private:
    double angle_ = 0.0;

};

#endif // HARMONY_ELEMENTS_SOURCE_AC_SOURCE_H

