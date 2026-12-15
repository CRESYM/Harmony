#include <gtest/gtest.h>
#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"
#include "Solver/Stability_Estimate/Stability_scan.h"
#include "Elements/Dynamic_device.h"
#include "Solver/OPF/Powerflow.h"
#include "json/simulation_builder.h"
#include "Solver/Helper_Functions/Standard_functions.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <fstream>
#include <filesystem>
#include <tuple>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

class TestStabilityEstimate : public testing::Test {};

TEST_F(TestStabilityEstimate, TestOperatingPoint) {
    ///* ---------- 0 Set Network Object ---------- */
    Network net;

    ///* ---------- 1.1 Create AC Buses ---------- */
    Bus* bus1_ac = new Bus("ACBUS01", "AC1", 3);
    Bus* bus2_ac = new Bus("ACBUS02", "AC1", 3);
    Bus* bus3_ac = new Bus("ACBUS03", "AC2", 3);
    Bus* bus4_ac = new Bus("ACBUS04", "AC2", 3); // 

    ///*  ---------- 1.2 Add AC Loads  ---------- */

    std::vector<double> load_params2 = { 3859.46, 2.047, 0 };
    Load* load2 = new Load("LOAD02", "AC2", 3, load_params2);
    net.connectElementToBus(load2, 1, bus4_ac);

    ///*  ---------- 1.3 Add AC Generators  ---------- */

    /// Generator 1
    double Zsrc = 0.1;
    AC_source* src1 = new AC_source("SRC01", "AC1", 3, 345e3, Zsrc);
    net.connectElementToBus(src1, 1, bus1_ac);
    map<string, double> src_info1 = {
        {"Pmax", 250.0},
        {"Pmin", 0.0},
        {"Qmax", 10.0},
        {"Qmin", -10.0},
        {"c2", 0.11},
        {"c1", 5.0},
        {"c0", 150},
        {"Vmax", 1.06},
        {"Vmin", 1.06},
        {"Vg", 345.0 * 1.06},
        {"Ref", 1}
    };

    src1->setOPFInfo(src_info1);

    ///*  ---------- 1.4 Add Branches  ---------- */
    double ACR1 = 1.0;
    double ACX1 = 40.0;
    std::complex<double> ACZ1(ACR1, ACX1);
    Impedance* br1_ac = new Impedance("br1_ac", "AC1", 3, ACZ1);
    net.connectElementToBus(br1_ac, /*terminal=*/1, bus1_ac);
    net.connectElementToBus(br1_ac, /*terminal=*/2, bus2_ac);

    double ACR2 = 1.0;
    double ACX2 = 40.0;
    std::complex<double> ACZ2(ACR2, ACX2);
    Impedance* br2_ac = new Impedance("br2_ac", "AC2", 3, ACZ2);
    net.connectElementToBus(br2_ac, /*terminal=*/1, bus3_ac);
    net.connectElementToBus(br2_ac, /*terminal=*/2, bus4_ac);

    ///*  ---------- 2.1 Create DC Buses  ---------- */
    Bus* bus1_dc = new Bus("DCBUS01", "DC1", 2);
    Bus* bus2_dc = new Bus("DCBUS02", "DC1", 2);

    ///*  ---------- 2.2 Create DC Buses  ---------- */
    double DCR1 = 10.0;
    Impedance* br1_dc = new Impedance("br1_dc", "DC1", 2, DCR1);
    net.connectElementToBus(br1_dc, /*terminal=*/1, bus1_dc);
    net.connectElementToBus(br1_dc, /*terminal=*/2, bus2_dc);

    ///*  ---------- 2.3 Create Converters ---------- */
    const double Vll_rms = 345.0e3;
    const double Vm_peak = Vll_rms * std::sqrt(2.0 / 3.0);
    vector<double> converter_params1 = {
        2 * M_PI * 50,  // Omega (Nominal Frequency in rad/s)
        50.0 * 1e6,     // Active Power (P) in W
        0 * 1e6,        // Reactive Power (Q) in VA
        0.0,            // Theta (Voltage Angle in rad)
        Vm_peak,        // AC Voltage (V_m) peak phase in V
        50 * 1e6,       // DC power (P_dc) in W
        400.0 * 1e3,    // DC Voltage (V_dc) in V
        0.05,           // Arm Inductance (L_arm) in H
        1.07,           // Arm Resistance (R_arm) in Ω
        0.01,           // Capacitance per Submodule (C_arm) in F
        400,            // Number of Submodules (N)
        0.0005,         // Reactor Inductance (L_reactor) in H
        0.0001,         // Reactor Resistance (R_reactor) in Ω
        0.0             // Time Delay (t_delay) in seconds
    };
    std::vector<double> controller_params1 = {
        1, 0, 0.001103374, 0.00073, 1, 0, // PLL controller parameters
        0, // DC voltage controller parameters
        1, 0, 6.6667e-07, 3.3333e-04, 1, 50e6, // active power
        0, // AC voltage
        1, 0, 6.6667e-07, 3.3333e-04, 1, 0, // reactive power
        1, 0, 120, 400, 1, 0, // energy controller parameters 
        1, 0, 19.93, 4500, 1, 166.67, // zcc controller parameters 
        1, 0, 117.93, 8.5e4, 2, 666.67, 0, // occ controller parameters
        1, 0, 19.93, 4500, 2, 0, 0, // ccc controller parameters
        0 // droop control
    };
    MMC* mmc1 = new MMC("MMC1", "AC1_DC1", converter_params1, controller_params1);
    net.connectElementToBus(mmc1, 1, bus2_ac);
    net.connectElementToBus(mmc1, 2, bus1_dc);

    vector<double> converter_params2 = {
        2 * M_PI * 50,  // Omega (Nominal Frequency in rad/s)
        -50.0 * 1e6,   // Active Power (P) in W
        -10e6,              // Reactive Power (Q) in VA
        0.0,            // Theta (Voltage Angle in rad)
        Vm_peak,        // AC Voltage (V_m) peak phase in V
        -50 * 1e6,     // DC power (P_dc) in W
        400.0 * 1e3,    // DC Voltage (V_dc) in V
        0.05,           // Arm Inductance (L_arm) in H
        1.07,           // Arm Resistance (R_arm) in Ω
        0.01,           // Capacitance per Submodule (C_arm) in F
        400,            // Number of Submodules (N)
        0.0005,         // Reactor Inductance (L_reactor) in H
        0.0001,         // Reactor Resistance (R_reactor) in Ω
        0.0             // Time Delay (t_delay) in seconds
    };
    std::vector<double> controller_params2 = {
        1, 0, 0.001103374, 0.00073, 1, 0, // PLL controller parameters
        1, 0, 2, 82, 1, 400e3, // DC voltage controller parameters
        0, // active power
        0, // AC voltage
        1, 0, 6.6667e-07, 3.3333e-04, 1, -10e6, // reactive power
        1, 0, 120, 400, 1, 0, // energy controller parameters 
        1, 0, 19.93, 4500, 1, -41.66, // zcc controller parameters 
        1, 0, 117.93, 8.5e4, 2, -89.71, 0, // occ controller parameters
        1, 0, 19.93, 4500, 2, 0, 0, // ccc controller parameters
        0  // droop control
    };
    MMC* mmc2 = new MMC("MMC2", "AC2_DC1", converter_params2, controller_params2);
    net.connectElementToBus(mmc2, 1, bus3_ac);
    net.connectElementToBus(mmc2, 2, bus2_dc);

    ///*----- 3 OPF Implementatiopn ----- */
    PowerFlow pf;

    std::map<std::string, double> global_params;
    double omega = 2 * M_PI * 50;
    global_params["omega"] = omega;
    global_params["baseMVA"] = 100;
    global_params["ACbaseKV"] = 345.0; // Base voltage in kV, can be adjusted as needed
    global_params["DCbaseKV"] = 400.0; // Base voltage for DC, can be adjusted as needed
    global_params["ACZbase"] =
        global_params["ACbaseKV"] * global_params["ACbaseKV"]
        / global_params["baseMVA"];

    global_params["DCZbase"] =
        global_params["DCbaseKV"] * global_params["DCbaseKV"]
        / global_params["baseMVA"];
    pf.make_OPF(&net, global_params, false, false, false, false);
    if (!pf.opfSolved()) {
        GTEST_SKIP() << "OPF did not succeed (no OPF solver in this build, or no Gurobi licence)";
    }

    auto eqPowers = [](const MMC& mmc) {
        const Eigen::VectorXd x = mmc.getEquilibriumState();
        const int p = static_cast<int>(x.size()) - 12;
        EXPECT_GE(p, 0) << "MMC '" << mmc.getElementSymbol()
            << "' has no plant equilibrium after OPF";
        if (p < 0)
            return std::tuple<double, double, double>(0.0, 0.0, 0.0);
        const double vgd = mmc.getVm() * std::cos(mmc.getTheta());
        const double vgq = -mmc.getVm() * std::sin(mmc.getTheta());
        const double pac = 1.5 * (vgd * x(p) + vgq * x(p + 1));
        const double qac = 1.5 * (vgd * x(p + 1) - vgq * x(p));
        const double pdc = 3.0 * mmc.getVdc() * x(p + 2);
        return std::tuple<double, double, double>(pac, qac, pdc);
    };

    // After make_OPF, plant currents must reproduce the OPF write-back (Pac, Qac, Pdc).
    {
        const auto [pac, qac, pdc] = eqPowers(*mmc1);
        EXPECT_NEAR(pac, mmc1->getP(), 2e6) << "MMC1 Pac at equilibrium vs OPF";
        EXPECT_NEAR(qac, mmc1->getQ(), 2e6) << "MMC1 Qac at equilibrium vs OPF";
        EXPECT_NEAR(pdc, mmc1->getPdc(), 3e6) << "MMC1 Pdc at equilibrium vs OPF";
    }
    {
        const auto [pac, qac, pdc] = eqPowers(*mmc2);
        EXPECT_NEAR(qac, mmc2->getQ(), 2e6) << "MMC2 Qac at equilibrium vs OPF";
        EXPECT_NEAR(pdc, mmc2->getPdc(), 2e6) << "MMC2 Pdc at equilibrium vs OPF";
    }

    // Making Stability Estimate Object
    StabilityEstimate* stability = new StabilityEstimate();
    stability->add_areas(&net);

    // Compute equivalent impedance between two AC buses, skipping the MMCs
    auto& dc_grids = stability->get_dc_grids();
    auto& ac_grids = stability->get_ac_grids();

    complex<double> y1 = 1.0 / ACZ1;
    complex<double> yeq1 = y1 * (1.0 / Zsrc) / (y1 + 1.0 / Zsrc);
    

	MatrixXcd Y_params = stability->compute_equivalent_admittance_parameters_num(dc_grids["DC1"], 1000);
	MatrixXcd Y_expected(2, 2);
    // 2-pin DC branch, scalar ports: go and return, loop R = 2 R_pole.
    const double y_dc = 1.0 / (2.0 * DCR1);
    Y_expected << y_dc, -y_dc,
		-y_dc, y_dc;
	EXPECT_TRUE(Y_params.isApprox(Y_expected, 1e-3))
        << "DC1 Y=\n" << Y_params << "\nexpected=\n" << Y_expected;

    MatrixXcd Y_params_ac1 = stability->compute_equivalent_admittance_parameters_num(ac_grids["AC1"], 1000);
	MatrixXcd Y_expected_ac1(2, 2);
    {
        // The branch R + jX is R + L (L = X/omega_0) in the frequency domain too, so in dq it is
        // [R + sL, w0 L; -w0 L, R + sL] in series with Zsrc (at f = 1000 Hz).
        (void)yeq1;
        const double w0 = 2.0 * M_PI * 50.0, L = ACX1 / w0;
        const complex<double> sL(0.0, 2.0 * M_PI * 1000.0 * L);
        MatrixXcd Zdq(2, 2);
        Zdq << ACR1 + sL + Zsrc, w0 * L,
            -w0 * L, ACR1 + sL + Zsrc;
        Y_expected_ac1 = Zdq.inverse();
    }
    EXPECT_TRUE(Y_params_ac1.isApprox(Y_expected_ac1, 1e-9)) << "AC1 Y=\n" << Y_params_ac1 << "\nexpected=\n" << Y_expected_ac1;
    {
        MatrixXcd Y_elem = stability->compute_equivalent_admittance_parameters_num(
            ac_grids["AC1"], 1000, /*park_per_component=*/true);
        MatrixXcd Y_block = stability->compute_equivalent_admittance_parameters_num(
            ac_grids["AC1"], 1000, /*park_per_component=*/false);
        EXPECT_TRUE(Y_block.isApprox(Y_elem, 1e-8))
            << "AC1 block A0=\n" << Y_block
            << "\nper-component=\n" << Y_elem
            << "\ndiff=\n" << (Y_block - Y_elem);
    }

	MatrixXcd Y_params_ac2 = stability->compute_equivalent_admittance_parameters_num(ac_grids["AC2"], 1000);
	// Structural checks for the AC2 passive admittance matrix.
	// The network is symmetric (balanced 3-phase), so the dq result should be:
	//   - 2x2 (dq frame, one converter terminal)
	//   - diagonal: decoupled d and q axes for a balanced network
	//   - equal d and q entries
	//   - positive real part (passive)
	EXPECT_EQ(Y_params_ac2.rows(), 2);
	EXPECT_EQ(Y_params_ac2.cols(), 2);
	EXPECT_TRUE(Y_params_ac2.allFinite());
	// For a balanced 3-phase passive network in dq frame, Y_dq has the form:
	//   [[a, b], [-b, a]]  (equal diagonal, antisymmetric off-diagonal)
	// Diagonal entries should be equal
	EXPECT_NEAR(std::abs(Y_params_ac2(0, 0) - Y_params_ac2(1, 1)), 0.0, 1e-8);
	// Off-diagonal entries should be antisymmetric: Y(0,1) = -Y(1,0)
	EXPECT_NEAR(std::abs(Y_params_ac2(0, 1) + Y_params_ac2(1, 0)), 0.0, 1e-8);
	// Positive real part (passive element)
	EXPECT_GT(Y_params_ac2(0, 0).real(), 0.0);
    {
        MatrixXcd Y_elem = stability->compute_equivalent_admittance_parameters_num(
            ac_grids["AC2"], 1000, /*park_per_component=*/true);
        MatrixXcd Y_block = stability->compute_equivalent_admittance_parameters_num(
            ac_grids["AC2"], 1000, /*park_per_component=*/false);
        EXPECT_TRUE(Y_block.isApprox(Y_elem, 1e-8))
            << "AC2 block A0=\n" << Y_block
            << "\nper-component=\n" << Y_elem
            << "\ndiff=\n" << (Y_block - Y_elem);
    }

	MatrixXcd TF_mmc2_ac = stability->compute_transfer_function("MMC2", "AC", 1000);
	EXPECT_EQ(TF_mmc2_ac.rows(), 2);
	EXPECT_EQ(TF_mmc2_ac.cols(), 2);
	EXPECT_TRUE(TF_mmc2_ac.allFinite());


    delete stability;
}

