/**
 * @file Element.cpp
 * @brief Implementation of Abstract base class for all electrical network components.
 */
#include "Element.h"
#include "network/Bus.h"
#include "ui/Visualization.h"
#include "core/Output_paths.h"

#include <symengine/lambda_double.h>

#include <algorithm>
#include <stdexcept>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


/**
 * @brief Destructor for the Element class.
 */
Element::~Element() {}

bool Element::isAcLocation() const {
	if (element_location.size() < 2) return false;
	const char a = element_location[0], c = element_location[1];
	return (a == 'A' || a == 'a') && (c == 'C' || c == 'c');
}

bool Element::isDcLocation() const {
	if (element_location.size() < 2) return false;
	const char d = element_location[0], c = element_location[1];
	return (d == 'D' || d == 'd') && (c == 'C' || c == 'c');
}

bool Element::isMmcLocation() const {
	return element_location.find('_') < element_location.length();
}

void Element::fillOpfBranchFromY(std::map<std::string, double>& branchData,
	std::map<std::string, double>& globalParams,
	const std::vector<std::vector<std::complex<double>>>& Y) const
{
	const int n = static_cast<int>(Y.size());
	if (n < 2 || (n % 2) != 0 || Y[0].size() != static_cast<size_t>(n))
		throw std::runtime_error("[OPF] " + element_symbol + " Y-matrix is not a square two-port.");
	const int p = n / 2;

	const bool dc = isDcLocation();
	std::complex<double> Y11 = Y[0][0];
	std::complex<double> Y12 = Y[0][static_cast<size_t>(p)];
	if (!dc && p > 1) {
		// Positive-sequence projection over the phase conductors (see Element.h).
		const std::vector<int> ph = opfPhaseConductors(p);
		if (ph.size() >= 3 && ph.size() % 3 == 0) {
			const std::complex<double> a = std::polar(1.0, 2.0 * M_PI / 3.0);
			const std::complex<double> rot[3] = { 1.0, a * a, a };
			auto project = [&](int r0, int c0) {
				std::complex<double> acc = 0.0;
				for (size_t i = 0; i < ph.size(); ++i)
					for (size_t j = 0; j < ph.size(); ++j)
						acc += std::conj(rot[i % 3]) * Y[static_cast<size_t>(r0 + ph[i])][static_cast<size_t>(c0 + ph[j])] * rot[j % 3];
				return acc / 3.0;
			};
			Y11 = project(0, 0);
			Y12 = project(0, p);
		}
	}
	if (std::abs(Y12) < 1e-18)
		throw std::runtime_error("[OPF] " + element_symbol + " series admittance Y12 is zero.");

	const double Zbase = dc ? globalParams.at("DCZbase") : globalParams.at("ACZbase");
	const std::complex<double> Zs = -std::complex<double>(1.0, 0.0) / Y12 / Zbase;
	const std::complex<double> Yend = Y11 + Y12;

	branchData["r"] = std::real(Zs);
	branchData["x"] = dc ? 0.0 : std::imag(Zs);
	branchData["b"] = dc ? 0.0 : 2.0 * std::imag(Yend) * Zbase;
	if (!dc) {
		branchData["transformer"] = 0;
		branchData["tap"] = 1.0;
		branchData["shift"] = 0.0;
		branchData["c_rating_a"] = 1.0;
		// Shunt of each end in per unit (the OPF itself uses b = b_fr + b_to).
		branchData["g_fr"] = std::real(Yend) * Zbase;
		branchData["b_fr"] = std::imag(Yend) * Zbase;
		branchData["g_to"] = std::real(Yend) * Zbase;
		branchData["b_to"] = std::imag(Yend) * Zbase;
	}
	if (element_location.size() >= 3)
		branchData["grid"] = locationAreaNumber(element_location);
	for (auto& [key, value] : element_OPF_info)
		branchData[key] = value;
}

std::vector<int> Element::opfPhaseConductors(int p) const
{
	std::vector<int> all(static_cast<size_t>(p));
	for (int i = 0; i < p; ++i) all[static_cast<size_t>(i)] = i;
	return all;
}

