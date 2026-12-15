/**
 * @file MMC.cpp
 * @brief Modular multilevel converter: construction, parameters, operating point, references, state labels.
 */
#include "MMC.h"
#include "Control/Controller/ProportionalIntegral_controller.h"

#include <algorithm>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


// -----------------------------------------------------------------------------
// State Vector Ordering
// -----------------------------------------------------------------------------
/**
 * @details
 * The state vector 'x' in MMC is ordered as follows (from end to start):
 * [iDelta_d, iDelta_q, iSigma_z, iSigma_d, iSigma_q, vCDelta_d, vCDelta_q, vCDelta_Zd, vCDelta_Zq, vCSigma_d, vCSigma_q, vCSigma_z]
 * where plant currents/voltages are expressed in the grid dq frame:
 *   - iDelta_d, iDelta_q   : AC differential currents (d/q axis)
 *   - iSigma_z             : Zero-sequence circulating current
 *   - iSigma_d, iSigma_q   : Circulating currents (d/q axis)
 *   - vCDelta_d, vCDelta_q : AC capacitor voltages (d/q axis)
 *   - vCDelta_Zd, vCDelta_Zq : Zero-sequence capacitor voltages (d/q axis)
 *   - vCSigma_d, vCSigma_q : Circulating capacitor voltages (d/q axis)
 *   - vCSigma_z            : Zero-sequence circulating capacitor voltage
 *
 * With a PLL, controllers operate in the converter dq frame (rotated by θ_pll);
 * plant derivatives remain in the grid frame. Additional states (if present) are
 * prepended for controllers, filters, PLL, and delay blocks.
 */
// -----------------------------------------------------------------------------

Eigen::Vector3d MMC::makeOperatingInput(
    double V_dc, double /*P_dc*/, bool /*dc_voltage_control*/,
    double V_m, double theta)
{
    const double Vgd = V_m * std::cos(theta);
    const double Vgq = -V_m * std::sin(theta);
    Eigen::Vector3d u;
    u << V_dc, Vgd, Vgq;
    return u;
}

/**
 * @brief MMC constructor with explicit parameters.
 * @param symbol Element symbol/name.
 * @param omega Nominal angular frequency (rad/s).
 * @param activePower Active power (W).
 * @param reactivePower Reactive power (VAR).
 * @param angle Initial phase angle (rad).
 * @param acVoltage AC voltage amplitude (V).
 * @param dcVoltage DC voltage (V).
 * @param armInductance Arm inductance (H).
 * @param armResistance Arm resistance (Ohm).
 * @param armCapacitance Arm capacitance (F).
 * @param numSubmodules Number of submodules.
 * @param reactorInductance Reactor inductance (H).
 * @param reactorResistance Reactor resistance (Ohm).
 * @param timeDelay Modulation time delay (s).
 */