// Park A0 on the assembled AC block vs per-element apply_transformation.
// No OPF: converters are skipped when forming the passive AC Y.
TEST_F(TestStabilityEstimate, AcBlockParkMatchesPerComponent) {
    Network net;

    Bus* bus1_ac = new Bus("ACBUS01", "AC1", 3);
    Bus* bus2_ac = new Bus("ACBUS02", "AC1", 3);
    Bus* bus3_ac = new Bus("ACBUS03", "AC2", 3);
    Bus* bus4_ac = new Bus("ACBUS04", "AC2", 3);

    Load* load2 = new Load("LOAD02", "AC2", 3, { 3859.46, 2.047, 0 });
    net.connectElementToBus(load2, 1, bus4_ac);

    AC_source* src1 = new AC_source("SRC01", "AC1", 3, 345e3, 0.1);
    net.connectElementToBus(src1, 1, bus1_ac);

    Impedance* br1_ac = new Impedance("br1_ac", "AC1", 3, std::complex<double>(1.0, 40.0));
    net.connectElementToBus(br1_ac, 1, bus1_ac);
    net.connectElementToBus(br1_ac, 2, bus2_ac);

    Impedance* br2_ac = new Impedance("br2_ac", "AC2", 3, std::complex<double>(1.0, 40.0));
    net.connectElementToBus(br2_ac, 1, bus3_ac);
    net.connectElementToBus(br2_ac, 2, bus4_ac);

    Bus* bus1_dc = new Bus("DCBUS01", "DC1", 2);
    Bus* bus2_dc = new Bus("DCBUS02", "DC1", 2);
    Impedance* br1_dc = new Impedance("br1_dc", "DC1", 2, 10.0);
    net.connectElementToBus(br1_dc, 1, bus1_dc);
    net.connectElementToBus(br1_dc, 2, bus2_dc);

    const double Vm_peak = 345.0e3 * std::sqrt(2.0 / 3.0);
    std::vector<double> converter_params = {
        2 * M_PI * 50, 50e6, 0, 0.0, Vm_peak, 50e6, 400e3,
        0.05, 1.07, 0.01, 400, 0.0005, 0.0001, 0.0
    };
    std::vector<double> controller_params = {
        1, 0, 0.001103374, 0.00073, 1, 0,
        0,
        1, 0, 6.6667e-07, 3.3333e-04, 1, 50e6,
        0,
        1, 0, 6.6667e-07, 3.3333e-04, 1, 0,
        1, 0, 120, 400, 1, 0,
        1, 0, 19.93, 4500, 1, 166.67,
        1, 0, 117.93, 8.5e4, 2, 666.67, 0,
        1, 0, 19.93, 4500, 2, 0, 0,
        0
    };
    MMC* mmc1 = new MMC("MMC1", "AC1_DC1", converter_params, controller_params);
    net.connectElementToBus(mmc1, 1, bus2_ac);
    net.connectElementToBus(mmc1, 2, bus1_dc);

    std::vector<double> converter_params2 = converter_params;
    converter_params2[1] = -50e6;
    converter_params2[5] = -50e6;
    MMC* mmc2 = new MMC("MMC2", "AC2_DC1", converter_params2, controller_params);
    net.connectElementToBus(mmc2, 1, bus3_ac);
    net.connectElementToBus(mmc2, 2, bus2_dc);

    StabilityEstimate stability;
    stability.add_areas(&net);
    auto& ac_grids = stability.get_ac_grids();
    ASSERT_TRUE(ac_grids.count("AC1"));
    ASSERT_TRUE(ac_grids.count("AC2"));

    const double freqs[] = { 100.0, 1000.0, 5000.0 };
    for (double f : freqs) {
        MatrixXcd Yb1 = stability.compute_equivalent_admittance_parameters_num(
            ac_grids["AC1"], f, /*park_per_component=*/false);
        MatrixXcd Ye1 = stability.compute_equivalent_admittance_parameters_num(
            ac_grids["AC1"], f, /*park_per_component=*/true);
        EXPECT_TRUE(Yb1.isApprox(Ye1, 1e-8))
            << "AC1 at " << f << " Hz, block=\n" << Yb1
            << "\nper-component=\n" << Ye1
            << "\ndiff=\n" << (Yb1 - Ye1);

        MatrixXcd Yb2 = stability.compute_equivalent_admittance_parameters_num(
            ac_grids["AC2"], f, /*park_per_component=*/false);
        MatrixXcd Ye2 = stability.compute_equivalent_admittance_parameters_num(
            ac_grids["AC2"], f, /*park_per_component=*/true);
        EXPECT_TRUE(Yb2.isApprox(Ye2, 1e-8))
            << "AC2 at " << f << " Hz, block=\n" << Yb2
            << "\nper-component=\n" << Ye2
            << "\ndiff=\n" << (Yb2 - Ye2);
    }
}

