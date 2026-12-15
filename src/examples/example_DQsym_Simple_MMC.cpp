/**
 * @file example_DQsym_Simple_MMC.cpp
 * @brief Runnable example: Simplified MMC model in the DQsym solver.
 */
#include "Examples.h"

#include "network/network.h"
#include "core/Include_components.h"
#include "Solver/DQsym/DQsym.h"

#include <memory>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_DQsym_Simple_MMC(bool plotting_enabled /*=true*/)
{

    std::cout << "=== example_DQsym_MMC (linear+nonlinear, DQsym mode) ===\n";

    const double f = 50.0;
    const double omega = 2.0 * M_PI * f;
    const double Vdc = 550;   // AC modulation index 2 |v_M| / V_dc about 0.85 at the operating point
    const double Vac = 200;
    const int    nKeep = 5;
   

    static std::unique_ptr<Network> retained;
    retained = std::make_unique<Network>();
    Network& net = *retained;

    Bus* gnd = new Bus("gnd", "GND", 1);
    Bus* ac_bus = new Bus("AC1", "AC1", 3);
    Bus* dc_bus = new Bus("DC1", "DC1", 2);    // 2-pin DC bus

    net.addBus(gnd);
    net.addBus(ac_bus);
    net.addBus(dc_bus);

    std::vector<double> controller_params = {
        0, // PLL controller parameters
        0, // DC voltage controller parameters

        1, 0, 2.57e-4, 3.2e-3, 1, 1e3,  //1, 0, 6.6667e-04, 3.3333e-01, 1,15e3,  // active power
        0, // AC voltage control
        0, /// reactive power
        0, // energy controller: PI, Kp=120, Ki=400, ref=0
        0, // ZCC: PI, Kp=19.93, Ki=4500, ref=0 (set dynamically)
       
         //The OCC d-axis reference at runtime is approximately 5 (set by active power), not 0. 
        // The 0 in controller_params is just the initial value, which gets immediately overwritten.
        1, 0, 48, 480, 2, 0, 0,//1, 0, 117.93, 8.5e4, 2, 0, 0, // occ controller parameters  
        0, // ccc controller parameters
        0 //1, 1, -0.0001, 2, Vdc, 100e6 // droop control
    };


    // MMC
    std::vector<double> params = {
        omega, 0, 0.0, 0.0, Vac, 0, Vdc,
        52.9e-3, 166.3e-3, 1.7568e-3, 36, 1e-2, 10, 0.0
    };
    MMC* mmc = new MMC("MMC1", "AC1_DC1", params, controller_params);
    net.addElement(mmc);
    net.connectElementToBus(mmc, 1, ac_bus);
    net.connectElementToBus(mmc, 2, dc_bus);

    // DC source (2-pin, values set internally via simulateInputStep)
    DC_source* vs_dc = new DC_source("Vs_dc", "DC1", 2,
        std::vector<double>{Vdc / 2.0, -Vdc / 2.0}, 0.0);
    net.addElement(vs_dc);
    net.connectElementToBus(vs_dc, 1, dc_bus);
    net.connectElementToBus(vs_dc, 2, gnd);

    // AC source (3-pin, zero voltage)
    AC_source* vs_ac = new AC_source("Vs_ac", "AC1", 3, Vac, 0.0);
    net.addElement(vs_ac);
    net.connectElementToBus(vs_ac, 1, ac_bus);
    net.connectElementToBus(vs_ac, 2, gnd);

    // DQsym — no inputFunction, sources/MMC handle u automatically
    DQsym dq;
    dq.initialize(&net);

    Config cfg;
    cfg.dt = 2e-5;
    cfg.t_start = 0.0;
    cfg.t_end = 4;
    cfg.f = f;
    cfg.omega = omega;
    cfg.nKeep = nKeep;

    cfg.swOnRes = Eigen::VectorXd::Constant(1, 0.01);
    cfg.swOffRes = Eigen::VectorXd::Constant(1, 1e6);
    cfg.swType = Eigen::VectorXi::Zero(1);
    cfg.breakerFunction = nullptr;
    cfg.outputBuses = { ac_bus };

    // Run — StateSpaceModel uses SSMMode::DQsym internally
    // DC source 2-pin → expanded to 6 B columns (2 groups of 3)
    // AC source 3-pin → 3 B columns (1 group of 3)
    // MMC virtual 12  → 12 B columns (4 groups of 3)
    // Total B_dqsym: 12×21 columns, all in groups of 3

	//disabled 18/5 to adding the try-catch block above, which is needed to catch exceptions thrown by DQsym when the system becomes unstable

    DQsymResult result = dq.run(cfg);

    std::cout << "Done: " << result.time.size() << " steps, "
        << result.DSSabcHist.size() << " groups.\n";

    // Same outputs as src/examples/json/dqsym_mmc.json (csv_file, snapshot_time = t_end).
    dq.exportCSV("DQsym_MMC_SigmaDelta.csv");
    dq.analyzeAtTime(cfg.t_end, plotting_enabled);
    if (plotting_enabled) {
        dq.plot();
    }
}