double Element::finiteOmega(double omega) {
	const double min_w = 1e-6;
	if (std::abs(omega) < min_w)
		return (omega < 0.0) ? -min_w : min_w;
	return omega;
}

// Bipolar loop two-port. Phase order is [end1 core0, end1 core1, end2 core0, end2 core1].
// V = V+ − V−, I = (I+ − I−)/2 with V+ = V/2, V− = −V/2:
//   T = [1/2, −1/2]^T at each end,  Y_eq = blkdiag(T,T)^T  Y  blkdiag(T,T).
std::vector<std::vector<complex<double>>> Element::reduceDcY(
	const std::vector<std::vector<complex<double>>>& Y) const {
	if (Y.size() == 2 && !Y[0].empty() && Y[0].size() == 2)
		return Y;
	if (Y.size() < 4 || Y[0].size() < 4 || (Y.size() % 2) != 0 || Y.size() != Y[0].size())
		return Y;
	const int n = static_cast<int>(Y.size()) / 2;
	auto mix = [&Y](int i0, int i1, int j0, int j1) {
		return (Y[i0][j0] + Y[i1][j1] - Y[i0][j1] - Y[i1][j0]) / 4.0;
	};
	std::vector<std::vector<complex<double>>> Ydc(2, std::vector<complex<double>>(2));
	Ydc[0][0] = mix(0, 1, 0, 1);
	Ydc[0][1] = mix(0, 1, n, n + 1);
	Ydc[1][0] = mix(n, n + 1, 0, 1);
	Ydc[1][1] = mix(n, n + 1, n, n + 1);
	return Ydc;
}

/**
 * @brief Attaches a bus to a specific terminal of the element.
 * @param bus Pointer to the Bus object to attach.
 * @param terminal The terminal number to which the bus is connected.
 */
void Element::attachBus(Bus* bus, int terminal) {
    connections[bus] = terminal;
}

/**
 * @brief Retrieves all buses connected to this element, in the order of its terminals (terminal 1 first).
 * @return A vector of pointers to the connected Bus objects.
 *
 * The connections are keyed by Bus*, so their own order is that of the heap addresses and can change from
 * run to run; callers take ends[0] as the from-bus of a branch (OPF branch tables, line models), which made
 * the OPF branch order and orientation run-dependent.
 */
std::vector<Bus*> Element::getBuses() {
    std::vector<std::pair<int, Bus*>> ends(connections.size());
    std::size_t k = 0;
    for (const auto& [bus, terminal] : connections) ends[k++] = { terminal, bus };
    std::stable_sort(ends.begin(), ends.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return a.second->getBusName() < b.second->getBusName();
    });
    std::vector<Bus*> buses;
    buses.reserve(ends.size());
    for (const auto& e : ends) buses.push_back(e.second);
    return buses;
}

/**
 * @brief Gets the other bus connected to the element, assuming it's a two-terminal element.
 * @param bus A pointer to one of the connected buses.
 * @return A pointer to the other connected bus, or nullptr if no other bus is found.
 */
Bus* Element::getOtherBus(Bus* bus) {
    for (std::map<Bus*, int>::iterator it = connections.begin(); it != connections.end(); ++it) {
        if (bus != it->first)
            return it->first;
    }
    return nullptr; // No other bus found
}

/**
 * @brief Computes the numerical Y-parameter matrix at a given frequency.
 * @param frequency The frequency in Hz for which to compute the Y-parameters.
 * @return A 2D vector of complex numbers representing the Y-parameter matrix.
 */
