#ifndef HARMONY_ELEMENTS_IMPEDANCE_RESISTOR_H
#define HARMONY_ELEMENTS_IMPEDANCE_RESISTOR_H

/**
 * @file Resistor.h
 * @brief Resistor element for nodal admittance (MNA) stamping.
 */

#include "Impedance_base.h"
#include "Passive_powerflow.h"

/**
 * @class Resistor
 * @brief Models a single- or multi-phase resistive branch.
 * @ingroup impedance
 */
class Resistor : public Impedance_base {
public:
    /**
     * @brief Construct a resistor with per-phase or uniform resistance values.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param R Resistance values in ohms (one value or one per pin).
     */
    Resistor(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& R);

    ~Resistor();
    
    // Override writeMNAmatrix for resistor stamping(nodal admittance)
    void writeMNAmatrix(SymEngine::DenseMatrix&, std::unordered_map<Bus*, int>&, int, std::map<Element*, std::vector<RCP<const Basic>>>&) override;
   
        
    /// OPF branch data (series branch or shunt), see Passive_powerflow.h.
    void computePowerFlow(std::map<std::string, double>& row,
        std::map<std::string, double>& g) const override
    {
        // Unequal phases: AC positive-sequence value 1 / mean(1/R) (uncoupled phases). DC series branch mean(R)
        // (the loop factor of the OPF builder doubles it: R+ + R-); DC shunt to ground 1 / mean(1/R) (each pole
        // R_i to ground at +-V/2: the builder's V^2 / (2 r) is then sum (V/2)^2 / R_i), as Load on DC. Equal
        // phases: R_values[0] as before.
        double g_sum = 0.0, r_sum = 0.0;
        for (double r : R_values) { g_sum += 1.0 / r; r_sum += r; }
        const double n = static_cast<double>(R_values.size());
        const double r_dc = isShuntToGround() ? n / g_sum : r_sum / n;
        fillPassivePowerFlow(row, g, element_location, { n / g_sum, 0.0 }, false, r_dc, false, element_OPF_info);
    }

    // Override to print resistor-specific data
    void printElementValues() override;

private:
    /// True when only one terminal is on a bus other than ground (the OPF builder's shunt case).
    bool isShuntToGround() const;
    std::vector<double> R_values;
};

#endif // HARMONY_ELEMENTS_IMPEDANCE_RESISTOR_H
