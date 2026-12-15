#ifndef HARMONY_ELEMENTS_SWITCH_SWITCH_H
#define HARMONY_ELEMENTS_SWITCH_SWITCH_H

/**
 * @file Switch.h
 * @brief Multi-phase switch element for open/closed branch control.
 */

#include "Elements/Element.h"
#include "Elements/Impedance/Passive_powerflow.h"

/**
 * @class Switch
 * @brief Single- or multi-phase switch with per-phase open/closed state.
 * @ingroup elements
 */
class Switch : public Element {
public:

    /**
     * @brief Construct a switch with an initial per-phase state vector.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param state Per-phase state (true = closed, false = open).
     */
    Switch(const std::string& symbol, const std::string& location, int pins, const std::vector<bool>& state);

    // override generic stamper
    void writeMNAmatrix(SymEngine::DenseMatrix&, std::unordered_map<Bus*, int>&, int, std::map<Element*, std::vector<RCP<const Basic>>>&) override;

	// change the state of the switch
    void setOpen() {
        phaseState.assign(phaseState.size(), false); // Set all phases to open
        updateAdmittance();
	}
    void setClosed() {
        phaseState.assign(phaseState.size(), true); // Set all phases to closed
        updateAdmittance();
    }
    void setState(int phase, bool state) {
        if (phase >= 0 && phase < static_cast<int>(phaseState.size())) {
            phaseState[phase] = state; // Set specific phase state
        }
        updateAdmittance();
	}
    void setState(bool state) {
        phaseState.assign(phaseState.size(), state);
        updateAdmittance();
    }

    /// On-resistance of a closed phase in the admittance (frequency-domain) model, Ohm. The
    /// time-domain model stamps the switch as an ideal connection.
    static constexpr double kOnResistance = 1e-4;

    // getters
    bool getState(int phase = 0) const { return phaseState[phase]; }

    /// OPF branch data (series branch or shunt), see Passive_powerflow.h.
    void computePowerFlow(std::map<std::string, double>& row,
        std::map<std::string, double>& g) const override
    {
        // Closed: a short; open: no branch (phase a decides).
        const bool open = phaseState.empty() || !phaseState[0];
        fillPassivePowerFlow(row, g, element_location, { 0.0, 0.0 }, open, 0.0, open, element_OPF_info);
    }

    void printElementValues() override;

private:
    void updateAdmittance();   // Y of the closed phases: 1 / kOnResistance between the terminals

    std::vector<bool> phaseState;           // true = closed, false = open
};

#endif // HARMONY_ELEMENTS_SWITCH_SWITCH_H

