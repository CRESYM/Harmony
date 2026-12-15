#ifndef GRID_FORMING_H
#define GRID_FORMING_H

#include "Control_block.h"

/**
 * @file Grid_forming.h
 * @brief Voltage-source grid-forming laws after the EPRI generic model (3002021403): droop, VSM, dVOC.
 * @ingroup control
 */

/**
 * @brief Grid-forming law: frequency deviation and internal voltage magnitude from the measured P and Q.
 *
 * P_f, Q_f: first-order lags T_r of the measured P and Q (no states when T_r = 0).
 * - type 1 droop: dw = k_f (P_ref - P_f), E = V_nom + k_v (Q_ref - Q_f)
 * - type 2 VSM:   tau_f d(dw)/dt = -dw + k_f (P_ref - P_f) + k_d dw_pll, E as droop
 * - type 3 dVOC:  dw = k_f (P_ref - P_f) / e^2, tau_v dE/dt = k_v (Q_ref - Q_f) / e + k2 (1 - e^2) E, e = E / V_nom
 * The host integrates the angle (d theta/dt = dw plus its frame offset) and places the states.
 */
struct GridFormingLaw : public ControlBlock {
	int type = 0;                 ///< 0 off, 1 droop, 2 VSM, 3 dVOC
	double k_f = 0.0;             ///< P-f droop [rad/s per W]
	double k_v = 0.0;             ///< Q-V droop [V per var]
	double T_r = 0.0;             ///< P/Q lag [s] (0 = none)
	double tau_f = 0.0;           ///< VSM time constant m_f / d_f [s]
	double k_d = 0.0;             ///< VSM damping on the PLL frequency deviation
	double k2 = 0.0, tau_v = 0.0; ///< dVOC voltage gain and time constant [s]
	double p_ref = 0.0, q_ref = 0.0, v_nom = 0.0;

	struct Step {
		double dw = 0.0;            ///< frequency deviation [rad/s]
		double E = 0.0;             ///< internal voltage magnitude
		double dPf = 0.0, dQf = 0.0;   ///< derivatives of the P and Q lags (T_r > 0)
		double ddw = 0.0;           ///< VSM: derivative of dw
		double dE = 0.0;            ///< dVOC: derivative of E
	};

	/**
	 * @param P, Q Measured powers. @param Pf, Qf Their lag states (equal to P, Q when T_r = 0).
	 * @param dw VSM frequency-deviation state. @param E dVOC voltage state. @param dw_pll PLL frequency deviation.
	 */
	Step step(double P, double Q, double Pf, double Qf, double dw, double E, double dw_pll) const {
		Step s;
		if (T_r > 0.0) {
			s.dPf = (P - Pf) / T_r;
			s.dQf = (Q - Qf) / T_r;
		}
		const double dP = p_ref - Pf, dQ = q_ref - Qf;
		s.E = v_nom + k_v * dQ;
		if (type == 1) s.dw = k_f * dP;
		else if (type == 2) {
			s.dw = dw;
			s.ddw = (-s.dw + k_f * dP + k_d * dw_pll) / tau_f;
		}
		else {
			s.E = E;
			const double e = s.E / v_nom;
			s.dw = k_f * dP / (e * e);
			s.dE = (k_v * dQ / e + k2 * (1.0 - e * e) * s.E) / tau_v;
		}
		return s;
	}
};

#endif // GRID_FORMING_H
