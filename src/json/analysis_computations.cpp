/**
 * @file analysis_computations.cpp
 * @brief equivalent_impedance, eigen_analysis and certificate JSON computations.
 */
#include "analysis_computations.h"

#include "Elements/Element.h"
#include "Elements/Converter/Converter.h"
#include "core/Output_paths.h"
#include "Solver/Helper_Functions/Differential_equations.h"
#include "Solver/Certificate/Device_gate.h"
#include "Solver/Certificate/Stability_certificate.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace analysis_computations {

namespace {

FrequencyRange rangeFrom(const JSON& calc, const JSON& simCfg, FrequencyRange fallback) {
	JSON j = calc.value("frequency_range", simCfg.value("frequency_range", JSON::object()));
	FrequencyRange r = fallback;
	r.start = j.value("start", r.start);
	r.end = j.value("end", r.end);
	if (j.contains("step") && j.at("step").is_number()) {
		const double step = j.at("step").get<double>();
		if (step > 0.0 && r.end >= r.start)
			r.points = static_cast<int>((r.end - r.start) / step) + 1;
	}
	else if (j.contains("points") && j.at("points").is_number_integer()) {
		r.points = j.at("points").get<int>();
	}
	r.points = std::max(r.points, 2);
	return r;
}

double logPoint(const FrequencyRange& r, int k) {
	if (r.start <= 0.0 || r.end <= 0.0)
		return r.start + k * (r.end - r.start) / (r.points - 1);
	return r.start * std::pow(r.end / r.start, static_cast<double>(k) / (r.points - 1));
}

void writeMatrixRow(std::ofstream& f, double freq, const Eigen::MatrixXcd& M) {
	f << freq << ",";
	for (int i = 0; i < M.rows(); ++i)
		for (int j = 0; j < M.cols(); ++j)
			f << M(i, j).real() << "+1i*(" << M(i, j).imag() << "),";
	f << "\n";
}

/** Solve the operating point and build A, B, C, D for state-space devices. */
bool linearize(Element* elem, const std::string& id) {
	try {
		if (auto* dev = dynamic_cast<DynamicDevice*>(elem)) {
			dev->solveEquilibrium();
			dev->computeABCD();
			return true;
		}
	}
	catch (const std::exception& ex) {
		std::cerr << "[analysis] '" << id << "' linearisation failed: " << ex.what() << std::endl;
	}
	return false;
}

bool isStateSpaceDevice(Element* elem) {
	return dynamic_cast<DynamicDevice*>(elem) != nullptr;
}

Eigen::MatrixXd stateMatrix(Element* elem) {
	if (auto* dev = dynamic_cast<DynamicDevice*>(elem)) return dev->getA();
	return Eigen::MatrixXd();
}

std::vector<std::string> stateNames(Element* elem, int n) {
	std::vector<std::string> names;
	if (auto* dev = dynamic_cast<DynamicDevice*>(elem))
		names = dev->stateLabels();
	if (static_cast<int>(names.size()) != n) {
		names.clear();
		for (int i = 0; i < n; ++i)
			names.push_back("x" + std::to_string(i + 1));
	}
	return names;
}

std::string csvField(const std::string& s) {
	if (s.find_first_of(",\"") == std::string::npos)
		return s;
	std::string out = "\"";
	for (char c : s) { if (c == '"') out += '"'; out += c; }
	return out + "\"";
}

std::vector<std::pair<std::string, Element*>> selectDevices(const JSON& calc, Network& network) {
	std::vector<std::pair<std::string, Element*>> out;
	const std::string only = calc.value("component_id", std::string());
	for (const auto& [id, elem] : network.getElements()) {
		if (!elem) continue;
		if (!only.empty() && id != only) continue;
		if (only.empty() && !isStateSpaceDevice(elem)) continue;
		out.emplace_back(id, elem);
	}
	if (!only.empty() && out.empty())
		throw std::invalid_argument("component '" + only + "' not found.\n");
	return out;
}

} // namespace

void throwIfLinearisationFailed(const std::vector<std::string>& failed, const std::string& study) {
	if (failed.empty()) return;
	std::string ids;
	for (const auto& id : failed) ids += (ids.empty() ? "" : ", ") + id;
	throw std::runtime_error(study + ": no operating point or linearisation for " + ids + " (see the messages above)");
}