MMC::MMC(const std::string& symbol, const std::string& location,
    double omega, double activePower, double reactivePower,
    double angle, double acVoltage, double Pdc, double dcVoltage,
    double armInductance, double armResistance, double armCapacitance,
    int numSubmodules, double reactorInductance, double reactorResistance,
    double timeDelay)
    : Converter(symbol, location) // AC side - input pins; DC side - output pins
{
    omega_0 = omega; P = activePower; Q = reactivePower; theta = angle; V_m = acVoltage; V_dc = dcVoltage; P_dc = Pdc;
    L_arm = armInductance; R_arm = armResistance; C_arm = armCapacitance;
    N = numSubmodules; L_reactor = reactorInductance; R_reactor = reactorResistance; t_delay = timeDelay;
    // Initialize active and reactive power limits for power flow calculations (ordered also for P < 0, a rectifier)
    P_min = std::min(0.5 * P, 1.5 * P);
    P_max = std::max(0.5 * P, 1.5 * P);
    Q_min = -std::abs(P);
    Q_max = std::abs(P);

    A_ = Eigen::MatrixXd::Zero(3, 3);
    B_ = Eigen::MatrixXd::Zero(3, 3);
    C_ = Eigen::MatrixXd::Identity(3, 3);
    D_ = Eigen::MatrixXd::Zero(3, 3);

     L_eq = L_reactor + L_arm / 2.0;
     R_eq = R_reactor + R_arm / 2.0;
     // AC modulation index of the operating point: E = m V_dc / 2 for the peak phase voltage V_m (no sqrt(3): V_m is
     // a phase, not a line-to-line value)
     m_1 = (V_m > 0 && V_dc > 0) ? (2.0 * V_m) / V_dc : 1.0;

    if (t_delay != 0) {
        number_of_states += 5 * pade_order; // Add states for delay system
        Adelay = Eigen::MatrixXd::Zero(5 * pade_order, 5 * pade_order);
        Bdelay = Eigen::MatrixXd::Zero(5 * pade_order, 5); // Assuming one input for delay system
        Cdelay = Eigen::MatrixXd::Zero(5, 5 * pade_order); // Assuming one output for delay system
        Ddelay = Eigen::MatrixXd::Zero(5, 5); // Assuming one output for delay system
        if (pade_order == 2) {
            padeDelaySystemMulti2(t_delay, Adelay, Bdelay, Cdelay, Ddelay, 5);
        }
        else if (pade_order == 3) {
            padeDelaySystemMulti3(t_delay, Adelay, Bdelay, Cdelay, Ddelay, 5);
        }
        else {
            throw std::invalid_argument("Unsupported Padé order for delay system. Only 2nd and 3rd orders are supported.");
        }
    }

	Y_matrix.resize(3, 3);
    setUncontrolledArmRefs();   // the AC arm voltage of an MMC without current control (no occ, no gfm)
}

/**
 * @brief MMC constructor with converter parameter vector.
 * @param symbol Element symbol/name.
 * @param converter_params Vector of converter parameters.
 */
MMC::MMC(const std::string& symbol, const std::string& location, const std::vector<double>& converter_params)
    : Converter(symbol, location) // AC side - input pins; DC side - output pins 
{
    omega_0 = converter_params[0]; P = converter_params[1]; Q = converter_params[2]; theta = converter_params[3]; 
    V_m = converter_params[4]; P_dc = converter_params[5]; V_dc = converter_params[6];
    L_arm = converter_params[7]; R_arm = converter_params[8]; C_arm = converter_params[9];
    N = static_cast<int>(converter_params[10]); L_reactor = converter_params[11]; 
    R_reactor = converter_params[12]; t_delay = converter_params[13];
    if (converter_params.size() > 14)
        pade_order = static_cast<int>(std::lround(converter_params[14]));

    // Initialize active and reactive power limits for power flow calculations (ordered also for P < 0, a rectifier)
    P_min = std::min(0.5 * P, 1.5 * P);
    P_max = std::max(0.5 * P, 1.5 * P);
    Q_min = -std::abs(P);
    Q_max = std::abs(P);

    // Initialize equilibrium state vector
    equilibrium_ = Eigen::VectorXd::Zero(6); // 6 dynamic states

    // Initialize system matrices to zero        
    A_ = Eigen::MatrixXd::Zero(3, 3);
    B_ = Eigen::MatrixXd::Zero(3, 3);
    C_ = Eigen::MatrixXd::Identity(3, 3);
    D_ = Eigen::MatrixXd::Zero(3, 3);

    L_eq = L_reactor + L_arm / 2.0;
    R_eq = R_reactor + R_arm / 2.0;
    // AC modulation index of the operating point: E = m V_dc / 2 for the peak phase voltage V_m (no sqrt(3): V_m is
    // a phase, not a line-to-line value)
    m_1 = (V_m > 0 && V_dc > 0) ? (2.0 * V_m) / V_dc : 1.0;

    if (t_delay != 0) {
        number_of_states += 5 * pade_order; // Add states for delay system
        Adelay = Eigen::MatrixXd::Zero(5 * pade_order, 5 * pade_order);
        Bdelay = Eigen::MatrixXd::Zero(5 * pade_order, 5); // Assuming one input for delay system
        Cdelay = Eigen::MatrixXd::Zero(5, 5 * pade_order); // Assuming one output for delay system
        Ddelay = Eigen::MatrixXd::Zero(5, 5); // Assuming one output for delay system
        if (pade_order == 2) {
            padeDelaySystemMulti2(t_delay, Adelay, Bdelay, Cdelay, Ddelay, 5);
        }
        else if (pade_order == 3) {
            padeDelaySystemMulti3(t_delay, Adelay, Bdelay, Cdelay, Ddelay, 5);
        }
        else {
            throw std::invalid_argument("Unsupported Padé order for delay system. Only 2nd and 3rd orders are supported.");
        }
    }

    Y_matrix.resize(3, 3);
    setUncontrolledArmRefs();   // the AC arm voltage of an MMC without current control (no occ, no gfm)
};

