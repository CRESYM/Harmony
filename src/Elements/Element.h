/**
 * @file Element.h
 * @brief Abstract base class for all electrical network components.
 */

#ifndef HARMONY_ELEMENTS_ELEMENT_H
#define HARMONY_ELEMENTS_ELEMENT_H

#include "core/Constants.h"
#include "core/Location.h"
#include "Solver/Helper_Functions/Helper_Functions.h"

class Bus; // Forward declaration of Bus class

/**
 * @defgroup elements Network elements
 * @brief Component models (R, L, C, sources, converters, etc.) and their stamping interfaces.
 * @{
 */

/**
 * @brief Base class for multi-phase network elements with Y-parameters and MNA stamping hooks.
 *
 * Derived classes implement frequency-domain admittance, symbolic MNA assembly, power-flow
 * contributions, and optional state-space behavior. Bus connections are stored as non-owning
 * terminal-to-bus mappings.
 *
 * @ingroup elements
 */
class Element {
public:
    /**
     * @brief Construct an element with symbol, location, and pin counts.
     *
     * Initializes the internal Y-parameter matrix to zeros with dimensions
     * (inputPins + outputPins) x (inputPins + outputPins), one row and column per port
     * (2 * pins for the two-terminal elements; converters resize it).
     *
     * @param symbol Component type symbol (e.g. "R", "L", "C").
     * @param location Grid or partition label (e.g. "AC1", "DC2", "PEC1").
     * @param inputPins Number of input pins/phases.
     * @param outputPins Number of output pins/phases.
     */
    Element(const std::string& symbol, const std::string& location, int inputPins, int outputPins)
        : element_symbol(symbol), element_location(location), input_pins(inputPins), output_pins(outputPins) {
        Y_matrix = createZeroMatrix(inputPins + outputPins, inputPins + outputPins);
    }

    /**
     * @brief Virtual destructor for derived-class cleanup.
     */
    virtual ~Element();

    /**
     * @brief Get the number of input pins/phases.
     * @return Input pin count.
     */
    int getInputPins() const { return input_pins; }

    /**
     * @brief Get the number of output pins/phases.
     * @return Output pin count.
     */
    int getOutputPins() const { return output_pins; }

    /**
     * @brief Enable or disable coordinate transformation for this element.
     * @param flag True to apply transformation (e.g. three-phase to dq).
     */
	void setTransformation(bool flag) { transformation = flag; }

    /**
     * @brief Query whether coordinate transformation is enabled for this element.
     * @return Current transformation flag.
     */
    bool getTransformation() const { return transformation; }
    /// Transformation flag as the Y-parameters see it: false inside compute_y_parameters_abc (per thread).
    bool transformationActive() const;

    /**
     * @brief Network angular frequency omega_0 [rad/s] of the dq (Park) transformation, Y(w -/+ omega_0).
     *
     * Default 2 pi 50. The JSON builder sets it on every element from the network frequency (simulation.omega,
     * else the rated frequency the plants agree on, else 50 Hz), so a 60 Hz network is transformed at 60 Hz.
     */
    virtual void setNominalAngularFrequency(double omega0) { if (omega0 > 0.0) nominal_omega_ = omega0; }
    double nominalAngularFrequency() const { return nominal_omega_; }

    /**
     * @brief Get the element type symbol.
     * @return Symbol string (e.g. "R", "L", "C").
     */
    std::string getElementSymbol() const { return element_symbol; }

    /**
     * @brief Collect all buses connected to this element.
     * @return Vector of non-owning bus pointers from the connections map.
     */
    std::vector<Bus*> getBuses();

    /**
     * @brief Find the terminal index associated with a given bus.
     * @param bus Bus pointer to look up.
     * @return Terminal index if connected; -1 if not found.
     */
    int getBusIndex(Bus* bus) {
        auto it = connections.find(bus);
        if (it != connections.end()) {
            return it->second; // Return the index of the bus in the connections map
        }
        return -1; // Return -1 if the bus is not found
	}