void runEquivalentImpedance(const JSON& calc, Network& network, const JSON& simCfg) {
	const FrequencyRange range = rangeFrom(calc, simCfg, FrequencyRange{});
	if (network.is_area_empty())
		network.add_areas();
	// The port matrices are cut at converter/plant terminals: without any there is nothing to compute.
	bool anyPort = false;
	for (auto* grids : { &network.get_ac_grids(), &network.get_dc_grids() })
		for (const auto& [gname, sub] : *grids) { (void)gname; anyPort = anyPort || (sub && !sub->getOutputs().empty()); }
	if (!anyPort) {
		if (calc.contains("location"))
			throw std::invalid_argument("equivalent_impedance: area '" + calc.at("location").get<std::string>()
				+ "' not found or has no ports.\n");
		std::cerr << "[WARN] equivalent_impedance: no area has a converter or plant port (the cut is made at "
			"converter/plant terminals); nothing written.\n";
		return;
	}
	StabilityEstimate stability;
	stability.add_areas(&network);
	if (calc.contains("yeff_zero_sequence")) stability.setYeffZeroSequenceOpen(calc.at("yeff_zero_sequence").get<std::string>() != "grounded"); if (calc.contains("yeff_order")) stability.setYeffOrder(calc.at("yeff_order").get<int>());
	const bool park = calc.value("park_per_component", true);
	const bool yeff = calc.value("yeff", false);
	const std::string only = calc.value("location", std::string());

	int written = 0;
	auto handle = [&](const std::string& name, SubNetwork* sub) {
		if (!sub || (!only.empty() && name != only)) return;
		// An area without converter/plant ports has no port matrix (the assembly needs at least one port).
		if (sub->getOutputs().empty()) {
			std::cout << "[equivalent_impedance] area '" << name
				<< "' has no converter ports; skipped.\n";
			return;
		}
		const Eigen::MatrixXcd Y0 =stability.compute_equivalent_admittance_parameters_num(sub, range.start, park, yeff);
		if (Y0.size() == 0) {
			std::cout << "[equivalent_impedance] area '" << name
				<< "' has no converter ports; skipped.\n";
			return;
		}
		std::ofstream fy(harmony_output::file(name + "_Yeq.csv"));
		std::ofstream fz(harmony_output::file(name + "_Zeq.csv"));
		harmony_output::applyCsvPrecision(fy);
		harmony_output::applyCsvPrecision(fz);
		for (int k = 0; k < range.points; ++k) {
			const double f = logPoint(range, k);
			const Eigen::MatrixXcd Y = stability.compute_equivalent_admittance_parameters_num(sub, f, park, yeff);
			const Eigen::MatrixXcd Z = Y.completeOrthogonalDecomposition().pseudoInverse();
			writeMatrixRow(fy, f, Y);
			writeMatrixRow(fz, f, Z);
		}
		std::cout << "[equivalent_impedance] area '" << name << "': " << Y0.rows() << "x" << Y0.cols()
			<< " port matrix, " << range.points << " points -> " << name << "_Yeq.csv, " << name << "_Zeq.csv\n";
		++written;
	};
	for (const auto& [name, sub] : stability.get_ac_grids()) handle(name, sub);
	for (const auto& [name, sub] : stability.get_dc_grids()) handle(name, sub);
	if (!only.empty() && written == 0)
		throw std::invalid_argument("equivalent_impedance: area '" + only + "' not found or has no ports.\n");
	if (written == 0)
		std::cerr << "[WARN] equivalent_impedance: no area has a converter or plant port (the cut is made at "
			"converter/plant terminals); nothing written.\n";
}


