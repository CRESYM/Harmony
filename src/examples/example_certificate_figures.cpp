/**
 * @file example_certificate_figures.cpp
 * @brief All five certificate workflows + paper-style figures.
 *
 * 1. Device gate
 * 2. PnP library
 * 3. Operating (P,Q) region (post-OPF style)
 * 4. GFM droop tuning assistant
 * 5. Local device vs system H = Y Z_eq
 *
 * Device: the grid-forming CIGRE B4 MMC station of benchmarking/PSCAD/pscad_mmc_gfm, case G4 (harmony/g4.json:
 * droop 4 % / 10 %, virtual impedance 0.605 ohm + 38.5 mH, CCC, DC-voltage modulation filter, third harmonic
 * 0.15), taken as it is. G4 is the case of that benchmark with no open-loop RHP pole at fixed terminal voltage
 * (G1-G3 have a 12.7 Hz pair on the GFM angle), so the passivity-based tests can certify something.
 */
#include "Examples.h"

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "core/Output_paths.h"
#include "Solver/Certificate/Device_gate.h"
#include "Solver/Certificate/Local_vs_system.h"
#include "Solver/Certificate/Operating_region.h"
#include "Solver/Certificate/PnP_library.h"
#include "Solver/Certificate/Stability_certificate.h"
#include "Solver/Certificate/Tuning_assistant.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;


namespace {

// pscad_mmc_gfm/harmony/g4.json (values from the PSCAD model and its steady state; nothing fitted)
struct GfmPack {
	double omega = 2.0 * M_PI * 50.0;
	double Pac = 640033707.652684;        // P_nom = P_dc, inverter 0.8 pu of 800 MVA
	double Qac = 9492166.424206054;       // Q_nom
	double Vm = 173338.5545218024;        // V_ac
	double Vdc = 400e3;
	double Larm = 0.029;
	double Rarm = 0.2722;
	double Carm = 0.01;
	double Nsm = 200;
	double t_delay = 1e-5;
	double Kdroop_P = -1.5707963267948965e-08;   // gfm.kp = -m_p omega_0 / S_n, m_p = 0.04
	double Kdroop_Q = -2.2453655975512465e-05;   // gfm.ki = -n_q V_n / S_n, n_q = 0.10
	double Tf_P = 0.02;
	double Tf_Q = 0.02;
	double Rv = 0.605;                    // virtual impedance
	double Lv = 0.03851549622823867;
	double Kp_ccc = 76.21;
	double Ki_ccc = 9526.0;
};

// converter block: omega_0, P_nom, Q_nom, theta_nom, V_ac, P_dc, V_dc, L_arm, R_arm, C_arm, N_sm, L_reactor,
// R_reactor, t_delay
std::vector<double> converterParams(const GfmPack& p)
{
	return {
		p.omega, p.Pac, p.Qac, 0.0, p.Vm, p.Pac, p.Vdc,
		p.Larm, p.Rarm, p.Carm, p.Nsm, 0.0, 0.0, p.t_delay
	};
}

// controllers in the order pll, dc_voltage, active_power, ac_voltage, reactive_power, energy, zcc, occ, ccc,
// droop, gfm; a loop = {1, 0 (PI), kp, ki, n_ref, refs...}, 0 = off
std::vector<double> controllerParams(const GfmPack& p)
{
	return {
		0, 0, 0, 0, 0, 0, 0, 0,
		1, 0, p.Kp_ccc, p.Ki_ccc, 2, 0.0, 0.0,
		0,
		1, 0, p.Kdroop_P, p.Kdroop_Q, 4, p.Tf_P, p.Tf_Q, p.Rv, p.Lv
	};
}

// filters in the order ac_voltage_dq, ac_voltage, active_power, reactive_power, dc_voltage; {1, T, zeta, omega_n}
std::vector<double> filterParams()
{
	return { 0, 0, 0, 0, 1, 0.0, 0.7, 12566.4 };
}

MMC* makeGfmMmc(const std::string& name, const GfmPack& p)
{
	MMC* mmc = new MMC(name, "AC1_DC1", converterParams(p), controllerParams(p), filterParams());
	MMC::ControlOptions o;                // control_options of g4.json
	o.ccc_decoupling = false;
	o.third_harmonic = 0.15;
	mmc->setControlOptions(o);
	mmc->solveEquilibrium();
	mmc->computeABCD();
	return mmc;
}

CertificateSpec defaultSpec()
{
	CertificateSpec s;
	s.f_min_Hz = 1.0;
	s.f_max_Hz = 1000.0;
	s.n_points = 60;
	s.ac_dq_block = true;
	s.phase_limit_deg = 90.0;
	s.require_passivity = true;
	s.require_phase = true;
	return s;
}

} // namespace