    /**
     * @brief Get the bus connected at the opposite terminal from a given bus.
     * @param bus One connected bus.
     * @return The other connected bus, or nullptr if not applicable.
     */
    Bus* getOtherBus(Bus*);

    /**
     * @brief Const access to the bus-to-terminal connection map.
     * @return Map from bus pointer to terminal index.
     */
    const std::map<Bus*, int>& getConnections() const { return connections; }

    /**
     * @brief Copy of the bus-to-terminal connection map.
     * @return Map from bus pointer to terminal index.
     */
    std::map<Bus*, int> getConnections() { return connections; }

    /**
     * @brief Get the element's grid or partition location label.
     * @return Location string.
     */
	std::string getElementLocation() const { return element_location; }
    

    /**
     * @brief Attach a bus to a specific element terminal.
     * @param bus Non-owning bus pointer.
     * @param terminal Terminal index (0-based).
     */
    void attachBus(Bus*, int);

    /**
     * @brief Print basic element metadata (symbol, input/output pin counts).
     */
    void printElementInfo() const {
        std::cout << "Element Symbol: " << element_symbol
            << ", Input Pins: " << input_pins
            << ", Output Pins: " << output_pins << std::endl;
    }

    /**
     * @brief Print extended element-specific values (override in derived classes).
     */
    virtual void printElementValues();

    /**
     * @brief Write Y-parameter matrix samples over a frequency sweep to a file.
     * @param start_frequency Lower bound of frequency range (Hz).
     * @param end_frequency Upper bound of frequency range (Hz).
     * @param number_of_points Number of frequency samples.
     */
    void writeFile(double start_frequency, double end_frequency, int number_of_points);

    /**
     * @brief Write Y-parameter samples at the given frequencies (Hz).
     */
    void writeFile(const std::vector<double>& frequencies);

    /**
     * @brief Plot Y-parameter matrix entries versus frequency.
     * @param start_frequency Lower bound of frequency range (Hz).
     * @param end_frequency Upper bound of frequency range (Hz).
     * @param number_of_points Number of frequency samples.
     */
    void plotYParameters(double start_frequency, double end_frequency, int number_of_points);

    /**
     * @brief Plot eigenvalues of the element model (override in state-space elements).
     */
    virtual void plotEigenvalues() { 
		std::cout << "Eigenvalue plotting is not available for the linear element." << std::endl;
    };

    /**
     * @brief Plot participation factors (override in state-space elements).
     */
    virtual void plotParticipationFactors() {
        std::cout << "Participation factors plotting is not available for the linear element." << std::endl;
    };

    /**
     * @brief Compute complex Y-parameters at a single frequency.
     *
     * Default implementation returns an empty matrix; derived classes provide the
     * frequency-dependent admittance.
     *
     * @param frequency Evaluation frequency in Hz.
     * @return Complex Y-parameter matrix as nested vectors.
     */
    virtual std::vector<std::vector<std::complex<double>>> compute_y_parameters(double frequency);

    /**
     * @brief Abc-frame Y-parameters at @p frequency, even if transformation is enabled.
     *
     * Used when Park A0 is applied to an assembled AC-block equivalent rather than
     * per component. Thread-safe: the flag is overridden per thread (transformationActive), not switched.
     */
    std::vector<std::vector<std::complex<double>>> compute_y_parameters_abc(double frequency);

    /**
     * @brief Get the symbolic or stored Y-parameter matrix.
     * @return SymEngine dense matrix representing Y-parameters.
     */
    virtual DenseMatrix get_y_parameters() { return Y_matrix; }; 

    /**
     * @brief Apply a coordinate or coupling transformation to Y-parameter blocks.
     * @param Y1 First Y-parameter block.
     * @param Y2 Second Y-parameter block.
     * @return Transformed Y-parameter matrix.
     */
    virtual std::vector<std::vector<std::complex<double>>> apply_transformation(std::vector<std::vector<std::complex<double>>>& Y1, std::vector<std::vector<std::complex<double>>>& Y2);

