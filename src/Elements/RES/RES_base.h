#ifndef HARMONY_ELEMENTS_RES_RES_BASE_H
#define HARMONY_ELEMENTS_RES_RES_BASE_H

/**
 * @file RES_base.h
 * @brief Base class for renewable energy source (RES) plant models.
 */

#include "Elements/Dynamic_device.h"

/**
 * @class RES_base
 * @brief Common base for wind and PV plant elements.
 * @ingroup res
 */
class RES_base : public DynamicDevice {
public:
	/**
	 * @brief Construct a three-phase RES element.
	 * @param symbol Element identifier.
	 * @param location Network area or location string.
	 */
	RES_base(const std::string& symbol, const std::string& location) : DynamicDevice(symbol, location, 3, 3) {}

	~RES_base() override = default;
	void computePowerFlow(std::map<std::string, double>& branchData,
		std::map<std::string, double>& globalParams) const override;

	// ---- DQsym current injection (see Element) ----
	// The plant's own nonlinear dq model is integrated with a linearly implicit theta-method
	// (Jacobian = A at the operating point, so stiff modes stay stable at the network step).
	// Network coupling: a Norton conductance G_N = -mean(diag D) is stamped at the terminal;
	// the plant injects i = port(x, v) + G_N v + (algebraic capacitor current, if any) with v
	// from the previous step. Frame: v_d + j v_q = V (pos.-seq. fundamental phasor, as the MMC),
	// with the q-axis sign of the plant models (kQSign).
	bool hasDqInjection() const override { return true; }
	/// Network-side states: the terminal capacitor voltages when resTerminalCapacitance() > 0.
	int getNumberOfPlantStates() const override { return stampCapacitance() > 0.0 ? 3 : 0; }
	std::vector<RCP<const Basic>> getVirtualInputSymbols() const override;
	void writeMNAmatrix(SymEngine::DenseMatrix& m, std::unordered_map<Bus*, int>& idx, int loc,
		std::map<Element*, std::vector<RCP<const Basic>>>& syms) override;
	void simulateInputStep(const std::vector<Eigen::MatrixXcd>& states, int nKeep,
		std::vector<Eigen::MatrixXcd>& out) const override;
	void dqInjectionStart(double dt) override;
	void dqInjectionStep(double dt, std::complex<double> v_pos) override;
	std::complex<double> dqInjectionVoltage() const override;
	double dqInjectionConductance() const override { return td_gn_; }
	double dqInjectionOmega() const override { return resOmega(); }
	std::complex<double> dqInjectionExtraAdmittance() const override {
		return { 0.0, kQSign * resOmega() * units_ * resTerminalCapacitance() / (voltageRatio() * voltageRatio()) };
	}
	std::complex<double> dqTerminalCurrent() const override { return td_port_; }
	std::complex<double> dqTerminalCurrentAt(std::complex<double> V) const override;
	/// Names of the plant states; the plant lists its named rows, the rest stay "x<k>".
	std::vector<std::string> dqStateNames() const override;
protected:
	virtual void resStateNames(std::vector<std::string>& names) const { (void)names; }
	virtual int resStateCount() const { return 0; }
public:
	bool dqInjectionSetpoint(double& P, double& Q) const override { resSetpoint(P, Q); P *= units_; Q *= units_; return true; }
	// set-point events: P and Q are park values (all units); other quantities are per unit of the element
	// Quantity "x<k>" sets state k of the packed dq state (the layout of <id>_states.csv), to
	// start a run from a measured state that is not the equilibrium (e.g. a slow mode still decaying in the reference).
	static int stateIndex(const std::string& q) {
		if (q.size() < 2 || q[0] != 'x' || q.find_first_not_of("0123456789", 1) != std::string::npos) return -1;
		return std::stoi(q.substr(1));
	}
	bool dqSetReference(const std::string& quantity, double value) override {
		if (const int k = stateIndex(quantity); k >= 0) {
			if (k >= td_x_.size()) return false;
			td_x_(k) = value;
			return true;
		}
		const bool power = quantity == "P" || quantity == "Q";
		if (quantity == "V") value /= voltageRatio();   // bus-side voltage -> unit terminal
		return resSetReference(quantity, power ? value / units_ : value);
	}
	bool dqReference(const std::string& quantity, double& value) const override {
		if (const int k = stateIndex(quantity); k >= 0) {
			// before the run starts the state vector is not built yet: accept the name, the value is read at the event
			if (td_x_.size() > 0 && k >= td_x_.size()) return false;
			value = k < td_x_.size() ? td_x_(k) : 0.0;
			return true;
		}
		if (!resReference(quantity, value)) return false;
		if (quantity == "P" || quantity == "Q") value *= units_;
		if (quantity == "V") value *= voltageRatio();
		return true;
	}

