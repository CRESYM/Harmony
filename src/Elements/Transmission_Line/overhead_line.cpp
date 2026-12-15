/**
 * @file overhead_line.cpp
 * @brief Implementation of Overhead transmission line with conductor bundle and ground-wire geometry.
 */
#include "overhead_line.h"

#include <algorithm>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


// Define constructors for Conductors
Overhead_Line::Conductors::Conductors(std::string organization, std::vector<int>& numbers, std::vector<double>& values_distances, double rc, double Rdc, double dsag, double dsb = 0, std::tuple<std::vector<double>, std::vector<double>> pos = { {},{} })
	: organization(organization), rc(rc), Rdc(Rdc), dsb(dsb), dsag(dsag) {
	if (numbers.size() == 1)
		number_bundles = numbers[0];
	else if (numbers.size() == 2) {
		number_bundles = numbers[0];
		number_conductors_bundle = numbers[1];
	}
	else { // illegal number of parameters
		throw std::invalid_argument("It is possible to add up to 2 arguments: number of conductor bundles and number of subconductors per bundle.");
		exit(2);
	}
	if (number_conductors_bundle < 1)
		number_conductors_bundle = 1;

	if (values_distances.size() == 2) {
		deltaXbc = values_distances[0]; ybc = values_distances[1];
		deltaYbc = 0; deltaTildeXbc = 0;
	}
	else if (values_distances.size() == 3) {
		deltaXbc = values_distances[0]; ybc = values_distances[1];
		deltaYbc = values_distances[2]; deltaTildeXbc = 0;
	}
	else if (values_distances.size() == 4) {
		deltaXbc = values_distances[0]; ybc = values_distances[1];
		deltaYbc = values_distances[2]; deltaTildeXbc = values_distances[3];
	}
	else {
		throw std::invalid_argument("Illegal number of distance parameters.");
		exit(2);
	}

	if (organization == "flat") {
		estimate_flat();
	}
	else if (organization == "vertical")
		estimate_vertical();
	else if (organization == "delta")
		estimate_delta();
	else if (organization == "concentric")
		estimate_concentric();
	else if (organization == "offset")
		estimate_offset();
	else if (organization == "absolute") {
		positions = pos;
		if (std::get<0>(positions).empty())
			throw std::invalid_argument("Organization \"absolute\" needs the bundle positions (JSON conductor \"positions\": "
				"[[x, y], ...], one per bundle, in m, before the sag correction).");
		if (std::get<0>(positions).size() != static_cast<size_t>(number_bundles)
			|| std::get<1>(positions).size() != static_cast<size_t>(number_bundles)) {
			throw std::invalid_argument("Incorrect absolute positions. Number of positions does not match the number of bundles.");
			exit(2);
		}
	}
	else {
		throw std::invalid_argument("Unknown conductor bundle organization.");
		exit(2);
	}

	std::vector<double> x;
	std::vector<double> y;
	std::tie(x, y) = positions;
	if (x.size() != static_cast<size_t>(number_bundles) || y.size() != static_cast<size_t>(number_bundles))
		throw std::invalid_argument("Organization \"" + organization + "\" gives " + std::to_string(x.size())
			+ " bundle positions for " + std::to_string(number_bundles) + " bundles.");

	std::vector<double> xsb;
	std::vector<double> ysb;
	std::tie(xsb, ysb) = bundle_position();

	std::vector<double> x_array;
	std::vector<double> y_array;

	for (int i = 0; i < number_bundles; ++i) {
		for (int j = 0; j < number_conductors_bundle; ++j) {
			x_array.push_back(x[i] + xsb[j]);
			y_array.push_back(y[i] + ysb[j] - 2.0 / 3.0 * dsag);
		}
	}

	positions = make_tuple(x_array, y_array);
}

