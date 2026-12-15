#ifndef HARMONY_ELEMENTS_TRANSMISSIONLINE_OVERHEAD_LINE_H
#define HARMONY_ELEMENTS_TRANSMISSIONLINE_OVERHEAD_LINE_H

/**
 * @file overhead_line.h
 * @brief Overhead transmission line with conductor bundle and ground-wire geometry.
 */

#include "Transmissionline.h"
#include "Elements/Element.h"

class Element; // Forward declaration of Element class

/**
 * @class Overhead_Line
 * @brief Overhead line model with bundle geometry and frequency-dependent Y parameters.
 * @ingroup transmission
 */
class Overhead_Line : public Element, public LadderLine {
private:
	/**
	 * @class Conductors
	 * @brief Phase conductor bundle geometry and electrical properties.
	 */
	class Conductors {
	public:
		int number_bundles = 1; //number of bundles (phases) nᵇ
		int number_conductors_bundle = 1; //number of subconductors per bundle nˢᵇ
		double ybc = 0; //height above the ground of the lowest bundle  [m]  yᵇᶜ
		double deltaYbc = 0; //vertical offset between the bundles   [m] Δyᵇᶜ
		double deltaXbc = 0; //horizontal offset between the lowest bundles  [m] Δxᵇᶜ
		double deltaTildeXbc = 0; //horizontal offset in group of bundles    [m] Δ̃xᵇᶜ
		// used for concentric and offset organization only
		double dsag = 0; //sag offset    [m] 
		double dsb = 0; // subconductor spacing (symmetric)  [m] 
		double rc = 0; //conductor radius  [m] 
		double Rdc = 0; // DC resistance of the entire conductor [Ω/km] 
		double gc = 1e-11; // shunt conductance  
		double mu_rc = 1; // relative conductor permeability μᵣᶜ
		std::tuple<std::vector<double>, std::vector<double>> positions = { {},{} }; //add absolute positions manually, 
		// then organization must be set to "absolute"
		std::string organization; // Symbol for organization

		// Constructors
		Conductors() {};
		/**
		 * @brief Construct a conductor bundle with organization and geometry parameters.
		 * @param organization Bundle arrangement symbol (flat, vertical, delta, etc.).
		 * @param numbers Bundle count and optional subconductors per bundle.
		 * @param values_distances Geometry: [Δxbc, ybc] or with Δybc / Δ̃xbc.
		 * @param rc Conductor radius (m).
		 * @param Rdc DC resistance of the entire conductor (Ω/km).
		 * @param dsag Sag offset (m).
		 * @param dsb Subconductor spacing (m).
		 * @param positions Absolute (x, y) bundle centers, one per bundle (organization "absolute" only).
		 */
		Conductors(std::string, std::vector<int>&, std::vector<double>&, double, double, double, double, std::tuple<std::vector<double>, std::vector<double>>); // Default constructor for organization

		// Functions for bundle positions
		void estimate_flat();
		void estimate_vertical();
		void estimate_delta();
		void estimate_concentric();
		void estimate_offset();

		std::tuple<std::vector<double>, std::vector<double>> bundle_position();
	};

	/**
	 * @class Groundwires
	 * @brief Overhead ground wire geometry and electrical properties.
	 */
	class Groundwires {
	public:
		int ng = 0; // number of groundwires (typically 0 or 2) 
		double deltaXg = 0; // horizontal offset between groundwires [m] Δxg
		double deltaYg = 0; // vertical offset between the lowest conductor and groundwires  [m] Δyg
		double rg = 0; // ground wire radius  [m] rg
		double dgsag = 0; // sag offset [m] dgsag
		double Rgdc = 0; // groundwire DC resistance [Ω/km]
		double mu_g = 1; // relative groundwire permeability μᵣ
		std::tuple<std::vector<double>, std::vector<double>> positions; // add absolute positions manually

