/**
 * @file Cable.cpp
 * @brief Implementation of Underground or aerial multi-conductor cable with layered geometry.
 */
#include "Cable.h"

#include <algorithm>
#include <cmath>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

/**
 * @brief Constructs a new Cable object.
 * @details This constructor initializes a cable element with its physical and electrical properties. It performs extensive calculations to model the cable's behavior, including impedance and admittance matrix computations using symbolic mathematics. The constructor handles various configurations, such as single-core, multi-layer cables, and multi-cable systems, and accounts for earth return path effects.
 *
 * @param symbol The unique identifier for the cable element.
 * @param location The location of the element within the circuit.
 * @param pins The number of connection pins for the element.
 * @param type_constructor The type of the cable (e.g., "underground").
 * @param configuration_constructor A string describing the cable's physical configuration.
 * @param length_constructor The length of the cable in meters.
 * @param earth A tuple containing the ground properties: relative permeability (μᵣ), relative permittivity (εᵣ), and resistivity (ρ) in Ωm.
 * @param conductors_constructor A map of conductor layers, where the key is a string identifier (e.g., "C1", "SC") and the value is a pointer to a Conductor object.
 * @param insulators_constructor A map of insulator layers, where the key is a string identifier (e.g., "I1") and the value is a pointer to an Insulator object.
 * @param positions_constructor A vector of (x, y) coordinate pairs specifying the position of each cable in a multi-cable system.
 */
