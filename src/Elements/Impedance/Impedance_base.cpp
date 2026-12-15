/**
 * @file Impedance_base.cpp
 * @brief Implementation of Base class for passive impedance-type network elements.
 */
#include "Impedance_base.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// Power flow computation (calls AC or DC based on network type)
void Impedance_base::computePowerFlow(std::map<std::string, double>& branchData,
    std::map<std::string, double>& globalParams) const {
	string area = element_location.substr(0, 2); // Extract area code from element_location
    if ((area[0] == 'D' || area[0] == 'd') && (area[1] == 'C' || area[1] == 'c')) { // DC network
        branchData["x"] = 0.0;
        branchData["b"] = 0.0;
        branchData["grid"] = locationAreaNumber(element_location); // Example of setting grid based on element_location

        // Convert SymEngine expression to double
        complex<double> Y_00 = substitute_symbol(Y_matrix.get(0, 0), omega, 0);

        std::complex<double> Z_eq = std::complex<double>(1.0) / Y_00 / globalParams["DCZbase"];

        branchData["r"] = std::real(Z_eq);

        for (auto& [key, value] : element_OPF_info)
            branchData[key] = value;
    }
    else if ((area[0] == 'A' || area[0] == 'a') && (area[1] == 'c' || area[1] == 'C')) { // AC network
        int key = branchData.size();  // Unique branch identifier
        branchData["transformer"] = 0;
        branchData["tap"] = 1.0;
        branchData["shift"] = 0.0;
        branchData["c_rating_a"] = 1.0;
        branchData["grid"] = locationAreaNumber(element_location); // Example of setting grid based on element_location

        // Compute Y parameters at operational frequency
        std::complex<double> s = globalParams["omega"] * std::complex<double>(0, 1);

        // Convert SymEngine expression to double. Three-phase elements: positive-sequence self admittance
        // (conj(e+)^T Y_11 e+ / 3, e+ = [1, a^2, a]), equal to Y(0,0) for equal uncoupled phases.
        const int p = static_cast<int>(Y_matrix.nrows()) / 2;
        complex<double> Y_00 = substitute_symbol(Y_matrix.get(0, 0), omega, globalParams["omega"]);
        if (p > 1 && p % 3 == 0) {
            const std::complex<double> al = std::polar(1.0, 2.0 * M_PI / 3.0);
            const std::complex<double> rot[3] = { 1.0, al * al, al };
            Y_00 = 0.0;
            for (int i = 0; i < p; ++i)
                for (int k = 0; k < p; ++k)
                    Y_00 += std::conj(rot[i % 3]) * substitute_symbol(Y_matrix.get(i, k), omega, globalParams["omega"]) * rot[k % 3];
            Y_00 /= 3.0;   // as Element::fillOpfBranchFromY: parallel three-phase groups add up
        }

        if (Y_00 == std::complex<double>(0, 0)) {
            throw std::runtime_error("Y_matrix(0,0) is zero, division by zero error.");
        }

        std::complex<double> Z_eq = std::complex<double>(1.0) / Y_00 / globalParams["ACZbase"];

        branchData["r"] = std::real(Z_eq);
        branchData["x"] = std::imag(Z_eq);
        branchData["b"] = 0;

        for (auto& [key, value] : element_OPF_info)
            branchData[key] = value;
    }
    else {
        throw std::runtime_error("Invalid network type specified in global parameters.");
    }
}