//check definitions and calculate parameters
void Overhead_Line::Conductors::estimate_flat() {

	if (number_bundles == 2) {
		positions = { {-deltaXbc / 2, deltaXbc / 2}, {ybc, ybc} };
	}
	else if (number_bundles == 3) {
		positions = { {-deltaXbc, 0, deltaXbc}, {ybc, ybc, ybc} };
	}
	else if (number_bundles == 6) {
		positions = { {-deltaXbc, 0, deltaXbc, -deltaXbc, 0, deltaXbc}, {ybc, ybc, ybc, ybc + deltaYbc, ybc + deltaYbc, ybc + deltaYbc} };
	}
	else {
		throw std::invalid_argument("Invalid definition of flat conductor organization.");
		exit(2);
	}
}

void Overhead_Line::Conductors::estimate_vertical() {
	if (number_bundles == 3) {
		// lowest bundle at ybc (as for six bundles); it started one spacing higher, at ybc + deltaYbc
		std::vector<double> x;
		std::vector<double> y;
		for (int i = 0; i < number_bundles; ++i) {
			x.push_back(deltaXbc / 2);
			y.push_back(ybc + i * deltaYbc);
		}
		positions =  std::make_tuple(x, y);
	}
	else if (number_bundles == 6) {
		std::vector<double> x = { deltaXbc / 2, deltaXbc / 2, deltaXbc / 2, -deltaXbc / 2, -deltaXbc / 2, -deltaXbc / 2 };
		std::vector<double> y = { ybc, ybc + deltaYbc, ybc + 2 * deltaYbc, ybc, ybc + deltaYbc, ybc + 2 * deltaYbc };
		positions = std::make_tuple(x, y);
	}
	else {
		throw std::invalid_argument("Invalid definition of vertical conductor organization.");
		exit(2);
	}
}

void Overhead_Line::Conductors::estimate_delta() {
	if (number_bundles % 3 == 0) {
		if (number_bundles == 3) {
			// documented arrangement (manual figure, PSCAD 3H5): outer bundles at -deltaXbc and +deltaXbc,
			// the middle one raised by deltaYbc
			std::vector<double> x = { -deltaXbc, 0, deltaXbc };
			std::vector<double> y = { ybc, ybc + deltaYbc, ybc };
			positions = std::make_tuple(x, y);
		}
		else if (number_bundles == 6) {
			std::vector<double> x = { -deltaXbc / 2 - deltaTildeXbc, -deltaXbc / 2 - deltaTildeXbc / 2, -deltaXbc / 2,
									  deltaXbc / 2, deltaXbc / 2 + deltaTildeXbc / 2, deltaXbc / 2 + deltaTildeXbc };
			std::vector<double> y = { ybc, ybc + deltaYbc, ybc, ybc, ybc + deltaYbc, ybc };
			positions = std::make_tuple(x, y);
		}
		else {
			throw std::invalid_argument("Delta is defined for 3 or 6 bundles, not " + std::to_string(number_bundles) + ".");
		}
	}
	else {
		throw std::invalid_argument("Delta cannot be constructed from " + std::to_string(number_bundles) + " conductors.");
		exit(2);
	}
}

void Overhead_Line::Conductors::estimate_concentric() {
	if (number_bundles % 3 == 0) {
		if (number_bundles == 3) {
			std::vector<double> x = { -deltaTildeXbc, 0, 0 };
			std::vector<double> y = { ybc + deltaYbc, ybc, ybc + 2 * deltaYbc };
			positions = std::make_tuple(x, y);
		}
		else if (number_bundles == 6) {
			std::vector<double> x = { -deltaXbc / 2 - deltaTildeXbc, -deltaXbc / 2, -deltaXbc / 2,
									  deltaXbc / 2, deltaXbc / 2, deltaXbc / 2 + deltaTildeXbc };
			std::vector<double> y = { ybc + deltaYbc, ybc, ybc + 2 * deltaYbc,
									  ybc, ybc + 2 * deltaYbc, ybc + deltaYbc };
			positions = std::make_tuple(x, y);
		}
		else {
			throw std::invalid_argument("Concentric is defined for 3 or 6 bundles, not " + std::to_string(number_bundles) + ".");
		}
	}
	else {
		throw std::invalid_argument("Concentric cannot be constructed from " + std::to_string(number_bundles) + " conductors.");
		exit(2);
	}
}

