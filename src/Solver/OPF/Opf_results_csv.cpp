/**
 * @file Opf_results_csv.cpp
 * @brief OPF solution as CSV tables (bus voltages, flows, generation, converters).
 *
 * Written after every solved OPF, also without plotting, so the web GUI and the
 * scripting bindings can show the result. First column names identify the table
 * (opf_bus, opf_branch, opf_gen, opf_dc_bus, opf_dc_branch, opf_converter).
 */
#include "ui/Visualization.h"
#include "core/Output_paths.h"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {
constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;

double at(const Eigen::MatrixXd& m, int r, int c, double fallback = 0.0) {
	return (r >= 0 && r < m.rows() && c >= 0 && c < m.cols()) ? m(r, c) : fallback;
}
double at(const opf::PairTable<double>& m, int r, int c) {
	return m(r, c);   // 0 for a pair without a branch or outside the table
}
double vat(const Eigen::VectorXd& v, int i, double fallback = 0.0) {
	return (i >= 0 && i < v.size()) ? v(i) : fallback;
}
std::ofstream open(const std::string& name) {
	std::ofstream f(harmony_output::file(name));
	f << std::setprecision(10);
	return f;
}
// Rows of a whole-network table that belong to grid ng (0-based), in table order. The solver
// partitions by the grid column, so the rows of one grid need not be contiguous (assuming
// so would mislabel buses of multi-grid cases). Without a grid
// column the rows are taken grid by grid from the counts.
std::vector<int> gridRows(const Eigen::MatrixXd& table, int gridCol, int ng, const std::vector<int>& counts)
{
	std::vector<int> rows;
	if (table.cols() > gridCol) {
		for (int r = 0; r < table.rows(); ++r)
			if (static_cast<int>(table(r, gridCol)) == ng + 1) rows.push_back(r);
		return rows;
	}
	int first = 0;
	for (int g = 0; g < ng && g < static_cast<int>(counts.size()); ++g) first += counts[static_cast<size_t>(g)];
	const int n = ng < static_cast<int>(counts.size()) ? counts[static_cast<size_t>(ng)] : 0;
	for (int r = first; r < first + n && r < table.rows(); ++r) rows.push_back(r);
	return rows;
}
} // namespace