bool writeEigenFiles(Element* elem, const std::string& id, bool relinearize) {
	{
		if (!isStateSpaceDevice(elem)) {
			std::cout << "[eigen_analysis] '" << id << "' has no state-space model; skipped.\n";
			return false;
		}
		if (relinearize && !linearize(elem, id)) throw std::runtime_error("'" + id + "': linearisation failed");
		const Eigen::MatrixXd A = stateMatrix(elem);
		if (A.rows() == 0 || A.rows() != A.cols()) {
			std::cout << "[eigen_analysis] '" << id << "': empty state matrix; skipped.\n";
			return false;
		}
		// State-space matrices of converters for scripting (dx/dt = A x + B u, y = C x + D u;
		// MMC: u = [Vdc, v_gd, v_gq], y = [i_dc, i_d, i_q] in the dq model frame).
		if (auto* conv = dynamic_cast<Converter*>(elem)) {
			const Eigen::IOFormat fmt(Eigen::FullPrecision, Eigen::DontAlignCols, ",", "\n");
			const std::pair<const char*, Eigen::MatrixXd> mats[] = { { "A", conv->getA() }, { "B", conv->getB() }, { "C", conv->getC() }, { "D", conv->getD() } };
			for (const auto& [tag, M] : mats)
				if (M.size() > 0) std::ofstream(harmony_output::file(id + "_ss_" + tag + ".csv")) << M.format(fmt) << "\n";
		}
		const int n = static_cast<int>(A.rows());
		// balanced: device matrices mix very different scales (delay blocks), see balancedEigenvalues()
		Eigen::MatrixXcd V;   // the same decomposition as participationFactors, so mode j is column j
		const Eigen::VectorXcd lambda = balancedEigenvalues(A, &V);
		const Eigen::MatrixXd P = DynamicDevice::participationFactors(A);
		const auto names = stateNames(elem, n);

		std::ofstream fe(harmony_output::file(id + "_eig.csv"));
		fe << "mode,real,imag,freq_Hz,damping_ratio,dominant_state,dominant_participation\n" << std::setprecision(12);
		int unstable = 0;
		for (int j = 0; j < n; ++j) {
			const double re = lambda(j).real();
			const double im = lambda(j).imag();
			const double mag = std::abs(lambda(j));
			const double zeta = mag > 0.0 ? -re / mag : 1.0;
			Eigen::Index imax = 0;
			P.col(j).maxCoeff(&imax);
			// same tolerance as the open-loop pole count: a zero mode computed as +1e-13 is not unstable
			if (re > 1e-9 * std::max(1.0, lambda.cwiseAbs().maxCoeff())) ++unstable;
			fe << (j + 1) << "," << re << "," << im << "," << std::abs(im) / (2.0 * M_PI) << ","
				<< zeta << "," << csvField(names[static_cast<size_t>(imax)]) << "," << P(imax, j) << "\n";
		}
		std::ofstream fp(harmony_output::file(id + "_participation.csv"));
		fp << "state" << std::setprecision(8);
		for (int j = 0; j < n; ++j) fp << ",m" << (j + 1);
		fp << "\n";
		for (int i = 0; i < n; ++i) {
			fp << csvField(names[static_cast<size_t>(i)]);
			for (int j = 0; j < n; ++j) fp << "," << P(i, j);
			fp << "\n";
		}
		std::cout << "[eigen_analysis] '" << id << "': " << n << " states, "
			<< unstable << " mode(s) with positive real part -> " << id << "_eig.csv\n";
	}
	return true;
}

void runEigenAnalysis(const JSON& calc, Network& network, const JSON&) {
	int analysed = 0;
	std::vector<std::string> failed;
	for (const auto& [id, elem] : selectDevices(calc, network)) {
		try {
			if (writeEigenFiles(elem, id, true)) ++analysed;
		}
		catch (const std::exception& ex) {
			std::cerr << "[eigen_analysis] " << ex.what() << "\n";
			failed.push_back(id);
		}
	}
	if (analysed == 0 && failed.empty())
		std::cout << "[eigen_analysis] no state-space device analysed.\n";
	throwIfLinearisationFailed(failed, "eigen_analysis");
}


