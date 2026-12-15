/**
 * @file DC_source.h
 * @brief Ideal DC voltage source with optional series impedance.
 * @ingroup source
 */

#ifndef HARMONY_ELEMENTS_SOURCE_DC_SOURCE_H
#define HARMONY_ELEMENTS_SOURCE_DC_SOURCE_H

#include "Source_base.h"

/**
 * @class DC_source
 * @brief DC-side voltage source for hybrid AC-DC networks.
 *
 * Supports scalar or per-phase voltage with scalar or vector series impedance,
 * analogous to @ref AC_source on the AC side.
 */
class DC_source : public Source_base {
public:
    /** @brief Scalar voltage and series resistance. */
    DC_source(const std::string& symbol, const std::string& location, int pins, double V, double R);

    /** @brief Per-conductor voltages with common series resistance. */
    DC_source(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& V, double R);

    /** @brief Scalar voltage with per-conductor impedance vector. */
    DC_source(const std::string& symbol, const std::string& location, int pins, double V, const std::vector<double>& Z);

    /** @brief Per-conductor voltage and impedance vectors. */
    DC_source(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& V, const std::vector<double>& Z);

    ~DC_source() {}

    /** @brief Stamp the source into the symbolic MNA matrix. */
    void writeMNAmatrix(SymEngine::DenseMatrix&, std::unordered_map<Bus*, int>&, int, std::map<Element*, std::vector<RCP<const Basic>>>&) override;

    std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;

    void simulateInputStep(
        const std::vector<Eigen::MatrixXcd>& states, int nKeep,
        std::vector<Eigen::MatrixXcd>& out) const override;

    /// DQsym set-point event "V": the voltage of the first conductor (same unit as its `V`); the
    /// other conductors keep their ratio to it (a +-200 kV source stays symmetric). For a DC-voltage step or a sine
    /// built from short ramps (DC-port test of a converter station).
    bool dqSetReference(const std::string& quantity, double value) override {
        if (quantity != "V" || V.empty() || V[0] == 0.0) return false;
        const double k = value / V[0];
        for (auto& v : V) v *= k;
        return true;
    }
    bool dqReference(const std::string& quantity, double& value) const override {
        if (quantity != "V" || V.empty()) return false;
        value = V[0];
        return true;
    }

private:
};

#endif // HARMONY_ELEMENTS_SOURCE_DC_SOURCE_H
