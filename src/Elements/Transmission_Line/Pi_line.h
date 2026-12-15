#ifndef PI_LINE_H
#define PI_LINE_H

/**
 * @file Pi_line.h
 * @brief Nominal pi model of a line: series R + sL, half of the shunt G + sC at each end.
 */

#include "Transmissionline.h"

/**
 * @class PiLine
 * @brief One nominal pi section of a TransmissionLine (same data: R', L', G', C' per unit length and the length).
 * @ingroup transmission
 *
 * With Z = (R' + sL') l and Y = (G' + sC') l:
 *
 *   port 1 --[Z]-- port 2,   Y/2 from each port to ground.
 *
 *   Y11 = Y22 = 1/Z + Y/2,   Y12 = Y21 = -1/Z.
 *
 * The admittance is rational, so every study uses the same model: the OPF reads r, x and b = omega C' l Zbase
 * from the element (Element::fillOpfBranchFromY), the frequency scans and the Nyquist count use Y(s), and the
 * network state-space model (DQsym) has the series inductor currents and the end capacitor voltages. A node has
 * one capacitor state: the end capacitance of every pi line at a bus is carried by one capacitor there (a
 * capacitor element to ground at that bus, else one of the pi lines; StateSpaceModel, mergeBusCapacitors).
 */
class PiLine : public TransmissionLine {
public:
	/// @param values R' (ohm/m), L' (H/m), G' (S/m), C' (F/m), length (m); a lumped branch from per-unit data
	/// has length 1 and the totals R, X/omega_0, 0, b/(omega_0 Zbase).
	PiLine(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values);
	~PiLine() {}

	bool hasDistributedModel() const override { return false; }
	/// Series branch only: inductor currents (none for L' = 0), the end conductances G/2 in D. The end
	/// capacitors are node states, stamped in writeMNAmatrix.
	bool portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
		Eigen::MatrixXd& C, Eigen::MatrixXd& D) const override;
	int getNumberOfPlantStates() const override;
	void writeMNAmatrix(SymEngine::DenseMatrix& m, std::unordered_map<Bus*, int>& idx, int loc,
		std::map<Element*, std::vector<RCP<const Basic>>>& syms) override;

	/// Shunt capacitance at each end, C' l / 2 (F per phase).
	double endCapacitance() const { return 0.5 * C_tl * length; }
	/// Capacitance stamped at terminal 1 or 2 in the state-space model: < 0 = its own end capacitance,
	/// otherwise the value given (0 = carried by another element at that bus, or the sum of several).
	void setEndStampCapacitance(int terminal, double c) { stampC_[terminal == 2 ? 1 : 0] = c; }
	double endStampCapacitance(int terminal) const {
		const double c = stampC_[terminal == 2 ? 1 : 0];
		return c >= 0.0 ? c : endCapacitance();
	}

private:
	Bus* busAt(int terminal) const;
	bool stampsEnd(int terminal) const;
	double stampC_[2] = { -1.0, -1.0 };
};

#endif