    /**
     * @brief Stamp this element into the symbolic MNA matrix (override in derived classes).
     * @param mna Global MNA matrix being assembled.
     * @param busIndexMap Maps buses to global node indices.
     * @param offset Current matrix offset for stamping.
     * @param elementSymbols Per-element symbolic substitution table.
     */
    virtual void writeMNAmatrix(SymEngine::DenseMatrix&, std::unordered_map<Bus*, int>&, int, std::map<Element*, std::vector<RCP<const Basic>>>&) {};

    /**
     * @brief Optional linear port model in the abc frame, used by the network state-space model.
     *
     * With v = node voltages at [terminal-1 pins; terminal-2 pins] and i = currents flowing
     * from those nodes into the element:  dx/dt = A x + B v,  i = C x + D v.
     * Its transfer function C (sI - A)^-1 B + D equals the element's abc Y-matrix.
     * @return false when the element has no such model (default).
     */
    virtual bool portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B,
        Eigen::MatrixXd& C, Eigen::MatrixXd& D) const {
        (void)A; (void)B; (void)C; (void)D;
        return false;
    }
    /// True when the element is stamped through portStateSpace().
    virtual bool usesPortStateSpace() const { return false; }
    /// Set-point events of the time-domain run ("setpoint_events"). @p quantity is "P", "Q",
    /// "Vdc" (MMC) or "V" (generator terminal voltage, V peak phase); values in W, var, V of the whole
    /// element. Return false when the element has no such reference.
    virtual bool dqSetReference(const std::string& quantity, double value) { (void)quantity; (void)value; return false; }
    virtual bool dqReference(const std::string& quantity, double& value) const { (void)quantity; (void)value; return false; }
    /// Timed breaker of DQsym ("switch_events"): open (true) or close (false) the element.
    /// Returns false when the element cannot be switched (only numeric impedances can).
    virtual bool setSwitchedOpen(bool open) { (void)open; return false; }
    /// True for lines whose frequency-domain model is distributed (transcendental in s).
    virtual bool hasDistributedModel() const { return false; }
    /// False for an element that the time-domain network model (DQsym, state_space) cannot represent; such a
    /// run stops with a message instead of leaving the element out.
    virtual bool hasTimeDomainModel() const { return true; }

    /// While set, line elements return the admittance of their lumped port model
    /// (portStateSpace(): ladder / wideband) instead of the distributed-parameter one. Used by the exact
    /// Nyquist count, which needs a rational response (the transcendental line model has infinitely
    /// many resonances, so the determinant has no power-law asymptote).
    static void setRationalLineAdmittance(bool on) { rational_line_admittance_ = on; }
    static bool rationalLineAdmittance() { return rational_line_admittance_; }
    /// Y(j omega) = C (j omega I - A)^-1 B + D of portStateSpace(); false when there is no port model.
    bool rationalPortAdmittance(double omega_rad, std::vector<std::vector<std::complex<double>>>& Y) const;
    /// Number of states of portStateSpace() (0 if none).
    int portStateCount() const;

    // ---- DQsym nonlinear current-injection interface (RES plants) ----
    /// True for elements simulated in DQsym as a nonlinear dq model that injects a current
    /// (positive-sequence fundamental phasor) at terminal 1 through 3 virtual inputs.
    virtual bool hasDqInjection() const { return false; }
    /// Reset the internal state to the operating point before a DQsym run (time step @p dt).
    virtual void dqInjectionStart(double dt) { (void)dt; }
    /// Time step of the coming DQsym run, given before the network is stamped (G_N may depend on it).
    virtual void dqInjectionTimeStep(double dt) { (void)dt; }
    /// DC port of an injector (2LC): draw the DC current from the DC network at terminal 2 and read
    /// the DC voltage there (set before the network is stamped). Off: the DC voltage is held.
    virtual void dqInjectionCoupleDc(bool on) { (void)on; }
    virtual bool dqInjectionDcCoupled() const { return false; }
    virtual void dqInjectionSetDcVoltage(double vdc) { (void)vdc; }
    virtual double dqInjectionDcCurrent() const { return 0.0; }
    /// Advance one DQsym step with the measured terminal voltage phasor @p v_pos.
    virtual void dqInjectionStep(double dt, std::complex<double> v_pos) { (void)dt; (void)v_pos; }
    /// Implicit plant-network coupling (coupling_order 2): the Norton source the plant would
    /// hand to the network after one step at terminal voltage v_pos, without changing its state.
    virtual std::complex<double> dqInjectionTrial(double dt, std::complex<double> v_pos) { (void)dt; (void)v_pos; return {}; }
    virtual bool dqInjectionHasTrial() const { return false; }
    /// Terminal voltage phasor at the operating point (used to check the network initial state).
    virtual std::complex<double> dqInjectionVoltage() const { return { 0.0, 0.0 }; }
    /// Norton conductance stamped at the terminal (the injected virtual current includes G_N v).
    virtual double dqInjectionConductance() const { return 0.0; }
    /// Rated angular frequency of the plant model (rad/s); 0 if not applicable.
    virtual double dqInjectionOmega() const { return 0.0; }
    /// Extra admittance (siemens, complex) included in the injected current as Y_x V
    /// besides G_N V (e.g. j w C_f for a terminal capacitor stamped as a network state).
    virtual std::complex<double> dqInjectionExtraAdmittance() const { return { 0.0, 0.0 }; }
    /// Terminal current delivered by the plant at the last step (its own port definition).
    virtual std::complex<double> dqTerminalCurrent() const { return { 0.0, 0.0 }; }
    /// Terminal current the network carries at the bus voltage V of this step (Norton source of
    /// the last plant step and its conductance at V). Default: dqTerminalCurrent().
    virtual std::complex<double> dqTerminalCurrentAt(std::complex<double> V) const { (void)V; return dqTerminalCurrent(); }
    /// Names of the plant states x0, x1, ... of a DQsym plant (state events "x<k>",
    /// <id>_states.csv); empty if the element has none. Unnamed states are "x<k>".
    virtual std::vector<std::string> dqStateNames() const { return {}; }
    /// Active/reactive power set-points used by the DQsym power flow (false if none).
    virtual bool dqInjectionSetpoint(double& P, double& Q) const { (void)P; (void)Q; return false; }
    /// Move the operating point to terminal voltage phasor @p V (from the power flow) and re-solve the equilibrium.
    virtual void dqInjectionSetOperatingPoint(std::complex<double> V) { (void)V; }
    /// Voltage-controlled injector (synchronous machine) for the DQsym power flow:
    /// returns true and the terminal voltage magnitude set-point (V peak, phase). Such injectors
    /// are PV buses; without any voltage source in the network the first one is the slack.
    virtual bool dqInjectionVoltageControl(double& Vm) const { (void)Vm; return false; }
    /// Move the operating point to terminal voltage V with terminal power S (W, var),
    /// used for PV / slack injectors whose P or Q come out of the power flow.
    virtual void dqInjectionSetOperatingPointPQ(std::complex<double> V, std::complex<double> S) { (void)S; dqInjectionSetOperatingPoint(V); }
    /// Plant state / input of the DQsym injection at the current step (for snapshot linearization).
    virtual Eigen::VectorXd dqSnapshotState() const { return Eigen::VectorXd(); }
    virtual Eigen::VectorXd dqSnapshotInput() const { return Eigen::VectorXd(); }
    /// Linearize the plant at a stored DQsym state/input (A, B, C, D at that point). False if unsupported.
    virtual bool dqLinearizeAt(const Eigen::VectorXd& x, const Eigen::VectorXd& u) { (void)x; (void)u; return false; }

    /**
     * @brief Number of internal state variables for dynamic elements.
     * @return State count; zero for static linear elements.
     */
    virtual int getNumberOfInternalStates() const { return 0; }

    /**
     * @brief Number of plant states exposed for simulation (may differ from internal states).
     * @return Plant state count; defaults to getNumberOfInternalStates().
     */
    virtual int getNumberOfPlantStates() const {
        return getNumberOfInternalStates();   // default: full state count
    }

    /**
     * @brief Simulate a step response given input states (override in dynamic elements).
     * @param states Input state trajectories per channel.
     * @param nKeep Number of harmonic columns to retain in the output.
     * @param out Filled with this step's input matrices. Callers may reuse @p out
     *        across steps to avoid reallocating.
     */
    virtual void simulateInputStep(
        const std::vector<Eigen::MatrixXcd>& states, int nKeep,
        std::vector<Eigen::MatrixXcd>& out) const {
        (void)states;
        (void)nKeep;
        out.clear();
    }

    /**
     * @brief Return symbolic names for virtual inputs used in stamping.
     * @return List of SymEngine symbol RCPs; empty if none.
     */
    virtual std::vector<RCP<const Basic>> getVirtualInputSymbols() const { return {}; }

    /**
     * @brief Return parameter substitutions for symbolic evaluation.
     * @return Map from symbols to replacement expressions.
     */
    virtual map_basic_basic getParameterSubstitutions() const {return {}; }

    /**
     * @brief Apply a solved OPF operating point. The base implementation does nothing.
     *
     * @param Vm AC voltage magnitude, peak phase [V].
     * @param theta AC voltage angle [rad].
     * @param Pac AC active power [W]. Positive leaves the element toward the AC grid.
     * @param Qac AC reactive power [VAr].
     * @param Vdc DC voltage [V].
     * @param Pdc DC power [W].
     */
    virtual void update_operating_point(double Vm, double theta, double Pac, double Qac,
        double Vdc, double Pdc) {
        (void)Vm; (void)theta; (void)Pac; (void)Qac; (void)Vdc; (void)Pdc;
    }

    /**
     * @brief Compute branch power-flow quantities (override in derived classes).
     * @param branchData Output map of branch OPF results.
     * @param globalParams Shared global OPF parameters.
     */
    virtual void computePowerFlow(std::map<std::string, double>& branchData,
		std::map<std::string, double>& globalParams) const {
	}

    /**
     * @brief Get stored OPF-related metadata for this element.
     * @return Map of OPF parameter names to values.
     */
    std::map<std::string, double> getOPFInfo() const {
        return element_OPF_info;
    }

    /**
     * @brief Store OPF-related metadata for this element.
     * @param info Map of OPF parameter names to values.
     */
    /// Line charging is not OPF data: a branch with charging is a PiLine, whose b the OPF takes from the element.
    /// Neither are the ratio and the phase shift of a transformer: the OPF takes both from the windings.
    /// There is no in-service flag either: an element is in the network or it is not.
    void setOPFInfo(std::map<std::string, double>& info) {
        if (info.count("b"))
            throw std::invalid_argument("[" + element_symbol + "] opf_info 'b' (line charging) is not read: model the "
                "branch as a pi_line (PiLine), whose shunt capacitance the OPF and the dynamic studies both use.");
        if (info.count("status"))
            throw std::invalid_argument("[" + element_symbol + "] opf_info 'status' is not read: an element that is "
                "out of service is left out of the network (JSON: \"enabled\": false), in every study.");
        for (const char* key : { "type_dc", "type_ac", "droop", "Pdcset", "Vdcset", "Vtar" })
            if (info.count(key))
                throw std::invalid_argument("[" + element_symbol + "] opf_info '" + std::string(key) + "' is not read: "
                    "the OPF treats a converter as its control loops do (active_power, dc_voltage, droop; "
                    "reactive_power, ac_voltage) with their references.");
        for (const char* key : { "Pg", "Qg", "mBase" })
            if (info.count(key))
                throw std::invalid_argument("[" + element_symbol + "] opf_info '" + std::string(key) + "' is not read: "
                    "the rating and the operating point of a machine are data of the element (JSON: machine.S_MVA, "
                    "operating_point P_MW and Q_MVAr; C++: setRatedPower, setDispatch).");
        for (const char* key : { "ratio", "angle" })
            if (info.count(key))
                throw std::invalid_argument("[" + element_symbol + "] opf_info '" + std::string(key) + "' is not read: "
                    "the ratio and the phase shift of a branch are those of a transformer element (its windings), "
                    "which the OPF and the dynamic studies both use.");
        element_OPF_info = info;
    }