/**
 * @brief MMC constructor with converter and controller parameter vectors.
 * @param symbol Element symbol/name.
 * @param converter_params Vector of converter parameters.
 * @param controller_params Vector of controller parameters.
 */
MMC::MMC(const std::string& symbol, const std::string& location, const std::vector<double>& converter_params, const std::vector<double>& controller_params)
    : MMC(symbol, location, converter_params) // Call the constructor with converter_params
{
    // Initialize controllers and filters based on controller_params
    init_Controller(controller_params);
}

/**
 * @brief MMC constructor with converter, controller, and filter parameter vectors.
 * @param symbol Element symbol/name.
 * @param converter_params Vector of converter parameters.
 * @param controller_params Vector of controller parameters.
 * @param filter_params Vector of filter parameters.
 */
MMC::MMC(const std::string& symbol, const std::string& location, const std::vector<double>& converter_params,
    const std::vector<double>& controller_params, const std::vector<double>& filter_params)
    : MMC(symbol, location, converter_params) // Call the constructor with converter_params
{
    // Initialize controllers based on controller_params
    init_Controller(controller_params);
    // Initialize filters based on filter_params
    init_Filter(filter_params);
}

/**
 * @brief Initialize the controller(s) in MMC using provided parameters.
 * @param controller_params Vector of controller parameters.
 */
