#ifndef HARMONY_ELEMENTS_IMPEDANCE_CAPACITOR_H
#define HARMONY_ELEMENTS_IMPEDANCE_CAPACITOR_H

/**
 * @file Capacitor.h
 * @brief Capacitor element with frequency-domain admittance Y = sC.
 */

#include "Impedance_base.h"
#include "Passive_powerflow.h"

class Bus;

/**
 * @class Capacitor
 * @brief Models a single- or multi-phase capacitive branch.
 * @ingroup impedance
 */
class Capacitor : public Impedance_base {
public:
    /**
     * @brief Construct a capacitor with per-phase or uniform capacitance values.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param capacitance Capacitance values in farads (one value or one per pin).
     */
    Capacitor(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& capacitance);


    ~Capacitor();
    
    void writeMNAmatrix(SymEngine::DenseMatrix&, std::unordered_map<Bus*, int>&, int, std::map<Element*, std::vector<RCP<const Basic>>>&) override;

    /// OPF branch data (series branch or shunt), see Passive_powerflow.h.
    void computePowerFlow(std::map<std::string, double>& row,
        std::map<std::string, double>& g) const override
    {
        // Open at DC. Unequal phases: positive-sequence value mean(C) (uncoupled phases).
        double Cm = 0.0;
        for (double c : C) Cm += c;
        const double Ct = Cm / static_cast<double>(C.size()) + stampExtra_;
        const bool none = Ct <= 0.0;
        fillPassivePowerFlow(row, g, element_location, { 0.0, none ? 0.0 : -1.0 / (g["omega"] * Ct) }, none, 0.0, true, element_OPF_info);
    }

    void printElementValues() override;

    /// Capacitance of other devices at the same bus (plant terminal capacitors) carried by
    /// this element in the time-domain stamp, so that one node has one capacitor state.
    void setParallelCapacitance(double extra) { stampExtra_ = extra; }
    double parallelCapacitance() const { return stampExtra_; }
    /// End capacitance of the pi lines at the same bus, carried in the time-domain stamp only (the OPF has
    /// it in the pi lines' own branch data).
    void setLineEndCapacitance(double c) { lineExtra_ = c; }

private:
    std::vector<double> C; // Capacitance value in Farads
    double stampExtra_ = 0.0;
    double lineExtra_ = 0.0;
	double initial_value = 0; // Initial voltage across the capacitor, not used for now
};

#endif // HARMONY_ELEMENTS_IMPEDANCE_CAPACITOR_H