/**
 * @file example_stability_cuts.cpp
 * @brief Stability assessment after the OPF in the C++ examples (same cuts as their JSON files).
 */
#include "Solver/DQsym/DQsym.h"
#include "Examples.h"

#include "network/network.h"
#include "core/Include_components.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"
#include "json/analysis_computations.h"

#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

void runExampleStability(Network& net, const std::vector<ExampleCut>& cuts,
	double f_start, double f_end, int points, bool plotting_enabled)
{
	// With generators the operating point is re-solved by the power flow of the dynamic network at
	// the dispatch on the devices (OPF result, or Pg of opf_info when the OPF did not run), as the JSON
	// studies do. The OPF network has the line charging and no node shunts: its point is not an operating
	// point of the dynamic network and the modes at s = 0 of the machine areas showed as unstable poles.
	{
		double f = 0.0;
		for (const auto& [id, elem] : net.getElements())
			if (auto* sg = dynamic_cast<Generator*>(elem)) {
				f = sg->machine().f;
				try { sg->solveEquilibrium(); }   // rating and dispatch from opf_info, if not set yet
				catch (const std::exception&) {}
			}
		if (f > 0.0) {
			try {
				DQsym dq;
				dq.initialize(&net);
				Config cfg;
				cfg.f = f;
				cfg.omega = 2.0 * M_PI * f;
				cfg.dt = 1e-4;
				cfg.t_start = 0.0;
				cfg.t_end = cfg.dt;
				cfg.nKeep = 2;
				cfg.initSteadyState = true;
				cfg.resOperatingPointFromPowerFlow = true;
				cfg.operatingPointOnly = true;
				for (const auto& [id, bus] : net.getBuses())
					if (id != "gnd") { cfg.outputBuses.push_back(bus); break; }
				std::cout << "[operating point] power flow of the dynamic network at the dispatch on the devices\n";
				dq.run(cfg);
			}
			catch (const std::exception& ex) {
				std::cout << "[NOTE] stability: that power flow failed (" << ex.what() << "); the device points are used as they are.\n";
			}
		}
	}
	// operating points: after the OPF write-back, or from the device parameters when the OPF did not run
	for (const auto& [id, elem] : net.getElements()) {
		try {
			if (auto* dev = dynamic_cast<DynamicDevice*>(elem)) { dev->solveEquilibrium(); dev->computeABCD(); }
		}
		catch (const std::exception& ex) {
			std::cerr << "[stability] '" << id << "' linearisation failed: " << ex.what() << "\n";
		}
	}
	net.add_areas();
	StabilityEstimate stability;
	stability.add_areas(&net);
	{
		std::vector<std::string> details;   // open-loop RHP poles for the exact Nyquist count
		stability.setOpenLoopRhp(analysis_computations::countOpenLoopRhpPoles(net, details), details);
	}
	for (const ExampleCut& c : cuts) {
		try {
			std::string device = c.device, location = c.location;
			if (!c.ports.empty()) {
				std::vector<StabilityEstimate::CutPort> list;
				for (const auto& [d, p] : c.ports) list.push_back({ d, p });
				stability.setCuts(list);
				device = c.name.empty() ? "cut" : c.name;
				location = "cuts";
			}
			else if (location == "system")
				device = c.name.empty() ? "system" : c.name;
			stability.writeFilesTFandZin(device, location, f_start, f_end, points);
			if (plotting_enabled) {
				if (c.plot == "nyquist") stability.nyquistplotTF(device, location, f_start, f_end, points);
				else stability.bodeplotTF(device, location, f_start, f_end, points);
			}
		}
		catch (const std::exception& ex) {
			std::cerr << "[stability] cut failed: " << ex.what() << "\n";
		}
	}
}
