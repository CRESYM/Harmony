/**
 * @file example_json_counterparts.cpp
 * @brief C++ twins of examples that started life as JSON inputs.
 *
 * Each function builds the same network, with the same data and computations, as
 * src/examples/json/<name>.json, so `Harmony --cpp <name>` and
 * `Harmony --json src/examples/json/<name>.json` write the same files.
 */
#include "Examples.h"
#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/DQsym/DQsym.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"
#include <memory>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

/** Elements keep raw Bus pointers; keep the last network alive like the JSON runner does. */
Network& freshNetwork()
{
	static std::unique_ptr<Network> retained;
	retained = std::make_unique<Network>();
	return *retained;
}

Bus* addBus(Network& net, const std::string& id, const std::string& location, int pins)
{
	Bus* b = new Bus(id, location, pins);
	net.addBus(b);
	return b;
}

void connect2(Network& net, Element* e, Bus* b1, Bus* b2)
{
	net.addElement(e);
	net.connectElementToBus(e, 1, b1);
	if (b2) net.connectElementToBus(e, 2, b2);
}

/** DQsym run shared by the dqsym_* twins (mirrors the JSON "dqsym" computation). */
void runDqsym(Network& net, double dt, double tEnd, int nKeep, std::vector<Bus*> outputs,
	const std::string& csv, bool plotting_enabled, bool steadyStateStart = true, bool resFromPowerFlow = true,
	std::vector<Config::SetpointEvent> events = {})
{
	DQsym dq;
	dq.initialize(&net);
	Config cfg;
	cfg.dt = dt;
	cfg.t_start = 0.0;
	cfg.t_end = tEnd;
	cfg.f = 50.0;
	cfg.omega = 2.0 * M_PI * cfg.f;
	cfg.nKeep = nKeep;
	cfg.swOnRes = Eigen::VectorXd();
	cfg.swOffRes = Eigen::VectorXd();
	cfg.swType = Eigen::VectorXi();
	cfg.initSteadyState = steadyStateStart;      // "initial_state": "steady_state"
	cfg.resOperatingPointFromPowerFlow = resFromPowerFlow;   // "res_operating_point"
	cfg.breakerFunction = nullptr;
	cfg.setpointEvents = std::move(events);      // "setpoint_events"
	cfg.outputBuses = std::move(outputs);
	dq.run(cfg);
	dq.exportInjectionCSV();
	dq.exportCSV(csv);
	if (plotting_enabled) dq.plot();
}

} // namespace

// ---------------------------------------------------------------- passives_rlc.json
void example_passives_rlc(bool plotting_enabled)
{
	// Named parameters of the JSON file: R_ohm = 10, L_H = 1 mH, C_F = 1 uF.
	const double R_ohm = 10.0, L_H = 1e-3, C_F = 1e-6;
	Network& net = freshNetwork();
	Bus* b1 = addBus(net, "bus1", "AC1", 1);
	Bus* b2 = addBus(net, "bus2", "AC1", 1);
	Bus* gnd = addBus(net, "gnd", "AC1", 1);
	auto* R1 = new Resistor("R1", "AC1", 1, { R_ohm });
	auto* L1 = new Inductor("L1", "AC1", 1, { L_H });
	auto* C1 = new Capacitor("C1", "AC1", 1, { C_F });
	connect2(net, R1, b1, b2);
	connect2(net, L1, b2, gnd);
	connect2(net, C1, b2, gnd);
	R1->writeFile(1.0, 1e4, 1000);
	if (plotting_enabled) R1->plotYParameters(1.0, 1e4, 1000);
}