void MMC::init_Controller(const std::vector<double>& controller_params) {
    for (int i = 0; i < static_cast<int>(controller_params.size()); ) {
        for (auto& controller_name : controller_list) {
            if (i >= static_cast<int>(controller_params.size())) {
                break; // Trailing slots (e.g. gfm) may be omitted in legacy packs
            }
            const ControllerSlot slot = readControllerSlot(controller_params, i, "MMC " + controller_name, true);
            if (slot.on) {
                controls_[controller_name] = slot.make(controller_name);
                const int number_of_values = slot.channels;

				// Update the number of states based on the controller type and number of values
                if (controller_name == "dc_voltage") {
                    if (t_delay != 0)
                        vdc_index = number_of_states - 12 - 5 * pade_order;
                    else
                        vdc_index = number_of_states - 12;
                    number_of_states += number_of_values;
                }
				else if (controller_name == "pll") {
					number_of_states += 2; // PLL has 2 states (frequency and phase)
                }
                else if (controller_name == "droop") {
                    // Alias of the P-V_dc droop on the active_power loop (control_options.dc_droop_W_per_V and
                    // dc_droop_ref_V): { "type": "P", "kp": k [W/V], "ref": V_dc,ref [V], 0 = the operating-point V_dc }.
                    // P = P* + k (V_dc - V_dc,ref) in machine sign. No controller and no states of its own: the slot only
                    // sets the two options (the same model, byte for byte). (Before Dec 2026 the slot's output was dropped.)
                    const double k = slot.gains.empty() ? 0.0 : slot.gains[0];
                    const double ki = slot.gains.size() > 1 ? slot.gains[1] : 0.0;
                    const double ref = slot.refs.empty() ? 0.0 : slot.refs[0];
                    if (ki != 0.0)
                        throw std::invalid_argument("MMC " + element_symbol + ": the 'droop' controller (P-V_dc droop) is "
                            "proportional: give { \"type\": \"P\", \"kp\": k in W/V, \"ref\": V_dc,ref in V } (ki must be 0).");
                    if (!(k > 0.0) || !std::isfinite(k))
                        throw std::invalid_argument("MMC " + element_symbol + ": the 'droop' gain kp must be > 0 (W/V).");
                    if (!(ref >= 0.0) || !std::isfinite(ref))
                        throw std::invalid_argument("MMC " + element_symbol + ": the 'droop' ref (V_dc,ref in V) must be >= 0 "
                            "(0 = the operating-point V_dc).");
                    droop_alias_k_ = k;
                    droop_alias_ref_ = ref;
                    control_options_.dc_droop = k;
                    control_options_.dc_droop_ref = ref;
                    controls_.erase(controller_name);
                }
                else if (controller_name == "gfm") {
                    // GFM packs: Kp=Kdroop_P, Ki=Kdroop_Q, refs={Tf_P, Tf_Q, Rvirt, Lvirt}
                    if (number_of_values < 4) {
                        throw std::invalid_argument(
                            "GFM controller requires 4 references: Tf_P, Tf_Q, Rvirt, Lvirt.");
                    }
                    // The delay states are already counted here and sit after the controller states,
                    // so they do not shift the GFM index.
                    gfm_index_ = number_of_states - 12 - (t_delay ? 5 * pade_order : 0);
                    number_of_states += 3; // theta_gfm, Pac_f, Qac_f
                }
                else 
                    number_of_states += number_of_values; // one integrator per channel
            }
        }    
    }

	// Check validity of controller parameters
    if (controls_.count("dc_voltage") && controls_.count("active_power"))
		throw std::invalid_argument("DC voltage and active power controllers cannot be used together in MMC.");
    // The 'droop' controller (alias of control_options.dc_droop_W_per_V) acts through the active_power loop.
    if (droop_alias_k_ > 0.0) {
        if (controls_.count("gfm"))
            throw std::invalid_argument("MMC " + element_symbol + ": the 'droop' controller (P-V_dc droop) acts through "
                "the active_power loop, which a grid-forming (gfm) station does not have.");
        if (controls_.count("dc_voltage"))
            throw std::invalid_argument("MMC " + element_symbol + ": 'droop' and 'dc_voltage' cannot be used together: a "
                "station that holds V_dc has no droop; a droop station shares V_dc through its active_power loop.");
        // with the active_power loop the droop shifts its reference; without it the droop sets the d-axis current
        // reference itself (direct droop), which needs the current loop and the PLL frame
        if (!controls_.count("active_power") && !(controls_.count("occ") && controls_.count("pll")))
            throw std::invalid_argument("MMC " + element_symbol + ": the 'droop' controller (P-V_dc droop) needs the "
                "active_power loop (it shifts the active-power reference by k (V_dc,ref - V_dc)) or, without it, occ "
                "and pll (direct droop: it sets the d-axis current reference).");
    }	if (controls_.count("ac_voltage") && controls_.count("reactive_power"))
		throw std::invalid_argument("AC voltage and reactive power controllers cannot be used together in MMC.");
    if (controls_.count("gfm") && controls_.count("pll"))
        throw std::invalid_argument("GFM and PLL cannot be enabled together on the same MMC.");
    if (controls_.count("gfm") && (controls_.count("active_power") || controls_.count("reactive_power")
            || controls_.count("ac_voltage") || controls_.count("dc_voltage") || controls_.count("occ")))
        throw std::invalid_argument(
            "GFM mode replaces outer P/Q/V and OCC loops; disable active_power, reactive_power, ac_voltage, dc_voltage, and occ.");
    // The outer loops act only through the references of the AC current loop.
    if (!controls_.count("occ") && !controls_.count("gfm") && (controls_.count("active_power")
            || controls_.count("dc_voltage") || controls_.count("reactive_power") || controls_.count("ac_voltage")))
        throw std::invalid_argument("MMC " + element_symbol + ": active_power, dc_voltage, reactive_power and ac_voltage "
            "set the references of the AC current loop and need the occ controller (without it they have no effect).");
    // The constructor set the open-loop references of an MMC without current control; with occ or gfm they are
    // the equilibrium's (zero until it is solved: a grid-forming zero start tests them to solve its operating point).
    if (controls_.count("occ") || controls_.count("gfm")) {
        ol_vMDelta_d_ref_ = 0.0;
        ol_vMDelta_q_ref_ = 0.0;
        ol_vMSigma_z_ref_ = 0.0;
    }
    applyDcDroopReference();   // the 'droop' controller: P* that keeps the operating point, as setControlOptions
}