std::vector<std::vector<complex<double>>> Element::compute_y_parameters(double frequency) {
    const double angular_frequency = 2 * frequency * M_PI;
	const double omega_0 = nominal_omega_;   // network frequency of the dq transformation (default 50 Hz)

    bool is_ac = isAcLocation();
	bool is_dc = isDcLocation();
    bool is_mmc = isMmcLocation();

    if (transformationActive() && is_ac && !is_mmc) {
        std::vector<std::vector<complex<double>>> Y_val_exact1 = evaluateYMatrix(angular_frequency - omega_0);
        std::vector<std::vector<complex<double>>> Y_val_exact2 = evaluateYMatrix(angular_frequency + omega_0);
		vector<vector<complex<double>>> Y = apply_transformation(Y_val_exact1, Y_val_exact2);
		return Y;
    }
    else if (is_dc && transformationActive()) {
        return reduceDcY(evaluateYMatrix(angular_frequency));
    }
    else {
        return evaluateYMatrix(angular_frequency);
    }
}

struct Element::YLambdaCache {
	int rows = -1;
	int cols = -1;
	std::vector<RCP<const Basic>> exprs;
	std::vector<std::unique_ptr<SymEngine::LambdaComplexDoubleVisitor>> fns;
};

bool Element::rational_line_admittance_ = false;

struct Element::RationalYCache {
	bool tried = false, ok = false, modal = false;
	Eigen::MatrixXd A, B, C, D;
	Eigen::VectorXcd lambda;
	Eigen::MatrixXcd CV, ViB;
};

bool Element::rationalPortAdmittance(double omega_rad, std::vector<std::vector<complex<double>>>& Y) const {
	if (!rational_y_cache_) rational_y_cache_ = std::make_shared<RationalYCache>();
	RationalYCache& c = *rational_y_cache_;
	const std::complex<double> s(0.0, omega_rad);
	auto direct = [&](std::complex<double> sv) -> Eigen::MatrixXcd {
		Eigen::MatrixXcd M = -c.A.cast<std::complex<double>>();
		M.diagonal().array() += sv;
		return c.C * M.partialPivLu().solve(c.B.cast<std::complex<double>>()) + c.D;
	};
	if (!c.tried) {
		c.tried = true;
		c.ok = portStateSpace(c.A, c.B, c.C, c.D) && c.A.rows() > 0 && c.A.allFinite();
		if (c.ok && c.A.rows() > 40) {
			// modal form once (the ladder has distinct modes); checked against a direct solve
			Eigen::EigenSolver<Eigen::MatrixXd> es(c.A);
			if (es.info() == Eigen::Success) {
				const Eigen::MatrixXcd V = es.eigenvectors();
				Eigen::FullPivLU<Eigen::MatrixXcd> lu(V);
				if (lu.isInvertible()) {
					c.lambda = es.eigenvalues();
					c.CV = c.C * V;
					c.ViB = lu.solve(c.B.cast<std::complex<double>>());
					const std::complex<double> st(0.0, 2.0 * M_PI * 733.0);
					const Eigen::MatrixXcd ref = direct(st);
					const Eigen::VectorXcd d = (st - c.lambda.array()).inverse().matrix();
					const Eigen::MatrixXcd got = c.CV * d.asDiagonal() * c.ViB + c.D;
					c.modal = (got - ref).norm() <= 1e-6 * std::max(ref.norm(), 1e-300);
				}
			}
		}
	}
	if (!c.ok) return false;
	Eigen::MatrixXcd Ym;
	if (c.modal) {
		const Eigen::VectorXcd d = (s - c.lambda.array()).inverse().matrix();
		Ym = c.CV * d.asDiagonal() * c.ViB + c.D;
	}
	else
		Ym = direct(s);
	Y.assign(static_cast<size_t>(Ym.rows()), std::vector<complex<double>>(static_cast<size_t>(Ym.cols())));
	for (int i = 0; i < Ym.rows(); ++i)
		for (int j = 0; j < Ym.cols(); ++j) Y[static_cast<size_t>(i)][static_cast<size_t>(j)] = Ym(i, j);
	return true;
}