TEST_F(TestStabilityEstimate, P2PBlockParkVsPerComponent) {
    const std::filesystem::path jsonPath =
        std::filesystem::path(__FILE__).parent_path().parent_path()
        / "tests" / "data" / "p2p_hvdc_link.json";   // the former PowerImpedance P2P benchmark case
    ASSERT_TRUE(std::filesystem::exists(jsonPath)) << jsonPath;

    std::ifstream in(jsonPath);
    ASSERT_TRUE(in) << jsonPath;
    const JSON config = JSON::parse(in);

    Network net;
    SimulationBuilder builder;
    ASSERT_NO_THROW(builder.buildFromJSON(config, net));

    StabilityEstimate stability;
    stability.add_areas(&net);
    auto& ac_grids = stability.get_ac_grids();
    ASSERT_TRUE(ac_grids.count("AC1"));
    ASSERT_TRUE(ac_grids.count("AC2"));

    auto relErr = [](const MatrixXcd& a, const MatrixXcd& b) {
        const double nb = b.norm();
        if (nb < 1e-18)
            return a.norm();
        return (a - b).norm() / nb;
    };

    double maxRelY = 0.0;
    const double freqs[] = { 10.0, 50.0, 100.0, 500.0, 1000.0 };
    for (double f : freqs) {
        for (const char* area : { "AC1", "AC2" }) {
            MatrixXcd Yb = stability.compute_equivalent_admittance_parameters_num(
                ac_grids[area], f, /*park_per_component=*/false);
            MatrixXcd Ye = stability.compute_equivalent_admittance_parameters_num(
                ac_grids[area], f, /*park_per_component=*/true);
            ASSERT_EQ(Yb.rows(), Ye.rows()) << area << " at " << f << " Hz";
            ASSERT_EQ(Yb.cols(), Ye.cols()) << area << " at " << f << " Hz";
            const double rel = relErr(Yb, Ye);
            maxRelY = std::max(maxRelY, rel);
            EXPECT_LT(rel, 1e-6)
                << area << " at " << f << " Hz, rel=" << rel
                << "\nblock=\n" << Yb << "\nper-component=\n" << Ye;
        }
    }
    std::cout << "[P2P] max relative Yeq error (block vs per-component): "
              << maxRelY << "\n";

    const int nTime = 11;
    const double f0 = 10.0, f1 = 1000.0;
    auto sweepMs = [&](bool perComponent) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < nTime; ++k) {
            const double f = f0 * std::pow(f1 / f0, static_cast<double>(k) / (nTime - 1));
            (void)stability.compute_equivalent_admittance_parameters_num(
                ac_grids["AC1"], f, perComponent);
            (void)stability.compute_equivalent_admittance_parameters_num(
                ac_grids["AC2"], f, perComponent);
        }
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli>(t1 - t0).count();
    };
    const double msElem = sweepMs(true);
    const double msBlock = sweepMs(false);
    std::cout << "[P2P] Yeq sweep " << nTime << " freqs x AC1+AC2: per-component "
              << msElem << " ms, block " << msBlock << " ms"
              << " (block/per-component = " << (msElem > 0.0 ? msBlock / msElem : 0.0)
              << ")\n";
}