Cable::Cable(const string& symbol, const std::string& location, int pins, const string& type_constructor,
	double length_constructor, std::tuple<double, double, double> earth, 
	std::map<string, Conductor*> conductors_constructor, std::map<string, Insulator*> insulators_constructor,
	std::vector<std::pair<double, double>> positions_constructor, bool eliminate_constructor)
	: Element(symbol, location, pins, pins), earth_parameters(earth),
	type(type_constructor), positions(positions_constructor), length(length_constructor),
	eliminate(eliminate_constructor)
{
	for (auto& [key, conductor] : conductors_constructor) {
		conductors[key].reset(conductor);
	}
	for (auto& [key, insulator] : insulators_constructor) {
		insulators[key].reset(insulator);
	}
    updateLayers();

    // Ground parameters
    double mu_g = std::get<0>(earth_parameters) * mu_0;     // ground permeability (relative * mu0)
    double epsilon_g = std::get<1>(earth_parameters) * epsilon_0; // ground permittivity
    double sigma_g = 1.0 / std::get<2>(earth_parameters);       // ground conductivity
    double rho_g = 1.0 / sigma_g;

    auto layer_keys = [](const auto& m, const std::vector<std::string>& preferred) {
        std::vector<std::string> keys;
        for (const auto& k : preferred) {
            if (m.find(k) != m.end())
                keys.push_back(k);
        }
        for (const auto& kv : m) {
            if (std::find(keys.begin(), keys.end(), kv.first) == keys.end())
                keys.push_back(kv.first);
        }
        return keys;
    };
    const auto conductor_keys = layer_keys(conductors, { "C1", "C2", "C3", "C4" });
    const auto insulator_keys = layer_keys(insulators, { "I1", "I2", "I3", "I4" });

    // Make sizes
    const size_t n_l = conductors.size(); // number of layers per cable
    const size_t n = positions.size();  // number of cables
    const int Num = static_cast<int>(n_l * n);

    // Prepare matrices (assume createZeroMatrix and DenseMatrix behave like before)
    Z = createZeroMatrix(Num, Num);
    P.resize(Num, Num);
    P.setZero(Num, Num);  // Eigen way to zero-initialize

    // -----------------------------
    // 1) Build series impedance for a single cable layer stack (Z[0:n_l-1,0:n_l-1])
    // -----------------------------
    int i_layer = 0;
    for (const auto& key : conductor_keys) {
        const auto& conductor = conductors.at(key);
        double r_i = conductor->ri;
        double r_o = conductor->ro;
        double mu_layer = conductor->permeability * mu_0;
        double rho = conductor->resistivity;

        // symbolic m = sqrt(s * mu / rho)
        RCP<const Basic> m = sqrt(mul(s, real_double(mu_layer / rho)));
        double delta_r = r_o - r_i;

        RCP<const Basic> Z_aa = real_double(0);
        RCP<const Basic> Z_bb = real_double(0);
        RCP<const Basic> Z_ab = real_double(0);

        if (r_i != 0) {
            // hollow conductor case
            RCP<const Basic> coth_term = coth(mul(m, real_double(delta_r)));
            Z_aa = sub(mul(real_double(rho / (2.0 * M_PI * r_i)), mul(m, coth_term)),
                real_double(rho / (2.0 * M_PI * r_i * (r_i + r_o))));
            Z_bb = add(mul(real_double(rho / (2.0 * M_PI * r_o)), mul(m, coth_term)),
                real_double(rho / (2.0 * M_PI * r_o * (r_i + r_o))));
        }
        else {
            // solid conductor
            RCP<const Basic> coth_approx = coth(mul(m, real_double(0.733 * r_o)));
            Z_bb = add(mul(real_double(rho / (2.0 * M_PI * r_o)), mul(m, coth_approx)),
                real_double(0.3179 * rho / (M_PI * r_o * r_o)));
        }
        // off-diagonal coupling inside conductor layers
        Z_ab = mul(mul(m, real_double(rho / (M_PI * (r_o + r_i)))),
            div(integer(1), sinh(mul(m, real_double(delta_r)))));

        // add computed elements into Z (diagonal and coupling with adjacent layer)
        Z.set(i_layer, i_layer, add(Z.get(i_layer, i_layer), Z_bb));
        if (i_layer > 0) {
            Z.set(i_layer, i_layer - 1, sub(Z.get(i_layer, i_layer - 1), Z_ab));
            Z.set(i_layer - 1, i_layer, sub(Z.get(i_layer - 1, i_layer), Z_ab));
            Z.set(i_layer - 1, i_layer - 1, add(Z.get(i_layer - 1, i_layer - 1), Z_aa));
        }

        ++i_layer;
    }

    // -----------------------------
    // 2) Shunt admittance: insulator contributions (P) and insulator impedances to Z
    //    add P_i to the submatrix P[0:insIndex, 0:insIndex].
    // -----------------------------
    int insIndex = 0;
    for (const auto& key : insulator_keys) {
        Insulator* ins = insulators.at(key).get();
        double r_i = ins->ri;
        double r_o = ins->ro;
        double mu_layer = ins->permeability * mu_0;
        double eps_layer = ins->permittivity * epsilon_0;

        RCP<const Basic> Z_i = mul(s, real_double(mu_layer / (2.0 * M_PI) * log(r_o / r_i)));
        double P_i = log(r_o / r_i) / (2.0 * M_PI * eps_layer);

        // diagonal addition to Z (insulator self impedance)
        Z.set(insIndex, insIndex, add(Z.get(insIndex, insIndex), Z_i));

        // P[0:insIndex, 0:insIndex] += P_i
        for (int r = 0; r <= insIndex; ++r) {
            for (int c = 0; c <= insIndex; ++c) {
                P(r, c) += P_i;
            }
        }

        ++insIndex;
    }

    // -----------------------------
    // 3) Expand the single-cable (n_l x n_l) block onto each cable's diagonal.
    //    Off-diagonal blocks stay zero here; mutual earth return is added below.
    // -----------------------------
    for (int i = 1; i < static_cast<int>(n); ++i) {
        for (int k = 0; k < static_cast<int>(n_l); ++k) {
            for (int l = 0; l < static_cast<int>(n_l); ++l) {
                Z.set((i * n_l) + k, (i * n_l) + l, Z.get(k, l));
                P((i * n_l) + k, (i * n_l) + l) = P(k, l);
            }
        }
    }

    // Earth return of the outer layers. Underground (y = depth): Wedepohl-Wilcox closed form of Pollaczek.
    // Aerial (y = height above ground): the overhead-line complex-depth (Deri-Semlyen) formula, as in
    // Overhead_Line, Z_g = s mu0/(2 pi) ln( sqrt(dx^2 + (y_i + y_j + 2 p)^2) / d ), p = 1/sqrt(s mu_g (sigma_g + s eps_g)).
    const bool aerial = (getType() == "aerial");
    RCP<const Basic> p_earth = sqrt(div(integer(1), mul(mul(s, real_double(mu_g)),
        add(real_double(sigma_g), mul(s, real_double(epsilon_g))))));
    auto aerialEarth = [&](double dx, double H, double d) -> RCP<const Basic> {
        RCP<const Basic> D = sqrt(add(real_double(dx * dx), pow(add(real_double(H), mul(integer(2), p_earth)), integer(2))));
        return mul(mul(s, real_double(mu_0 / (2.0 * M_PI))), log(div(D, real_double(d))));
    };

    // Self earth-return on the outer layer of each cable (H = 2 y_i).
    if (n_l > 0 && n > 0) {
        RCP<const Basic> m_g = sqrt(mul(s, real_double(mu_g / rho_g)));
        double d_outer = 0.0;
        for (const auto& cPair : conductors) d_outer = std::max(d_outer, cPair.second->ro);
        for (const auto& iPair : insulators) d_outer = std::max(d_outer, iPair.second->ro);
        const int outer = static_cast<int>(n_l) - 1;
        for (int i = 0; i < static_cast<int>(n); ++i) {
            const double H = 2.0 * positions[i].second;
			const double gamma_earth = std::exp(gamma_num);
            RCP<const Basic> Z_g = aerial ? aerialEarth(0.0, H, d_outer)
                : mul(mul(s, real_double(mu_g / (2.0 * M_PI))),
                sub(sub(real_double(0.5),
                    log(mul(m_g, real_double(gamma_earth * d_outer / 2.0)))),
                    mul(m_g, real_double(2.0 * H / 3.0))));
            const int idx = i * static_cast<int>(n_l) + outer;
            Z.set(idx, idx, add(Z.get(idx, idx), Z_g));
        }
    }

    // Mutual earth-return between cables (outer layer only, j > i).
    for (int i = 0; i < static_cast<int>(n); ++i) {
        for (int j = i + 1; j < static_cast<int>(n); ++j) {
            RCP<const Basic> m_g = sqrt(mul(s, real_double(mu_g / rho_g)));
            double H = positions[i].second + positions[j].second;
            double dx = positions[i].first - positions[j].first;
            double dy = positions[i].second - positions[j].second;
            double d_ij_num = sqrt(dx * dx + dy * dy);

            const double gamma_earth = std::exp(gamma_num);
            RCP<const Basic> Z_g = aerial ? aerialEarth(dx, H, d_ij_num)
                : mul(mul(s, real_double(mu_g / (2.0 * M_PI))),
                sub(sub(real_double(0.5),
                    log(mul(m_g, real_double(gamma_earth * d_ij_num / 2.0)))),
                    mul(m_g, real_double(2.0 * H / 3.0))));

            // Add mutual Zg to the last layer entry of each cable (index = (i*n_l + n_l - 1))
            int idx_i = i * n_l + static_cast<int>(n_l) - 1;
            int idx_j = j * n_l + static_cast<int>(n_l) - 1;
            Z.set(idx_i, idx_j, add(Z.get(idx_i, idx_j), Z_g));
            Z.set(idx_j, idx_i, add(Z.get(idx_j, idx_i), Z_g));
        }
    }

    // -----------------------------
    // 4) Loop -> conductor quantities for core/sheath/armor (0-based layer indices):
    //    Z_cond = A^T Z_loop A with A lower triangular ones, i.e. column (row) j of each block becomes the
    //    suffix sum of columns (rows) j..n_l-1. Summing from the outside in, each column adds only its
    //    already summed neighbor (adding every outer column again double-counted for >= 3 layers).
    // -----------------------------
    for (int k = 0; k < static_cast<int>(n); ++k) {
        for (int l = 0; l < static_cast<int>(n); ++l) {
            for (int i = static_cast<int>(n_l) - 2; i >= 0; --i) {
                for (int p = 0; p < static_cast<int>(n_l); ++p) {
                    Z.set(l * n_l + p, k * n_l + i, add(Z.get(l * n_l + p, k * n_l + i),
                        Z.get(l * n_l + p, k * n_l + i + 1)));
                }
            }

            for (int i = static_cast<int>(n_l) - 2; i >= 0; --i) {
                for (int p = 0; p < static_cast<int>(n_l); ++p) {
                    Z.set(k * n_l + i, l * n_l + p, add(Z.get(k * n_l + i, l * n_l + p),
                        Z.get(k * n_l + i + 1, l * n_l + p)));
                }
            }
        }
    }

    // -----------------------------
    // 5) Aerial cables: potential coefficients of the outer surfaces through the air to the earth
    //    (image method, P_ij = ln(D'_ij / d_ij) / (2 pi eps0), self: ln(2 y_i / r_outer)). A buried cable's
    //    outer surface is at earth potential: no term. (The term was added for "underground"; it cancels
    //    when the outer layers are eliminated, so only "eliminate": false results change.)
    // -----------------------------
    if (aerial) {
        for (int i = 0; i < static_cast<int>(n); ++i) {
            for (int j = 0; j < static_cast<int>(n); ++j) {
                double H = positions[i].second + positions[j].second;
                double x = std::abs(positions[i].first - positions[j].first);
                double y = std::abs(positions[i].second - positions[j].second);

                double D1, D2;
                if (i == j) {
                    double max_conductor_radius = 0.0;
                    for (const auto& cPair : conductors) max_conductor_radius = std::max(max_conductor_radius, cPair.second->ro);
                    double max_insulator_radius = 0.0;
                    for (const auto& iPair : insulators) max_insulator_radius = std::max(max_insulator_radius, iPair.second->ro);
                    D1 = std::max(max_conductor_radius, max_insulator_radius);
                    D2 = H;
                }
                else {
                    D1 = sqrt(x * x + y * y);
                    D2 = sqrt(x * x + H * H);
                }

                double P_ij = log(D2 / D1) / (2.0 * M_PI * epsilon_0);
                // Add P_ij to the n_l x n_l block for cables i and j
                for (int k = i * n_l; k < (i + 1) * n_l; ++k) {
                    for (int l = j * n_l; l < (j + 1) * n_l; ++l) {
                        P(k, l) += P_ij;
                    }
                }
            }
        }
    }

    // -----------------------------
    // 6) Kron reduction: keep core indices [0, n_l, 2 n_l, ...] when eliminate is set.
    //    Otherwise retain every layer.
    // -----------------------------
    std::vector<int> cond_noElim;
    if (eliminate) {
        for (int idx = 0; idx < static_cast<int>(n); ++idx) {
            cond_noElim.push_back(idx * static_cast<int>(n_l));
        }
        P = kron_reduction(P, cond_noElim);
        Z = kron_reduction(Z, cond_noElim);
    }

    Eigen::LLT<Eigen::MatrixXd> llt(P);
    if (llt.info() != Eigen::Success || !P.allFinite())
        throw std::invalid_argument("Cable '" + element_symbol + "': the potential-coefficient matrix is not positive "
            "definite (check the insulator radii and permittivities, and that every conductor layer is covered by an "
            "insulator layer).");
    MatrixXd P_inv = llt.solve(Eigen::MatrixXd::Identity(P.rows(), P.cols()));
    const int final_size = Z.nrows();
    Y = createZeroMatrix(Z.nrows(), Z.ncols());
    for (int r = 0; r < Y.nrows(); ++r) {
        for (int c = 0; c < Y.ncols(); ++c) {
            Y.set(r, c, mul(s, real_double(P_inv(r, c))));
        }
    }

    input_pins = final_size;
    output_pins = final_size;
    Y_matrix = createZeroMatrix(2 * final_size, 2 * final_size);
}