/**
 * @brief Initialize the filter(s) in MMC using provided parameters.
 * @param filter_params Vector of filter parameters, conaining filter names and their parameters.
 * @param filter_list List of filter name to initialize.
 * @param filter_size Size of the filter (default is 1). Only used for AC voltage dq filter.
 * @param filter_order Order of the filter (default is 2). Only used for AC voltage dq filter.
 * @details filter_params should contain the following structure: 0 if the filer is not used,
 * 1 if the filter is used, followed by the filter parameters (3 double values for each filter, 
 * representing Kp, Ki, and T). For the first order fiter, only T is used, and Kp and Ki are set to 0 in the main.cpp.
 */
void MMC::init_Filter(const std::vector<double>& filter_params) {
    for (int i = 0; i < filter_params.size(); ) {
        for (auto& filter_name : filter_list) {
            if (i >= static_cast<int>(filter_params.size())) {
                break; // trailing filter slots may be omitted
            }
            if (static_cast<bool>(filter_params[i])) {
                if ((i + 3) >= filter_params.size()) {
                    throw std::invalid_argument("Insufficient parameters for filter initialization.");
                }
                // { T, zeta, omega_n [rad/s] }: second-order low-pass, or first order 1/(1 + sT) when omega_n is 0.
                // ac_voltage_dq (d and q) is always first order.
                const double T = filter_params[i + 1], zeta = filter_params[i + 2], omega_n = filter_params[i + 3];
                const bool dq = filter_name == "ac_voltage_dq";
                const bool firstOrder = dq || (omega_n == 0.0 && T > 0.0);
                filters[filter_name] = Filter::lowPass(dq ? 2 : 1, T, zeta, firstOrder ? 0.0 : omega_n);

                const int n_added = filters[filter_name].stateCount();
                number_of_states += n_added;
                // Filters occupy indices after PLL and before outer loops, so
                // cached controller indices must shift.
                if (controls_.count("dc_voltage"))
                    vdc_index += n_added;
                if (gfm_index_ >= 0)
                    gfm_index_ += n_added;
                i += 4;
            }
            else {
                i += 1; // Skip to the next filter
            }
        }
    }
}

/**
 * @brief Update the MMC operating point and controller references.
 * @param Vm AC voltage magnitude [V peak phase].
 * @param theta AC voltage phase angle [rad].
 * @param Pac Active power [W], MMC machine convention: positive = export to AC
 *        (AC current leaving the converter).
 * @param Qac Reactive power [VAr], Q = 1.5(Vd Iq − Vq Id).
 *        With Vq≈0, Vd>0: Q>0 ⇒ Iq>0. PowerImpedance frame.
 * @param Vdc DC voltage [V].
 * @param Pdc DC power [W], MMC machine convention: positive = import from DC
 *        (DC current entering the converter). For a lossless inverter,
 *        Pac and Pdc are both positive.
 *
 * When applying MatACDC/Harmony OPF results, negate network injections:
 * Pac = -ps, Qac = -qs, Pdc = -pn (see PowerFlow::make_OPF).
 */