TEST_F(TestStabilityEstimate, AcBlockYeffDiffersFromA0WhenUnbalanced) {
    Network net;

    Bus* gnd = new Bus("gnd", "GND", 1);
    Bus* bsrc = new Bus("Bsrc", "AC1", 3);
    Bus* bmid = new Bus("Bmid", "AC1", 3);
    Bus* bpcc = new Bus("Bpcc", "AC1", 3);
    Bus* bdc = new Bus("Bdc", "DC1", 2);

    AC_source* src = new AC_source("Vs_ac", "AC1", 3, 200.0, 0.5);
    net.connectElementToBus(src, 1, bsrc);

    Resistor* r1 = new Resistor("R1", "AC1", 3, { 1.0, 1.0, 5.0 });
    net.connectElementToBus(r1, 1, bsrc);
    net.connectElementToBus(r1, 2, bmid);

    Inductor* l1 = new Inductor("L1", "AC1", 3, { 0.01 });
    net.connectElementToBus(l1, 1, bmid);
    net.connectElementToBus(l1, 2, bpcc);

    Capacitor* c1 = new Capacitor("C1", "AC1", 3, { 20e-6 });
    net.connectElementToBus(c1, 1, bpcc);
    net.connectElementToBus(c1, 2, gnd);

    DC_source* vdc = new DC_source("Vs_dc", "DC1", 2, std::vector<double>{ 200.0, -200.0 }, 0.1);
    net.connectElementToBus(vdc, 1, bdc);

    std::vector<double> converter_params = {
        2 * M_PI * 50, 0.0, 0.0, 0.0, 200.0, 0.0, 400.0,
        0.0529, 0.1663, 0.0017568, 36.0, 0.01, 10.0, 0.0
    };
    std::vector<double> controller_params = {
        0, 0, 1, 0, 0.000257, 0.0032, 1, 1000.0,
        0, 0, 0, 0,
        1, 0, 48.0, 480.0, 2, 0.0, 0.0,
        0, 0
    };
    MMC* mmc = new MMC("MMC1", "AC1_DC1", converter_params, controller_params);
    net.connectElementToBus(mmc, 1, bpcc);
    net.connectElementToBus(mmc, 2, bdc);

    StabilityEstimate stability;
    stability.add_areas(&net);
    auto& ac_grids = stability.get_ac_grids();
    ASSERT_TRUE(ac_grids.count("AC1"));

    const double freqs[] = { 80.0, 200.0, 400.0 };
    double maxRel = 0.0;
    for (double f : freqs) {
        MatrixXcd Ya0 = stability.compute_equivalent_admittance_parameters_num(
            ac_grids["AC1"], f, /*park_per_component=*/false, /*yeff=*/false);
        MatrixXcd Yeff = stability.compute_equivalent_admittance_parameters_num(
            ac_grids["AC1"], f, /*park_per_component=*/false, /*yeff=*/true);
        ASSERT_EQ(Ya0.rows(), 2);
        ASSERT_EQ(Yeff.rows(), 2);
        EXPECT_TRUE(Ya0.allFinite()) << "A0 at " << f << " Hz";
        EXPECT_TRUE(Yeff.allFinite()) << "Yeff at " << f << " Hz";
        const double nb = Ya0.norm();
        const double rel = nb < 1e-18 ? Yeff.norm() : (Yeff - Ya0).norm() / nb;
        maxRel = std::max(maxRel, rel);
    }
    EXPECT_GT(maxRel, 1e-6)
        << "expected unbalance C± correction, max rel=" << maxRel;
    std::cout << "[Yeff] max rel ||Yeff-A0||/||A0|| = " << maxRel << "\n";
}

