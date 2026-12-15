/**
 * @file example_OPF_all_components.cpp
 * @brief C++ twin of src/examples/json/opf_all_components.json: an OPF with every passive element
 *        and both converter types.
 *
 * The point-to-point case with, in AC1, a shunt capacitor; in AC2, the line made of a series resistor,
 * an inductor and a closed switch, with an open switch in parallel (left out of the OPF); a 2LC that
 * holds the DC voltage instead of the second MMC; and a DC hub bus without converter between two DC
 * branches (impedance and resistor) with a constant-power DC load and a resistive DC load.
 * MMC1 holds the DC voltage (640 kV pole to pole, so that the 345 kV converter terminals need an insertion
 * index |m| = 2 Vpk / V_dc = 0.88 <= 1), the 2LC sends 40 MW to AC2.
 */
#include "Examples.h"

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/OPF/Powerflow.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_OPF_all_components(bool plotting_enabled) {
    Network net;
    const double w = 314.159265358979;
    const double Vpk = 345e3 * std::sqrt(2.0 / 3.0);   // peak phase voltage of the 345 kV grids

    // ---------- AC buses
    Bus* ac1 = new Bus("ACBUS01", "AC1", 3);
    Bus* ac2 = new Bus("ACBUS02", "AC1", 3);
    Bus* ac3 = new Bus("ACBUS03", "AC1", 3);
    Bus* ac4 = new Bus("ACBUS04", "AC2", 3);
    Bus* ac5 = new Bus("ACBUS05", "AC2", 3);
    Bus* ac6 = new Bus("ACBUS06", "AC2", 3);
    Bus* ac7 = new Bus("ACBUS07", "AC2", 3);
    Bus* ac8 = new Bus("ACBUS08", "AC2", 3);

    // ---------- load and sources
    net.connectElementToBus(new Load("LOAD02", "AC2", 3, { 2280.0, 1.457, 0.0 }), 1, ac6);

    AC_source* src1 = new AC_source("SRC01", "AC1", 3, 281691.3786616803, 0.025);
    std::map<std::string, double> src1_info = { {"Pmax", 250.0}, {"Pmin", 10.0}, {"Qmax", 10.0}, {"Qmin", -10.0},
        {"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Ref", 1}, {"Vg", 365.7} };
    src1->setOPFInfo(src1_info);
    net.connectElementToBus(src1, 1, ac1);

    AC_source* grid2 = new AC_source("GRID2", "AC2", 3, 281691.3786616803, 0.025);
    std::map<std::string, double> grid2_info = { {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
        {"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1} };
    grid2->setOPFInfo(grid2_info);
    net.connectElementToBus(grid2, 1, ac6);

    // ---------- AC1: line, transformer, shunt capacitor
    Impedance* br1 = new Impedance("br1_ac", "AC1", 3, std::complex<double>(1.25, 35.0));
    net.connectElementToBus(br1, 1, ac1);
    net.connectElementToBus(br1, 2, ac2);
    const std::vector<double> tr_values = { 0.125, 1000.0, 0.125, 1000.0, 999.9525 };
    Transformer_classic* tr1 = new Transformer_classic("TR1", "AC1", 3, tr_values);
    net.connectElementToBus(tr1, 1, ac2);
    net.connectElementToBus(tr1, 2, ac3);
    net.connectElementToBus(new Capacitor("C_sh", "AC1", 3, { 1.3e-7 }), 1, ac2);

    // ---------- AC2: transformer, R + L + closed switch, open switch in parallel
    Transformer_classic* tr2 = new Transformer_classic("TR2", "AC2", 3, tr_values);
    net.connectElementToBus(tr2, 1, ac4);
    net.connectElementToBus(tr2, 2, ac5);
    Resistor* r2 = new Resistor("R2", "AC2", 3, { 1.25 });
    net.connectElementToBus(r2, 1, ac5);
    net.connectElementToBus(r2, 2, ac7);
    Inductor* l2 = new Inductor("L2", "AC2", 3, { 35.0 / w });
    net.connectElementToBus(l2, 1, ac7);
    net.connectElementToBus(l2, 2, ac8);
    Switch* swc = new Switch("SW_closed", "AC2", 3, { true, true, true });
    net.connectElementToBus(swc, 1, ac8);
    net.connectElementToBus(swc, 2, ac6);
    Switch* swo = new Switch("SW_open", "AC2", 3, { false, false, false });
    net.connectElementToBus(swo, 1, ac5);
    net.connectElementToBus(swo, 2, ac6);

    // ---------- DC network: hub bus DCBUS03 without converter, with two DC loads
    Bus* dc1 = new Bus("DCBUS01", "DC1", 2);
    Bus* dc2 = new Bus("DCBUS02", "DC1", 2);
    Bus* dc3 = new Bus("DCBUS03", "DC1", 2);
    Impedance* zdc = new Impedance("Zdc1", "DC1", 2, 5.0);
    net.connectElementToBus(zdc, 1, dc1);
    net.connectElementToBus(zdc, 2, dc3);
    Resistor* rdc = new Resistor("Rdc2", "DC1", 2, { 5.0 });
    net.connectElementToBus(rdc, 1, dc3);
    net.connectElementToBus(rdc, 2, dc2);
    net.connectElementToBus(new LoadPQ("LoadDC", "DC1", 2, { 5e6, 0.0 }), 1, dc3);
    net.connectElementToBus(new Load("RloadDC", "DC1", 2, { 100000.0, 0.0, 0.0 }), 1, dc3);

    // ---------- MMC1 (DC voltage 640 kV, rectifier from AC1)
    const std::vector<double> mmc_params = {
        w, -50e6, 0.0, 0.0, Vpk, -50e6, 640e3, 0.05, 1.07, 0.01, 400, 0.0005, 0.0001, 0.0 };
    const std::vector<double> mmc_ctrl = {
        1, 0, 0.001103374, 0.00073, 1, 0,          // pll
        1, 0, 0.05, 2.0, 1, 640e3,                 // dc_voltage
        0,                                         // active_power
        0,                                         // ac_voltage
        1, 0, 6.6667e-07, 3.3333e-04, 1, 0,        // reactive_power
        1, 0, 120, 400, 1, 0,                      // energy
        1, 0, 19.93, 4500, 1, -41.66,              // zcc
        1, 0, 117.93, 8.5e4, 2, -89.71, 0,         // occ
        1, 0, 19.93, 4500, 2, 0, 0,                // ccc
        0 };                                       // droop
    MMC* mmc1 = new MMC("MMC1", "AC1_DC1", mmc_params, mmc_ctrl);
    net.connectElementToBus(mmc1, 1, ac3);
    net.connectElementToBus(mmc1, 2, dc1);

    // ---------- VSC2: 2LC, active power 40 MW into AC2
    // omega_0, P_nom, Q_nom, theta_nom, V_ac, P_dc, V_dc, L_reactor, R_reactor, t_delay, pade_order
    const std::vector<double> vsc_params = { w, 40e6, 0.0, 0.0, Vpk, 40e6, 640e3, 0.1, 0.3, 0.0002, 3.0 };
    // pll, dc_voltage, active_power, ac_voltage, reactive_power, energy, zcc, occ, ccc, droop, gfm
    const std::vector<double> vsc_ctrl = {
        1, 0, 0.0007, 0.014, 1, 0,                 // pll
        0,                                         // dc_voltage
        1, 0, 1.5e-7, 1.5e-4, 1, 40e6,             // active_power
        0,                                         // ac_voltage
        1, 0, 1.5e-7, 1.5e-4, 1, 0.0,              // reactive_power
        0, 0,                                      // energy, zcc
        1, 0, 100.0, 300.0, 2, 0.0, 0.0,           // occ
        0, 0, 0 };                                 // ccc, droop, gfm
    TwoLC* vsc2 = new TwoLC("VSC2", "AC2_DC1", vsc_params, vsc_ctrl);
    net.connectElementToBus(vsc2, 1, ac4);
    net.connectElementToBus(vsc2, 2, dc2);

    // ---------- OPF (as the "opf" computation of the JSON case)
    std::map<std::string, double> g;
    g["omega"] = w;
    g["baseMVA"] = 100.0;
    g["ACbaseKV"] = 345.0;
    g["DCbaseKV"] = 640.0;
    g["ACZbase"] = g["ACbaseKV"] * g["ACbaseKV"] / g["baseMVA"];
    g["DCZbase"] = g["DCbaseKV"] * g["DCbaseKV"] / g["baseMVA"];
    PowerFlow pf;
    pf.make_OPF(&net, g, /*vscControl=*/true, /*writeTxt=*/false, /*plotResult=*/false && plotting_enabled,
        /*print_info=*/false, /*include_dc=*/true, /*MISOCP=*/true);
}