void Overhead_Line::Conductors::estimate_offset() {
	if (number_bundles % 3 == 0) {
		if (number_bundles == 3) {
			// documented arrangement (manual figure, PSCAD 3LOffset): two bundles side by side at ybc,
			// deltaTildeXbc apart about the tower axis, the third above the first by deltaYbc.
			// (It was a copy of the concentric arrangement.)
			std::vector<double> x = { -deltaTildeXbc / 2, deltaTildeXbc / 2, -deltaTildeXbc / 2 };
			std::vector<double> y = { ybc, ybc, ybc + deltaYbc };
			positions = std::make_tuple(x, y);
		}
		else {
			// no documented double-circuit offset arrangement (it silently gave the concentric one)
			throw std::invalid_argument("Offset is defined for 3 bundles only, not " + std::to_string(number_bundles)
				+ "; use \"concentric\" or \"absolute\" positions.");
		}
	}
	else {
		throw std::invalid_argument("Offset cannot be constructed from " + std::to_string(number_bundles) + " conductors.");
		exit(2);
	}
}

std::tuple<std::vector<double>, std::vector<double>> Overhead_Line::Conductors::bundle_position() {
	// Ring of subconductors uses n_sb, not the number of phases.
	if (number_conductors_bundle <= 1) {
		return std::make_tuple(std::vector<double>{0}, std::vector<double>{0});
	}
	const int nsub = number_conductors_bundle;
	const double phi = 2.0 * M_PI / nsub;
	const double half = std::sin(phi / 2.0);
	if (std::abs(half) < 1e-18) {
		return std::make_tuple(std::vector<double>(static_cast<size_t>(nsub), 0.0),
			std::vector<double>(static_cast<size_t>(nsub), 0.0));
	}
	const double r = dsb / 2.0 / half;
	double phi_s = M_PI / 2.0;
	if (nsub % 2 == 0) {
		phi_s += phi / 2.0;
	}

	std::vector<double> xsb;
	std::vector<double> ysb;
	xsb.reserve(static_cast<size_t>(nsub));
	ysb.reserve(static_cast<size_t>(nsub));
	for (int i = 0; i < nsub; ++i) {
		xsb.push_back(r * std::cos(phi_s));
		ysb.push_back(r * std::sin(phi_s));
		phi_s += phi;
	}
	return std::make_tuple(xsb, ysb);
}

// Groundwires definition
Overhead_Line::Groundwires::Groundwires(int ng, std::vector<double>& values, double ybc, double mu_g = 1.0, std::tuple<std::vector<double>, std::vector<double>> pos = { {},{} })
	: ng(ng), mu_g(mu_g)
{
	if (ng <= 0) {
		positions = { {}, {} };
		return;
	}
	if (values.size() < 2) {
		throw std::invalid_argument("Illegal number of parameters. Need at least Rgdc and rg.");
	}
	Rgdc = values[0];
	rg = values[1];
	if (values.size() >= 3)
		dgsag = values[2];
	if (values.size() >= 4)
		deltaYg = values[3];
	if (values.size() >= 5)
		deltaXg = values[4];

	if (std::get<0>(pos).size() == static_cast<size_t>(ng)
		&& std::get<1>(pos).size() == static_cast<size_t>(ng)) {
		positions = pos;
		return;
	}
	if (values.size() < 4) {
		throw std::invalid_argument("Illegal number of parameters. Need at least 4 (Rgdc, rg, dgsag, DeltaYg); DeltaXg is optional.");
	}

	std::vector<double> x;
	std::vector<double> y;
	for (int i = 0; i < ng; i++) {
		x.push_back(deltaXg * (-(ng - 1.0) / 2 + i));
		y.push_back(deltaYg + ybc - 2.0 / 3.0 * dgsag);
	}
	positions = std::make_tuple(x, y);
}