std::vector<std::vector<complex<double>>> Element::evaluateYMatrix(double omega_rad) {
	if (rational_line_admittance_ && hasDistributedModel() && Y_matrix.nrows() > 0) {
		std::vector<std::vector<complex<double>>> Yr;
		if (rationalPortAdmittance(omega_rad, Yr) && static_cast<int>(Yr.size()) == static_cast<int>(Y_matrix.nrows()))
			return Yr;
	}
	const int rows = static_cast<int>(Y_matrix.nrows());
	const int cols = static_cast<int>(Y_matrix.ncols());
	if (!y_lambda_cache_)
		y_lambda_cache_ = std::make_shared<YLambdaCache>();
	YLambdaCache& cache = *y_lambda_cache_;

	// Rebuild when the symbolic matrix was replaced or resized.
	bool rebuild = cache.rows != rows || cache.cols != cols;
	for (int i = 0; !rebuild && i < rows; ++i)
		for (int j = 0; j < cols; ++j)
			if (cache.exprs[static_cast<size_t>(i * cols + j)].get() != Y_matrix.get(i, j).get()) {
				rebuild = true;
				break;
			}
	if (rebuild) {
		cache.rows = rows;
		cache.cols = cols;
		cache.exprs.assign(static_cast<size_t>(rows * cols), RCP<const Basic>());
		cache.fns.clear();
		cache.fns.resize(static_cast<size_t>(rows * cols));
		for (int i = 0; i < rows; ++i)
			for (int j = 0; j < cols; ++j) {
				const size_t k = static_cast<size_t>(i * cols + j);
				cache.exprs[k] = Y_matrix.get(i, j);
				try {
					auto fn = std::make_unique<SymEngine::LambdaComplexDoubleVisitor>();
					fn->init({ omega }, *cache.exprs[k]);
					cache.fns[k] = std::move(fn);
				}
				catch (...) {
					cache.fns[k].reset(); // evaluated with subs() below
				}
			}
	}

	std::vector<std::vector<complex<double>>> Y(static_cast<size_t>(rows),
		std::vector<complex<double>>(static_cast<size_t>(cols)));
	const std::complex<double> w(omega_rad, 0.0);
	for (int i = 0; i < rows; ++i)
		for (int j = 0; j < cols; ++j) {
			const size_t k = static_cast<size_t>(i * cols + j);
			if (cache.fns[k]) {
				std::complex<double> out;
				cache.fns[k]->call(&out, &w);
				Y[static_cast<size_t>(i)][static_cast<size_t>(j)] = out;
			}
			else {
				map_basic_basic m;
				m[omega] = real_double(omega_rad);
				Y[static_cast<size_t>(i)][static_cast<size_t>(j)] = eval_complex_double(*subs(cache.exprs[k], m));
			}
		}
	return Y;
}

int Element::portStateCount() const {
    Eigen::MatrixXd A, B, C, D;
    return portStateSpace(A, B, C, D) ? static_cast<int>(A.rows()) : 0;
}

