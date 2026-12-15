/**
 * @file Dynamic_device.cpp
 * @brief Eigen analysis, participation factors and state labels shared by the dynamic devices.
 */
#include "Dynamic_device.h"

#include "Solver/Helper_Functions/Differential_equations.h"
#include "ui/Visualization.h"

#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

Eigen::MatrixXd DynamicDevice::participationFactors(const Eigen::MatrixXd& A)
{
	Eigen::MatrixXcd V;                                    // right eigenvectors
	balancedEigenvalues(A, &V);
	const Eigen::MatrixXcd W = V.inverse();                // left eigenvectors (rows)
	const int n = static_cast<int>(A.rows());
	Eigen::MatrixXd P(n, n);
	for (int i = 0; i < n; ++i)
		for (int j = 0; j < n; ++j)
			P(i, j) = std::abs(V(i, j) * W(j, i));
	for (int j = 0; j < n; ++j) {
		const double col_sum = P.col(j).sum();
		if (col_sum > 0.0) P.col(j) /= col_sum;
	}
	return P;
}

std::vector<std::string> DynamicDevice::stateLabels() const
{
	std::vector<std::string> labels;
	for (int i = 0; i < A_.rows(); ++i) labels.push_back("x" + std::to_string(i + 1));
	return labels;
}

void DynamicDevice::checkStability() const
{
	const Eigen::VectorXcd ev = balancedEigenvalues(A_);
	// |Re| below 1e-6 1/s (a time constant of 11 days) is a zero eigenvalue (pure integrator, e.g. a DC-voltage
	// state with the DC voltage as an input): marginal, not stable. (The earlier test made that branch unreachable.)
	const double tol = 1e-6;
	const double re_max = ev.size() > 0 ? ev.real().maxCoeff() : -1.0;
	if (re_max > tol)
		std::cout << "System is UNSTABLE around this operating point.\n";
	else if (re_max >= -tol)
		std::cout << "System is MARGINALLY STABLE or needs further analysis.\n";
	else
		std::cout << "System is STABLE around this operating point.\n";
}

void DynamicDevice::printEigenvalues() const
{
	std::cout << "Eigenvalues:\n" << balancedEigenvalues(A_) << "\n";
}

void DynamicDevice::plotEigenvalues()
{
	const Eigen::VectorXcd ev = balancedEigenvalues(A_);
	std::vector<std::complex<double>> eigvals(ev.data(), ev.data() + ev.size());
	plot_eigenvalues_implot(eigvals, "Eigenvalues of " + deviceKind() + " " + element_symbol);
}

void DynamicDevice::plotParticipationFactors()
{
	const Eigen::MatrixXd P = participationFactors(A_);
	const Eigen::VectorXcd ev = balancedEigenvalues(A_);
	std::vector<std::string> mode_labels;
	for (int k = 0; k < ev.size(); ++k)
		mode_labels.push_back(std::to_string(ev(k).real()) + "+" + std::to_string(ev(k).imag()) + "j");
	plot_participation_factors_implot(matrixToVector(P), stateLabels(), mode_labels,
		"Participation Factors of " + deviceKind() + " " + element_symbol);
}
