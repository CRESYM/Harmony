/**
 * @file example_gfl_gfm_share.cpp
 * @brief GFL-GFM interaction: maximum share of grid-following generation (stability scan).
 *
 * C++ twin of src/examples/json/gfl_gfm_share.json. A synchronous generator (grid forming, ST1A
 * exciter, TGOV1 governor) and a PV plant (grid following, PLL + current control, 1 MW units) supply
 * a 1000 MW resistive load in an island; the PV plant is behind a 0.12 H line and a step-up
 * transformer. The scan moves the GFL share from 30 % to 95 %: PV units = 10 x share, generator
 * rating 2050 - 20 x share MVA, dispatch 1000 - 10 x share MW. At every share the operating point
 * comes from the power flow and the whole-system cut gives the exact count, the closest approach
 * of the loci to -1 and the damping of the critical mode; the boundary is bisected.
 */
#include "Examples.h"

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/Stability_Estimate/Stability_scan.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

/// The island at GFL share @p share (%), as the JSON case with its "set" entries applied.
std::unique_ptr<Network> buildIsland(double share)
{
    auto net = std::make_unique<Network>();
    auto bus = [&](const std::string& id) { Bus* b = new Bus(id, "AC1", 3); net->addBus(b); return b; };
    Bus* sgb = bus("SGB");
    Bus* mid = bus("MID");
    Bus* poc = bus("POC");
    Bus* resb = bus("RESB");
    auto link = [&](Element* e, Bus* a, Bus* b) {
        net->addElement(e);
        net->connectElementToBus(e, 1, a);
        if (b) net->connectElementToBus(e, 2, b);
    };
    const double ratio = 855.3773704957129;          // 315 V (LL) -> 269.4 kV
    const double vLL = 315.0 * ratio;

    SgMachineData m;                                 // generator.json machine data, rating from the share
    m.S = (2050.0 - 20.0 * share) * 1e6;
    m.V_ll = std::round(vLL * 1e-3 * 1e4) / 1e4 * 1e3;
    m.f = 50.0;
    SgExciterData ex;
    ex.type = "st1a";
    ex.TR = 0.02; ex.KA = 200.0; ex.TA = 0.02; ex.TC = 1.0; ex.TB = 10.0; ex.Efd_max = 6.0; ex.Efd_min = -5.0;
    SgGovernorData gov;
    gov.type = "tgov1";
    gov.R = 0.05; gov.T1 = 0.5; gov.T2 = 3.0; gov.T3 = 10.0; gov.Vmax = 1.1; gov.Vmin = 0.0; gov.Dt = 0.0;
    SgOperatingPoint op;
    op.P = (1000.0 - 10.0 * share) * 1e6;
    op.Q = 0.0;
    op.Vm = m.V_ll * std::sqrt(2.0 / 3.0);
    op.theta = 0.0;
    link(new Generator("SG1", "AC1", std::round(vLL * 1e3) / 1e3, m, ex, gov, op), sgb, nullptr);

    const double rLoad = vLL * vLL / 1000e6;         // 1000 MW at rated voltage
    link(new Load("LOAD", "AC1", 3, { std::round(rLoad * 1e4) / 1e4, 0.0, 0.0 }), sgb, nullptr);
    link(new Resistor("Rline", "AC1", 3, { 2.0, 2.0, 2.0 }), sgb, mid);
    link(new Inductor("Lline", "AC1", 3, { 0.12, 0.12, 0.12 }), mid, poc);
    link(new Transformer_real("TR", "AC1", 3, { 1e-3, 1e-5, 1e-3 / (ratio * ratio), 1e-5 / (ratio * ratio), ratio, 0.0 }), poc, resb);

    const std::vector<double> plant_params = {
        1009603.68, 0.0, 0, 0, 0, 0, 0, 0.0072, 800.0, 0.00025, 0.032, 6.3e-05, 0.0, 0.0015, 0.051,
        0.0, 315.0, 50.0, 0.0, 0.0, 0.95, 0.0, 18, 300, 54, 32.9, 8.21, 26.3, 7.61, 0.05, -0.29,
        45, 800, 30.7, 25, 1000 };
    const std::vector<double> pv_controller = {
        1, 0, 0.732885617235351, 4.88590411490234, 1, 0,
        1, 0, 16.20032898666123, 324.0065797332246, 1, 800.0,
        0,
        1, 0, 0.002, 0.04, 1, 0,
        0,
        1, 0, 0.099225, 4.96125, 2, 0, 0,
        0 };
    auto* pv = new PVplant("RES", "AC1", plant_params, pv_controller);
    pv->setUnits(std::round(10.0 * share));
    link(pv, resb, nullptr);
    return net;
}

} // namespace

void example_gfl_gfm_share(bool plotting_enabled /*=true*/)
{
    // the island at 50 % GFL share: whole-system cut with the network view
    {
        static std::unique_ptr<Network> retained;     // the plot keeps references to the network data
        retained = buildIsland(50.0);
        runExampleStability(*retained, { { "", "system", "nyquist" } }, 0.1, 2000.0, 300, plotting_enabled);
    }
    // the scan: 30 .. 95 % in 8 values, boundary bisected 4 times
    StabilityScanSettings st;
    st.name = "gfl_share";
    st.variable = "GFL share";
    st.unit = "%";
    for (int k = 0; k < 8; ++k) st.values.push_back(30.0 + 65.0 * k / 7.0);
    st.criterion = "stable";
    st.bisectSteps = 4;
    st.plot = plotting_enabled;
    runStabilityScan(st, [](double share) -> std::string {
        std::unique_ptr<Network> net = buildIsland(share);
        runExampleStability(*net, { { "", "system", "nyquist" } }, 0.1, 2000.0, 300, false);
        return "system";
    });
}