void MMC::update_operating_point(double Vm, double theta, double Pac, double Qac, double Vdc, double Pdc) {
    V_m = Vm;
    this->theta = theta;
    V_dc = Vdc;
    P = Pac;
    Q = Qac;
    P_dc = Pdc;

    const double Vgd = Vm * std::cos(theta);
    const double Vgq = -Vm * std::sin(theta);
    const double denom = Vgd * Vgd + Vgq * Vgq;

    if (denom < 1e-6) {
        throw std::runtime_error("Voltage magnitude too small for dq transformation.");
    }

    // P = 1.5(Vd Id + Vq Iq), Q = 1.5(Vd Iq − Vq Id).
    const double Id = (2.0 / 3.0) * (Vgd * P - Vgq * Q) / denom;
    const double Iq = (2.0 / 3.0) * (Vgq * P + Vgd * Q) / denom;

    // Set OCC controller reference (dq current) in the control frame: the PLL frame with a PLL (v_d = V_m,
    // v_q = 0 at the operating point), the grid frame without. An axis without an outer loop keeps this value
    // constant in that frame.
    if (controls_.count("occ")) {
        if (controls_.count("pll"))
            controls_["occ"]->setReference({ (2.0 / 3.0) * P / Vm, (2.0 / 3.0) * Q / Vm });
        else
            controls_["occ"]->setReference({ Id, Iq });
    }
    setUncontrolledArmRefs();   // no occ and no gfm: the constant AC arm voltage of this operating point

    if (controls_.count("gfm")) {
        double vMd = 0.0, vMq = 0.0, vMz = V_dc / 2.0;
        const double iSigma_z = (std::abs(V_dc) > 1e-3) ? P_dc / (3.0 * V_dc) : 0.0;
        computeOpenLoopArmRefs(Id, Iq, V_dc, iSigma_z, vMd, vMq, vMz);
        double th_e = 0.0;
        gfmInternalVoltage(vMd, vMq, Id, Iq, gfm_E_ref_, th_e);
        ol_vMDelta_d_ref_ = vMd;
        ol_vMDelta_q_ref_ = vMq;
        ol_vMSigma_z_ref_ = vMz;
    }

    // DC voltage control has priority over active power
    if (controls_.count("dc_voltage")) {
        controls_["dc_voltage"]->setReference({ Vdc });
    }
    else {
        if (controls_.count("active_power")) controls_["active_power"]->setReference({ Pac });
        applyDcDroopReference();   // P-V_dc droop (through the active_power loop or direct), no-op when off
    }

    // Reactive power control has priority over AC voltage magnitude
    if (controls_.count("reactive_power")) {
        controls_["reactive_power"]->setReference({ Qac });
    }
    else if (controls_.count("ac_voltage")) {
        // one channel: the AC voltage magnitude (the loop measures |v| of the measured voltage)
        controls_["ac_voltage"]->setReference({ Vm });
    }

    // Zero circulating current control: the DC current per phase, P_dc = 3 V_dc i_Sigma,z
    if (controls_.count("zcc")) {
        if (Vdc > 1e-3) {  // Prevent division by zero
            controls_["zcc"]->setReference({ Pdc / (3.0 * Vdc) });
        }
        else {
            controls_["zcc"]->setReference({ 0.0 });
        }
    }

    // Energy controller
    if (controls_.count("energy")) {
        controls_["energy"]->setReference({ 3.0 * C_arm * Vdc * Vdc / N });
    }
}

std::pair<double, double> MMC::getGfmDroops() const
{
	if (!hasGfm())
		return { 0.0, 0.0 };
	const auto p = controls_.at("gfm")->getParameters();
	return { p.size() > 0 ? p[0] : 0.0, p.size() > 1 ? p[1] : 0.0 };
}