void Element::stampPortStateSpace(SymEngine::DenseMatrix& matrix, std::unordered_map<Bus*, int>& bus_indices,
    int location, std::map<Element*, std::vector<RCP<const Basic>>>& symbol_map)
{
    Eigen::MatrixXd A, B, C, D;
    if (!portStateSpace(A, B, C, D))
        throw std::runtime_error("[" + element_symbol + "] has no state-space port model.");
    const int n = static_cast<int>(A.rows());
    const int np = input_pins + output_pins;
    if (B.rows() != n || B.cols() != np || C.rows() != np || C.cols() != n || D.rows() != np || D.cols() != np)
        throw std::runtime_error("[" + element_symbol + "] state-space port model has inconsistent sizes.");

    // Global row of each port (node index + pin), or -1 for ground / unconnected.
    std::vector<int> portRow(static_cast<size_t>(np), -1);
    for (auto& [bus, terminal] : connections) {
        if (!bus || bus_indices.count(bus) == 0) continue;
        const int base = bus_indices[bus];
        if (terminal == 1)
            for (int p = 0; p < input_pins; ++p) portRow[static_cast<size_t>(p)] = base + p;
        else if (terminal == 2)
            for (int p = 0; p < output_pins; ++p) portRow[static_cast<size_t>(input_pins + p)] = base + p;
    }

    std::vector<RCP<const Basic>> xs;
    xs.reserve(static_cast<size_t>(n));
    for (int k = 0; k < n; ++k)
        xs.push_back(symbol("Xss_" + element_symbol + "_" + std::to_string(k)));

    auto lincomb = [&](const Eigen::RowVectorXd& coeffs) -> RCP<const Basic> {
        RCP<const Basic> e = zero;
        for (int j = 0; j < n; ++j)
            if (coeffs(j) != 0.0)
                e = add(e, mul(real_double(coeffs(j)), xs[static_cast<size_t>(j)]));
        return e;
    };
    const int rhs = static_cast<int>(matrix.ncols()) - 1;

    // State rows: dx_k/dt - sum_p B(k,p) v_p = sum_j A(k,j) x_j
    for (int k = 0; k < n; ++k) {
        const int row = location + k;
        matrix.set(row, row, one);
        for (int p = 0; p < np; ++p) {
            const int col = portRow[static_cast<size_t>(p)];
            if (col < 0 || B(k, p) == 0.0) continue;
            matrix.set(row, col, subSym(matrix.get(row, col), real_double(B(k, p))));
        }
        matrix.set(row, rhs, addSym(matrix.get(row, rhs), lincomb(A.row(k))));
    }
    // Node rows: conductances D in the matrix, state currents C x on the right-hand side.
    for (int p = 0; p < np; ++p) {
        const int r = portRow[static_cast<size_t>(p)];
        if (r < 0) continue;
        for (int q = 0; q < np; ++q) {
            const int c = portRow[static_cast<size_t>(q)];
            if (c < 0 || D(p, q) == 0.0) continue;
            matrix.set(r, c, addSym(matrix.get(r, c), real_double(D(p, q))));
        }
        if (n > 0)
            matrix.set(r, rhs, subSym(matrix.get(r, rhs), lincomb(C.row(p))));
    }
    symbol_map[this] = xs;
}

namespace {
// Per thread: compute_y_parameters_abc must not switch the element's transformation flag itself, as that
// would race when the exact Nyquist count evaluates frequencies in parallel.
thread_local int tl_abc_override = 0;
}

bool Element::transformationActive() const { return transformation && tl_abc_override == 0; }

std::vector<std::vector<complex<double>>> Element::compute_y_parameters_abc(double frequency) {
    struct Scope { Scope() { ++tl_abc_override; } ~Scope() { --tl_abc_override; } } scope;
    return compute_y_parameters(frequency);
}

/**
 * @brief Applies a transformation (e.g., abc to dq) to the admittance matrices.
 * @param Y1 The admittance matrix computed at angular frequency (omega - omega_0).
 * @param Y2 The admittance matrix computed at angular frequency (omega + omega_0).
 * @return The transformed 2D vector of complex numbers representing the Y-parameter matrix in the new frame.
 */
std::vector<std::vector<complex<double>>> Element::apply_transformation(std::vector<std::vector<complex<double>>>& Y1, std::vector<std::vector<complex<double>>>& Y2) {
    return apply_park_A0(Y1, Y2);
}

/**
 * @brief Prints the symbolic Y-parameter matrix of the element to the console.
 */
void Element::printElementValues() {
    std::cout << "Element : " << getElementSymbol() << std::endl;
    std::cout << "Y matrix symbolic entries: " << endl; 
    for (int i = 0; i < Y_matrix.nrows(); i++) {
        for (int j = 0; j < Y_matrix.ncols(); j++) {
            std::cout << simplify(Y_matrix.get(i, j))->__str__() << " "; 
        }
        std::cout << std::endl;
    }
}

/**
 * @brief Writes the Y-parameter matrix to a CSV file over a specified frequency range.
 * @param start_frequency The starting frequency for the sweep.
 * @param end_frequency The ending frequency for the sweep.
 * @param number_of_points The number of frequency points to compute and write.
 */
