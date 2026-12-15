// Harmony's PV array (PSCAD Source 2 datasheet fit) at the voltages of a PSCAD panel curve (data/v0/panel_*.csv).
// Module data of the benchmark array (data/v0/array_parameters.json). Used by compare_panel.py.
// Build (from the build folder, after building Harmony):
//   c++ -std=c++20 -O1 -I<repo>/src -I<eigen3> <repo>/benchmarking/PSCAD/pscad_pv/tools/pv_array_curve.cpp \
//       libharmony_core.a <the link libraries of the Harmony target> -o pv_array_curve
// usage: pv_array_curve G_W_m2 Tcell_C in.csv out.csv [diode_ideality]   (diode_ideality 0 or absent: fitted)
#include "Elements/RES/PV_plant.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
int main(int argc, char** argv) {
    if (argc < 5) { std::fprintf(stderr, "usage: pv_array_curve G Tcell_C in.csv out.csv [diode_ideality]\n"); return 2; }
    PVarrayParameters p;
    p.datasheet = true; p.modules_series = 18; p.modules_parallel = 300; p.cells = 54;
    p.Voc = 32.9; p.Isc = 8.21; p.Vmpp = 26.3; p.Impp = 7.61; p.ct_isc = 0.05; p.ct_voc = -0.29;
    p.Tnoct = 45 + 273.15; p.Gnoct = 800; p.Vocnoct = 30.7;
    if (argc > 5) p.ideality_cell = std::atof(argv[5]);
    p.G = std::atof(argv[1]); p.Tc = std::atof(argv[2]) + 273.15;
    PVarray a(p);
    std::ifstream in(argv[3]); std::string line; std::getline(in, line);
    std::ofstream out(argv[4]); out.precision(12); out << "V,I\n";
    while (std::getline(in, line)) {
        std::stringstream ss(line); std::string v; std::getline(ss, v, ',');
        const double V = std::atof(v.c_str());
        double I;
        try { I = a.terminalCurrent(V); } catch (...) { I = std::nan(""); }
        out << V << "," << I << "\n";
    }
    const PVarrayParameters& q = a.parameters();
    std::printf("n=%.4f Rs_cell=%.6g Rsh_cell=%.6g Voc=%.3f\n", q.n, q.Rsr, q.Rsh, a.openCircuitVoltage());
}