std::vector<std::vector<complex<double>>> Cable::compute_y_at_omega(double omega_rad)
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
    // matrix lost about eps * exp(alpha_max l) and long lines gave wrong Y at high frequency.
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

void Cable::perUnitLength(Eigen::MatrixXd& Rp, Eigen::MatrixXd& Lp, Eigen::MatrixXd& Gp, Eigen::MatrixXd& Cp) const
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

bool Cable::portStateSpace(Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D) const
{
    Eigen::MatrixXd Rp, Lp, Gp, Cp;
    perUnitLength(Rp, Lp, Gp, Cp);
    // "line_model": "wideband" fits the frequency-dependent Z'(jw) (see Line_ladder.h)
    return linePortStateSpace(element_symbol, [this](double w) { return Eigen::MatrixXcd(substitute_symbol(Z, omega, w)); },
        Rp, Lp, Gp, Cp, length, A, B, C, D);
}

std::vector<std::vector<complex<double>>> Cable::compute_y_parameters(double frequency)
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

void Cable::computePowerFlow(std::map<std::string, double>& branchData,
	std::map<std::string, double>& globalParams) const
{
	// DC cables: series R at a low frequency so shunt C does not dominate.
	const double f = isDcLocation() ? 1.0 : globalParams.at("omega") / (2.0 * M_PI);
	auto Y = const_cast<Cable*>(this)->compute_y_parameters(f);
	if (isDcLocation() && !transformationActive())
		Y = reduceDcY(Y);
	fillOpfBranchFromY(branchData, globalParams, Y);
}

