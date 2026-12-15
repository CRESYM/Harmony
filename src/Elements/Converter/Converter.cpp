/**
 * @file Converter.cpp
 * @brief Implementation of Base class for power electronic converters with state-space models.
 */
#include "Converter.h"
#include "ui/Visualization.h"
#include "core/Output_paths.h"
#include "Solver/Helper_Functions/Differential_equations.h"

#include <fstream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


Converter::~Converter() = default;

void Converter::equilibriumCurrents(double& id, double& iq, double& isz) const
{
	// MMC layout: i_d, i_q, i_Sigma_z at the start of the last 12 states
	id = iq = isz = 0.0;
	const int n = static_cast<int>(equilibrium_.size());
	const int p = n - 12;
	if (p >= 0 && n >= p + 3) {
		id = equilibrium_(p);
		iq = equilibrium_(p + 1);
		isz = equilibrium_(p + 2);
	}
}

void Converter::dumpLinearizationOp(const std::string& id) const
{
	const double v_ln_pk = 380e3 * std::sqrt(2.0 / 3.0);
	const double vgd = V_m * std::cos(theta);
	const double vgq = -V_m * std::sin(theta);
	double id_a = 0.0, iq = 0.0, isz = 0.0;
	equilibriumCurrents(id_a, iq, isz);
	const double pac_ss = 1.5 * (vgd * id_a + vgq * iq);
	const double qac_ss = 1.5 * (vgd * iq - vgq * id_a);
	const double pdc_ss = 3.0 * V_dc * isz;
	const double vac_pu = (v_ln_pk > 0.0) ? V_m / v_ln_pk : 0.0;
	std::cout << "OP_MMC id=" << id
		<< " Pac_MW=" << P / 1e6
		<< " Qac_MVAR=" << Q / 1e6
		<< " Pdc_MW=" << P_dc / 1e6
		<< " Vac_pu=" << vac_pu
		<< " theta_deg=" << theta * 180.0 / M_PI
		<< " Vdc_kV=" << V_dc / 1e3
		<< " Vgd_kV=" << vgd / 1e3
		<< " Vgq_kV=" << vgq / 1e3
		<< " Id_A=" << id_a
		<< " Iq_A=" << iq
		<< " iSz_A=" << isz
		<< " Pac_ss_MW=" << pac_ss / 1e6
		<< " Qac_ss_MW=" << qac_ss / 1e6
		<< " Pdc_ss_MW=" << pdc_ss / 1e6
		<< "\n";
	std::ofstream csv(harmony_output::file("harmony_linearization_op.csv"), std::ios::app);
	if (csv)
		csv << id << "," << P / 1e6 << "," << Q / 1e6 << "," << P_dc / 1e6 << ","
			<< vac_pu << "," << theta * 180.0 / M_PI << "," << V_dc / 1e3 << ","
			<< vgd / 1e3 << "," << vgq / 1e3 << "," << id_a << "," << iq << ","
			<< isz << "," << pac_ss / 1e6 << "," << qac_ss / 1e6 << ","
			<< pdc_ss / 1e6 << "\n";
}









   
