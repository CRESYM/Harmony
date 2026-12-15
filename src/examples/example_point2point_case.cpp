/**
 * @file example_point2point_case.cpp
 * @brief Runnable example: Point-to-point HVDC-style OPF case.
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


void example_point2point_case() {

    ///* ---------- 0 Set Network Object ---------- */
    Network net;

    ///* ---------- 1.1 Create AC Buses ---------- */
    Bus* bus1_ac = new Bus("ACBUS01", "AC1", 3);
    Bus* bus2_ac = new Bus("ACBUS02", "AC1", 3);
    Bus* bus3_ac = new Bus("ACBUS03", "AC1", 3); 
    Bus* bus4_ac = new Bus("ACBUS04", "AC2", 3); 
    Bus* bus5_ac = new Bus("ACBUS05", "AC2", 3); 
    Bus* bus6_ac = new Bus("ACBUS06", "AC2", 3); 

    ///*  ---------- 1.2 Add AC Loads  ---------- */

    // using RLC model
    std::vector<double> load_params2 = { 2.28e3, 1.457, 0 };
    Load* load2 = new Load("LOAD02", "AC2", 3, load_params2);
    // using PQ load model
    // LoadPQ* load2 = new LoadPQ("LOAD02", "AC2", 3, { 50e6, 5e6 });
    net.connectElementToBus(load2, 1, bus6_ac);

    ///*  ---------- 1.3 Add AC Generators  ---------- */

    /// Generator 1
    double Zsrc = 0.025; 
    AC_source* src1 = new AC_source("SRC01", "AC1", 3, 345e3 * std::sqrt(2.0 / 3.0), Zsrc);   // peak phase voltage of a 345 kV (line-to-line RMS) grid
    net.connectElementToBus(src1, 1, bus1_ac);
    map<string, double> src_info1 = {
        {"Pmax", 250.0},   // Maximum active power output (MW)
        {"Pmin", 10.0},    // Minimum active power output (MW)

        {"Qmax", 10.0},    // Maximum reactive power output (MVar)
        {"Qmin", -10.0},   // Minimum reactive power output (MVar)

        {"c2", 0.11},      // Quadratic coefficient of the generation cost function (c2*P^2 + c1*P + c0)
        {"c1", 5.0},       // Linear coefficient of the generation cost function
        {"c0", 150},       // Constant term of the generation cost function (fixed operation cost)

        {"Ref", 1},         // Reference bus flag (1 = set as slack/reference bus)
        {"Vg", 345 * 1.06} // Generator terminal voltage reference
    };
    src1->setOPFInfo(src_info1);

    ///*  ---------- 1.4 Add Branches  ---------- */

    double ACR1 = 1.25; double ACX1 = 35;
    std::complex<double> ACZ1(ACR1, ACX1);
    Impedance* br1_ac = new Impedance("br1_ac", "AC1", 3, ACZ1);
    net.connectElementToBus(br1_ac, /*terminal=*/1, bus1_ac);
    net.connectElementToBus(br1_ac, /*terminal=*/2, bus2_ac);

    double ACR2 = 1.25; double ACX2 = 35;
    std::complex<double> ACZ2(ACR2, ACX2);
    Impedance* br2_ac = new Impedance("br2_ac", "AC2", 3, ACZ2);
    net.connectElementToBus(br2_ac, /*terminal=*/1, bus5_ac);
    net.connectElementToBus(br2_ac, /*terminal=*/2, bus6_ac);
    // Grid equivalent of the second AC area (voltage and frequency reference): 345 kV behind 0.025 H.
    // In the OPF it is a generator that can also absorb power.
    AC_source* grid2 = new AC_source("GRID2", "AC2", 3, 345e3 * std::sqrt(2.0 / 3.0), 0.025);
    net.connectElementToBus(grid2, 1, bus6_ac);
    std::map<std::string, double> grid2_info = {
        {"Pmax", 250.0}, {"Pmin", -250.0}, {"Qmax", 100.0}, {"Qmin", -100.0},
        {"c2", 0.11}, {"c1", 5.0}, {"c0", 150.0}, {"Vg", 345.0}, {"Ref", 1}
    };
    grid2->setOPFInfo(grid2_info);


    ///*  ---------- 1.5 Add Converter Transformers  ---------- */
    std::vector<double> tr_values = {
        0.125,   // Primary winding resistance
        1000.0,   // Primary winding inductance
        0.125,   // Secondary winding resistance
        1000.0,   // Secondary winding inductance
        999.9525  // Mutual inductance
    };

    Transformer_classic* tr1 = new Transformer_classic("TR1", "AC1", 3, tr_values);
    net.connectElementToBus(tr1, 1, bus2_ac);
    net.connectElementToBus(tr1, 2, bus3_ac);

    Transformer_classic* tr2 = new Transformer_classic("TR2", "AC2", 3, tr_values);
    net.connectElementToBus(tr2, 1, bus4_ac);
    net.connectElementToBus(tr2, 2, bus5_ac);

    ///*  ---------- 2.1 Create DC Buses  ---------- */
    Bus* bus1_dc = new Bus("DCBUS01", "DC1", 2);
    Bus* bus2_dc = new Bus("DCBUS02", "DC1", 2);

    ///*  ---------- 2.2 Create DC Buses  ---------- */
    double DCR1 = 10;
    Impedance* br1_dc = new Impedance("br1_dc", "DC1", 2, DCR1);
    net.connectElementToBus(br1_dc, /*terminal=*/1, bus1_dc);
    net.connectElementToBus(br1_dc, /*terminal=*/2, bus2_dc);

    ///*  ---------- 2.3 Create Converters ---------- */
    vector<double> converter_params1 = {
        2 * M_PI * 50,  // Omega (Nominal Frequency in rad/s)
        50.0 * 1e6,     // Active Power (P) in W
        0 * 1e6,        // Reactive Power (Q) in VA
        0.0,            // Theta (Voltage Angle in rad)
        345e3 * std::sqrt(2.0 / 3.0),    // AC Voltage (V_m) in V (peak phase)
        50 * 1e6,       // DC power (P_dc) in W
        640.0 * 1e3,    // DC Voltage (V_dc) in V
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
    net.connectElementToBus(mmc1, 1, bus3_ac);
    net.connectElementToBus(mmc1, 2, bus1_dc);

    vector<double> converter_params2 = {
        2 * M_PI * 50,  // Omega (Nominal Frequency in rad/s)
        -50.0 * 1e6,    // Active Power (P) in W
        -20e6,          // Reactive Power (Q) in VA
        0.0,            // Theta (Voltage Angle in rad)
        345e3 * std::sqrt(2.0 / 3.0),    // AC Voltage (V_m) in V (peak phase)
        -50 * 1e6,       // DC power (P_dc) in W
        640.0 * 1e3,    // DC Voltage (V_dc) in V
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
        1, 0, 0.05, 2.0, 1, 640e3, // DC voltage controller parameters
        0, // active power
        0, // AC voltage
        1, 0, 6.6667e-07, 3.3333e-04, 1, -20e6, // reactive power
        1, 0, 120, 400, 1, 0, // energy controller parameters 
        1, 0, 19.93, 4500, 1, -41.66, // zcc controller parameters 
        1, 0, 117.93, 8.5e4, 2, -89.71, 0, // occ controller parameters
        1, 0, 19.93, 4500, 2, 0, 0, // ccc controller parameters
        0  // droop control
    };
    MMC* mmc2 = new MMC("MMC2", "AC2_DC1", converter_params2, controller_params2);
    net.connectElementToBus(mmc2, 1, bus4_ac);
    net.connectElementToBus(mmc2, 2, bus2_dc);

    ///*----- 3 OPF Implementatiopn ----- */
    PowerFlow pf;

    std::map<std::string, double> global_params;
    double omega = 2 * M_PI * 50;
    global_params["omega"] = omega;
    global_params["baseMVA"] = 100;
    global_params["ACbaseKV"] = 345.0; // Base voltage in kV, can be adjusted as needed
    global_params["DCbaseKV"] = 640.0; // Base voltage for DC, can be adjusted as needed
    global_params["ACZbase"] =
        global_params["ACbaseKV"] * global_params["ACbaseKV"] / global_params["baseMVA"];
    global_params["DCZbase"] =
        global_params["DCbaseKV"] * global_params["DCbaseKV"] / global_params["baseMVA"];

    pf.make_OPF(&net, global_params, false, false, false, true,
        true, /*MISOCP=*/true);

    // Same stability cuts as point2point_case.json
    runExampleStability(net, { {"MMC1", "AC"}, {"MMC2", "DC", "nyquist"}, {"", "system", "nyquist"} }, 1.0, 1000.0, 200, false);
}