		/**
		 * @brief Construct ground wire geometry from parameter tuples.
		 * @param ng Number of ground wires (typically 0 or 2).
		 * @param values Geometry: [Rgdc, rg, dgsag, Δyg] with optional Δxg (Rgdc in Ω/km).
		 * @param ybc Height of the lowest phase bundle (m), used to place the wires.
		 * @param mu_g Relative permeability of the ground wire.
		 * @param positions Optional absolute (x, y) positions per ground wire.
		 */
		Groundwires(int, std::vector<double>&, double, double, std::tuple<std::vector<double>, std::vector<double>>);
	};

	double length = 0;  // line length [m]
	std::unique_ptr<Conductors> conductors;
	std::unique_ptr<Groundwires> groundwires;

	// Earth parameters are defined as (mu_r, epsilon_r, resistivity)
	std::tuple<double, double, double> earthParameters = std::make_tuple(1, 1, 1); // (μᵣ_earth, ϵᵣ_earth, ρ_earth) in units ([], [], [Ωm])
	Eigen::MatrixXd P;
	DenseMatrix Y;
	DenseMatrix Z;

	bool eliminate = true;

	// Variables to store organization x and y values
	std::vector<double> organization_x_values;
	std::vector<double> organization_y_values;
public:
	/**
	 * @brief Construct an overhead line with earth, conductor, and ground-wire data.
	 * @param symbol Element identifier.
	 * @param location Network area or location string.
	 * @param length Line length (m).
	 * @param earth Earth parameters tuple (mu_r, epsilon_r, resistivity).
	 * @param conductor Tuple (organization, counts, geometry, rc, Rdc, dsag, dsb).
	 * @param groundwire Tuple (count, geometry [Rgdc, rg, dgsag, Δyg, Δxg], mu_g).
	 * @param conductor_positions Bundle centers (x, y) in m before the sag correction, one per bundle;
	 *        used only with organization "absolute" (required there).
	 */
	Overhead_Line(const std::string& symbol, const std::string& location, double length, std::tuple<double, double, double> earth,
		std::tuple<std::string, std::vector<int>, std::vector<double>, double, double, double, double> conductor,
		std::tuple<int, std::vector<double>, double> groundwire,
		std::tuple<std::vector<double>, std::vector<double>> conductor_positions = { {}, {} });

	~Overhead_Line() override = default;

	// Function to compute Y parameters
	virtual std::vector<std::vector<std::complex<double>>> compute_y_parameters(double omega_num) override;

	// ---- Network state-space model: lumped T-section ladder (see Line_ladder.h) ----
	bool portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
		Eigen::MatrixXd& C, Eigen::MatrixXd& D) const override;
	bool usesPortStateSpace() const override { return true; }
	bool hasDistributedModel() const override { return true; }
	int getNumberOfPlantStates() const override { return portStateCount(); }
	void writeMNAmatrix(SymEngine::DenseMatrix& m, std::unordered_map<Bus*, int>& idx, int loc,
		std::map<Element*, std::vector<RCP<const Basic>>>& syms) override { stampPortStateSpace(m, idx, loc, syms); }
	/// Shunt conductance per phase conductor [S/m] (default 1e-11; JSON "conductor": {"gc": ...}).
	/// Replaces the value on the diagonal of the per-unit-length shunt admittance Y'.
	void setShuntConductance(double gc);
	/// Ideal transposition (JSON "transposed": true): equal self and equal mutual terms of Z' and of the potential
	/// coefficients, the means of the untransposed line. Three phases only.
	void setTransposed();
	/// Per-unit-length R', L', G', C' at the fit frequency.
	void perUnitLength(Eigen::MatrixXd& Rp, Eigen::MatrixXd& Lp, Eigen::MatrixXd& Gp, Eigen::MatrixXd& Cp) const;

	void computePowerFlow(std::map<std::string, double>& branchData,
		std::map<std::string, double>& globalParams) const override;

private:
	std::vector<std::vector<std::complex<double>>> compute_y_at_omega(double omega_rad);
};

#endif // HARMONY_ELEMENTS_TRANSMISSIONLINE_OVERHEAD_LINE_H