void Cable::updateLayers() {
	// Core: nominal area -> equivalent resistivity of the solid/hollow tube.
	if (Conductor* conductor = getConductor("C1")) {
		double area = conductor->area;
		if (area != 0) {
			conductor->resistivity = (conductor->resistivity * M_PI * pow(conductor->ro, 2) / area);
		}
	}

	// Wire screen SC merged into the sheath C2 (after the loop over the map: the merge erases "SC").
	if (getConductor("SC") != nullptr) {
		auto conductorSC = getConductor("SC");
		auto conductorC2 = getConductor("C2");

		if (conductorSC && conductorC2) {
			if (conductorSC->area != 0) {
				conductorC2->ri = sqrt(pow(conductorSC->ro, 2) - conductorSC->area / M_PI);
			}
			else {
				conductorC2->ri = conductorSC->ri;
			}

			// The sheath annulus (area A_C2, rho_C2) is replaced by the area A_C2 rho_SC / rho_C2 of screen
			// material, so the merged tube has the screen's resistivity: its DC resistance is then that of
			// screen and sheath in parallel, rho_SC / (A_SC + A_C2 rho_SC / rho_C2).
			double c2OuterRadius = sqrt((pow(conductorC2->ro, 2) - pow(conductorSC->ro, 2)) *
				conductorSC->resistivity / conductorC2->resistivity + pow(conductorSC->ro, 2));
			conductorC2->ro = c2OuterRadius;
			conductorC2->resistivity = conductorSC->resistivity;

			// Remove the SC conductor
			removeConductor("SC");

			// Change Insulator 1
			if (getInsulator("I1") == nullptr)
				throw std::invalid_argument("Cable '" + element_symbol + "': a screen layer SC needs the insulator I1.");
			getInsulator("I1")->ro = conductorC2->ri;
			auto insulatorI2 = getInsulator("I2");

			// Change Insulator 2 if present
			if (insulatorI2 != nullptr) {
				double x = log(insulatorI2->ro / conductorC2->ro) / log(insulatorI2->ro / insulatorI2->ri);
				insulatorI2->ri = conductorC2->ro;
				insulatorI2->permittivity *= x; // Using 'permittivity' for dielectric constant
				insulatorI2->permeability /= x; // Assuming 'permeability' is the member representing permeability
			}

		}
		else {
			throw std::invalid_argument("There must be present sheath together with screen layer.");

		}
	}

	// Once per cable, after any screen merge. The conductor loop above must not
	// repeat this: a three-layer cable would otherwise cube the correction.
	if (getInsulator("I1") && getInsulator("I1")->a != 0) {
		// Screen thicknesses shrink the insulation radii. Permittivity is rescaled
		// so the original radii keep the same capacitance: ε *= ln(ro/ri)/ln(b/a).
		double x = log(getInsulator("I1")->ro / getInsulator("I1")->ri) / log(getInsulator("I1")->b / getInsulator("I1")->a);
		getInsulator("I1")->permittivity *= x;
	}
}