void runCertificate(const JSON& calc, Network& network, const JSON& simCfg, bool plottingEnabled) {
	(void)plottingEnabled;
	CertificateSpec spec;
	const FrequencyRange range = rangeFrom(calc, simCfg, FrequencyRange{ spec.f_min_Hz, spec.f_max_Hz, spec.n_points });
	spec.f_min_Hz = range.start;
	spec.f_max_Hz = range.end;
	spec.n_points = range.points;
	spec.ac_dq_block = calc.value("ac_dq_block", spec.ac_dq_block);
	spec.phase_limit_deg = calc.value("phase_limit_deg", spec.phase_limit_deg);
	spec.passivity_eps = calc.value("passivity_eps", spec.passivity_eps);
	spec.shift_delta = calc.value("shift_delta", spec.shift_delta);
	spec.gain_limit = calc.value("gain_limit", spec.gain_limit);
	spec.sector_alpha = calc.value("sector_alpha", spec.sector_alpha);
	spec.sector_beta = calc.value("sector_beta", spec.sector_beta);
	spec.require_passivity = calc.value("require_passivity", spec.require_passivity);
	spec.require_phase = calc.value("require_phase", spec.require_phase);
	spec.require_shifted = calc.value("require_shifted", spec.require_shifted);
	spec.require_nr_phase = calc.value("require_nr_phase", spec.require_nr_phase);
	spec.require_nr_zero_outside = calc.value("require_nr_zero_outside", spec.require_nr_zero_outside);
	spec.require_small_gain = calc.value("require_small_gain", spec.require_small_gain);
	spec.require_dw = calc.value("require_dw", spec.require_dw);
	spec.require_sector = calc.value("require_sector", spec.require_sector);
	const bool systemCheck = calc.value("system_check", true);

	const auto devices = selectDevices(calc, network);
	std::vector<std::string> failed;
	for (const auto& [id, elem] : devices)
		if (isStateSpaceDevice(elem) && !linearize(elem, id)) failed.push_back(id);
	throwIfLinearisationFailed(failed, "certificate");

	StabilityEstimate stability;
	int openLoopP = 0;                       // open-loop RHP poles of every state-space device (H = Y Z_eq)
	std::vector<std::string> rhpDetails;
	std::vector<std::string> otherFailed;    // devices behind Z_eq without a linearisation
	if (systemCheck) {
		// Z_eq contains the other devices of the network: linearise those a component_id selection left out.
		for (const auto& [oid, other] : network.getElements()) {
			if (!other || !isStateSpaceDevice(other)) continue;
			bool selected = false;
			for (const auto& d : devices) selected = selected || d.second == other;
			if (!selected && !linearize(other, oid)) otherFailed.push_back(oid);
		}
		openLoopP = countOpenLoopRhpPoles(network, rhpDetails);
		if (network.is_area_empty())
			network.add_areas();
		stability.add_areas(&network);
		stability.setYeff(calc.value("yeff", false));
		if (calc.contains("yeff_zero_sequence")) stability.setYeffZeroSequenceOpen(calc.at("yeff_zero_sequence").get<std::string>() != "grounded"); if (calc.contains("yeff_order")) stability.setYeffOrder(calc.at("yeff_order").get<int>());
		if (calc.contains("park_per_component"))
			stability.setParkPerComponent(calc.at("park_per_component").get<bool>());
	}
	// Both tests hold only on the sampled band: a mode outside it (e.g. a delay/current-loop resonance
	// above f_max) is not seen.
	std::cerr << "[WARN] certificate: checked on " << spec.f_min_Hz << "-" << spec.f_max_Hz << " Hz ("
		<< spec.n_points << " points) only; set frequency_range to cover every control and delay dynamic.\n";

	JSON summary = JSON::array();
	for (const auto& [id, elem] : devices) {
		JSON entry;
		entry["device_id"] = id;
		entry["location"] = elem->getElementLocation();
		try {
			const DeviceGateResult gate = evaluateDeviceGate(*elem, id, spec);
			writeCertificateSweepCsv(gate.sweep, harmony_output::file(id + "_certificate.csv"));
			entry["allow"] = gate.allow;
			entry["reason"] = gate.reason;
			entry["convention"] = "load";   // Y of converters/plants turned to current into the device
			entry["band_Hz"] = { spec.f_min_Hz, spec.f_max_Hz };
			entry["points"] = spec.n_points;
			entry["refined_points"] = gate.sweep.n_refined;
			entry["open_loop_rhp_poles"] = gate.sweep.open_loop_rhp_poles;
			if (!gate.sweep.note.empty())
				entry["note"] = gate.sweep.note;
			const auto check = [&](const char* name, bool required, bool pass, double worst) {
				entry["checks"][name] = { {"required", required}, {"pass", pass}, {"worst", worst} };
			};
			check("passivity", spec.require_passivity, gate.sweep.pass_passivity, gate.sweep.worst_passivity);
			check("phase", spec.require_phase, gate.sweep.pass_phase, gate.sweep.worst_phase_deg);
			check("shifted", spec.require_shifted, gate.sweep.pass_shifted, gate.sweep.worst_shifted);
			check("nr_phase", spec.require_nr_phase, gate.sweep.pass_nr_phase, gate.sweep.worst_nr_phase_deg);
			check("nr_zero_outside", spec.require_nr_zero_outside, gate.sweep.pass_nr_zero, gate.sweep.worst_nr_zero_margin);
			check("small_gain", spec.require_small_gain, gate.sweep.pass_small_gain, gate.sweep.worst_small_gain);
			check("dw", spec.require_dw, gate.sweep.pass_dw, gate.sweep.worst_dw);
			check("sector", spec.require_sector, gate.sweep.pass_sector, 0.0);
			std::cout << "[certificate] " << gate.reason << "\n";
		}
		catch (const std::exception& ex) {
			entry["allow"] = false;
			entry["reason"] = std::string("local certificate failed: ") + ex.what();
			std::cerr << "[certificate] '" << id << "': " << ex.what() << "\n";
		}

		if (systemCheck && isStateSpaceDevice(elem)) {
			std::string location = calc.value("location", std::string());
			if (location.empty()) {
				const std::string loc = elem->getElementLocation();
				location = loc.substr(0, loc.find('_'));
			}
			try {
				CertificateSweep sys = sweepReturnRatioCertificate(stability, id, location, spec);
				const std::string name = id + "_" + location + "_certificate_system.csv";
				writeCertificateSweepCsv(sys, harmony_output::file(name));
				// A device with no grid behind the cut gives a (near-)singular Zeq and
				// meaningless numbers; report it as not applicable instead of FAIL.
				const bool finitePts = sys.n_nonfinite == 0;
				const bool sized = std::isfinite(sys.worst_passivity) && std::abs(sys.worst_passivity) < 1e6
					&& std::isfinite(sys.worst_small_gain) && sys.worst_small_gain < 1e9;
				const bool valid = finitePts && sized && otherFailed.empty();
				// Her(I+H) > 0 on the axis means no encirclement, so Z = P: it certifies stability only
				// if the open loop (every device in H) has no RHP pole.
				const bool pass = valid && sys.pass_passivity && openLoopP == 0;
				entry["system"] = {
					{"location", location},
					{"valid", valid},
					{"pass", pass},
					{"worst_passivity", valid ? sys.worst_passivity : 0.0},
					{"worst_small_gain", valid ? sys.worst_small_gain : 0.0},
					{"worst_phase_deg", sys.worst_phase_deg},
					{"open_loop_rhp_poles", openLoopP},
					{"band_Hz", { spec.f_min_Hz, spec.f_max_Hz }},
					{"points", spec.n_points},
				};
				std::string why;
				if (!finitePts)
					why = "non-finite H at " + std::to_string(sys.n_nonfinite) + " point(s): system check not applicable";
				else if (!otherFailed.empty()) {
					why = "no linearisation for";
					for (const auto& o : otherFailed) why += " " + o;
					why += ": system check not applicable";
				}
				else if (!sized)
					why = "no grid behind this cut (Zeq singular): system check not applicable";
				else if (openLoopP > 0) {
					why = "open loop has " + std::to_string(openLoopP) + " RHP pole(s) (";
					for (size_t i = 0; i < rhpDetails.size(); ++i) why += (i ? ", " : "") + rhpDetails[i];
					why += "): Her(I+H) > 0 does not certify stability";
				}
				if (!why.empty())
					entry["system"]["note"] = why;
				std::cout << "[certificate] system Her(I+H) at " << id << "/" << location << ": "
					<< (!valid ? "not applicable" : pass ? "PASS" : "FAIL")
					<< (valid ? " (worst " + std::to_string(sys.worst_passivity) + ", P = " + std::to_string(openLoopP) + ")" : std::string())
					<< (why.empty() ? std::string() : " [" + why + "]") << "\n";
			}
			catch (const std::exception& ex) {
				entry["system"] = { {"location", location}, {"error", ex.what()} };
				std::cerr << "[certificate] system check at '" << id << "/" << location << "': " << ex.what() << "\n";
			}
		}
		summary.push_back(entry);
	}
	std::ofstream fj(harmony_output::file("certificates.json"));
	fj << summary.dump(2) << "\n";
}

int countOpenLoopRhpPoles(Network& network, std::vector<std::string>& details) {
	details.clear();
	int total = 0;
	const std::map<std::string, Element*> sorted(network.getElements().begin(), network.getElements().end());
	for (const auto& [id, elem] : sorted) {
		if (!elem || !isStateSpaceDevice(elem)) continue;
		// same rule as the device certificate (Stability_certificate.cpp)
		const int n = deviceOpenLoopRhpPoles(*elem);
		if (n <= 0) continue;
		details.push_back(id + ": " + std::to_string(n));
		total += n;
	}
	return total;
}

} // namespace analysis_computations