// Yeff: Y at w -+ 3 w0 and the bands beyond the first cancel exactly (the Park kernels keep only the part of
// A0(w -+ 2 w0) that comes from Y(w -+ w0)); a 1-pin AC element maps to the balanced three-phase dq admittance.
TEST_F(TestStabilityEstimate, ParkYeffSidebandsCancelAndOnePinIsBalanced) {
    using cd = std::complex<double>;
    std::srand(7);   // NOLINT(bugprone-random-generator-seed): fixed seed, the test must be reproducible
    auto randY = [](int n, bool reciprocal) {
        MatrixXcd M = MatrixXcd::Random(n, n);
        if (reciprocal) M = (M + M.transpose()).eval();
        return matrixToVector(M);
    };
    for (const bool reciprocal : { true, false }) {
        std::vector<std::vector<std::vector<cd>>> Y;
        for (int j = 0; j < 6; ++j) Y.push_back(randY(6, reciprocal));     // 2 ports, w + (2j - 5) w0, j = 0 .. 5
        const MatrixXcd full = vectorToMatrix(apply_park_Yeff(Y[1], Y[2], Y[3], Y[4]));
        const MatrixXcd sub = vectorToMatrix(apply_park_Yeff(Y[2], Y[2], Y[3], Y[3]));
        const MatrixXcd order2 = vectorToMatrix(apply_park_Yeff_order(Y, 2));
        EXPECT_LT((full - sub).norm(), 1e-12 * full.norm()) << reciprocal;
        EXPECT_LT((order2 - sub).norm(), 1e-12 * full.norm()) << reciprocal;
    }
    // inductor L on one pin (1 x 1): Z_dq = [[j w L, w0 L], [-w0 L, j w L]], as the three-phase inductor (same kernels)
    const double L = 0.05, f0 = 50.0, f = 70.0;
    auto yL = [&](double fq) { return std::vector<std::vector<cd>>{ { 1.0 / cd(0.0, 2.0 * M_PI * fq * L) } }; };
    const MatrixXcd Y1 = vectorToMatrix(apply_park_A0(yL(f - f0), yL(f + f0)));
    ASSERT_EQ(Y1.rows(), 2);
    ASSERT_EQ(Y1.cols(), 2);
    const MatrixXcd Z = Y1.inverse();
    const double wL = 2.0 * M_PI * f * L, w0L = 2.0 * M_PI * f0 * L;
    EXPECT_LT(std::abs(Z(0, 0) - cd(0.0, wL)), 1e-9 * wL);
    EXPECT_LT(std::abs(Z(1, 1) - cd(0.0, wL)), 1e-9 * wL);
    EXPECT_LT(std::abs(Z(0, 1) - w0L), 1e-9 * wL);
    EXPECT_LT(std::abs(Z(1, 0) + w0L), 1e-9 * wL);
    std::vector<std::vector<cd>> Y3(3, std::vector<cd>(3, cd(0.0)));
    std::vector<std::vector<cd>> Y3p = Y3;
    for (int i = 0; i < 3; ++i) { Y3[i][i] = yL(f - f0)[0][0]; Y3p[i][i] = yL(f + f0)[0][0]; }
    EXPECT_LT((vectorToMatrix(apply_park_A0(Y3, Y3p)) - Y1).norm(), 1e-12 * Y1.norm());
    // 1-pin series element between two buses (2 x 2): 4 x 4 dq, one dq pair per terminal
    const std::vector<std::vector<cd>> s2m = { { yL(f - f0)[0][0], -yL(f - f0)[0][0] }, { -yL(f - f0)[0][0], yL(f - f0)[0][0] } };
    const std::vector<std::vector<cd>> s2p = { { yL(f + f0)[0][0], -yL(f + f0)[0][0] }, { -yL(f + f0)[0][0], yL(f + f0)[0][0] } };
    const MatrixXcd Y2 = vectorToMatrix(apply_park_A0(s2m, s2p));
    ASSERT_EQ(Y2.rows(), 4);
    EXPECT_LT((Y2.topLeftCorner(2, 2) - Y1).norm(), 1e-12 * Y1.norm());
    EXPECT_LT((Y2.topRightCorner(2, 2) + Y1).norm(), 1e-12 * Y1.norm());
}

// Periodic linearisation: band 0 of an AC area is the block A0 of the assembled abc Y (park_per_component not used)
// with the zero-sequence condition of yeff_zero_sequence, as the sidebands of the device stamp. The plain block A0 is
// not affected by the key. Network with an unbalanced zero-sequence path (grounded source and capacitors, unequal R).
TEST_F(TestStabilityEstimate, PeriodicBand0FollowsZeroSequenceKey) {
    Network net;
    Bus* gnd = new Bus("gnd", "GND", 1);
    Bus* bsrc = new Bus("Bsrc", "AC1", 3);
    Bus* bpcc = new Bus("Bpcc", "AC1", 3);
    AC_source* src = new AC_source("Vs_ac", "AC1", 3, 200.0, 0.5);
    net.connectElementToBus(src, 1, bsrc);
    Resistor* r1 = new Resistor("R1", "AC1", 3, { 1.0, 1.0, 5.0 });
    net.connectElementToBus(r1, 1, bsrc);
    net.connectElementToBus(r1, 2, bpcc);
    Capacitor* c1 = new Capacitor("C1", "AC1", 3, { 20e-6, 40e-6, 10e-6 });
    net.connectElementToBus(c1, 1, bpcc);
    net.connectElementToBus(c1, 2, gnd);
    Bus* bdc = new Bus("Bdc", "DC1", 2);
    DC_source* vdc = new DC_source("Vs_dc", "DC1", 2, std::vector<double>{ 200.0, -200.0 }, 0.1);
    net.connectElementToBus(vdc, 1, bdc);
    std::vector<double> converter_params = {
        2 * M_PI * 50, 0.0, 0.0, 0.0, 200.0, 0.0, 400.0,
        0.0529, 0.1663, 0.0017568, 36.0, 0.01, 10.0, 0.0
    };
    std::vector<double> controller_params = {
        0, 0, 1, 0, 0.000257, 0.0032, 1, 1000.0,
        0, 0, 0, 0,
        1, 0, 48.0, 480.0, 2, 0.0, 0.0,
        0, 0
    };
    MMC* mmc = new MMC("MMC1", "AC1_DC1", converter_params, controller_params);
    net.connectElementToBus(mmc, 1, bpcc);
    net.connectElementToBus(mmc, 2, bdc);

    StabilityEstimate plain;
    plain.add_areas(&net);
    SubNetwork* ac = plain.get_ac_grids().at("AC1");
    const double f = 80.0;
    // plain block A0: the key does not act
    plain.setYeffZeroSequenceOpen(true);
    const MatrixXcd A0open = plain.compute_equivalent_admittance_parameters_num(ac, f, false, false);
    plain.setYeffZeroSequenceOpen(false);
    const MatrixXcd A0raw = plain.compute_equivalent_admittance_parameters_num(ac, f, false, false);
    EXPECT_LT((A0open - A0raw).norm(), 1e-14 * A0raw.norm());

    StabilityEstimate per;
    per.add_areas(&net);
    EXPECT_THROW(per.setPeriodicLinearisation(true, 0), std::invalid_argument);
    per.setPeriodicLinearisation(true, 1);
    ASSERT_TRUE(per.getParkPerComponent());     // default: the band 0 must not use it
    SubNetwork* acp = per.get_ac_grids().at("AC1");
    per.setYeffZeroSequenceOpen(false);         // grounded: band 0 is the plain block A0
    const MatrixXcd B0grounded = per.compute_equivalent_admittance_parameters_num(acp, f);
    EXPECT_LT((B0grounded - A0raw).norm(), 1e-12 * A0raw.norm());
    per.setYeffZeroSequenceOpen(true);          // open (default): the zero sequence changes band 0
    const MatrixXcd B0open = per.compute_equivalent_admittance_parameters_num(acp, f);
    EXPECT_GT((B0open - A0raw).norm(), 1e-6 * A0raw.norm());
    per.setParkPerComponent(false);
    EXPECT_LT((per.compute_equivalent_admittance_parameters_num(acp, f) - B0open).norm(), 1e-14 * B0open.norm());
}