void Cable::printElementValues() {
	std::cout << "Cable Element Values:" << std::endl;
	std::cout << "Type: " << type << std::endl;
	std::cout << "Length: " << length << " meters" << std::endl;
	std::cout << "Earth Parameters (mu_r, epsilon_r, rho [Omega m]): (" 
		<< std::get<0>(earth_parameters) << ", "
		<< std::get<1>(earth_parameters) << ", "
		<< std::get<2>(earth_parameters) << ")" << std::endl;
	std::cout << "Conductors:" << std::endl;
	for (const auto& pair : conductors) {
		const std::string& key = pair.first;
		const auto& conductor = pair.second;
		std::cout << "  " << key << ": "
			<< "ri = " << conductor->ri << " m, "
			<< "ro = " << conductor->ro << " m, "
			<< "resistivity = " << conductor->resistivity << " Omega m, "
			<< "permeability = " << conductor->permeability << ", "
			<< "area = " << conductor->area << " m^2" << std::endl;
	}
	std::cout << "Insulators:" << std::endl;
	for (const auto& pair : insulators) {
		const std::string& key = pair.first;
		const auto& insulator = pair.second;
		std::cout << "  " << key << ": "
			<< "ri = " << insulator->ri << " m, "
			<< "ro = " << insulator->ro << " m, "
			<< "permittivity = " << insulator->permittivity << ", "
			<< "permeability = " << insulator->permeability;
		if (insulator->a != 0 || insulator->b != 0) {
			std::cout << ", a = " << insulator->a << " m, b = " << insulator->b << " m";
		}
		std::cout << std::endl;
	}
	std::cout << "Positions of Cables:" << std::endl;
	for (size_t i = 0; i < positions.size(); ++i) {
		std::cout << "  Cable " << i + 1 << ": (x = " << positions[i].first << " m, y = " << positions[i].second << " m)" << std::endl;
	}
}