Overhead_Line::Overhead_Line(const std::string& symbol, const std::string& location, double len, std::tuple<double, double, double> earth,
	std::tuple<std::string, std::vector<int>, std::vector<double>, double, double, double, double> conductor,
	std::tuple<int, std::vector<double>, double> groundwire,
	std::tuple<std::vector<double>, std::vector<double>> conductor_positions) : length(len), earthParameters(earth), Element(symbol, location, 1, 1) {

	conductors = std::make_unique<Conductors>(std::get<0>(conductor), std::get<1>(conductor), std::get<2>(conductor), std::get<3>(conductor), std::get<4>(conductor), std::get<5>(conductor), std::get<6>(conductor), conductor_positions);
	groundwires = std::make_unique<Groundwires>(std::get<0>(groundwire), std::get<1>(groundwire), conductors->ybc, std::get<2>(groundwire));

	// Calculate earth parameters
	RCP<const Basic> mu_earth = real_double(std::get<0>(earthParameters) * mu_0);
	RCP<const Basic> epsilon_earth = real_double(std::get<1>(earthParameters) * epsilon_0);
	RCP<const Basic> sigma_earth = real_double(1.0 / std::get<2>(earthParameters));

	// Initialize arrays
	std::vector<double> x_array;
	std::vector<double> y_array;
	std::vector<double> r_array;
	std::vector<double> rho_array;
	std::vector<double> mu_array;

	std::vector<double> x;
	std::vector<double> y;
	std::tie(x, y) = conductors->positions;

	
	for (int i = 0; i < conductors->number_bundles * conductors->number_conductors_bundle; ++i) {
		x_array.push_back(x[i]);
		y_array.push_back(y[i]);
		r_array.push_back(conductors->rc);
		rho_array.push_back(conductors->Rdc * 1e-3);
		mu_array.push_back(conductors->mu_rc * mu_0);
	}

	std::tie(x, y) = groundwires->positions;
	for (int i = 0; i < groundwires->ng; ++i) {
		x_array.push_back(x[i]);
		y_array.push_back(y[i]);
		r_array.push_back(groundwires->rg);
		rho_array.push_back(groundwires->Rgdc * 1e-3);
		mu_array.push_back(groundwires->mu_g * mu_0);
	}
	
	// Calculate the number of elements in the matrices
	int Num = conductors->number_bundles * conductors->number_conductors_bundle + groundwires->ng;
	Y = createZeroMatrix(Num, Num);
	P.resize(Num, Num);
	Z = createZeroMatrix(Num, Num);

	// depth of penetration
	RCP<const Basic> de = sqrt(div(integer(1), mul(mul(s, mu_earth), add(sigma_earth, mul(s, epsilon_earth))))); // de = sqrt(1/(jωμ(σ+jωε))) 
	
	// Loop over each phase and groundwire
	for (int iPhase = 0; iPhase < Num; ++iPhase) {
		double x_i = x_array[iPhase];
		double y_i = y_array[iPhase];
		double r_i = r_array[iPhase];
		double rho = rho_array[iPhase] * (M_PI * r_i * r_i);
		double mu = mu_array[iPhase];
		RCP<const Basic> m = sqrt(mul(s, real_double(mu / rho))); // m = sqrt(jωμ/ρ) as symbolic values
	
		for (int jPhase = 0; jPhase < Num; ++jPhase) {
			double x_j = x_array[jPhase];
			double y_j = y_array[jPhase];
			double Di_j = sqrt(pow((x_i - x_j), 2) + pow((y_i + y_j), 2)); // Dij = sqrt((xi - xj)² + (yi + yj)²)
			RCP<const Basic> tildeDi_j = sqrt(add(real_double(pow((x_i - x_j), 2)), pow(add(real_double(y_i + y_j), mul(integer(2), de)), integer(2)))); // D̃ij = sqrt((xi - xj)² + (yi + yj + 2de)²)
			double di_j = sqrt(pow((x_i - x_j), 2) + pow((y_i - y_j), 2)); // dij = sqrt((xi - xj)² + (yi - yj)²)
	
			if (iPhase != jPhase) {
				RCP<const Basic> Z0 = mul(mul(s, log(div(tildeDi_j, real_double(di_j)))), real_double(mu_0 / (2 * M_PI))); // Z0 = jω(μ0/2π)ln(D̃ij/dij)
				Z.set(iPhase, jPhase, add(Z.get(iPhase, jPhase), Z0)); // Zij = Zij + Z0
				P(iPhase, jPhase) = 1 / (2 * M_PI * epsilon_0) * log(Di_j / di_j); // Pij = 1/(2πε0)ln(Dij/dij)
			}
			else {
				double exp_help = 0.3179 * rho / (M_PI * r_i * r_i); // 0.3179ρ/(πri²)
				RCP<const Basic> Zi = div(mul(m, real_double(rho / (2 * M_PI * r_i))), tanh(mul(m, real_double(0.733 * r_i)))); // Zi = (1/(2πri)) mρ / tanh(0.733*ri*m)
				Zi = add(Zi, real_double(exp_help)); // Zi = Zi + 0.3179ρ/(πri²)
				RCP<const Basic> Z0 = mul(mul(s, log(div(tildeDi_j, real_double(r_i)))), real_double(mu_0 / (2 * M_PI))); // Z0 = jω(μ0/2π)ln(D̃ij/ri)
				Z.set(iPhase, jPhase, add(Z.get(iPhase, jPhase), add(Zi, Z0))); // Zij = Zij + Zi + Z0
				P(iPhase, jPhase) = 1 / (2 * M_PI * epsilon_0) * log(Di_j / r_i); // Pij = 1/(2πε0)ln(Dij/ri)
			}
		}
	}	
	
	// Kron: keep the first subconductor of each phase bundle (eliminates
	// extra subconductors and ground wires).
	const int nsb = std::max(conductors->number_conductors_bundle, 1);
	std::vector<int> cond_noElim;
	for (int i = 0; i < conductors->number_bundles; ++i) {
		cond_noElim.push_back(i * nsb);
	}
	if (nsb > 1) {
		for (int iPhase = 0; iPhase < conductors->number_bundles; ++iPhase) {
			int keep_idx = cond_noElim[iPhase];
			int start = iPhase * nsb + 1;
			int end = (iPhase + 1) * nsb - 1;
			for (int ic = start; ic <= end; ++ic) {
				for (int i = 0; i < Num; ++i) {
					Z.set(i, ic, sub(Z.get(i, ic), Z.get(i, keep_idx)));
					P(i, ic) -= P(i, keep_idx);
				}
				for (int j = 0; j < Num; ++j) {
					Z.set(ic, j, sub(Z.get(ic, j), Z.get(keep_idx, j)));
					P(ic, j) -= P(keep_idx, j);
				}
			}
		}
	}

	P = kron_reduction(P, cond_noElim);
	Z = kron_reduction(Z, cond_noElim);

	// Determine Y matrix. After Kron, size is the number of retained phase
	// conductors (number_bundles), not subconductors per bundle.
	const int n = static_cast<int>(cond_noElim.size());
	P = P.inverse();
	Y = createZeroMatrix(n, n);
	for (int i = 0; i < n; i++) {
		for (int j = 0; j < n; j++) {
			Y.set(i, j, mul(s, real_double(P(i, j))));
			if (i == j) {
				Y.set(i, j, add(Y.get(i, j), real_double(conductors->gc)));
			}
		}
	}

	Z.resize(n, n);
	P.resize(n, n);

	input_pins = n;
	output_pins = n;
	Y_matrix.resize(2 * n, 2 * n); // Resize Y_matrix in Element class
}