void MMC::setGfmDroops(double Kdroop_P, double Kdroop_Q)
{
	if (!hasGfm())
		return;
	auto* gfm = controls_["gfm"].get();
	auto p = gfm->getParameters();
	// PI setParameters expects {Kp, Ki, zeta, bandwidth}
	if (p.size() < 4)
		p.resize(4, 0.0);
	p[0] = Kdroop_P;
	p[1] = Kdroop_Q;
	gfm->setParameters(p);
}

/**
 * @brief Print MMC element and controller parameter values.
 */
void MMC::printElementValues() {
    Element::printElementInfo();
    std::cout << "MMC Parameters:\n"
        << "  Active Power (P): " << P / 1e6 << " MW\n"
        << "  Reactive Power (Q): " << Q / 1e6 << " MVA\n"
        << "  DC Power (P_dc): " << P_dc / 1e6 << " MW\n"
        << "  AC Voltage Amplitude (V_m): " << V_m / 1e3 << " kV\n"
        << "  DC Voltage (V_dc): " << V_dc / 1e3 << " kV\n"
        << "  Nominal Frequency (omega_0): " << omega_0 << " rad/s\n"
        << "  Arm Inductance (L_arm): " << L_arm << " H\n"
        << "  Arm Resistance (R_arm): " << R_arm << " Omega\n"
        << "  Capacitance per Submodule (C_arm): " << C_arm << " F\n"
        << "  Number of Submodules (N): " << N << "\n"
        << "  Reactor Inductance (L_reactor): " << L_reactor << " H\n"
        << "  Reactor Resistance (R_reactor): " << R_reactor << " Omega\n"
        << "  Time Delay (t_delay): " << t_delay << " s\n";
    for (const auto& pair : controls_) {
        const std::string& controllerName = pair.first;
        Controller* controller = pair.second.get();
        cout << endl;
        std::cout << "  Controller: " << controllerName << "\n";
        controller->printValues(); // Print controller values
    }
}


map_basic_basic MMC::getParameterSubstitutions() const {
    map_basic_basic subs;
    subs[symbol("m_delta_" + element_symbol)] = real_double(m_1);
    subs[symbol("m_sigma_" + element_symbol)] = real_double(1.0);
    return subs;
}




namespace {
const char* referenceController(const std::string& quantity) {
    if (quantity == "P" || quantity == "p") return "active_power";
    if (quantity == "Q" || quantity == "q") return "reactive_power";
    if (quantity == "Vdc" || quantity == "vdc" || quantity == "VDC") return "dc_voltage";
    return nullptr;
}
} // namespace

bool MMC::setControlReference(const std::string& quantity, double value)
{
    // "V" of a grid-forming station is its internal voltage magnitude E; "Vdc" of a droop
    // station (no dc_voltage controller) is the droop's V_dc reference.
    if ((quantity == "V" || quantity == "E") && controls_.count("gfm")) { gfm_E_ref_ = value; return true; }
    if (quantity == "Vdc" && !controls_.count("dc_voltage") && control_options_.dc_droop > 0.0) {
        control_options_.dc_droop_ref = value;
        return true;
    }
    // "dc_droop" is the P-V_dc droop gain (W/V) of a droop station, so a run can switch it
    // (PSCAD DCS2 D4 raises B3's gain level by level).
    if (quantity == "dc_droop" && !controls_.count("dc_voltage") && control_options_.dc_droop > 0.0) {
        if (!(value > 0.0)) return false;
        control_options_.dc_droop = value;
        return true;
    }
    // "controller_reset" sets every PI integrator of the station to zero (PSCAD: a blocked step,
    // Rst = NOT DBlk on all PI_AntiWindUp blocks; the B4 stations re-block for one step at 20 and 40 ms of the cold
    // start). The value is ignored. PLL, filters and delays keep their states. DQsym only.
    if (quantity == "controller_reset") {
        for (const int r : pi_rows_)
            if (r >= 0 && r < x_ctrl_dqsym_.size()) x_ctrl_dqsym_(r) = 0.0;
        return true;
    }
    const char* name = referenceController(quantity);
    if (!name || !controls_.count(name)) return false;
    controls_[name]->setReference(value, 0);
    return true;
}