// Characteristic loci and the critical-mode estimate on known transfer functions.
TEST_F(TestStabilityEstimate, LociAndCriticalModeOfKnownLoop) {
    using cd = std::complex<double>;
    // 2x2 loop H(s) = diag(L1, L2): L1 = k / ((s/a + 1)(s/b + 1)(s/c + 1)) has a lightly damped
    // closed-loop pair; L2 is a small first-order loop. The closed-loop poles of 1 + L1 are known.
    const double a = 2.0 * M_PI * 5.0, b = 2.0 * M_PI * 20.0, c = 2.0 * M_PI * 40.0, k = 8.0;
    auto L1 = [&](cd s) { return k / ((s / a + 1.0) * (s / b + 1.0) * (s / c + 1.0)); };
    auto L2 = [&](cd s) { return 0.2 / (s / (2.0 * M_PI * 100.0) + 1.0); };
    std::vector<double> f;
    std::vector<Eigen::MatrixXcd> H;
    for (int p = 0; p < 400; ++p) {
        const double fq = std::pow(10.0, -1.0 + 4.0 * p / 399.0);
        const cd s(0.0, 2.0 * M_PI * fq);
        Eigen::MatrixXcd M = Eigen::MatrixXcd::Zero(2, 2);
        M(0, 0) = L1(s); M(1, 1) = L2(s);
        f.push_back(fq); H.push_back(M);
    }
    const auto d = StabilityEstimate::computeLoci(f, H, { "DEV1:d", "DEV2:d" });
    ASSERT_GE(d.kMin, 0);
    ASSERT_EQ(d.modeShape.size(), 2u);
    EXPECT_EQ(d.modeShape[0].first, "DEV1");
    EXPECT_GT(d.modeShape[0].second, 0.99);
    // closed-loop poles of 1 + L1: roots of (s/a+1)(s/b+1)(s/c+1) + k
    Eigen::Vector4d poly;   // coefficients of s^3 .. s^0
    poly << 1.0 / (a * b * c), (1.0 / (a * b) + 1.0 / (a * c) + 1.0 / (b * c)), (1.0 / a + 1.0 / b + 1.0 / c), 1.0 + k;
    Eigen::Matrix3d comp = Eigen::Matrix3d::Zero();
    comp(0, 0) = -poly(1) / poly(0); comp(0, 1) = -poly(2) / poly(0); comp(0, 2) = -poly(3) / poly(0);
    comp(1, 0) = 1.0; comp(2, 1) = 1.0;
    const Eigen::Vector3cd roots = comp.eigenvalues();
    cd pole(0, 0);
    for (int i = 0; i < 3; ++i) if (roots(i).imag() > pole.imag()) pole = roots(i);
    auto g = [&](double fq, cd& val) {
        const cd s(0.0, 2.0 * M_PI * fq);
        val = (1.0 + L1(s)) * (1.0 + L2(s));
        return true;
    };
    const auto me = StabilityEstimate::estimateMode(g, d.f[static_cast<size_t>(d.kMin)]);
    ASSERT_TRUE(me.ok);
    EXPECT_NEAR(me.frequencyHz, pole.imag() / (2.0 * M_PI), 1e-3 * pole.imag() / (2.0 * M_PI));
    EXPECT_NEAR(me.zeta, -pole.real() / std::abs(pole), 1e-3);
}

// Every dip of every locus is a candidate mode (not only the closest approach): a lightly damped mode
// on a second locus is listed and estimated, and the scan's damping criterion uses the least damped mode.
TEST_F(TestStabilityEstimate, LociListEveryDipAndDampingCriterionUsesLeastDampedMode) {
    using cd = std::complex<double>;
    const double a = 2.0 * M_PI * 5.0, b = 2.0 * M_PI * 20.0, c = 2.0 * M_PI * 40.0, k = 8.0;
    auto L1 = [&](cd s) { return k / ((s / a + 1.0) * (s / b + 1.0) * (s / c + 1.0)); };
    // L3 = -g 2 zr wr s / (s^2 + 2 zr wr s + wr^2): 1 + L3 = 0 at s^2 + 2 zr (1 - g) wr s + wr^2 = 0
    const double wr = 2.0 * M_PI * 60.0, zr = 0.2, gr = 0.9;
    auto L3 = [&](cd s) { return -gr * 2.0 * zr * wr * s / (s * s + 2.0 * zr * wr * s + wr * wr); };
    std::vector<double> f;
    std::vector<Eigen::MatrixXcd> H;
    for (int p = 0; p < 600; ++p) {
        const double fq = std::pow(10.0, -1.0 + 4.0 * p / 599.0);
        const cd s(0.0, 2.0 * M_PI * fq);
        Eigen::MatrixXcd M = Eigen::MatrixXcd::Zero(2, 2);
        M(0, 0) = L1(s); M(1, 1) = L3(s);
        f.push_back(fq); H.push_back(M);
    }
    const auto d = StabilityEstimate::computeLoci(f, H, { "DEV1:d", "DEV3:d" });
    // the dip of the second locus near 60 Hz is a candidate, with DEV3 as its device
    const StabilityEstimate::LociData::Mode* dip = nullptr;
    for (const auto& m : d.modes)
        if (std::abs(d.f[static_cast<size_t>(m.k)] - 60.0) < 3.0) dip = &m;
    ASSERT_NE(dip, nullptr);
    EXPECT_LT(dip->distance, 0.2);
    ASSERT_FALSE(dip->shape.empty());
    EXPECT_EQ(dip->shape.front().first, "DEV3");
    auto g = [&](double fq, cd& val) {
        const cd s(0.0, 2.0 * M_PI * fq);
        val = (1.0 + L1(s)) * (1.0 + L3(s));
        return true;
    };
    const auto me = StabilityEstimate::estimateMode(g, d.f[static_cast<size_t>(dip->k)]);
    ASSERT_TRUE(me.ok);
    const double zc = zr * (1.0 - gr);   // closed-loop damping ratio of the 60 Hz pair: 2 %
    EXPECT_NEAR(me.frequencyHz, 60.0 * std::sqrt(1.0 - zc * zc), 1e-3 * 60.0);
    EXPECT_NEAR(me.zeta, zc, 1e-3);

    // damping criterion: the least damped mode decides; without it (older files) the critical mode
    StabilityScanPoint p;
    p.evaluated = true; p.Z = 0; p.verdict = "stable";
    p.modeZetaPct = 5.0; p.leastZetaPct = 1.0;
    EXPECT_FALSE(stabilityScanAcceptable(p, "damping", 1.5));
    p.leastZetaPct = std::numeric_limits<double>::quiet_NaN();
    EXPECT_TRUE(stabilityScanAcceptable(p, "damping", 1.5));
}