std::vector<std::vector<complex<double>>> Overhead_Line::compute_y_at_omega(double omega_rad)
{
	if (rationalLineAdmittance()) {
		// lumped port model (ladder / wideband) for the exact Nyquist count, see Element.h
		std::vector<std::vector<complex<double>>> Yr;
		if (rationalPortAdmittance(omega_rad, Yr) && static_cast<int>(Yr.size()) == 2 * static_cast<int>(Z.nrows()))
			return Yr;
	}
	double angular_frequency = finiteOmega(omega_rad);
	int n = Z.nrows();  // Size of the original matrices
	std::vector<std::vector<complex<double>>> Y_val_exact(2 * n);
	for (int i = 0; i < 2 * n; i++)
		Y_val_exact[i].resize(2 * n);

	Eigen::MatrixXcd Z_num = substitute_symbol(Z, omega, angular_frequency);
	Eigen::MatrixXcd Y_num = substitute_symbol(Y, omega, angular_frequency);

	// Step 2: Compute Gamma = sqrt(Z * Y) using Eigen's matrix square root
	Eigen::MatrixXcd ZY = Z_num * Y_num;  // Product of Z and Y
	Eigen::MatrixXcd Gamma = ZY.sqrt(); 

	// Step 3: Compute Yc = Z.inverse() * Gamma
	Eigen::MatrixXcd Z_inv = Z_num.inverse();  // Inverse of Z
	Eigen::MatrixXcd Yc = Z_inv * Gamma;  // Compute Yc

	// Step 4–5: Γl and E = exp(-Γl) only (Γ = principal root, so E decays). With exp(+Γl) the full
	// matrix lost about eps * exp(alpha_max l): a 1000 km line was wrong above about 50 kHz.
	//   coth(Γl) = (I + E²)(I - E²)^-1,  csch(Γl) = 2 E (I - E²)^-1  (functions of Γl, they commute).
	const Eigen::MatrixXcd Gamma_l = Gamma * length;
	const Eigen::MatrixXcd E = (-Gamma_l).exp();
	const Eigen::MatrixXcd E2 = E * E;
	const Eigen::MatrixXcd I_n = Eigen::MatrixXcd::Identity(n, n);
	const Eigen::MatrixXcd M_inv = (I_n - E2).inverse();

	// Step 6: Initialize the matrix blocks
	Eigen::MatrixXcd Y11 = Yc * (I_n + E2) * M_inv;  // Yc * coth(Γl)
	Eigen::MatrixXcd Y12 = -2.0 * Yc * E * M_inv;    // -Yc * csch(Γl)

	// Step 7: Fill in the Y parameters matrix
	for (int i = 0; i < Y11.rows(); ++i) {
		for (int j = 0; j < Y11.cols(); ++j) {
			Y_val_exact[i][j] = Y11(i, j);
			Y_val_exact[i][j + Y11.cols()] = Y12(i, j);
			Y_val_exact[i + Y11.rows()][j] = Y12(i, j);
			Y_val_exact[i + Y11.rows()][j + Y11.cols()] = Y11(i, j);
		}
	}

	return Y_val_exact;
}

