#ifndef HARMONY_ELEMENTS_SOURCE_SOURCE_BASE_H
#define HARMONY_ELEMENTS_SOURCE_SOURCE_BASE_H

/**
 * @file Source_base.h
 * @brief Base class for AC and DC voltage sources and generators.
 */

#include "Elements/Element.h"

/**
 * @class Source_base
 * @brief Common properties and power-flow methods for source elements.
 * @ingroup source
 */
class Source_base : public Element {
public:
	/**
	 * @brief Construct a source with equal input and output pin counts.
	 * @param symbol Element identifier.
	 * @param location Network area or location string.
	 * @param pins Number of pins (phases).
	 */
	Source_base(const std::string& symbol, const std::string& location, int pins) : Element(symbol, location, pins, pins) {}
	~Source_base() {}

    // Power flow computations for AC and DC networks
    void computePowerFlow(std::map<std::string, double>& branchData,
        std::map<std::string, double>& globalParams) const override;

	double getZsrc() const { return Zsrc.empty() ? 0 : Zsrc[0]; }
	double getVg() const { return V.empty() ? 0 : V[0]; }
	/// Source voltage across its two terminals (pole to pole for a two-pin DC source), V.
	double getVspan() const { return V.empty() ? 0 : (V.size() >= 2 ? V[0] - V[1] : V[0]); }

	/**
	 * @brief Finite series-admittance Y from @ref Zsrc (ideal Z=0 → 1e-12 Ω).
	 *
	 * Used by AC/DC voltage sources so impedance-based TF evaluation does not
	 * hit SymEngine `1/0` ("Not Implemented"). Generators keep their own Y.
	 */
	std::vector<std::vector<std::complex<double>>> yFromSeriesResistance() const;

	/**
	 * @brief Series resistance of pin @p p for the time-domain MNA stamp [Ohm].
	 *
	 * The same @ref Zsrc as the frequency-domain Y (@ref yFromSeriesResistance), but an ideal
	 * source (Z = 0, non-finite or below 1e-12 Ohm) returns 0 so its branch stays a pure voltage source.
	 */
	double seriesResistance(int p) const;
	/// True when every pin has zero series resistance (an ideal voltage source).
	bool isIdealSource() const;
protected:
	/// Adds -R on the diagonal of each branch-current row (location + p): v1 - v2 - R i = V.
	void stampSeriesResistance(SymEngine::DenseMatrix& matrix, int location) const;

	std::vector<double> Zsrc = {};               // Internal source impedance [Ohms]
    std::vector<double> V = {};                  // Voltage amplitude or DC voltage [kV]
    std::vector<double> theta = {};              // Phase shift, used only for AC sources [radians]

    // Properties used for power flow
    double P;      // Active power output [MW]
    double Q;      // Reactive power output [MVAr]
    double P_min;  // Min active power output [MW]
    double P_max;  // Max active power output [MW]
    double Q_min;  // Min reactive power output [MVA]
    double Q_max;  // Max reactive power output [MVA]
};

#endif // HARMONY_ELEMENTS_SOURCE_SOURCE_BASE_H
