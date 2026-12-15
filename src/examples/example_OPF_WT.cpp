/**
 * @file example_OPF_WT.cpp
 * @brief Runnable example: OPF study including a wind-turbine plant.
 */
#include "Examples.h"

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/OPF/Powerflow.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_OPF_WT(bool plotting_enabled /*=true*/)
{
    Network net;

    /* ---------- 1.1 Create AC Buses ---------- */
    Bus* bus1_ac = new Bus("ACBUS01", "AC1", 3); // WT side
    Bus* bus2_ac = new Bus("ACBUS02", "AC1", 3);
    Bus* bus3_ac = new Bus("ACBUS03", "AC1", 3); // MMC1 side

    Bus* bus4_ac = new Bus("ACBUS04", "AC2", 3); // MMC2 side
    Bus* bus5_ac = new Bus("ACBUS05", "AC2", 3);
    Bus* bus6_ac = new Bus("ACBUS06", "AC2", 3); // load side

    /* ---------- 1.2 Add AC Load ---------- */
    std::vector<double> load_params2 = { 3859.46, 2.047, 0 };
    Load* load2 = new Load("LOAD02", "AC2", 3, load_params2);
    net.connectElementToBus(load2, 1, bus6_ac);

    /* ---------- 1.3 Add Wind Turbines ---------- */
    // Same per-unit machine as the 2.14 MVA plant, scaled to the 20 MW OPF rating.
    const std::vector<double> wt4_plant = {
        20e6, 0.0, 690.0, 50.0, 0.0, 1200.0,
        0.0, 1.1342e-5,
        2.14e-4, 2.14e-5, 2.988837738062426, 458.5633803868, 0.41105672,
        0.280374, 0.0,
        152.854, 1.225, 11.0, 4.0, 25.0, 0.0, 28.0, 1.183658834e9, 0.0,
        0.055832, 0.045068, 5.671e-5, 0.027916, 360.0,
        1.0, 1440.0, 1.5, 1.15
    };
    const std::vector<double> wt4_control = {
        1, 0, 0.05325027336821547, 0.3550018224547698, 1, 0,
        1, 0, 2.0, 40.0, 1, 1200.0,
        1, 0, 0.01, 0.5, 1, 20e6,
        1, 0, 2.0e4, 5.0e4, 1, 0,
        1, 0, 1.0e-4, 0.02, 1, 0,
        1, 0, 20.0, 200.0, 1, 0,
        1, 0, 0.19044, 9.522, 2, 0, 0,
        1, 0, 0.19044, 9.522, 2, 0, 0,
        1, 0, 40.0, 4.0, 1, 0,
        1
    };

    // Two identical 690 V turbines as one park behind an ideal unit transformer to the 345 kV bus.
    WT4plant* wt2 = new WT4plant("WT4_01", "AC1", wt4_plant, wt4_control);
    wt2->setUnits(2);
    wt2->setGridVoltage(345e3);
    net.connectElementToBus(wt2, 1, bus1_ac);

    /* ---------- 1.4 Add AC Branches ---------- */
    std::complex<double> ACZ1(1.25, 35);
    Impedance* br1_ac = new Impedance("br1_ac", "AC1", 3, ACZ1);
    net.connectElementToBus(br1_ac, 1, bus1_ac);
    net.connectElementToBus(br1_ac, 2, bus2_ac);

    std::complex<double> ACZ2(1.25, 35);
    Impedance* br2_ac = new Impedance("br2_ac", "AC2", 3, ACZ2);
    net.connectElementToBus(br2_ac, 1, bus5_ac);
    net.connectElementToBus(br2_ac, 2, bus6_ac);

    /* ---------- 1.5 Add AC Transformers ---------- */
    // 1:1 transformer: 30 ohm leakage (0.025 p.u. on 100 MVA), magnetising reactance 314 kohm.
    std::vector<double> tr_values = {
        0.125,
        1000.0,
        0.125,
        1000.0,
        999.9525
    };

    Transformer_classic* tr1 = new Transformer_classic("TR1", "AC1", 3, tr_values);
    net.connectElementToBus(tr1, 1, bus2_ac);
    net.connectElementToBus(tr1, 2, bus3_ac);

    Transformer_classic* tr2 = new Transformer_classic("TR2", "AC2", 3, tr_values);
    net.connectElementToBus(tr2, 1, bus4_ac);
    net.connectElementToBus(tr2, 2, bus5_ac);

    /* ---------- 1.6 Grid equivalents (voltage and frequency reference of each AC area) ---------- */
    // 345 kV line-to-line RMS = 281.69 kV peak phase, behind 0.025 H. Both take part in the OPF.
    const double Vgrid = 345e3 * std::sqrt(2.0 / 3.0);
    std::map<std::string, double> grid_info = {
        {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
        {"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1}
    };
    AC_source* grid1 = new AC_source("GRID1", "AC1", 3, Vgrid, 0.025);
    net.connectElementToBus(grid1, 1, bus2_ac);
    grid1->setOPFInfo(grid_info);
    AC_source* grid2 = new AC_source("GRID2", "AC2", 3, Vgrid, 0.025);
    net.connectElementToBus(grid2, 1, bus6_ac);
    grid2->setOPFInfo(grid_info);

    /* ---------- 2.1 Create DC Buses ---------- */
    Bus* bus1_dc = new Bus("DCBUS01", "DC1", 2);
    Bus* bus2_dc = new Bus("DCBUS02", "DC1", 2);

    /* ---------- 2.2 Create DC Branch ---------- */
    double DCR1 = 10;
    Impedance* br1_dc = new Impedance("br1_dc", "DC1", 2, DCR1);
    net.connectElementToBus(br1_dc, 1, bus1_dc);
    net.connectElementToBus(br1_dc, 2, bus2_dc);

    /* ---------- 2.3 Create Converters (MMC machine signs: Pac,Pdc > 0 = inverter) ---------- */
    std::vector<double> converter_params1 = {
        2 * M_PI * 50,
        50.0 * 1e6,
        0,
        0.0,
        345e3 * std::sqrt(2.0 / 3.0),   // AC voltage, peak phase
        50 * 1e6,
        640.0 * 1e3,
        0.05,
        1.07,
        0.01,
        400,
        0.0005,
        0.0001,
        0.0
    };

    std::vector<double> controller_params1 = {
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

    MMC* mmc1 = new MMC("MMC1", "AC1_DC1", converter_params1, controller_params1);
    net.connectElementToBus(mmc1, 1, bus3_ac);
    net.connectElementToBus(mmc1, 2, bus1_dc);

    // Rectifier seed: Pac,Pdc < 0 (AC import / DC export)
    std::vector<double> converter_params2 = {
        2 * M_PI * 50,
        -50.0 * 1e6,
        -20e6,
        0.0,
        345e3 * std::sqrt(2.0 / 3.0),   // AC voltage, peak phase
        -50 * 1e6,
        640.0 * 1e3,
        0.05,
        1.07,
        0.01,
        400,
        0.0005,
        0.0001,
        0.0
    };

    std::vector<double> controller_params2 = {
        1, 0, 0.001103374, 0.00073, 1, 0,
        1, 0, 0.05, 2.0, 1, 640e3,
        0,
        0,
        1, 0, 6.6667e-07, 3.3333e-04, 1, -20e6,
        1, 0, 120, 400, 1, 0,
        1, 0, 19.93, 4500, 1, -41.66,
        1, 0, 117.93, 8.5e4, 2, -89.71, 0,
        1, 0, 19.93, 4500, 2, 0, 0,
        0
    };

    MMC* mmc2 = new MMC("MMC2", "AC2_DC1", converter_params2, controller_params2);
    net.connectElementToBus(mmc2, 1, bus4_ac);
    net.connectElementToBus(mmc2, 2, bus2_dc);

    /* ---------- 3 OPF Implementation ---------- */
    PowerFlow pf;

    std::map<std::string, double> global_params;
    double omega = 2 * M_PI * 50;

    global_params["omega"] = omega;
    global_params["baseMVA"] = 100;
    global_params["ACbaseKV"] = 345.0;
    global_params["DCbaseKV"] = 640.0;

    global_params["ACZbase"] =
        global_params["ACbaseKV"] * global_params["ACbaseKV"]
        / global_params["baseMVA"];

    global_params["DCZbase"] =
        global_params["DCbaseKV"] * global_params["DCbaseKV"]
        / global_params["baseMVA"];

    global_params["Z_base"] = global_params["ACZbase"];

    pf.make_OPF(&net, global_params, false, false, plotting_enabled, true);

    // Same stability cuts as opf_wt.json
    runExampleStability(net, { {"WT4_01", "AC"}, {"MMC1", "DC"}, {"", "system", "nyquist"} }, 1.0, 1000.0, 200, plotting_enabled);
}