protected:
	/**
	 * @brief Fill Matpower-style r, x, b (per unit) from a numeric two-port Y at the OPF frequency.
	 *
	 * AC branches use the positive-sequence two-port: the blocks Y_ij (end i, end j) of the
	 * phase-domain matrix are projected on u = [1, a^2, a, 1, a^2, a, ...] over the phase
	 * conductors (opfPhaseConductors), y1_ij = u^H Y_ij u / 3. For one three-phase circuit
	 * this is y_s - y_m; parallel circuits (6, 9 ... conductors) add up. Other conductors
	 * (sheaths, armour kept as terminals) are taken as grounded. A single conductor
	 * (one-line equivalent) is used as it is.
	 */
	void fillOpfBranchFromY(std::map<std::string, double>& branchData,
		std::map<std::string, double>& globalParams,
		const std::vector<std::vector<std::complex<double>>>& Y) const;

	/// Indices (0..p-1) of the phase conductors in one end of a p-conductor two-port.
	virtual std::vector<int> opfPhaseConductors(int p) const;

	bool transformation = false; // Flag to indicate if a transformation is applied (e.g. three-phase to dq-frame)
	double nominal_omega_ = 100.0 * 3.14159265358979323846;   ///< omega_0 of the dq transformation [rad/s]

	bool isAcLocation() const;
	bool isDcLocation() const;
	bool isMmcLocation() const;
	static double finiteOmega(double omega);
	/// Bipolar loop 2x2: Y_eq = T^T Y T with T = [1/2, -1/2]^T at each end.
	std::vector<std::vector<std::complex<double>>> reduceDcY(
		const std::vector<std::vector<std::complex<double>>>& Y) const;

    std::string element_symbol; // Element symbol (e.g., R, L, C)
	std::string element_location; // Element location (it can be AC1,2,... or DC1,2,... or PEC1,2,...)
    int input_pins; // Number of input pins/phases
    int output_pins;  // Number of output pins/phases
    std::map<Bus* , int> connections; // Map of bus connections to the element's terminal
    std::map<std::string, double> element_OPF_info = {};

    DenseMatrix Y_matrix; // Y-parameter matrix representing the admittance of the element

    /**
     * @brief Numeric Y_matrix at angular frequency @p omega_rad (rad/s).
     *
     * Each symbolic entry is compiled once into a SymEngine lambda (rebuilt
     * automatically when Y_matrix changes), so frequency sweeps do not call
     * subs()/eval on the expression tree at every point. Entries that cannot
     * be compiled fall back to subs() + eval_complex_double().
     */
    std::vector<std::vector<std::complex<double>>> evaluateYMatrix(double omega_rad);

    /**
     * @brief Stamp portStateSpace() into the symbolic MNA matrix.
     *
     * Rows location..location+n-1 hold the state derivatives (dx/dt - B v = A x);
     * the node rows get the conductances D and the state currents C x on the right-hand side,
     * with the same conventions as Inductor/Capacitor/Resistor.
     */
    void stampPortStateSpace(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices,
        int location, std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map);

private:
    struct RationalYCache;
    mutable std::shared_ptr<RationalYCache> rational_y_cache_;
    static bool rational_line_admittance_;
    struct YLambdaCache;
    std::shared_ptr<YLambdaCache> y_lambda_cache_;
};

/** @} */ // end of elements group

#endif // HARMONY_ELEMENTS_ELEMENT_H
