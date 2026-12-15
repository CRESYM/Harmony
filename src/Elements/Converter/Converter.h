#ifndef HARMONY_ELEMENTS_CONVERTER_CONVERTER_H
#define HARMONY_ELEMENTS_CONVERTER_CONVERTER_H

/**
 * @file Converter.h
 * @brief Base class for power electronic converters with state-space models.
 */

#include "Elements/Dynamic_device.h"
#include "core/Include_control_blocks.h"
#include "Solver/Helper_Functions/StateSpace_response.h"
#include "Solver/Helper_Functions/Differential_equations.h"

/**
 * @class Converter
 * @brief Abstract power converter with ABCD matrices, controllers, and filters.
 * @ingroup converter
 */
class Converter : public DynamicDevice {
public:

	/**
	 * @brief Construct a three-phase, two-terminal converter element.
	 * @param symbol Element identifier.
	 * @param location Network area string encoding AC and DC areas (e.g. AC1_DC1).
	 */
	Converter(const std::string& symbol, const std::string& location)
		: DynamicDevice(symbol, location, 3, 2) {}

	virtual ~Converter();

	// Continuous-time matrix getters  


	double getP() const { return P; }
	double getQ() const { return Q; }
	double getPdc() const { return P_dc; }
	double getVm() const { return V_m; }
	double getTheta() const { return theta; }
	double getVdc() const { return V_dc; }

	/**
	 * @brief Fill one MatACDC converter row of the OPF from the converter's set-points and controls.
	 *
	 * rc + jxc = R_eq + jω L_eq is the series impedance between the AC bus and the converter
	 * voltage; no filter or transformer, and no losses unless given in opf_info.
	 */
	void fillOpfConverterRow(std::map<std::string, double>& data,
		std::map<std::string, double>& globalParams, double R_eq, double L_eq) const
	{
        for (auto& [key, value] : element_OPF_info)
			data[key] = value; // Copy OPF info to branch data

        // Match the OPF converter equivalent to the converter plant: no AC filter /
        // transformer, and rc+jxc = R_eq + jω L_eq with L_eq = L_arm/2 + L_reactor.
        // MatACDC row defaults (bf=0.0887 pu, LossA=1.103 MW, xc=0.164 pu) would
        // otherwise produce a PCC (V,P,Q,Pdc) that is not an MMC equilibrium.
        if (!element_OPF_info.count("bf"))
            data["bf"] = 0.0;
        if (!element_OPF_info.count("rtf"))
            data["rtf"] = 0.0;
        if (!element_OPF_info.count("xtf"))
            data["xtf"] = 0.0;
        if (!element_OPF_info.count("LossA"))
            data["LossA"] = 0.0;
        if (!element_OPF_info.count("LossB"))
            data["LossB"] = 0.0;
        if (!element_OPF_info.count("LossCrec"))
            data["LossCrec"] = 0.0;
        if (!element_OPF_info.count("LossCinv"))
            data["LossCinv"] = 0.0;
        if (!element_OPF_info.count("xc"))
            data["xc"] = globalParams["omega"] * L_eq / globalParams["ACZbase"];
        if (!element_OPF_info.count("rc"))
            data["rc"] = R_eq / globalParams["ACZbase"];
        // MatACDC P_G/Q_G: OPF enforces pn = -P_G and qs = -Q_G.
        // P_G/Q_G are converter powers in MW (Q = 1.5(Vd Iq − Vq Id)).
        data["P_g"] = P / 1e6;
        data["Q_g"] = Q / 1e6;
        // DC voltage target (pu) held in Vtar only until make_Converter (Powerflow_network_params.cpp) copies it to
        // Vdcset for type_dc 2 and sets Vtar to the AC target (V_m).
        data["Vtar"] = V_dc / 1e3 / globalParams["DCbaseKV"];

		data["gridac"] = locationAreaNumber(element_location); // AC grid number

        // DC side type_dc(1 = constant DC power control (i.e. active power), 2 = constant DC voltage control, 3 = DC droop control)
        double k_droop = 0.0, P_star = 0.0, V_ref = 0.0;
        if (opfDcDroop(k_droop, P_star, V_ref) && k_droop > 0.0 && V_ref > 0.0) {
            // DC droop. The OPF row (Powerflow_solver) is -pcv = Pdcset - (V - Vdcset) / droop in MW and pu, pcv the
            // converter's injection into the DC bus, so -pcv = P_g = P / 1e6 as for type_dc 1. The law
            // P = P* + k (V_dc - V_dc,ref) with V_dc = 1e3 DCbaseKV V [V] reads, in MW,
            //   P / 1e6 = P* / 1e6 + (k DCbaseKV / 1e3) (V - V_dc,ref / (1e3 DCbaseKV)),
            // hence Pdcset = P* / 1e6 [MW], Vdcset = V_dc,ref / (1e3 DCbaseKV) [pu], droop = -1e3 / (k DCbaseKV) [pu/MW]
            // (negative). E.g. k = 15000 W/V, 400 kV: 6000 MW per pu. The row takes V as the tangent at Vdcset in V^2:
            // exact at V = Vdcset, else the power is off by k (V_dc - V_dc,ref)^2 / (2 V_dc,ref) [W].
            data["type_dc"] = 3;
            data["droop"] = -1e3 / (k_droop * globalParams["DCbaseKV"]);
            data["Pdcset"] = P_star / 1e6;
            data["Vdcset"] = V_ref / 1e3 / globalParams["DCbaseKV"];
        }
        else if (controls_.count("active_power"))
            data["type_dc"] = 1;
        else if (controls_.count("dc_voltage"))
            data["type_dc"] = 2;

        // AC side type_ac matches Powerflow_solver / MatACDC: 1 = Q, 2 = Vac.
        // The OPF treats the station as its control loops do: the types and the set-points are those of the element,
        // and opf_info cannot change them (Element::setOPFInfo refuses type_dc, type_ac, droop, Pdcset, Vdcset, Vtar).
        if (controls_.count("ac_voltage"))
            data["type_ac"] = 2;
        else if (controls_.count("reactive_power"))
            data["type_ac"] = 1;
    }