// ---------------------------------------------------------------- mmc_named_params.json
void example_mmc_named_params(bool plotting_enabled)
{
	// Same values as example_MMC (MMC1); the JSON file gives every entry a name.
	const double omega_0 = 2 * M_PI * 50, P_nom = 100e6, Q_nom = 0, theta_nom = 0, V_ac = 100e3,
		P_dc = 100e6, V_dc = 240e3, L_arm = 50e-3, R_arm = 1.07, C_arm = 0.01, N_sm = 400,
		L_reactor = 0.06, R_reactor = 0.535, t_delay = 150e-6;
	const double pac_kp = 6.6667e-07, pac_ki = 3.3333e-04, pac_ref = 100e6;
	const double energy_kp = 120, energy_ki = 400;
	const double zcc_kp = 19.93, zcc_ki = 4500, zcc_ref = 166.67;
	const double occ_kp = 117.93, occ_ki = 8.5e4, occ_ref_d = 666.67, occ_ref_q = 0;
	const double ccc_kp = 19.93, ccc_ki = 4500;
	std::vector<double> converter_params = { omega_0, P_nom, Q_nom, theta_nom, V_ac, P_dc, V_dc,
		L_arm, R_arm, C_arm, N_sm, L_reactor, R_reactor, t_delay };
	std::vector<double> controller_params = {
		0,                                     // PLL off
		0,                                     // DC voltage off
		1, 0, pac_kp, pac_ki, 1, pac_ref,      // active power
		0,                                     // AC voltage off
		0,                                     // reactive power off
		1, 0, energy_kp, energy_ki, 1, 0,      // energy
		1, 0, zcc_kp, zcc_ki, 1, zcc_ref,      // ZCC
		1, 0, occ_kp, occ_ki, 2, occ_ref_d, occ_ref_q, // OCC
		1, 0, ccc_kp, ccc_ki, 2, 0, 0,         // CCC
		0 };                                   // droop off
	Network& net = freshNetwork();
	Bus* ac = addBus(net, "ac_bus", "AC1", 3);
	Bus* dc = addBus(net, "dc_bus", "DC1", 2);
	auto* mmc = new MMC("MMC1", "AC1_DC1", converter_params, controller_params);
	connect2(net, mmc, ac, dc);
	mmc->solveEquilibrium();
	mmc->computeABCD();
	mmc->writeFile(1.0, 1000.0, 1000);
	if (plotting_enabled) mmc->plotYParameters(1.0, 1000.0, 1000);
}

// ---------------------------------------------------------------- mmc_unbalanced_rlc.json
void example_mmc_unbalanced_rlc(bool plotting_enabled)
{
	(void)plotting_enabled;  // the JSON file writes files only ("plot": false)
	const double omega = 2 * M_PI * 50;
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* src = addBus(net, "Bsrc", "AC1", 3);
	Bus* mid = addBus(net, "Bmid", "AC1", 3);
	Bus* pcc = addBus(net, "Bpcc", "AC1", 3);
	Bus* bdc = addBus(net, "Bdc", "DC1", 2);
	auto* mmc = new MMC("MMC1", "AC1_DC1",
		{ omega, 0.0, 0.0, 0.0, 200.0, 0.0, 550.0, 0.0529, 0.1663, 0.0017568, 36.0, 0.01, 10.0, 0.0 },
		{ 0, 0, 1, 0, 0.000257, 0.0032, 1, 1000.0, 0, 0, 0, 0, 1, 0, 48.0, 480.0, 2, 0.0, 0.0, 0, 0 });
	connect2(net, mmc, pcc, bdc);
	connect2(net, new DC_source("Vs_dc", "DC1", 2, std::vector<double>{ 275.0, -275.0 }, 0.1), bdc, gnd);
	connect2(net, new AC_source("Vs_ac", "AC1", 3, 200.0, 0.5), src, gnd);
	connect2(net, new Resistor("R1", "AC1", 3, { 1.0, 1.0, 5.0 }), src, mid);  // unbalanced phase c
	connect2(net, new Inductor("L1", "AC1", 3, { 0.01 }), mid, pcc);
	connect2(net, new Capacitor("C1", "AC1", 3, { 2e-5 }), pcc, gnd);
	mmc->solveEquilibrium();
	mmc->computeABCD();
	net.add_areas();
	for (bool yeff : { false, true }) {   // standard dq model, then the Y_eff (C+/-) model
		StabilityEstimate stability;
		stability.add_areas(&net);
		stability.setParkPerComponent(false);
		stability.setYeff(yeff);
		stability.print_summary();
		stability.writeFilesTFandZin("MMC1", "AC", 10.0, 1000.0, 500, true);
	}
}

