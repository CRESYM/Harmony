#ifndef HARMONY_ELEMENTS_TRANSMISSIONLINE_TRANSMISSIONLINE_H
#define HARMONY_ELEMENTS_TRANSMISSIONLINE_TRANSMISSIONLINE_H

/**
 * @file Transmissionline.h
 * @brief Lumped-parameter transmission line model with distributed R, L, G, C.
 */

#include "Elements/Element.h"
#include "Line_ladder.h"

class Element; // Forward declaration of Element class

/**
 * @class TransmissionLine
 * @brief Lumped transmission line with per-unit-length R, L, G, C parameters.
 * @ingroup transmission
 */
class TransmissionLine : public Element, public LadderLine {
public:
	// ---- Network state-space model: lumped T-section ladder (see Line_ladder.h) ----
	bool portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
		Eigen::MatrixXd& C, Eigen::MatrixXd& D) const override;
	bool usesPortStateSpace() const override { return true; }
	bool hasDistributedModel() const override { return true; }
	int getNumberOfPlantStates() const override { return portStateCount(); }
	void writeMNAmatrix(SymEngine::DenseMatrix& m, std::unordered_map<Bus*, int>& idx, int loc,
		std::map<Element*, std::vector<RCP<const Basic>>>& syms) override { stampPortStateSpace(m, idx, loc, syms); }
	/// Per-unit-length R', L', G', C' at the fit frequency.
	void perUnitLength(Eigen::MatrixXd& Rp, Eigen::MatrixXd& Lp, Eigen::MatrixXd& Gp, Eigen::MatrixXd& Cp) const;

    /**
     * @brief Construct a transmission line from a parameter vector.
     * @param symbol Element identifier.
     * @param location Network area or location string.
     * @param pins Number of pins (phases).
     * @param values Per-unit-length R, L, G, C and line length values.
     */
	TransmissionLine(const std::string& symbol, const std::string& location, int pins, const std::vector<double>&);

    ~TransmissionLine() {}

	/// Y parameters at a frequency; omega is kept away from 0 (finiteOmega), where the closed form is 0/0 for G' = 0.
	std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;

	void computePowerFlow(std::map<std::string, double>& branchData,
		std::map<std::string, double>& globalParams) const override;

protected:
	/// For derived lumped models (PiLine): reads R', L', G', C' and length, leaves Y_matrix to the derived class.
	struct DataOnly {};
	TransmissionLine(const std::string& symbol, const std::string& location, int pins, const std::vector<double>& values, DataOnly);

	double R_tl = 0.01;       // Resistance per unit length (ohms/m)
	double L_tl = 2.5e-7;     // Inductance per unit length (H/m)
	double G_tl = 1e-9;       // Conductance per unit length (S/m)
	double C_tl = 1e-11;      // Capacitance per unit length (F/m)
	double length = 1000;     // Length of the transmission line (m)

	int m_pins = 0;

private:
	void readValues(const std::vector<double>& values);
};

#endif // HARMONY_ELEMENTS_TRANSMISSIONLINE_TRANSMISSIONLINE_H