	/** @brief P-V_dc droop of the station for the OPF: gain @p k [W/V], @p Pstar [W] and @p Vref [V] of
	 *  P = P* + k (V_dc - V_dc,ref) in machine sign. False when the station has no such droop. */
	virtual bool opfDcDroop(double& k, double& Pstar, double& Vref) const { (void)k; (void)Pstar; (void)Vref; return false; }

	/** @brief AC currents i_d, i_q and the DC current per phase (P_dc = 3 V_dc i_Sz) at the equilibrium. */
	virtual void equilibriumCurrents(double& id, double& iq, double& isz) const;

	/** @brief Print the voltages and powers used to linearize Y(s). */
	void dumpLinearizationOp(const std::string& id) const;

	/** @brief Use a DQsym (or other) state as the linearization point, skipping Newton. */
	void setEquilibriumState(const Eigen::VectorXd& x,
		const Eigen::VectorXd& u = Eigen::VectorXd())
	{
		equilibrium_ = x;
		operating_input_ = u;
		if (u.size() < 3)
			return;
		V_dc = u(0);
		V_m = std::hypot(u(1), u(2));
		theta = std::atan2(-u(2), u(1));   // model frame: v_d = V_m cos(theta), v_q = -V_m sin(theta)
		const int p = static_cast<int>(x.size()) - 12;
		if (p >= 0 && static_cast<int>(x.size()) >= p + 2) {
			P = 1.5 * (u(1) * x(p) + u(2) * x(p + 1));
			Q = 1.5 * (u(1) * x(p + 1) - u(2) * x(p));
		}
	}

	std::string getACarea() const {
		auto pos = element_location.find('_');
		return element_location.substr(0, pos);
	} // Get AC area from location string
	std::string getDCarea() const {
		auto pos = element_location.find('_');
		return element_location.substr(pos + 1);
	} // Get DC area from location string


	virtual Eigen::MatrixXd computeStateDerivatives(const Eigen::VectorXd& x, const Eigen::VectorXd& u) {
		return Eigen::MatrixXd::Zero(1, 1);
	};

	// Time-domain simulation
	virtual std::vector<Eigen::MatrixXcd> simulateTimeStep(const std::vector<Eigen::MatrixXcd>& input, double Ts, int nKeep1, int nKeep2) { return std::vector<Eigen::MatrixXcd>(1, Eigen::MatrixXcd::Zero(1, 1)); }



protected:
	double omega_0;  // Nominal frequency
	double P;        // Active power [W]; >0 = AC export. P = 1.5(Vd Id + Vq Iq)
	double Q;        // Reactive power [VAr]; Q = 1.5(Vd Iq - Vq Id)
	double P_dc;     // DC power [W]; >0 = DC import. Pdc = 3 Vdc iΣz
	double P_min;    // Min active power output [W]
	double P_max;    // Max active power output [W]
	double Q_min;    // Min reactive power output [VA]
	double Q_max;    // Max reactive power output [VA]
	double theta;    // AC voltage angle [rad]
	double V_m;      // AC voltage amplitude [V]
	double V_dc;     // DC-bus voltage [V]
	double L_reactor; // Inductance of the phase reactor [H]
	double R_reactor; // Resistance of the phase reactor [Omega]
	double t_delay;   // Time delay [s]

	std::string deviceKind() const override { return "Converter"; }

	Eigen::MatrixXd Adelay, Bdelay, Cdelay, Ddelay; // Delay system matrices

	int pade_order = 2; // Order of Padé approximation for delays

	Eigen::VectorXcd initial_state; // Initial state for time-domain simulations


	std::map<std::string, Filter> filters;

	// List of controller and filter names, it can be changed only by developers
	const std::vector<std::string> controller_list = {
		"pll",  "dc_voltage", "active_power", "ac_voltage", "reactive_power", "energy", "zcc", "occ", "ccc",
		"droop", "gfm"
	}; // Trailing slot (gfm) may be omitted in legacy packs.
	const std::vector<std::string> filter_list = {
		"ac_voltage_dq", "ac_voltage", "active_power", "reactive_power", "dc_voltage"
	}; // List of filter names



	

};

#endif // HARMONY_ELEMENTS_CONVERTER_CONVERTER_H
