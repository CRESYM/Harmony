#ifndef HARMONY_ELEMENTS_TRANSMISSIONLINE_CABLE_H
#define HARMONY_ELEMENTS_TRANSMISSIONLINE_CABLE_H

/**
 * @file Cable.h
 * @brief Underground or aerial multi-conductor cable with layered geometry.
 */

#include "Elements/Element.h"
#include "Line_ladder.h"

class Element; // Forward declaration of Element class

/**
 * @class Cable
 * @brief Multi-layer cable model with conductor and insulator sections.
 * @ingroup transmission
 */
class Cable : public Element, public LadderLine {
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
	 * @class Conductor
	 * @brief Conducting layer with inner/outer radius and material properties.
	 */
	class Conductor {
	public:
		/**
		 * @brief Construct a cable conductor layer.
		 * @param ri Inner radius (m).
		 * @param ro Outer radius (m).
		 * @param resistivity Resistivity rho (Ω·m).
		 * @param permeability Relative permeability mu_r.
		 * @param area Nominal cross-sectional area (m²).
		 */
		Conductor(double ri = 0, double ro = 0, double resistivity = 0, double permeability = 1, double area = 0)
			: ri(ri), ro(ro), resistivity(resistivity), permeability(permeability), area(area) {}

		// Member variables
		double ri; //conductor inner radius
		double ro; //conductor outer radius
		double resistivity; //conductor resistivity ρ [Ωm]
		double permeability;  //relative permeability μᵣ
		double area; //nominal area
	};

	/**
	 * @class Insulator
	 * @brief Insulating layer with optional inner/outer semiconductor radii.
	 */
	class Insulator {
	public:
		/**
		 * @brief Construct a cable insulator layer.
		 * @param ri Inner radius (m).
		 * @param ro Outer radius (m).
		 * @param permittivity Relative permittivity epsilon_r.
		 * @param permeability Relative permeability mu_r.
		 * @param innerSemiConductorOuterRadius Inner semiconductor outer radius a (m).
		 * @param outerSemiConductorInnerRadius Outer semiconductor inner radius b (m).
		 */
		Insulator(double ri = 0, double ro = 0, double permittivity = 1, double permeability = 1, double innerSemiConductorOuterRadius = 0, double outerSemiConductorInnerRadius = 0)
			: ri(ri), ro(ro), permittivity(permittivity), permeability(permeability), a(innerSemiConductorOuterRadius), b(outerSemiConductorInnerRadius) {}

		// Member variables
		double ri;  //insulator inner radius
		double ro;  //insulator outer radius
		double permittivity; //relative permittivity epsilon_r
		double permeability; //relative permeability mu_r

		//If a semiconductor is present in an insulator, we have: r_i < semiconductor < a + a < insulator < b + b < semiconductor < r_o
		double a; //inner semiconductor outer radius -> Inner semiconductor r_i < r < a
		double b; //outer semiconductor inner radius -> Outer semiconductor b < r < r_o
	};

	// Constructor simple
	/**
	 * @brief Default cable with placeholder symbol, location, and pin counts.
	 */
	Cable() : Element("cable", "DC1", 1, 1), length(0), type("underground"), eliminate(true) {};
	
	/**
	 * @brief Construct a cable from geometry, earth, conductor, and insulator maps.
	 * @param symbol Element identifier.
	 * @param location Network area or location string.
	 * @param pins Number of pins (phases).
	 * @param type_constructor Cable type ("underground" or "aerial").
	 * @param length_constructor Line length (m).
	 * @param earth Earth parameters tuple (mu_r, epsilon_r, resistivity).
	 * @param conductors_constructor Map of conductor symbols to Conductor layers.
	 * @param insulators_constructor Map of insulator symbols to Insulator layers.
	 * @param positions_constructor (x, y) positions of each cable in the layout.
	 * @param eliminate_constructor If true, Kron-reduce grounded sheath/armor layers to the core.
	 */
	Cable(const std::string& symbol, const std::string& location, int pins, const std::string& type_constructor,
		double length_constructor, std::tuple<double, double, double> earth,
		std::map<std::string, Conductor*> conductors_constructor, std::map<std::string, Insulator*> insulators_constructor,
		std::vector<std::pair<double, double>> positions_constructor, bool eliminate_constructor = true);