// The scan reads the least damped mode from <stem>_margins.json, and a study that recorded a failed
// operating point (nyquist JSON "operating_point": {"failed": true}) is not evaluated.
TEST_F(TestStabilityEstimate, ScanReadsLeastDampedModeAndFailedOperatingPoint) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "harmony_test_scan_point";
    std::filesystem::create_directories(dir);
    {
        std::ofstream n(dir / "system_nyquist.json");
        n << "{\"closed_loop_open_rhp_poles\": 0, \"verdict\": \"stable\", "
             "\"operating_point\": {\"source\": \"opf\", \"vsc_control\": false, \"failed\": false, \"note\": \"\"}}\n";
        std::ofstream m(dir / "system_margins.json");
        m << "{\"min_distance\": 0.3, \"min_distance_frequency_hz\": 38.0, \"critical_mode_frequency_hz\": 38.05, "
             "\"critical_mode_damping_ratio\": 0.0154, \"least_damped_mode_frequency_hz\": 131.75, "
             "\"least_damped_mode_damping_ratio\": 0.0140, \"least_damped_mode_device\": \"MMC2\", "
             "\"mode_shape\": [{\"device\": \"MMC1\", \"participation\": 0.7}]}\n";
    }
    StabilityScanPoint p = readStabilityScanPoint(dir.string(), "system", 1.0);
    ASSERT_TRUE(p.evaluated);
    EXPECT_NEAR(p.leastZetaPct, 1.40, 1e-9);
    EXPECT_NEAR(p.leastHz, 131.75, 1e-9);
    EXPECT_EQ(p.leastDevice, "MMC2");
    EXPECT_FALSE(stabilityScanAcceptable(p, "damping", 1.5));   // the critical 38 Hz mode alone would pass
    {
        std::ofstream n(dir / "system_nyquist.json");
        n << "{\"closed_loop_open_rhp_poles\": 0, \"verdict\": \"stable\", "
             "\"operating_point\": {\"source\": \"parameters\", \"vsc_control\": true, \"failed\": true, "
             "\"note\": \"the OPF did not solve\"}}\n";
    }
    p = readStabilityScanPoint(dir.string(), "system", 1.0);
    EXPECT_FALSE(p.evaluated);
    EXPECT_NE(p.message.find("no operating point"), std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// P of the exact count covers only the devices that enter the determinant: two electrically separate
// islands, each with an MMC; a single-device cut of MMC1 contains MMC1 only, so RHP poles of MMC2 (an
// unstable device in the other island) must not enter P of that cut. The system cut contains both.
TEST_F(TestStabilityEstimate, CountTakesOpenLoopPolesOfTheCutDevicesOnly) {
    Network net;
    const double Vm_peak = 345.0e3 * std::sqrt(2.0 / 3.0);
    const std::vector<double> converter_params = {
        2 * M_PI * 50, 50e6, 0, 0.0, Vm_peak, 50e6, 400e3,
        0.05, 1.07, 0.01, 400, 0.0005, 0.0001, 0.0
    };
    const std::vector<double> controller_params = {
        1, 0, 0.001103374, 0.00073, 1, 0,
        0,
        1, 0, 6.6667e-07, 3.3333e-04, 1, 50e6,
        0,
        1, 0, 6.6667e-07, 3.3333e-04, 1, 0,
        1, 0, 120, 400, 1, 0,
        1, 0, 19.93, 4500, 1, 166.67,
        1, 0, 117.93, 8.5e4, 2, 666.67, 0,
        1, 0, 19.93, 4500, 2, 0, 0,
        0
    };
    for (int island = 1; island <= 2; ++island) {
        const std::string i = std::to_string(island);
        const std::string ac = "AC" + i, dc = "DC" + i;
        Bus* bsrc = new Bus("ACBUS" + i + "1", ac, 3);
        Bus* bpcc = new Bus("ACBUS" + i + "2", ac, 3);
        Bus* bdc = new Bus("DCBUS" + i + "1", dc, 2);
        AC_source* src = new AC_source("SRC" + i, ac, 3, 345e3, 0.1);
        net.connectElementToBus(src, 1, bsrc);
        Impedance* br = new Impedance("br" + i, ac, 3, std::complex<double>(1.0, 40.0));
        net.connectElementToBus(br, 1, bsrc);
        net.connectElementToBus(br, 2, bpcc);
        DC_source* vdc = new DC_source("VDC" + i, dc, 2, std::vector<double>{ 200e3, -200e3 }, 0.1);
        net.connectElementToBus(vdc, 1, bdc);
        MMC* mmc = new MMC("MMC" + i, ac + "_" + dc, converter_params, controller_params);
        net.connectElementToBus(mmc, 1, bpcc);
        net.connectElementToBus(mmc, 2, bdc);
    }
    StabilityEstimate stability;
    stability.add_areas(&net);
    (void)stability.compute_transfer_function("MMC1", "AC", 100.0);
    EXPECT_EQ(stability.cutDevices(), std::vector<std::string>({ "MMC1" }));
    (void)stability.compute_transfer_function("system", "system", 100.0);
    EXPECT_EQ(stability.cutDevices(), std::vector<std::string>({ "MMC1", "MMC2" }));

    // MMC2 has two RHP poles: P of the MMC1 cut is 0, of the system 2
    EXPECT_EQ(StabilityEstimate::openLoopRhpOfDevices({ "MMC2: 2" }, 2, { "MMC1" }), 0);
    EXPECT_EQ(StabilityEstimate::openLoopRhpOfDevices({ "MMC2: 2" }, 2, { "MMC1", "MMC2" }), 2);
    // periodic linearisation replaces the device's LTI count; details that do not add up: unknown (-1)
    EXPECT_EQ(StabilityEstimate::openLoopRhpOfDevices({ "MMC1: 1", "MMC1 (bands -1..1): 3", "MMC2: 2" }, 5, { "MMC1" }), 3);
    EXPECT_EQ(StabilityEstimate::openLoopRhpOfDevices({ "MMC2: 2" }, 3, { "MMC1" }), -1);
    EXPECT_EQ(StabilityEstimate::openLoopRhpOfDevices({}, 0, { "MMC1" }), 0);
}

// The 100 Hz terminal voltage of a station from its grid (solvePeriodicOperatingPoint): Case E of
// benchmarking/PSCAD/pscad_unbalanced (series capacitor with one phase bypassed) and the transposed line of Case D.
TEST_F(TestStabilityEstimate, PeriodicOperatingPoint) {
    for (const char* name : { "e_0p3_yd", "d_transposed" }) {
        const std::filesystem::path jsonPath = std::filesystem::path(__FILE__).parent_path().parent_path()
            / "benchmarking" / "PSCAD" / "pscad_unbalanced" / "harmony" / (std::string(name) + ".json");
        if (!std::filesystem::exists(jsonPath)) GTEST_SKIP() << jsonPath;
        std::ifstream in(jsonPath);
        const JSON config = JSON::parse(in);
        Network net;
        SimulationBuilder builder;
        ASSERT_NO_THROW(builder.buildFromJSON(config, net));
        auto* mmc = dynamic_cast<DynamicDevice*>(net.getElements().at("MMC1"));
        ASSERT_NE(mmc, nullptr);
        mmc->solveEquilibrium();
        mmc->computeABCD();
        StabilityEstimate stability;
        stability.add_areas(&net);
        StabilityEstimate::PeriodicOperatingPoint op;
        ASSERT_NO_THROW(op = stability.solvePeriodicOperatingPoint(mmc)) << name;
        const double V = op.V0.norm();
        EXPECT_LT(op.residual, 1e-6) << name;
        EXPECT_LE(op.iterations, 10) << name;
        // the sources carry the operating point of the case
        EXPECT_NEAR(std::abs(op.source_scale), 1.0, 0.01) << name;
        if (std::string(name) == "d_transposed") {
            EXPECT_LT(op.v_neg, 1e-6 * V);
            EXPECT_LT(op.i_neg, 1e-6 * op.I0.norm());
        }
        else {
            EXPECT_GT(op.v_neg, 0.03 * V);
            EXPECT_LT(op.v_neg, 0.045 * V);
            // the device is left with that input and its orbit
            Eigen::VectorXd mean;
            Eigen::VectorXcd phasor;
            mmc->periodicPortCurrent(mean, phasor);
            EXPECT_LT(std::abs(phasor(1) - op.Id) + std::abs(phasor(2) - op.Iq), 1e-12 * op.I0.norm());
            // the same orbit from the input given directly
            mmc->setPeriodicInput(op.Ud, op.Uq, op.Udc);
            mmc->solvePeriodicOrbit();
            mmc->periodicPortCurrent(mean, phasor);
            EXPECT_LT(std::abs(phasor(1) - op.Id) + std::abs(phasor(2) - op.Iq), 1e-9 * op.I0.norm());
            // a negative-sequence impedance of the station of some tens of ohm
            EXPECT_GT(op.v_neg / op.i_neg, 30.0);
            EXPECT_LT(op.v_neg / op.i_neg, 60.0);
        }
    }
}

// A plant (PV, ports [d, q], no DC side) behind an unbalanced series inductance: the operating point solved with the
// grid; with equal inductances there is no 100 Hz component.
TEST_F(TestStabilityEstimate, PeriodicOperatingPointPlant) {
    const std::filesystem::path jsonPath = std::filesystem::path(__FILE__).parent_path().parent_path()
        / "benchmarking" / "PSCAD" / "pscad_time_domain" / "harmony" / "pv_vstep.json";
    if (!std::filesystem::exists(jsonPath)) GTEST_SKIP() << jsonPath;
    std::ifstream in(jsonPath);
    const JSON base = JSON::parse(in);
    for (const bool unbalanced : { true, false }) {
        JSON config = base;
        for (auto& c : config["components"])
            if (c["type"] == "inductor")
                c["values"] = unbalanced ? std::vector<double>{ 2e-5, 4e-5, 1e-5 } : std::vector<double>{ 2e-5, 2e-5, 2e-5 };
        Network net;
        SimulationBuilder builder;
        ASSERT_NO_THROW(builder.buildFromJSON(config, net));
        auto* pv = dynamic_cast<DynamicDevice*>(net.getElements().at("PV1"));
        ASSERT_NE(pv, nullptr);
        pv->solveEquilibrium();
        pv->computeABCD();
        StabilityEstimate stability;
        stability.add_areas(&net);
        StabilityEstimate::PeriodicOperatingPoint op;
        ASSERT_NO_THROW(op = stability.solvePeriodicOperatingPoint(pv)) << unbalanced;
        const double V = op.V0.norm();
        std::cout << "[plant] unbalanced " << unbalanced << ": V_neg " << op.v_neg / V << " of V, I_neg " << op.i_neg
                  << " A (mean " << op.I0.norm() << " A), sources x " << std::abs(op.source_scale) << ", "
                  << op.iterations << " iterations, residual " << op.residual << "\n";
        EXPECT_LT(op.residual, 1e-6);
        EXPECT_EQ(op.Udc, std::complex<double>(0.0));
        if (unbalanced) {
            EXPECT_GT(op.v_neg, 1e-3 * V);
            EXPECT_LT(op.v_neg, 0.1 * V);
            Eigen::VectorXd mean;
            Eigen::VectorXcd phasor;
            pv->periodicPortCurrent(mean, phasor);
            ASSERT_EQ(phasor.size(), 2);
            EXPECT_LT(std::abs(phasor(0) - op.Id) + std::abs(phasor(1) - op.Iq), 1e-12 * op.I0.norm());
        }
        else
            EXPECT_LT(op.v_neg, 1e-6 * V);
    }
}