void Overhead_Line::setShuntConductance(double gc)
{
	if (!(gc >= 0.0)) throw std::invalid_argument("overhead_line conductor gc must be >= 0 (S/m).");
	const double dg = gc - conductors->gc;
	if (dg == 0.0) return;
	for (unsigned i = 0; i < Y.nrows(); ++i)
		Y.set(i, i, add(Y.get(i, i), real_double(dg)));
	conductors->gc = gc;
}

void Overhead_Line::setTransposed()
{
	// Ideal transposition of a three-phase line (each phase in each position for a third of the length):
	// Z' and the potential coefficients become circulant with equal self and equal mutual terms, the means of
	// the untransposed ones. Y' = s P^-1 + gc follows from the averaged P.
	const int n = static_cast<int>(Z.nrows());
	if (n != 3)
		throw std::invalid_argument("overhead_line '" + element_symbol + "': \"transposed\" needs exactly three phases (has "
			+ std::to_string(n) + ").");
	RCP<const Basic> zs = div(add(add(Z.get(0, 0), Z.get(1, 1)), Z.get(2, 2)), integer(3));
	RCP<const Basic> zm = div(add(add(Z.get(0, 1), Z.get(0, 2)), Z.get(1, 2)), integer(3));
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			Z.set(i, j, i == j ? zs : zm);
	// Y = s P^-1 (+ gc on the diagonal): average P = (Y - gc) / s, invert, rebuild
	Eigen::Matrix3cd Pinv;
	const double w1 = 1.0;   // Y is linear in s: its coefficient is read at omega = 1 rad/s
	const Eigen::MatrixXcd Y1 = substitute_symbol(Y, omega, w1);
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			Pinv(i, j) = (Y1(i, j) - (i == j ? conductors->gc : 0.0)) / std::complex<double>(0.0, w1);
	const Eigen::Matrix3d Pm = Pinv.real().inverse();
	const double ps = Pm.trace() / 3.0, pm = (Pm(0, 1) + Pm(0, 2) + Pm(1, 2)) / 3.0;
	Eigen::Matrix3d Pt;
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			Pt(i, j) = i == j ? ps : pm;
	const Eigen::Matrix3d Ct = Pt.inverse();
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j) {
			RCP<const Basic> y = mul(s, real_double(Ct(i, j)));
			Y.set(i, j, i == j ? add(y, real_double(conductors->gc)) : y);
		}
}