	void setLength(double newLength) { length = newLength; }
	void addConductor(const std::string& key, Conductor* conductor) {
		conductors[key].reset(conductor);
	}
	void addInsulator(const std::string& key, Insulator* insulator) {
		insulators[key].reset(insulator);
	}
	void addPosition(double x, double y) { positions.emplace_back(x, y); }
	void setEarthParameters(double mu, double epsilon, double rho) { earth_parameters = std::make_tuple(mu, epsilon, rho); }
	void setConfiguration(const std::string& newConfig) { configuration = newConfig; }
	void setEliminate(bool value) { eliminate = value; } //to change the value of eliminate


	// Getter methods
	double getLength() const { return length; }
	const std::tuple<double, double, double>& getEarthParameters() const { return earth_parameters; }
	const std::vector<std::pair<double, double>>& getPositions() const { return positions; }
	const std::string& getConfiguration() const { return configuration; }
	const std::string& getType() const { return type; }
	bool getEliminate() const { return eliminate; }

	/// Cores only when the sheath/armour layers are kept as terminals (core of cable i = i * layers).
	std::vector<int> opfPhaseConductors(int p) const override {
		const int n = static_cast<int>(positions.size());
		if (eliminate || n <= 0 || p % n != 0 || p == n) return Element::opfPhaseConductors(p);
		std::vector<int> cores;
		for (int i = 0; i < n; ++i) cores.push_back(i * (p / n));
		return cores;
	}

	Conductor* getConductor(const std::string& key) {
		auto it = conductors.find(key);
		if (it != conductors.end()) {
			return it->second.get();
		}
		return nullptr;
	}

	Insulator* getInsulator(const std::string& key) {
		auto it = insulators.find(key);
		if (it != insulators.end()) {
			return it->second.get();
		}
		return nullptr;
	}

	void updateInsulator(const std::string& key, Insulator* insulator) {
		insulators[key].reset(insulator);
	}

	void updateLayers();

	void updateConductor(const std::string& key, Conductor* conductor) {
		conductors[key].reset(conductor);
	}

	void removeConductor(const std::string& key) {
		conductors.erase(key);
	}

	const std::map<std::string, std::unique_ptr<Conductor>>& getCableConductors() const {
		return conductors;
	}

	const std::map<std::string, std::unique_ptr<Insulator>>& getCableInsulators() const {
		return insulators;
	}

	// Functions for handling properties
	bool hasProperty(const std::string& key) { return (conductors.find(key) != conductors.end() || insulators.find(key) != insulators.end()); }
	bool isConductor(const std::string& key) { return (conductors.find(key) != conductors.end()); }
	bool isInsulator(const std::string& key) { return (insulators.find(key) != insulators.end()); }


	// Function to compute Y parameters
	virtual std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency) override;
	void computePowerFlow(std::map<std::string, double>& branchData,
		std::map<std::string, double>& globalParams) const override;

	virtual void printElementValues() override;

	// Destructor
	~Cable() override = default;

private:
	double length;
	std::map<std::string, std::unique_ptr<Conductor>> conductors;
	std::map<std::string, std::unique_ptr<Insulator>> insulators;
	std::vector<std::pair<double, double>> positions; // (x, y) of each cable [m]
	std::tuple<double, double, double> earth_parameters; // (μᵣ, ϵᵣ, ρ [Ω·m])

	std::string configuration = "coaxial";
	std::string type; // "underground" or "aerial"
	bool eliminate = true;

	DenseMatrix Z;
	DenseMatrix Y;
	Eigen::MatrixXd P; //DenseMatrix P;

	std::vector<std::vector<std::complex<double>>> compute_y_at_omega(double omega_rad);
};

#endif // HARMONY_ELEMENTS_TRANSMISSIONLINE_CABLE_H