bool MMC::controlReference(const std::string& quantity, double& value) const
{
    if ((quantity == "V" || quantity == "E") && controls_.count("gfm")) {
        if (!(gfm_E_ref_ > 0.0) && equilibrium_.size() != number_of_states) {
            try { const_cast<MMC*>(this)->solveEquilibrium(); }
            catch (const std::exception& ex) {
                throw std::runtime_error(element_symbol + ": no internal voltage E of the grid-forming control (operating point: "
                    + ex.what() + ")");
            }
        }
        value = gfm_E_ref_;
        return true;
    }
    if (quantity == "Vdc" && !controls_.count("dc_voltage") && control_options_.dc_droop > 0.0) {
        value = dcDroopRef();
        return true;
    }
    if (quantity == "dc_droop" && !controls_.count("dc_voltage") && control_options_.dc_droop > 0.0) {
        value = control_options_.dc_droop;
        return true;
    }
    const char* name = referenceController(quantity);
    if (!name) return false;
    const auto it = controls_.find(name);
    if (it == controls_.end()) return false;
    const auto refs = it->second->getReference();
    if (refs.empty()) return false;
    value = refs[0];
    return true;
}

std::vector<std::string> MMC::stateLabels() const
{
    // the order of computeStateDerivatives: PLL, signal filters, outer d and q loops, energy, zcc, occ, ccc, GFM,
    // measurement filters, delay, the 12 arm states
    std::vector<std::string> L;
    auto add = [&](const std::string& s) { L.push_back(s); };
    if (controls_.count("pll")) { add("pll_xi"); add("pll_theta"); }
    for (const char* f : { "ac_voltage_dq", "active_power", "reactive_power", "dc_voltage", "ac_voltage" }) {
        const auto it = filters.find(f);
        if (it == filters.end()) continue;
        const int n = it->second.stateCount();
        for (int k = 0; k < n; ++k) add(std::string("filter_") + f + (n > 1 ? "_" + std::to_string(k + 1) : ""));
    }
    if (controls_.count("active_power")) add("active_power_xi");
    else if (controls_.count("dc_voltage")) add("dc_voltage_xi");
    if (controls_.count("reactive_power")) add("reactive_power_xi");
    else if (controls_.count("ac_voltage")) add("ac_voltage_xi");
    if (controls_.count("energy")) add("energy_xi");
    if (controls_.count("zcc")) add("zcc_xi");
    if (controls_.count("occ")) { add("occ_xi_d"); add("occ_xi_q"); }
    if (controls_.count("ccc")) { add("ccc_xi_d"); add("ccc_xi_q"); }
    if (controls_.count("gfm")) { add("gfm_theta"); add("gfm_P_f"); add("gfm_Q_f"); }
    for (int k = 0; k < n_meas_; ++k) add("meas_" + std::to_string(k + 1));
    if (t_delay != 0) for (int k = 0; k < 5 * pade_order; ++k) add("t_d_" + std::to_string(k + 1));
    for (const char* a : { "iDelta_d", "iDelta_q", "iSigma_z", "iSigma_d", "iSigma_q", "vDelta_d", "vDelta_q",
                           "vDelta_{Zd}", "vDelta_{Zq}", "vSigma_d", "vSigma_q", "vSigma_z" })
        add(a);
    if (static_cast<int>(L.size()) != number_of_states) {   // a layout this list does not know: numbered names
        L.clear();
        for (int k = 0; k < number_of_states; ++k) add("x" + std::to_string(k + 1));
    }
    return L;
}