	/// N identical units in parallel at the same terminal (wind / PV park): the model is one unit
	/// at P/N, Q/N; Y(s), the injected current, the Norton conductance and the terminal capacitor
	/// are scaled by N (exact for identical units; eigenvalues are those of one unit).
	void setUnits(double n) {
		if (!(n > 0.0)) throw std::invalid_argument("[" + element_symbol + "] units must be > 0");
		units_ = n;
	}
	double units() const { return units_; }

	/// Ideal unit transformer between the unit terminal and the connection bus.
	/// @p v_ll is the nominal line-to-line RMS voltage of the bus (V); the ratio is
	/// n = v_ll * sqrt(2/3) / nominalPeakVoltage(). The unit model keeps its own voltage level:
	/// it sees v_bus / n and injects i_unit / n, so Y(s), the Norton conductance and the terminal
	/// capacitor are divided by n^2. Not set (0): the unit terminal is the bus (n = 1).
	void setGridVoltage(double v_ll) {
		if (!(v_ll >= 0.0)) throw std::invalid_argument("[" + element_symbol + "] grid_voltage must be >= 0");
		grid_voltage_ll_ = v_ll;
	}
	double gridVoltage() const { return grid_voltage_ll_; }
	/// Nominal terminal voltage of one unit (peak, phase), V; 0 = unknown.
	virtual double nominalPeakVoltage() const { return 0.0; }
	double voltageRatio() const {
		const double vn = nominalPeakVoltage();
		return (grid_voltage_ll_ > 0.0 && vn > 0.0) ? grid_voltage_ll_ * 0.816496580927726 / vn : 1.0;
	}
	void dqInjectionSetOperatingPoint(std::complex<double> V) override;
	void dqInjectionSetOperatingPointPQ(std::complex<double> V, std::complex<double> S) override;
	// Snapshot linearization of a DQsym run (state and input at a time step).
	Eigen::VectorXd dqSnapshotState() const override { return td_x_; }
	Eigen::VectorXd dqSnapshotInput() const override {
		Eigen::VectorXd u = resOperatingInput();
		if (u.size() >= 2) { u(0) = td_v_.real(); u(1) = kQSign * td_v_.imag(); }   // td_v_ is the unit-side voltage
		return u;
	}
	bool dqLinearizeAt(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override {
		if (x.size() == 0 || x.size() != resEquilibrium().size() || u.size() != resOperatingInput().size()) return false;
		resSetOperatingPoint(x, u);
		return true;
	}

protected:
	/// Plant right-hand side in its own dq frame; @p port = terminal current (injection).
	virtual Eigen::VectorXd resEvaluate(const Eigen::VectorXd& x, const Eigen::VectorXd& u, Eigen::Vector2d* port) = 0;
	/// Make sure equilibrium, operating input and A/B/C/D are available.
	/**
	 * Linearisation of a plant whose port is its terminal current (2 outputs, inputs v_d, v_q): A and B from the
	 * Jacobians of resEvaluate, C and D by central differences of the port current (step 1e-8 max(1, |x|)).
	 * @p who names the plant in messages.
	 */
	void linearizePlant(const std::string& who);
public:
	bool supportsPeriodicLinearisation() const override { return true; }
protected:
	// Linearisation about a periodic operating point (Dynamic_device_hss.cpp). The model input is the unit
	// terminal voltage in the plant's frame: the bus voltage over the unit transformer ratio, q axis mirrored.
	void hssAddRipple(Eigen::VectorXd& u, double vd, double vq) const override {
		u(0) += vd / voltageRatio();
		u(1) -= kQSign * vq / voltageRatio();
	}
	Eigen::VectorXd hssDerivative(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override { return resEvaluate(x, u, nullptr); }
	/// Bus-side current of all units, the q axis mirrored (as hssToPorts).
	Eigen::VectorXd hssOutput(const Eigen::VectorXd& x, const Eigen::VectorXd& u) override {
		Eigen::Vector2d port;
		resEvaluate(x, u, &port);
		const double k = units_ / voltageRatio();
		return Eigen::Vector2d(k * port(0), -kQSign * k * port(1));
	}
	double hssPortCapacitance() const override { return units_ * resTerminalCapacitance() / (voltageRatio() * voltageRatio()); }
	Linearisation hssLinearise(const Eigen::VectorXd& x, const Eigen::VectorXd& u, bool outputs) override;
	double hssOmega() const override { return resOmega(); }
	Eigen::MatrixXcd hssToPorts(Eigen::MatrixXcd H, int order, std::complex<double> s) const override;
	/**
	 * Terminal admittance of the linearisation in Harmony's dq frame (q axis mirrored), times the units: Y(s) =
	 * C (sI - A)^-1 B + D, less s C_stamped on the diagonal for a terminal capacitor the network stamps itself.
	 */
	std::vector<std::vector<std::complex<double>>> plantAdmittance(double frequency, const std::string& who,
		double stampedCapacitance = 0.0);
	/// Equilibrium and linearisation on first use.
	void resPrepare() {
		if (equilibrium_.size() == 0) solveEquilibrium();
		if (A_.size() == 0) computeABCD();
	}
	const Eigen::VectorXd& resEquilibrium() const { return equilibrium_; }
	const Eigen::VectorXd& resOperatingInput() const { return operating_input_; }
	const Eigen::MatrixXd& resA() const { return A_; }
	const Eigen::MatrixXd& resD() const { return D_; }
	const Eigen::MatrixXd& resB() const { return B_; }
	const Eigen::MatrixXd& resC() const { return C_; }
	/// Terminal capacitance modelled only algebraically (omega*C terms) in the plant; it is
	/// stamped as a real capacitor in the network instead (0 = none).
	virtual double resTerminalCapacitance() const { return 0.0; }
	double units_ = 1.0;
	/// Several plants (or a plant and a capacitor) at one bus share one capacitor state:
	/// >= 0 replaces the plant's own terminal capacitance in the network stamp (0 = carried elsewhere).
	double stampCf_ = -1.0;
public:
	double ownBusCapacitance() const { return units_ * resTerminalCapacitance() / (voltageRatio() * voltageRatio()); }
	double stampCapacitance() const { return stampCf_ >= 0.0 ? stampCf_ : ownBusCapacitance(); }
	void setStampCapacitance(double c) { stampCf_ = c; }
protected:
	double grid_voltage_ll_ = 0.0;   ///< nominal bus voltage (line-to-line RMS) for the unit transformer; 0 = none
	/// Y of one unit -> Y of the park at the connection bus (N units in parallel, unit transformer n).
	std::vector<std::vector<std::complex<double>>> scaleByUnits(std::vector<std::vector<std::complex<double>>> Y) const {
		const double k = units_ / (voltageRatio() * voltageRatio());
		if (k != 1.0) for (auto& r : Y) for (auto& v : r) v *= k;
		return Y;
	}
	/// Lower bound of the Norton conductance (S); e.g. the subtransient admittance of a machine.
	virtual double resMinNortonConductance() const { return 0.0; }
	virtual double resOmega() const = 0;
	/// Active / reactive power set-points (W, var) of the plant.
	virtual void resSetpoint(double& P, double& Q) const = 0;
	/// Change a reference of one unit during a time-domain run (set-point events).
	virtual bool resSetReference(const std::string& quantity, double value) { (void)quantity; (void)value; return false; }
	virtual bool resReference(const std::string& quantity, double& value) const { (void)quantity; (void)value; return false; }
	/// Re-solve the equilibrium and A/B/C/D after update_operating_point().
	/// New operating point: equilibrium and linearisation again.
	void resResolve() { solveEquilibrium(); computeABCD(); }
	/// Use (x, u) as operating point and recompute A/B/C/D (snapshot linearization).
	/// Snapshot linearisation at a given state and input (DQsym).
	void resSetOperatingPoint(const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
		equilibrium_ = x; operating_input_ = u; computeABCD();
	}

	/// Plant dq frame vs the DQsym phasor (v_d + j v_q = V). The plant equations use
	/// L di/dt = v - R i - j w L i (impedance +j w L), i.e. the same handedness as the phasor;
	/// Harmony's Y-matrix dq convention is the mirrored one (hence the sign flip in compute_y_parameters).
	static constexpr double kQSign = 1.0;
	Eigen::VectorXd td_x_;
	std::complex<double> td_i_{ 0.0, 0.0 };
public:
	/// Norton source after one plant step from the present state at terminal voltage v_pos; the state is not changed.
	std::complex<double> dqInjectionTrial(double dt, std::complex<double> v_pos) override;
	bool dqInjectionHasTrial() const override { return true; }
protected:
	std::complex<double> nortonSource(const Eigen::Vector2d& port, const Eigen::Vector2d& u) const;
	std::complex<double> td_v_{ 0.0, 0.0 };
	std::complex<double> td_port_{ 0.0, 0.0 };   ///< plant terminal current (its own definition)
	double td_gn_ = 0.0;
	double td_dt_ = -1.0;
	Eigen::PartialPivLU<Eigen::MatrixXd> td_lu_;
	void updateInjection(const Eigen::Vector2d& port, const Eigen::Vector2d& u);
};


#endif // HARMONY_ELEMENTS_RES_RES_BASE_H