// ---------------------------------------------------------------- dqsym_transformer_load.json
void example_dqsym_transformer_load(bool plotting_enabled)
{
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* B1 = addBus(net, "B1", "AC1", 3);
	Bus* B2 = addBus(net, "B2", "AC1", 3);
	Bus* B3 = addBus(net, "B3", "AC1", 3);
	connect2(net, new AC_source("Vs", "AC1", 3, 200.0, 0.0), B1, gnd);
	connect2(net, new Inductor("Lline", "AC1", 3, { 0.002 }), B1, B2);
	// R_primary, L_primary, R_secondary, L_secondary, turns_ratio, phase_shift
	connect2(net, new TransformerYY_real("T1", "AC1", 3, { 0.1, 0.001, 0.02, 0.0002, 2.0, 0.0 }), B2, B3);
	connect2(net, new Load("Ld", "AC1", 3, { 5.0, 0.005, 0.0 }), B3, nullptr);
	runDqsym(net, 2e-5, 0.1, 3, { B2, B3 }, "dqsym_transformer_load.csv", plotting_enabled);
}

// ---------------------------------------------------------------- dqsym_line_load.json
void example_dqsym_line_load(bool plotting_enabled)
{
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* B1 = addBus(net, "B1", "AC1", 3);
	Bus* B2 = addBus(net, "B2", "AC1", 3);
	connect2(net, new AC_source("Vs", "AC1", 3, 1000.0, 0.0), B1, gnd);
	// R' [Ohm/m], L' [H/m], G' [S/m], C' [F/m], length [m]  (100 km)
	connect2(net, new TransmissionLine("TL", "AC1", 3, { 3e-5, 1e-6, 0.0, 1.2e-11, 1e5 }), B1, B2);
	connect2(net, new Load("Ld", "AC1", 3, { 50.0, 0.05, 0.0 }), B2, nullptr);
	runDqsym(net, 1e-5, 0.1, 2, { B2 }, "dqsym_line_load.csv", plotting_enabled);
}

// ---------------------------------------------------------------- dqsym_dc_line.json
void example_dqsym_dc_line(bool plotting_enabled)
{
	// DC (bipolar) source, 100 km DC line and a DC R-L load, energised at t = 0 in DQsym.
	// The 2-conductor line and load states are DC states (zero sequence, harmonic 0).
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* DC1 = addBus(net, "DC1", "DC1", 2);
	Bus* DC2 = addBus(net, "DC2", "DC1", 2);
	connect2(net, new DC_source("Vs", "DC1", 2, std::vector<double>{ 200.0, -200.0 }, 0.0), DC1, gnd);
	connect2(net, new TransmissionLine("TL", "DC1", 2, { 3e-5, 1e-6, 0.0, 1.2e-11, 1e5 }), DC1, DC2);
	connect2(net, new Load("Ld", "DC1", 2, { 50.0, 0.05, 0.0 }), DC2, nullptr);
	runDqsym(net, 1e-5, 0.1, 2, { DC2 }, "dqsym_dc_line.csv", plotting_enabled, false);
}

// ---------------------------------------------------------------- dqsym_cable_wideband.json
void example_dqsym_cable_wideband(bool plotting_enabled)
{
	// 100 km DC cable (the cable of example_cable) energised from 320 kV behind 1 Ohm into 300 Ohm.
	// Wideband line model: the frequency-dependent series impedance (skin effect, sheath and armour
	// return) is fitted with a passive real-pole model, so the travelling waves are damped as in the
	// cable data. setLineModel(false) gives the plain ladder (R', L' frozen at 50 Hz) for comparison.
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* b1 = addBus(net, "bus1", "DC1", 1);
	Bus* b2 = addBus(net, "bus2", "DC1", 1);
	std::map<std::string, Cable::Conductor*> conductors = {
		{ "C1", new Cable::Conductor(0, 24.25e-3, 1.72e-8) },
		{ "C2", new Cable::Conductor(41.75e-3, 46.25e-3, 22e-8) },
		{ "C3", new Cable::Conductor(49.75e-3, 60.55e-3, 18e-8, 10) } };
	std::map<std::string, Cable::Insulator*> insulators = {
		{ "I1", new Cable::Insulator(24.25e-3, 41.75e-3, 2.3) },
		{ "I2", new Cable::Insulator(46.25e-3, 49.75e-3, 2.3) },
		{ "I3", new Cable::Insulator(60.55e-3, 65.75e-3, 2.3) } };
	std::vector<std::pair<double, double>> positions = { { 0.0, 1.0 } };
	Cable* cable = new Cable("cable", "DC1", 1, "aerial", 100e3, std::make_tuple(1.0, 1.0, 1.0), conductors, insulators, positions);
	cable->setLineModel(true, 5000.0);   // wideband, fitted up to 5 kHz
	connect2(net, new DC_source("Vs", "DC1", 1, std::vector<double>{ 320e3 }, 1.0), b1, gnd);
	connect2(net, cable, b1, b2);
	connect2(net, new Load("Rload", "DC1", 1, { 300.0, 0.0, 0.0 }), b2, nullptr);
	runDqsym(net, 1e-5, 0.03, 2, { b2 }, "dqsym_cable_wideband.csv", plotting_enabled, false);
}

