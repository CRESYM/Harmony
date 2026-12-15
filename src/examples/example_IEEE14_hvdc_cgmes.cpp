/**
 * @file example_IEEE14_hvdc_cgmes.cpp
 * @brief IEEE 14-bus network with a 30 MW VSC link (bus 2 to bus 5), imported from CGMES: hybrid AC-DC OPF and system stability.
 *
 * C++ twin of src/examples/json/ieee14_hvdc_cgmes.json (written from the imported case, one component at a time).
 */
#include "Examples.h"

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/OPF/Powerflow.h"

#include <cmath>
#include <complex>
#include <map>
#include <string>
#include <vector>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void example_IEEE14_hvdc_cgmes(bool plotting_enabled /*=true*/)
{
    Network net;

    const double base_mva = 100.0;
    const double base_kv = 135.0;
    const double omega = 314.1592653589793;
    const double z_base = base_kv * base_kv / base_mva;

    /* ---------- buses ---------- */
    Bus* bus_acbus1 = new Bus("ACBUS1", "AC1", 3);
    std::map<std::string, double> bus_acbus1_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus1->setOPFInfo(bus_acbus1_info);
    Bus* bus_acbus2 = new Bus("ACBUS2", "AC1", 3);
    std::map<std::string, double> bus_acbus2_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus2->setOPFInfo(bus_acbus2_info);
    Bus* bus_acbus3 = new Bus("ACBUS3", "AC1", 3);
    std::map<std::string, double> bus_acbus3_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus3->setOPFInfo(bus_acbus3_info);
    Bus* bus_acbus4 = new Bus("ACBUS4", "AC1", 3);
    std::map<std::string, double> bus_acbus4_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus4->setOPFInfo(bus_acbus4_info);
    Bus* bus_acbus5 = new Bus("ACBUS5", "AC1", 3);
    std::map<std::string, double> bus_acbus5_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus5->setOPFInfo(bus_acbus5_info);
    Bus* bus_acbus6 = new Bus("ACBUS6", "AC1", 3);
    std::map<std::string, double> bus_acbus6_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus6->setOPFInfo(bus_acbus6_info);
    Bus* bus_acbus7 = new Bus("ACBUS7", "AC1", 3);
    std::map<std::string, double> bus_acbus7_info = { {"Vmax", 1.06}, {"Vmin", 0.9400000000000001} };
    bus_acbus7->setOPFInfo(bus_acbus7_info);
    Bus* bus_acbus8 = new Bus("ACBUS8", "AC1", 3);
    std::map<std::string, double> bus_acbus8_info = { {"Vmax", 1.06}, {"Vmin", 0.9400000000000001} };
    bus_acbus8->setOPFInfo(bus_acbus8_info);
    Bus* bus_acbus9 = new Bus("ACBUS9", "AC1", 3);
    std::map<std::string, double> bus_acbus9_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus9->setOPFInfo(bus_acbus9_info);
    Bus* bus_acbus10 = new Bus("ACBUS10", "AC1", 3);
    std::map<std::string, double> bus_acbus10_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus10->setOPFInfo(bus_acbus10_info);
    Bus* bus_acbus11 = new Bus("ACBUS11", "AC1", 3);
    std::map<std::string, double> bus_acbus11_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus11->setOPFInfo(bus_acbus11_info);
    Bus* bus_acbus12 = new Bus("ACBUS12", "AC1", 3);
    std::map<std::string, double> bus_acbus12_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus12->setOPFInfo(bus_acbus12_info);
    Bus* bus_acbus13 = new Bus("ACBUS13", "AC1", 3);
    std::map<std::string, double> bus_acbus13_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus13->setOPFInfo(bus_acbus13_info);
    Bus* bus_acbus14 = new Bus("ACBUS14", "AC1", 3);
    std::map<std::string, double> bus_acbus14_info = { {"Vmax", 1.06}, {"Vmin", 0.94} };
    bus_acbus14->setOPFInfo(bus_acbus14_info);
    Bus* bus_dcbus_l1a = new Bus("DCBUS_L1A", "DC1", 2);
    Bus* bus_dcbus_l1b = new Bus("DCBUS_L1B", "DC1", 2);

    /* ---------- loads (series R-L-C to ground) ---------- */
    Load* ld2 = new Load("LD2", "AC1", 3, std::vector<double>{ 625.5852763453447, 1.165415079271485, 0.0 });
    net.connectElementToBus(ld2, 1, bus_acbus2);
    Load* ld3 = new Load("LD3", "AC1", 3, std::vector<double>{ 185.90816750842478, 0.11935793473085264, 0.0 });
    net.connectElementToBus(ld3, 1, bus_acbus3);
    Load* ld4 = new Load("LD4", "AC1", 3, std::vector<double>{ 378.75480967805055, 0.0, 0.00010300427754451517 });
    net.connectElementToBus(ld4, 1, bus_acbus4);
    Load* ld5 = new Load("LD5", "AC1", 3, std::vector<double>{ 2296.2533156498675, 1.5387792243234972, 0.0 });
    net.connectElementToBus(ld5, 1, bus_acbus5);
    Load* ld6 = new Load("LD6", "AC1", 3, std::vector<double>{ 1123.452033683747, 2.3946822922421096, 0.0 });
    net.connectElementToBus(ld6, 1, bus_acbus6);
    Load* ld9 = new Load("LD9", "AC1", 3, std::vector<double>{ 469.22046412581494, 0.8404524433947436, 0.0 });
    net.connectElementToBus(ld9, 1, bus_acbus9);
    Load* ld10 = new Load("LD10", "AC1", 3, std::vector<double>{ 1430.7833217027217, 2.9350092916135373, 0.0 });
    net.connectElementToBus(ld10, 1, bus_acbus10);
    Load* ld11 = new Load("LD11", "AC1", 3, std::vector<double>{ 4117.979341510652, 6.741223896874921, 0.0 });
    net.connectElementToBus(ld11, 1, bus_acbus11);
    Load* ld12 = new Load("LD12", "AC1", 3, std::vector<double>{ 2795.385969323611, 2.3338989894692825, 0.0 });
    net.connectElementToBus(ld12, 1, bus_acbus12);
    Load* ld13 = new Load("LD13", "AC1", 3, std::vector<double>{ 1139.6428736856733, 1.5585226976264577, 0.0 });
    net.connectElementToBus(ld13, 1, bus_acbus13);
    Load* ld14 = new Load("LD14", "AC1", 3, std::vector<double>{ 1099.3583255738633, 1.174283971438319, 0.0 });
    net.connectElementToBus(ld14, 1, bus_acbus14);

    /* ---------- bus shunts (to ground) ---------- */
    Capacitor* shc9 = new Capacitor("SHC9", "AC1", 3, std::vector<double>{ 3.318456975304153e-06 });
    net.connectElementToBus(shc9, 1, bus_acbus9);

    /* ---------- generators ---------- */
    {
        // rating: machine.S_MVA, else 1.1 x the largest OPF limit, as the JSON builder does
        SgMachineData m;
        m.S = 365.64 * 1e6;
        m.V_ll = 135.0 * 1e3;
        SgOperatingPoint op;
        op.P = 232.4 * 1e6;
        op.Q = -16.9 * 1e6;
        op.Vm = 143100.0 * std::sqrt(2.0 / 3.0);
        Generator* g1 = new Generator("G1", "AC1", 143100.0, m, SgExciterData{}, SgGovernorData{}, op);
        std::map<std::string, double> g1_info = { {"Qmax", 10.0}, {"Qmin", 0.0}, {"Pmax", 332.4}, {"Pmin", 0.0}, {"c2", 0.0}, {"c1", 1.0}, {"c0", 0.0} };
        g1->setOPFInfo(g1_info);
        net.connectElementToBus(g1, 1, bus_acbus1);
    }
    {
        // rating: machine.S_MVA, else 1.1 x the largest OPF limit, as the JSON builder does
        SgMachineData m;
        m.S = 154.0 * 1e6;
        m.V_ll = 135.0 * 1e3;
        SgOperatingPoint op;
        op.P = 40.0 * 1e6;
        op.Q = 42.4 * 1e6;
        op.Vm = 141075.0 * std::sqrt(2.0 / 3.0);
        Generator* g2 = new Generator("G2", "AC1", 141075.0, m, SgExciterData{}, SgGovernorData{}, op);
        std::map<std::string, double> g2_info = { {"Qmax", 50.0}, {"Qmin", -40.0}, {"Pmax", 140.0}, {"Pmin", 0.0}, {"c2", 0.0}, {"c1", 1.0}, {"c0", 0.0} };
        g2->setOPFInfo(g2_info);
        net.connectElementToBus(g2, 1, bus_acbus2);
    }
    {
        // rating: machine.S_MVA, else 1.1 x the largest OPF limit, as the JSON builder does
        SgMachineData m;
        m.S = 110.00000000000001 * 1e6;
        m.V_ll = 135.0 * 1e3;
        SgOperatingPoint op;
        op.P = 0.0 * 1e6;
        op.Q = 23.4 * 1e6;
        op.Vm = 136350.0 * std::sqrt(2.0 / 3.0);
        Generator* g3 = new Generator("G3", "AC1", 136350.0, m, SgExciterData{}, SgGovernorData{}, op);
        std::map<std::string, double> g3_info = { {"Qmax", 40.0}, {"Qmin", 0.0}, {"Pmax", 100.0}, {"Pmin", 0.0}, {"c2", 0.0}, {"c1", 1.0}, {"c0", 0.0} };
        g3->setOPFInfo(g3_info);
        net.connectElementToBus(g3, 1, bus_acbus3);
    }
    {
        // rating: machine.S_MVA, else 1.1 x the largest OPF limit, as the JSON builder does
        SgMachineData m;
        m.S = 110.00000000000001 * 1e6;
        m.V_ll = 135.0 * 1e3;
        SgOperatingPoint op;
        op.P = 0.0 * 1e6;
        op.Q = 12.2 * 1e6;
        op.Vm = 144450.00000000003 * std::sqrt(2.0 / 3.0);
        Generator* g6 = new Generator("G6", "AC1", 144450.00000000003, m, SgExciterData{}, SgGovernorData{}, op);
        std::map<std::string, double> g6_info = { {"Qmax", 24.0}, {"Qmin", -6.0}, {"Pmax", 100.0}, {"Pmin", 0.0}, {"c2", 0.0}, {"c1", 1.0}, {"c0", 0.0} };
        g6->setOPFInfo(g6_info);
        net.connectElementToBus(g6, 1, bus_acbus6);
    }
    {
        // rating: machine.S_MVA, else 1.1 x the largest OPF limit, as the JSON builder does
        SgMachineData m;
        m.S = 110.00000000000001 * 1e6;
        m.V_ll = 135.0 * 1e3;
        SgOperatingPoint op;
        op.P = 0.0 * 1e6;
        op.Q = 17.4 * 1e6;
        op.Vm = 147150.0 * std::sqrt(2.0 / 3.0);
        Generator* g8 = new Generator("G8", "AC1", 147150.0, m, SgExciterData{}, SgGovernorData{}, op);
        std::map<std::string, double> g8_info = { {"Qmax", 24.0}, {"Qmin", -6.0}, {"Pmax", 100.0}, {"Pmin", 0.0}, {"c2", 0.0}, {"c1", 1.0}, {"c0", 0.0} };
        g8->setOPFInfo(g8_info);
        net.connectElementToBus(g8, 1, bus_acbus8);
    }

    /* ---------- branches ---------- */
    PiLine* br1_1_2 = new PiLine("BR1_1_2", "AC1", 3, std::vector<double>{ 3.532005, 0.03432568664711444, 0.0, 9.221817278855547e-07, 1.0 });
    std::map<std::string, double> br1_1_2_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br1_1_2->setOPFInfo(br1_1_2_info);
    net.connectElementToBus(br1_1_2, 1, bus_acbus1);
    net.connectElementToBus(br1_1_2, 2, bus_acbus2);
    PiLine* br2_1_5 = new PiLine("BR2_1_5", "AC1", 3, std::vector<double>{ 9.8469675, 0.12938991295880353, 0.0, 8.593057009842667e-07, 1.0 });
    std::map<std::string, double> br2_1_5_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br2_1_5->setOPFInfo(br2_1_5_info);
    net.connectElementToBus(br2_1_5, 1, bus_acbus1);
    net.connectElementToBus(br2_1_5, 2, bus_acbus5);
    PiLine* br3_2_3 = new PiLine("BR3_2_3", "AC1", 3, std::vector<double>{ 8.5639275, 0.11484631038582468, 0.0, 7.64991660632335e-07, 1.0 });
    std::map<std::string, double> br3_2_3_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br3_2_3->setOPFInfo(br3_2_3_info);
    net.connectElementToBus(br3_2_3, 1, bus_acbus2);
    net.connectElementToBus(br3_2_3, 2, bus_acbus3);
    PiLine* br4_2_4 = new PiLine("BR4_2_4", "AC1", 3, std::vector<double>{ 10.5905475, 0.10228671741793509, 0.0, 5.938291429566071e-07, 1.0 });
    std::map<std::string, double> br4_2_4_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br4_2_4->setOPFInfo(br4_2_4_info);
    net.connectElementToBus(br4_2_4, 1, bus_acbus2);
    net.connectElementToBus(br4_2_4, 2, bus_acbus4);
    PiLine* br5_2_5 = new PiLine("BR5_2_5", "AC1", 3, std::vector<double>{ 10.3791375, 0.10087122518506439, 0.0, 6.043084807734884e-07, 1.0 });
    std::map<std::string, double> br5_2_5_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br5_2_5->setOPFInfo(br5_2_5_info);
    net.connectElementToBus(br5_2_5, 1, bus_acbus2);
    net.connectElementToBus(br5_2_5, 2, bus_acbus5);
    PiLine* br6_3_4 = new PiLine("BR6_3_4", "AC1", 3, std::vector<double>{ 12.2125725, 0.09921788384748996, 0.0, 2.2355920676013444e-07, 1.0 });
    std::map<std::string, double> br6_3_4_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br6_3_4->setOPFInfo(br6_3_4_info);
    net.connectElementToBus(br6_3_4, 1, bus_acbus3);
    net.connectElementToBus(br6_3_4, 2, bus_acbus4);
    Impedance* br7_4_5 = new Impedance("BR7_4_5", "AC1", 3, std::complex<double>(2.4330375, 7.6745475));
    std::map<std::string, double> br7_4_5_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br7_4_5->setOPFInfo(br7_4_5_info);
    net.connectElementToBus(br7_4_5, 1, bus_acbus4);
    net.connectElementToBus(br7_4_5, 2, bus_acbus5);
    Impedance* br8_6_11 = new Impedance("BR8_6_11", "AC1", 3, std::complex<double>(17.310105, 36.249525));
    std::map<std::string, double> br8_6_11_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br8_6_11->setOPFInfo(br8_6_11_info);
    net.connectElementToBus(br8_6_11, 1, bus_acbus6);
    net.connectElementToBus(br8_6_11, 2, bus_acbus11);
    Impedance* br9_6_12 = new Impedance("BR9_6_12", "AC1", 3, std::complex<double>(22.400347500000002, 46.6213725));
    std::map<std::string, double> br9_6_12_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br9_6_12->setOPFInfo(br9_6_12_info);
    net.connectElementToBus(br9_6_12, 1, bus_acbus6);
    net.connectElementToBus(br9_6_12, 2, bus_acbus12);
    Impedance* br10_6_13 = new Impedance("BR10_6_13", "AC1", 3, std::complex<double>(12.055837499999997, 23.7417075));
    std::map<std::string, double> br10_6_13_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br10_6_13->setOPFInfo(br10_6_13_info);
    net.connectElementToBus(br10_6_13, 1, bus_acbus6);
    net.connectElementToBus(br10_6_13, 2, bus_acbus13);
    Impedance* br11_9_10 = new Impedance("BR11_9_10", "AC1", 3, std::complex<double>(5.7973725, 15.400125));
    std::map<std::string, double> br11_9_10_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br11_9_10->setOPFInfo(br11_9_10_info);
    net.connectElementToBus(br11_9_10, 1, bus_acbus9);
    net.connectElementToBus(br11_9_10, 2, bus_acbus10);
    Impedance* br12_9_14 = new Impedance("BR12_9_14", "AC1", 3, std::complex<double>(23.165797499999996, 49.276755));
    std::map<std::string, double> br12_9_14_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br12_9_14->setOPFInfo(br12_9_14_info);
    net.connectElementToBus(br12_9_14, 1, bus_acbus9);
    net.connectElementToBus(br12_9_14, 2, bus_acbus14);
    Impedance* br13_10_11 = new Impedance("BR13_10_11", "AC1", 3, std::complex<double>(14.9536125, 35.004757500000004));
    std::map<std::string, double> br13_10_11_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br13_10_11->setOPFInfo(br13_10_11_info);
    net.connectElementToBus(br13_10_11, 1, bus_acbus10);
    net.connectElementToBus(br13_10_11, 2, bus_acbus11);
    Impedance* br14_12_13 = new Impedance("BR14_12_13", "AC1", 3, std::complex<double>(40.26266999999999, 36.42813));
    std::map<std::string, double> br14_12_13_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br14_12_13->setOPFInfo(br14_12_13_info);
    net.connectElementToBus(br14_12_13, 1, bus_acbus12);
    net.connectElementToBus(br14_12_13, 2, bus_acbus13);
    Impedance* br15_13_14 = new Impedance("BR15_13_14", "AC1", 3, std::complex<double>(31.1519925, 63.426644999999986));
    std::map<std::string, double> br15_13_14_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    br15_13_14->setOPFInfo(br15_13_14_info);
    net.connectElementToBus(br15_13_14, 1, bus_acbus13);
    net.connectElementToBus(br15_13_14, 2, bus_acbus14);
    Impedance* dcline1 = new Impedance("DCLINE1", "DC1", 2, 13.45617819010414);
    net.connectElementToBus(dcline1, 1, bus_dcbus_l1a);
    net.connectElementToBus(dcline1, 2, bus_dcbus_l1b);

    /* ---------- transformers (two coupled windings) ---------- */
    Transformer_classic* tr16_4_7 = new Transformer_classic("TR16_4_7", "AC1", 3, std::vector<double>{ 0.455670412326, 277.495655641026, 0.4764015, 290.12054110787636, 283.6785663417097 });
    std::map<std::string, double> tr16_4_7_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    tr16_4_7->setOPFInfo(tr16_4_7_info);
    net.connectElementToBus(tr16_4_7, 1, bus_acbus4);
    net.connectElementToBus(tr16_4_7, 2, bus_acbus7);
    Transformer_classic* tr17_4_9 = new Transformer_classic("TR17_4_9", "AC1", 3, std::vector<double>{ 1.1897082463325623, 272.50639689722067, 1.2670475625, 290.22120929114277, 281.0680273876449 });
    std::map<std::string, double> tr17_4_9_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    tr17_4_9->setOPFInfo(tr17_4_9_info);
    net.connectElementToBus(tr17_4_9, 1, bus_acbus4);
    net.connectElementToBus(tr17_4_9, 2, bus_acbus9);
    Transformer_classic* tr18_5_6 = new Transformer_classic("TR18_5_6", "AC1", 3, std::vector<double>{ 0.4987057572810002, 252.0164736819796, 0.5741330625000002, 290.13298467689077, 270.3358116876007 });
    std::map<std::string, double> tr18_5_6_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    tr18_5_6->setOPFInfo(tr18_5_6_info);
    net.connectElementToBus(tr18_5_6, 1, bus_acbus5);
    net.connectElementToBus(tr18_5_6, 2, bus_acbus6);
    Transformer_classic* tr19_7_8 = new Transformer_classic("TR19_7_8", "AC1", 3, std::vector<double>{ 0.40129171874999997, 290.110977833508, 0.40129171874999997, 290.110977833508, 290.05988378497926 });
    std::map<std::string, double> tr19_7_8_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    tr19_7_8->setOPFInfo(tr19_7_8_info);
    net.connectElementToBus(tr19_7_8, 1, bus_acbus7);
    net.connectElementToBus(tr19_7_8, 2, bus_acbus8);
    Transformer_classic* tr20_7_9 = new Transformer_classic("TR20_7_9", "AC1", 3, std::vector<double>{ 0.25061653125, 290.09179327279446, 0.25061653125, 290.09179327279446, 290.05988378497926 });
    std::map<std::string, double> tr20_7_9_info = { {"rateAC", 9999.0}, {"rateB", 9999.0}, {"rateC", 9999.0}, {"angmin", -360.0}, {"angmax", 360.0} };
    tr20_7_9->setOPFInfo(tr20_7_9_info);
    net.connectElementToBus(tr20_7_9, 1, bus_acbus7);
    net.connectElementToBus(tr20_7_9, 2, bus_acbus9);

    /* ---------- converters ---------- */
    MMC* mmc1 = new MMC("MMC1", "AC1",
        std::vector<double>{ 314.1592653589793, -30000000.0, 5000000.0, 0.0, 110227.03842524301, -30000000.0, 250000.0, 0.05, 1.07, 0.01, 400.0, 0.0005, 0.0001, 0.0 },
        std::vector<double>{ 1.0, 0.0, 0.001103374, 0.00073, 1.0, 0.0, 0.0, 1.0, 0.0, 6.6667e-07, 0.00033333, 1.0, -30000000.0, 0.0, 1.0, 0.0, 6.6667e-07, 0.00033333, 1.0, 5000000.0, 1.0, 0.0, 120.0, 400.0, 1.0, 0.0, 1.0, 0.0, 19.93, 4500.0, 1.0, 200.0, 1.0, 0.0, 117.93, 85000.0, 2.0, 800.0, 0.0, 1.0, 0.0, 19.93, 4500.0, 2.0, 0.0, 0.0, 0.0 });
    net.connectElementToBus(mmc1, 1, bus_acbus2);
    net.connectElementToBus(mmc1, 2, bus_dcbus_l1a);
    MMC* mmc2 = new MMC("MMC2", "AC1",
        std::vector<double>{ 314.1592653589793, 0.0, -5000000.0, 0.0, 110227.03842524301, 0.0, 250000.0, 0.05, 1.07, 0.01, 400.0, 0.0005, 0.0001, 0.0 },
        std::vector<double>{ 1.0, 0.0, 0.001103374, 0.00073, 1.0, 0.0, 1.0, 0.0, 0.05, 2.0, 1.0, 250000.0, 0.0, 0.0, 1.0, 0.0, 6.6667e-07, 0.00033333, 1.0, -5000000.0, 1.0, 0.0, 120.0, 400.0, 1.0, 0.0, 1.0, 0.0, 19.93, 4500.0, 1.0, 0.0, 1.0, 0.0, 117.93, 85000.0, 2.0, 0.0, 0.0, 1.0, 0.0, 19.93, 4500.0, 2.0, 0.0, 0.0, 0.0 });
    net.connectElementToBus(mmc2, 1, bus_acbus5);
    net.connectElementToBus(mmc2, 2, bus_dcbus_l1b);

    /* ---------- OPF ---------- */
    std::map<std::string, double> global_parameters = {
        {"omega", omega}, {"baseMVA", base_mva}, {"ACbaseKV", base_kv}, {"DCbaseKV", 250.0},
        {"ACZbase", z_base}, {"DCZbase", 250.0 * 250.0 / base_mva}
    };
    PowerFlow pf;
    pf.make_OPF(&net, global_parameters, /*vscControl=*/true, /*writeTxt=*/false, /*plotResult=*/plotting_enabled, /*print_info=*/false);

    // Same stability cut as ieee14_hvdc_cgmes.json
    runExampleStability(net, { {"", "system", "nyquist"} }, 1.0, 1000.0, 200, plotting_enabled);
}