void write_opf_results_csv(const OPFVisualData& d)
{
	const double sAc = d.baseMVA_ac;
	const double sDc = d.baseMW_dc;
	const int busCols = static_cast<int>(d.bus_entire_ac.cols());

	// --- AC buses (rows are ordered grid by grid, as the solution vectors)
	{
		auto f = open("opf_ac_buses.csv");
		f << "opf_bus,grid,bus,vm_pu,va_deg,pd_mw,qd_mvar,pg_mw,qg_mvar,vmin_pu,vmax_pu,has_res,pres_mw,qres_mvar\n";
		int outRow = 0;
		for (int ng = 0; ng < d.ngrids; ++ng) {
			const std::vector<int> busRows = gridRows(d.bus_entire_ac, 13, ng, d.nbuses_ac);
			const std::vector<int> genRows = gridRows(d.gen_entire_ac, 21, ng, d.ngens_ac);
			const int nb = static_cast<int>(busRows.size());
			const int ngen = static_cast<int>(genRows.size());
			static const Eigen::MatrixXd kNoRes;
			const auto& renewables = ng < static_cast<int>(d.res_ac.size()) ? d.res_ac[static_cast<size_t>(ng)] : kNoRes;
			static const Eigen::VectorXd kNoVec;
			const auto& presK = ng < static_cast<int>(d.pres_ac_k.size()) ? d.pres_ac_k[static_cast<size_t>(ng)] : kNoVec;
			const auto& qresK = ng < static_cast<int>(d.qres_ac_k.size()) ? d.qres_ac_k[static_cast<size_t>(ng)] : kNoVec;
			for (int i = 0; i < nb; ++i, ++outRow) {
				const int row = busRows[static_cast<size_t>(i)];
				const int bus = static_cast<int>(at(d.bus_entire_ac, row, 0, i + 1));
				double pg = 0.0, qg = 0.0;
				for (int j = 0; j < ngen; ++j)
					if (static_cast<int>(at(d.gen_entire_ac, genRows[static_cast<size_t>(j)], 0)) == bus) {
						pg += vat(d.pgen_ac_k[ng], j) * sAc;
						qg += vat(d.qgen_ac_k[ng], j) * sAc;
					}
				bool hasRes = false;
				double pres = 0.0, qres = 0.0;
				for (int j = 0; j < renewables.rows(); ++j) {
					if (static_cast<int>(renewables(j, 0)) == bus) {
						hasRes = true;
						pres += vat(presK, j) * sAc;
						qres += vat(qresK, j) * sAc;
					}
				}
				const double vm = std::sqrt(std::max(0.0, vat(d.vn2_ac_k[ng], i)));
				const double va = ng < static_cast<int>(d.theta_ac_k.size()) ? vat(d.theta_ac_k[ng], i) * kRadToDeg : 0.0;
				f << outRow + 1 << ',' << ng + 1 << ',' << bus << ',' << vm << ',' << va << ','
				  << at(d.bus_entire_ac, row, 2) << ',' << at(d.bus_entire_ac, row, 3) << ','
				  << pg << ',' << qg << ','
				  << (busCols >= 14 ? at(d.bus_entire_ac, row, 12) : 0.0) << ','
				  << (busCols >= 14 ? at(d.bus_entire_ac, row, 11) : 0.0) << ','
				  << hasRes << ',' << pres << ',' << qres << '\n';
			}
		}
	}
	// --- generators
	{
		auto f = open("opf_generators.csv");
		f << "opf_gen,grid,bus,pg_mw,qg_mvar,pmax_mw,pmin_mw,qmax_mvar,qmin_mvar\n";
		int outRow = 0;
		for (int ng = 0; ng < d.ngrids; ++ng) {
			const std::vector<int> genRows = gridRows(d.gen_entire_ac, 21, ng, d.ngens_ac);
			for (int j = 0; j < static_cast<int>(genRows.size()); ++j, ++outRow) {
				const int genRow = genRows[static_cast<size_t>(j)];
				f << outRow + 1 << ',' << ng + 1 << ',' << static_cast<int>(at(d.gen_entire_ac, genRow, 0)) << ','
				  << vat(d.pgen_ac_k[ng], j) * sAc << ',' << vat(d.qgen_ac_k[ng], j) * sAc << ','
				  << at(d.gen_entire_ac, genRow, 8) << ',' << at(d.gen_entire_ac, genRow, 9) << ','
				  << at(d.gen_entire_ac, genRow, 3) << ',' << at(d.gen_entire_ac, genRow, 4) << '\n';
			}
		}
	}
	// --- AC branches: from-end flows
	{
		auto f = open("opf_ac_branches.csv");
		f << "opf_branch,grid,from,to,p_mw,q_mvar,s_mva\n";
		const int cols = static_cast<int>(d.branch_entire_ac.cols());
		for (int r = 0; r < d.branch_entire_ac.rows(); ++r) {
			const int i = static_cast<int>(d.branch_entire_ac(r, 0));
			const int j = static_cast<int>(d.branch_entire_ac(r, 1));
			const int ng = static_cast<int>(d.branch_entire_ac(r, cols - 1));
			double p = 0.0, q = 0.0;
			if (ng >= 1 && ng <= static_cast<int>(d.pij_ac_k.size())) {
				p = at(d.pij_ac_k[ng - 1], i - 1, j - 1) * sAc;
				q = at(d.qij_ac_k[ng - 1], i - 1, j - 1) * sAc;
			}
			f << r + 1 << ',' << ng << ',' << i << ',' << j << ',' << p << ',' << q << ',' << std::hypot(p, q) << '\n';
		}
	}
	if (d.nbuses_dc <= 0) return;
	// --- DC buses, branches, converters
	{
		auto f = open("opf_dc_buses.csv");
		f << "opf_dc_bus,bus,vdc_pu,vmin_pu,vmax_pu\n";
		for (int i = 0; i < d.bus_dc.rows(); ++i)
			f << i + 1 << ',' << static_cast<int>(d.bus_dc(i, 0)) << ',' << std::sqrt(std::max(0.0, vat(d.vn2_dc_k, i))) << ','
			  << at(d.bus_dc, i, 12) << ',' << at(d.bus_dc, i, 11) << '\n';
	}
	{
		auto f = open("opf_dc_branches.csv");
		f << "opf_dc_branch,from,to,p_mw\n";
		for (int r = 0; r < d.branch_dc.rows(); ++r) {
			const int i = static_cast<int>(d.branch_dc(r, 0)), j = static_cast<int>(d.branch_dc(r, 1));
			f << r + 1 << ',' << i << ',' << j << ',' << at(d.pij_dc_k, i - 1, j - 1) * sDc * d.pol_dc << '\n';
		}
	}
	{
		auto f = open("opf_converters.csv");
		// vc_pu: voltage at the converter node; vdc_pu: voltage of its DC bus; modulation_index: 2 |v_M| / V_dc with the
		// peak phase voltage at the converter node (0 when a base voltage is missing)
		f << "opf_converter,dc_bus,ac_bus,grid,ps_mw,qs_mvar,vc_pu,vdc_pu,modulation_index\n";
		for (int i = 0; i < d.conv_dc.rows(); ++i) {
			const int dcBus = static_cast<int>(d.conv_dc(i, 0)) - 1;
			const double vc = std::sqrt(std::max(0.0, vat(d.v2c_dc_k, i)));
			const double vdc = std::sqrt(std::max(0.0, vat(d.vn2_dc_k, dcBus)));
			const double kvAc = at(d.conv_dc, i, 13), kvDc = dcBus >= 0 && dcBus < d.bus_dc.rows() ? at(d.bus_dc, dcBus, 9) : 0.0;
			const double m = (kvAc > 0.0 && kvDc > 0.0 && vdc > 0.0) ? 2.0 * std::sqrt(2.0 / 3.0) * kvAc * vc / (kvDc * vdc) : 0.0;
			f << i + 1 << ',' << static_cast<int>(d.conv_dc(i, 0)) << ',' << static_cast<int>(at(d.conv_dc, i, 1)) << ','
			  << static_cast<int>(at(d.conv_dc, i, 2)) << ',' << vat(d.ps_dc_k, i) * sDc << ',' << vat(d.qs_dc_k, i) * sDc << ','
			  << vc << ',' << vdc << ',' << m << '\n';
		}
	}
	std::cout << "[OPF] Result tables written to " << harmony_output::file("opf_*.csv") << "\n";
}