void example_certificate_figures(bool plotting_enabled /*=true*/)
{
	std::cout << "\n=== Certificate workflows (device gate / PnP / region / tune / local-vs-H) ===\n";

	const CertificateSpec spec = defaultSpec();
	GfmPack base;
	MMC* mmc = makeGfmMmc("MMC_CERT", base);

	// ----- 1. Device gate -----
	const DeviceGateResult gate = evaluateDeviceGate(*mmc, "MMC_CERT", spec);
	reportDeviceGate(gate, plotting_enabled);
	writeCertificateSweepCsv(gate.sweep, harmony_output::file("certificate_device_sweep.csv"));

	// Passiveive branch as a second library entry that should ALLOW.
	std::complex<double> Zac(1.0, 0.1);
	Impedance* line = new Impedance("LINE_PASSIVE", "AC1", 3, Zac);
	CertificateSpec line_spec = spec;
	line_spec.ac_dq_block = false;
	line_spec.n_points = 40;
	line_spec.require_phase = false; // passivity-only gate for lines
	const DeviceGateResult gate_line = evaluateDeviceGate(*line, "LINE_PASSIVE", line_spec);

	// ----- 2. PnP library -----
	PnPCertificateLibrary library;
	library.addFromGate(gate, "MMC_GFM");
	library.addFromGate(gate_line, "Impedance");
	library.saveJson(harmony_output::file("pnp_certificate_library.json"));
	library.saveCsv(harmony_output::file("pnp_certificate_library.csv"));
	library.printSummary();

	// ----- 3. Operating region (post-OPF style) -----
	OperatingRegionGrid grid;
	grid.P_min = 0.4 * base.Pac;
	grid.P_max = 1.2 * base.Pac;
	grid.Q_min = -0.3 * base.Pac;
	grid.Q_max = 0.3 * base.Pac;
	grid.n_P = 5;
	grid.n_Q = 5;
	grid.Vm = base.Vm;
	grid.Vdc = base.Vdc;
	const std::pair<double, double> opf_pq{ base.Pac, base.Qac };
	CertificateSpec region_spec = spec;
	region_spec.n_points = 30;
	std::cout << "Sampling (P,Q) operating region...\n";
	const OperatingRegionResult region =
		certifyOperatingRegion(*mmc, grid, region_spec, &opf_pq);
	reportOperatingRegion(region, plotting_enabled);
	writeOperatingRegionCsv(region.samples, harmony_output::file("certificate_operating_region.csv"));

	// Restore nominal OP after region sweep.
	mmc->update_operating_point(base.Vm, 0.0, base.Pac, base.Qac, base.Vdc, base.Pac);
	mmc->solveEquilibrium();
	mmc->computeABCD();

	// ----- 4. GFM tuning assistant -----
	GfmTuningBounds bounds;
	bounds.n_P = 5;
	bounds.n_Q = 3;
	bounds.scale_P_lo = 0.25;
	bounds.scale_P_hi = 4.0;
	bounds.scale_Q_lo = 0.5;
	bounds.scale_Q_hi = 2.0;
	CertificateSpec tune_spec = spec;
	tune_spec.n_points = 40;
	const GfmTuningResult tune = tuneGfmDroops(*mmc, tune_spec, bounds);
	reportGfmTuning(tune, plotting_enabled);
	writeCertificateSweepCsv(tune.before, harmony_output::file("certificate_tune_before.csv"));
	writeCertificateSweepCsv(tune.after, harmony_output::file("certificate_tune_after.csv"));

	// ----- Network + StabilityEstimate for local vs system -----
	Network net;
	Bus* bus_ac = new Bus("AC1", "AC1", 3);
	Bus* bus_dc = new Bus("DC1", "DC1", 2);
	net.addBus(bus_ac);
	net.addBus(bus_dc);
	net.addElement(mmc);
	net.connectElementToBus(mmc, 1, bus_ac);
	net.connectElementToBus(mmc, 2, bus_dc);
	std::vector<double> Zsrc = { 0.1, 0.1, 0.1 };
	AC_source* src = new AC_source("G1", "AC1", 3, base.Vm, Zsrc);
	net.addElement(src);
	net.connectElementToBus(src, 1, bus_ac);
	net.add_areas();

	StabilityEstimate stability;
	stability.add_areas(&net);

	// ----- 5. Local vs system H -----
	try {
		const LocalVsSystemResult cmp =
			compareLocalVsSystem(*mmc, stability, "MMC_CERT", "AC", spec);
		reportLocalVsSystem(cmp, plotting_enabled);
		writeCertificateSweepCsv(cmp.system_H, harmony_output::file("certificate_system_H_sweep.csv"));
	}
	catch (const std::exception& ex) {
		std::cout << "[LocalVsSystem] skipped: " << ex.what() << "\n";
	}

	if (plotting_enabled) {
		const Eigen::MatrixXcd Y50 = elementAdmittance(*mmc, 50.0, true);
		plot_certificate_dw_slice(Y50, 50.0, "Numerical range W(Y) @ 50 Hz");
		plot_certificate_numerical_range(Y50, 50.0, spec.phase_limit_deg, "Small-phase NR @ 50 Hz");
		plot_certificate_dw_shell(Y50, 50.0, spec, "DW shell xz @ 50 Hz");
		plot_certificate_geometric_sweep(gate.sweep, "Geometric sweep: MMC_CERT");
	}

	delete line;
	std::cout << "Certificate workflows done"
		<< (plotting_enabled ? " (close visualization window to exit)." : ".") << "\n";
}