// ---------------------------------------------------------------- dqsym_pv_plant.json
void example_dqsym_pv_plant(bool plotting_enabled)
{
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* bus0 = addBus(net, "bus0", "AC1", 3);
	Bus* bus1 = addBus(net, "bus1", "AC1", 3);
	Bus* bus2 = addBus(net, "bus2", "AC1", 3);
	connect2(net, new AC_source("Vs", "AC1", 3, 315.0 * std::sqrt(2.0 / 3.0), 0.0), bus0, gnd);
	connect2(net, new Resistor("Rline", "AC1", 3, { 0.001, 0.001, 0.001 }), bus0, bus2);
	connect2(net, new Inductor("Lline", "AC1", 3, { 2e-5, 2e-5, 2e-5 }), bus2, bus1);
	const std::vector<double> plant_params = {
		1009603.68, 0.0, 0, 0, 0, 0, 0, 0.0072, 800.0, 0.00025, 0.032, 6.3e-05, 0.0, 0.0015, 0.051,
		0.0, 315.0, 50.0, 0.0, 0.0, 0.95, 0.0, 18, 300, 54, 32.9, 8.21, 26.3, 7.61, 0.05, -0.29,
		45, 800, 30.7, 25, 1000 };
	const std::vector<double> controller_params = {
		1, 0, 0.732885617235351, 4.88590411490234, 1, 0,
		1, 0, 16.20032898666123, 324.0065797332246, 1, 800.0,
		0,
		1, 0, 0.002, 0.04, 1, 0,
		0,
		1, 0, 0.099225, 4.96125, 2, 0, 0,
		0 };
	connect2(net, new PVplant("PV1", "AC1", plant_params, controller_params), bus1, nullptr);
	runDqsym(net, 2e-5, 0.2, 2, { bus1 }, "dqsym_pv_plant.csv", plotting_enabled);
}

// ---------------------------------------------------------------- dqsym_sg_smib.json
static Generator* makeExampleGenerator()
{
	// 100 MVA, 13.8 kV salient-pole machine, ST1A exciter, TGOV1 governor, 80 MW / 10 MVAr at 1 pu, 0 deg.
	SgMachineData m;
	m.S = 100e6; m.V_ll = 13.8e3; m.f = 50.0;
	SgExciterData ex; ex.type = "st1a";
	SgGovernorData gov; gov.type = "tgov1";
	SgOperatingPoint op; op.P = 80e6; op.Q = 10e6; op.Vm = 13.8e3 * std::sqrt(2.0 / 3.0); op.theta = 0.0;
	return new Generator("G1", "AC1", 13.8e3, m, ex, gov, op);
}

void example_dqsym_sg_smib(bool plotting_enabled)
{
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* bus0 = addBus(net, "bus0", "AC1", 3);
	Bus* bus1 = addBus(net, "bus1", "AC1", 3);
	Bus* bus2 = addBus(net, "bus2", "AC1", 3);
	const double Zb = 13.8e3 * 13.8e3 / 100e6;
	connect2(net, new AC_source("Vs", "AC1", 3, 13.8e3 * std::sqrt(2.0 / 3.0), 0.0), bus0, gnd);
	connect2(net, new Resistor("Rline", "AC1", 3, std::vector<double>(3, 0.01 * Zb)), bus0, bus2);
	connect2(net, new Inductor("Lline", "AC1", 3, std::vector<double>(3, 0.2 * Zb / (2.0 * M_PI * 50.0))), bus2, bus1);
	connect2(net, makeExampleGenerator(), bus1, nullptr);
	// "res_operating_point": "parameters": the set-point mismatch excites the electromechanical mode
	runDqsym(net, 1e-4, 5.0, 2, { bus1 }, "dqsym_sg_smib.csv", plotting_enabled, true, false);
}