void Overhead_Line::perUnitLength(Eigen::MatrixXd& Rp, Eigen::MatrixXd& Lp, Eigen::MatrixXd& Gp, Eigen::MatrixXd& Cp) const
{
    // Freeze the frequency-dependent Z'(jw), Y'(jw) at the fit frequency.
    const double w = 2.0 * M_PI * ladder_fit_hz_;
    const Eigen::MatrixXcd Zn = substitute_symbol(Z, omega, w);
    const Eigen::MatrixXcd Yn = substitute_symbol(Y, omega, w);
    Rp = Zn.real();
    Lp = Zn.imag() / w;
    Gp = Yn.real();
    Cp = Yn.imag() / w;
}

bool Overhead_Line::portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D) const
{
    Eigen::MatrixXd Rp, Lp, Gp, Cp;
    perUnitLength(Rp, Lp, Gp, Cp);
    // "line_model": "wideband" fits the frequency-dependent Z'(jw) (see Line_ladder.h)
    return linePortStateSpace(element_symbol, [this](double w) { return Eigen::MatrixXcd(substitute_symbol(Z, omega, w)); },
        Rp, Lp, Gp, Cp, length, A, B, C, D);
}

std::vector<std::vector<complex<double>>> Overhead_Line::compute_y_parameters(double frequency)
{
	const double omega = 2.0 * frequency * M_PI;
	const double omega_0 = nominal_omega_;   // network frequency of the dq transformation
	if (transformationActive() && isAcLocation() && !isMmcLocation()) {
		auto Y1 = compute_y_at_omega(omega - omega_0);
		auto Y2 = compute_y_at_omega(omega + omega_0);
		return apply_transformation(Y1, Y2);
	}
	auto Y = compute_y_at_omega(omega);
	if (transformationActive() && isDcLocation())
		return reduceDcY(Y);
	return Y;
}

void Overhead_Line::computePowerFlow(std::map<std::string, double>& branchData,
	std::map<std::string, double>& globalParams) const
{
	// DC lines: series R at a low frequency so shunt C does not dominate (as cables).
	const double f = isDcLocation() ? 1.0 : globalParams.at("omega") / (2.0 * M_PI);
	auto Y = const_cast<Overhead_Line*>(this)->compute_y_parameters(f);
	if (isDcLocation() && !transformationActive())
		Y = reduceDcY(Y);
	fillOpfBranchFromY(branchData, globalParams, Y);
}

