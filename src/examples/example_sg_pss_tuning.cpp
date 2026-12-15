/**
 * @file example_sg_pss_tuning.cpp
 * @brief PSS tuning on a single machine infinite bus by a stability scan of the PSS gain.
 *
 * C++ twin of src/examples/json/sg_pss_tuning.json. A 100 MVA hydro unit (ST1A static exciter,
 * KA = 200, no transient gain reduction; HYGOV governor; PSS1A) at 90 MW behind a 1.0 pu line to
 * an infinite bus. Without the PSS the 0.74 Hz electromechanical mode is unstable. The device cut
 * at Ks = 10 gives the loci and the critical mode; the scan of Ks from 0 to 40 with the criterion
 * "damping >= 10 %" finds the smallest gain (generator controls: Sg_controls).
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

std::unique_ptr<Network> buildSmib(double Ks)
{
    auto net = std::make_unique<Network>();
    auto bus = [&](const std::string& id, const std::string& loc, int pins) { Bus* b = new Bus(id, loc, pins); net->addBus(b); return b; };
    Bus* gnd = bus("gnd", "GND", 1);
    Bus* b0 = bus("bus0", "AC1", 3);
    Bus* b1 = bus("bus1", "AC1", 3);
    Bus* b2 = bus("bus2", "AC1", 3);
    auto link = [&](Element* e, Bus* a, Bus* b) {
        net->addElement(e);
        net->connectElementToBus(e, 1, a);
        if (b) net->connectElementToBus(e, 2, b);
    };
    link(new AC_source("Vs", "AC1", 3, 11267.65281680262, std::vector<double>{ 0.0 }), b0, gnd);
    link(new Resistor("Rline", "AC1", 3, { 0.019044, 0.019044, 0.019044 }), b0, b2);
    link(new Inductor("Lline", "AC1", 3, { 0.006061, 0.006061, 0.006061 }), b2, b1);   // 1.0 pu (100 MVA, 13.8 kV, 50 Hz)

    SgMachineData m;   // generator.json data
    m.S = 100e6; m.V_ll = 13.8e3; m.f = 50.0;
    SgExciterData ex;
    ex.type = "st1a";
    ex.TR = 0.02; ex.KA = 200.0; ex.TA = 0.02; ex.TC = 0.0; ex.TB = 0.0; ex.Efd_max = 6.0; ex.Efd_min = -5.0;
    SgGovernorData gov;
    gov.type = "hygov";
    gov.R = 0.05; gov.r = 0.5; gov.Tr = 5.0; gov.Tf = 0.05; gov.Tg = 0.5; gov.Velm = 0.2;
    gov.Gmax = 1.0; gov.Gmin = 0.0; gov.Tw = 1.25; gov.At = 1.2; gov.Dturb = 0.5; gov.qNL = 0.08;
    SgPssData pss;
    pss.type = "pss1a";
    pss.Ks = Ks; pss.Tw = 10.0; pss.T1 = 0.15; pss.T2 = 0.03; pss.T3 = 0.15; pss.T4 = 0.03;
    pss.Vs_max = 0.1; pss.Vs_min = -0.1;
    SgOperatingPoint op;
    op.P = 90e6; op.Q = 0.0; op.Vm = 13.8e3 * std::sqrt(2.0 / 3.0); op.theta = 0.0;
    link(new Generator("G1", "AC1", 13.8e3, m, ex, gov, op, pss), b1, nullptr);
    return net;
}

} // namespace

void example_sg_pss_tuning(bool plotting_enabled /*=true*/)
{
    {
        static std::unique_ptr<Network> retained;   // the plots keep references to the network data
        retained = buildSmib(10.0);
        runExampleStability(*retained, { { "G1", "AC", "nyquist" } }, 0.1, 100.0, 300, plotting_enabled);
    }
    StabilityScanSettings st;
    st.name = "pss_gain";
    st.variable = "PSS gain Ks";
    st.unit = "pu";
    for (int k = 0; k < 9; ++k) st.values.push_back(5.0 * k);
    st.criterion = "damping";
    st.threshold = 10.0;
    st.bisectSteps = 5;
    st.plot = plotting_enabled;
    runStabilityScan(st, [](double Ks) -> std::string {
        std::unique_ptr<Network> net = buildSmib(Ks);
        runExampleStability(*net, { { "G1", "AC" } }, 0.1, 100.0, 300, false);
        return "G1_AC";
    });
}