void Element::writeFile(double start_frequency, double end_frequency, int number_of_points) {
    std::ofstream myfile;
    myfile.open(harmony_output::file(element_symbol + ".csv"));
    harmony_output::applyCsvPrecision(myfile);

    // Print the Y-parameters in file
    // Use (N-1) so the last sample is exactly end_frequency (log-spaced).
    const int n = std::max(number_of_points, 2);
    const double gap = std::pow(10.0,
        (std::log10(end_frequency) - std::log10(start_frequency)) / (n - 1));
    double frequency = start_frequency;
    for (int p = 0; p < n; p++) {
        std::vector<std::vector<complex<double>>> Y = compute_y_parameters(frequency);
        
        // write in file (sizes of the evaluated matrix: dq after Park is smaller than the abc Y_matrix)
        myfile << frequency << ",";
        for (size_t i = 0; i < Y.size(); ++i) {
            for (size_t j = 0; j < Y[i].size(); ++j) {
                myfile << Y[i][j].real() << "+1i*(" << Y[i][j].imag() << "),";
            }
        }
        myfile << "\n";

        frequency = frequency * gap; // increase frequency
    }
    
    myfile.close();
}

void Element::writeFile(const std::vector<double>& frequencies) {
    std::ofstream myfile(harmony_output::file(element_symbol + ".csv"));
    harmony_output::applyCsvPrecision(myfile);
    for (double frequency : frequencies) {
        std::vector<std::vector<complex<double>>> Y = compute_y_parameters(frequency);
        myfile << frequency << ",";
        for (size_t i = 0; i < Y.size(); ++i) {
            for (size_t j = 0; j < Y[i].size(); ++j) {
                myfile << Y[i][j].real() << "+1i*(" << Y[i][j].imag() << "),";
            }
        }
        myfile << "\n";
    }
}

/**
 * @brief Generates data and triggers a Bode plot for the Y-parameter matrix.
 * @param start_frequency The starting frequency for the plot.
 * @param end_frequency The ending frequency for the plot.
 * @param number_of_points The number of points to plot across the frequency range.
 */
void Element::plotYParameters(double start_frequency, double end_frequency, int number_of_points) {
    const int n = std::max(number_of_points, 2);
    std::vector<double> frequencies;
    // Sizes of the evaluated matrix (dq after Park is smaller than the abc Y_matrix).
    const std::vector<std::vector<complex<double>>> Y0 = compute_y_parameters(start_frequency);
    const int rows = static_cast<int>(Y0.size());
    const int cols = rows > 0 ? static_cast<int>(Y0[0].size()) : 0;
    std::vector<std::vector<double>> magnitudes(n, std::vector<double>(static_cast<size_t>(rows * cols), 0.0));
    std::vector<std::vector<double>> phases(n, std::vector<double>(static_cast<size_t>(rows * cols), 0.0));
    std::vector<std::string> labels;
    const double gap = std::pow(10.0,
        (std::log10(end_frequency) - std::log10(start_frequency)) / (n - 1));
    double frequency = start_frequency;
    for (int p = 0; p < n; p++) {
        frequencies.push_back(frequency);
        std::vector<std::vector<complex<double>>> Y = compute_y_parameters(frequency);

        for (int i = 0; i < rows && i < static_cast<int>(Y.size()); ++i) {
            for (int j = 0; j < cols && j < static_cast<int>(Y[i].size()); ++j) {
                double magnitude = 20 * log10(std::abs(Y[i][j]));
                double phase = std::arg(Y[i][j]) * 180.0 / M_PI; // Convert to degrees

                magnitudes[p][cols * i + j] = magnitude;
                phases[p][cols * i + j] = phase;
            }
        }
        frequency *= gap; // increase frequency
    }

    // Making labels
    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < cols; ++j) {
            labels.push_back("Y_{" + to_string(i+1) + to_string(j+1) + "}");
        }
    }

    bode_plot_implot(frequencies, magnitudes, phases, labels, "Y-Parameters of " + element_symbol);
}