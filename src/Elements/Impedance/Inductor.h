#ifndef HARMONY_ELEMENTS_IMPEDANCE_INDUCTOR_H
#define HARMONY_ELEMENTS_IMPEDANCE_INDUCTOR_H

/**
 * @file Inductor.h
 * @brief Inductor element with frequency-domain admittance Y = 1/(sL).
 */

#include "Impedance_base.h"
#include "Passive_powerflow.h"

/**
 * @class Inductor
 * @brief Represents an inductor element for circuit/network equations.
 * @ingroup impedance
 *
 * Supports frequency-domain representation where admittance is Y(s) = 1 / (s * L)
 * for each modeled branch and stamps into the symbolic MNA matrix.
 */
class Inductor : public Impedance_base {
public:
    /**
     * @brief Construct an inductor with per-phase or uniform inductance values.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param inductance Inductance values in henries (one value or one per pin).
     */
    Inductor(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& inductance);

    // MNA matrix writer
    void writeMNAmatrix(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices, int location, std::map<Element*, std::vector<RCP<const Basic>>>&) override;

    /// OPF branch data (series branch or shunt), see Passive_powerflow.h.
    void computePowerFlow(std::map<std::string, double>& row,
        std::map<std::string, double>& g) const override
    {
        // A short at DC. Unequal phases: positive-sequence reactance omega / mean(1/L) (uncoupled phases).
        double invL = 0.0;
        for (double l : L) invL += 1.0 / l;
        const double Leq = static_cast<double>(L.size()) / invL;
        fillPassivePowerFlow(row, g, element_location, { 0.0, g["omega"] * Leq }, !(Leq > 0.0), 0.0, false, element_OPF_info);
    }

    void printElementValues() override;

    double getInitialCurrent() const;

private:
    std::vector<double> L;   // inductance (H)
    double initial_value = 0; // Initial current value for the inductor, not used for now
};

#endif // HARMONY_ELEMENTS_IMPEDANCE_INDUCTOR_H