// ---------------------------------------------------------------- dqsym_p2p_hvdc.json
void example_dqsym_p2p_hvdc(bool plotting_enabled)
{
	// 800 MW, +-320 kV point-to-point link (ratings of the DQsym Simulink P2P example). MMC1: P/Q, MMC2: Vdc/Q,
	// both with PLL, arm energy,
	// circulating (zero-sequence) and output current control; Thevenin grids (SCR 20 + transformer leakage); 100 km cable.
	Network& net = freshNetwork();
	Bus* gnd = addBus(net, "gnd", "GND", 1);
	Bus* ac1g = addBus(net, "AC1G", "AC1", 3);
	Bus* ac1c = addBus(net, "AC1C", "AC1", 3);
	Bus* ac2g = addBus(net, "AC2G", "AC2", 3);
	Bus* ac2c = addBus(net, "AC2C", "AC2", 3);
	Bus* dc1 = addBus(net, "DC1", "DC1", 2);
	Bus* dc2 = addBus(net, "DC2", "DC1", 2);
	const double w = 2.0 * M_PI * 50.0, Vm = 333e3 * std::sqrt(2.0 / 3.0), Vdc = 640e3, P = 800e6;
	const double Ib = 2.0 / 3.0 * 1e9 / Vm, Zb = Vm / Ib;
	const double Larm = 0.15 * Zb / w, Rarm = 0.0015 * Zb, Carm = 1.758e-3, N = 36;
	const double kpi = 0.6 * Zb, kii = 6.0 * Zb, kpp = (0.5 / 3.0) * Ib / 1e9, kip = 10.0 * Ib / 1e9;
	const double kpll = 0.001103374 * 281691.0 / Vm, kipll = 0.00073 * 281691.0 / Vm;
	auto mmc = [&](const std::string& id, const std::string& loc, double p, bool vdcControl) {
		const std::vector<double> conv = { w, p, 0.0, 0.0, Vm, p, Vdc, Larm, Rarm, Carm, N, 0.0, 0.0, 0.0 };
		std::vector<double> ctrl = { 1, 0, kpll, kipll, 1, 0 };
		const std::vector<double> outer = vdcControl ? std::vector<double>{ 1, 0, 0.03, 0.1, 1, Vdc, 0 }
			: std::vector<double>{ 0, 1, 0, kpp, kip, 1, p };
		ctrl.insert(ctrl.end(), outer.begin(), outer.end());
		// reactive power; arm energy and zero-sequence circulating current control (they damp the DC-side
		// resonance of the arm inductors with the cable); output current control; circulating current
		// suppression (second harmonic)
		const std::vector<double> rest = { 0, 1, 0, kpp, kip, 1, 0.0, 1, 0, 120, 400, 1, 0,
			1, 0, 20, 4500, 1, p / (3.0 * Vdc), 1, 0, kpi, kii, 2, 2.0 / 3.0 * p / Vm, 0.0,
			1, 0, 20, 4500, 2, 0, 0, 0 };
		ctrl.insert(ctrl.end(), rest.begin(), rest.end());
		return new MMC(id, loc, conv, ctrl);
	};
	connect2(net, new AC_source("G1", "AC1", 3, Vm, 0.01), ac1g, gnd);
	connect2(net, new Impedance("Z1", "AC1", 3, std::complex<double>(1.1, 18.8)), ac1g, ac1c);
	connect2(net, mmc("MMC1", "AC1_DC1", P, false), ac1c, dc1);
	connect2(net, new TransmissionLine("Cable", "DC1", 2, { 5e-6, 1.5e-7, 0.0, 2e-10, 1e5 }), dc1, dc2);
	connect2(net, mmc("MMC2", "AC2_DC1", -P, true), ac2c, dc2);
	connect2(net, new Impedance("Z2", "AC2", 3, std::complex<double>(1.1, 18.8)), ac2g, ac2c);
	connect2(net, new AC_source("G2", "AC2", 3, Vm, 0.01), ac2g, gnd);
	// at 1 s the power reference of MMC1 ramps from 800 to 400 MW in 0.2 s
	runDqsym(net, 2e-5, 2.0, 5, { ac1c, ac2c, dc1, dc2 }, "dqsym_p2p.csv", plotting_enabled, true, true,
		{ { "MMC1", "P", 1.0, 400e6, 0.2 } });
}

