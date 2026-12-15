// DQsym and model features: timed breakers, cold-start keys, plant state names, the exciter's
// terminal-voltage smoothing, the WT4 machine-side converter resistance, and the wideband cable fit at DC.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>

#include "core/Include_components.h"
#include "Elements/RES/WT3_plant.h"
#include "Elements/Machine/Sg_controls.h"
#include "Elements/Transmission_Line/Line_ladder.h"
#include "json/json_validator.h"
#include "json/simulation_builder.h"
#include "network/network.h"
#include "ui/cli.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace fs = std::filesystem;
using JSON = nlohmann::json;

namespace {

/// Single-phase-equivalent AC test network: source 230 V behind 0.05 H, a 10 ohm load that a breaker closes.
JSON breakerCase(const fs::path& out, double tSwitch)
{
	return JSON::parse(R"({
	  "simulation": { "title": "breaker", "output_directory": ")" + out.generic_string() + R"(", "omega": 314.1592653589793 },
	  "buses": [ { "id": "gnd", "location": "GND", "pins": 1 }, { "id": "S", "location": "AC1", "pins": 3 },
	             { "id": "L", "location": "AC1", "pins": 3 } ],
	  "components": [
	    { "id": "G", "location": "AC1", "type": "ac_source", "pins": 3, "voltage": 230.0, "values": [0.001],
	      "connected_buses": [ { "bus_id": "S", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] },
	    { "id": "X", "location": "AC1", "type": "impedance", "pins": 3, "complex": [0.1, 15.70796],
	      "connected_buses": [ { "bus_id": "S", "terminal": 1 }, { "bus_id": "L", "terminal": 2 } ] },
	    { "id": "Rb", "location": "AC1", "type": "impedance", "pins": 3, "complex": [1000.0, 0.0],
	      "connected_buses": [ { "bus_id": "L", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] },
	    { "id": "Load", "location": "AC1", "type": "impedance", "pins": 3, "complex": [10.0, 0.0],
	      "connected_buses": [ { "bus_id": "L", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] } ],
	  "computations": [ { "type": "dqsym", "dt": 2e-05, "t_start": 0.0, "t_end": 0.3, "frequency": 50.0, "n_keep": 2,
	    "switch_count": 0, "switch_on_resistance": [], "switch_off_resistance": [], "switch_types": [],
	    "output_bus_ids": ["L"], "initial_state": "zero", "plot": false, "output_step": 0.001,
	    "csv_file": ")" + (out / "wave.csv").generic_string() + R"(",
	    "switch_events": [ { "component": "Load", "time": )" + std::to_string(tSwitch) + R"(, "closed": true } ] } ]
	})");
}

} // namespace

TEST(DQsymFeatures, SwitchEventsValidate) {
	const JSON ok = breakerCase(fs::temp_directory_path(), 0.1);
	EXPECT_NO_THROW(JsonValidator::validateRoot(ok));
	JSON bad = ok;
	bad["computations"][0]["switch_events"][0]["closed"] = "yes";
	EXPECT_THROW(JsonValidator::validateRoot(bad), std::invalid_argument);
	JSON badKey = ok;
	badKey["computations"][0]["switch_events"][0]["open_factor"] = 10.0;
	EXPECT_THROW(JsonValidator::validateRoot(badKey), std::invalid_argument);
}

TEST(DQsymFeatures, SetpointEventFromAndLagValidate) {
	JSON c = breakerCase(fs::temp_directory_path(), 0.1);
	c["computations"][0]["setpoint_events"] = JSON::parse(R"([ { "component": "G", "quantity": "V", "time": 0.0, "from": 0.0, "tau": 0.01 } ])");
	EXPECT_NO_THROW(JsonValidator::validateRoot(c));
	c["computations"][0]["setpoint_events"][0].erase("from");   // neither value nor from
	EXPECT_THROW(JsonValidator::validateRoot(c), std::invalid_argument);
}

TEST(DQsymFeatures, TimedBreakerReachesTheClosedSteadyState) {
	// The load closes at 0.1 s; at 0.3 s the run must sit at the steady state of the closed circuit, and it must
	// equal a run in which the load is closed from the start (switching at 0 s): the switched run must use the closed
	// circuit's discrete C and D, not keep the open circuit's output matrices.
	const fs::path dir = fs::temp_directory_path() / "harmony_test_breaker";
	fs::create_directories(dir / "a");
	fs::create_directories(dir / "b");
	for (const auto& [sub, ts] : { std::pair<std::string, double>{ "a", 0.1 }, { "b", 1e-9 } }) {
		std::ofstream(dir / sub / "case.json") << breakerCase(dir / sub, ts).dump(1);
		ASSERT_EQ(runJsonSimulation(dir / sub / "case.json", false, false), 0) << sub;
	}
	auto lastRow = [](const fs::path& folder) {
		std::ifstream f(folder / "wave.csv");
		std::string line, last;
		while (std::getline(f, line)) if (!line.empty()) last = line;
		return last;
	};
	const std::string ra = lastRow(dir / "a"), rb = lastRow(dir / "b");
	ASSERT_FALSE(ra.empty() || rb.empty()) << "no waveform CSV";
	std::stringstream sa(ra), sb(rb);
	std::string ca, cb;
	std::getline(sa, ca, ',');
	std::getline(sb, cb, ',');   // time
	double maxDiff = 0.0, maxAbs = 0.0;
	while (std::getline(sa, ca, ',') && std::getline(sb, cb, ',')) {
		const double a = std::stod(ca), b = std::stod(cb);
		maxDiff = std::max(maxDiff, std::abs(a - b));
		maxAbs = std::max(maxAbs, std::abs(b));
	}
	EXPECT_GT(maxAbs, 1.0);
	EXPECT_LT(maxDiff, 1e-3 * maxAbs);
}

TEST(DQsymFeatures, CouplingOrderValidatesAndRuns) {
	const fs::path out = fs::temp_directory_path() / "harmony_coupling_order";
	fs::create_directories(out);
	JSON c = breakerCase(out, 0.1);
	c["computations"][0]["coupling_order"] = 2;
	EXPECT_NO_THROW(JsonValidator::validateRoot(c));
}

TEST(DQsymFeatures, Wt3GridSideOnlyHasNoMachineCurrent) {
	// PSCAD T1b: rotor-side converter blocked, stator open; the equilibrium is the grid-side converter alone
	const fs::path p = fs::path(__FILE__).parent_path().parent_path() / "benchmarking" / "PSCAD" / "pscad_wt3" / "harmony" / "t1b.json";
	if (!fs::exists(p)) GTEST_SKIP() << "case not found";
	std::ifstream in(p);
	const JSON config = JSON::parse(in);
	Network net;
	SimulationBuilder builder;
	ASSERT_NO_THROW(builder.buildFromJSON(config, net));
	auto* wt3 = dynamic_cast<WT3plant*>(net.getElements().at("WT3"));
	ASSERT_NE(wt3, nullptr);
	ASSERT_NO_THROW(wt3->solveEquilibrium());
	const Eigen::VectorXd& x = wt3->getEquilibriumState();
	for (int i = 4; i < 10; ++i) EXPECT_NEAR(x(i), 0.0, 1e-6) << "machine current state " << i;   // isd .. icq
	JSON bad = config;
	for (auto& c : bad["components"])
		if (c["type"] == "wt3_plant") c["plant"]["gsc_delay_s"] = -1.0;
	Network net2;
	SimulationBuilder b2;
	EXPECT_ANY_THROW(b2.buildFromJSON(bad, net2));
}

TEST(DQsymFeatures, PlantStateNamesFromTheCli) {
	const fs::path ex = fs::path(__FILE__).parent_path().parent_path() / "src" / "examples" / "json" / "wt4_plant_pscad.json";
	if (!fs::exists(ex)) GTEST_SKIP() << "example not found";
	testing::internal::CaptureStdout();
	const int rc = printStateNames(ex);
	const std::string out = testing::internal::GetCapturedStdout();
	ASSERT_EQ(rc, 0);
	const JSON j = JSON::parse(out.substr(out.find('{')));
	ASSERT_FALSE(j.empty());
	bool speed = false;
	for (const auto& [id, names] : j.items())
		for (const auto& n : names) speed = speed || n.get<std::string>().find("rotor speed") != std::string::npos;
	EXPECT_TRUE(speed);
}

TEST(DQsymFeatures, ExciterTerminalSmoothingAddsOneLastState) {
	SgExciterData ex;
	ex.type = "st1a";
	SgControls a(ex, SgGovernorData{}, SgPssData{});
	const int na = a.layout(0);
	ex.TS = 0.02;
	SgControls b(ex, SgGovernorData{}, SgPssData{});
	const int nb = b.layout(0);
	EXPECT_EQ(nb, na + 1);   // appended last: the indices of the other states do not move
}

TEST(DQsymFeatures, WidebandFitKeepsTheDcResistance) {
	// Z'(w) = R_dc (1 + f^2 / (f^2 + 100^2)) + j w L: the fitted constant term is the DC value.
	const double Rdc = 0.011093, L = 2.5e-3;
	auto Zp = [&](double w) {
		Eigen::MatrixXcd Z(1, 1);
		const double f = w / (2.0 * M_PI);
		Z(0, 0) = std::complex<double>(Rdc * (1.0 + f * f / (f * f + 1.0e4)), w * L);   // skin effect: R - R_dc ~ f^2 at low f
		return Z;
	};
	const WidebandSeriesFit fit = LadderLine::fitSeriesImpedance(Zp, 50.0, 0.1, 1.0e4, 5);
	EXPECT_NEAR(fit.evaluate(2.0 * M_PI * 1e-6).real()(0, 0), Rdc, 1e-4 * Rdc);
}


// Set-point event "V" of a DC source (DC-voltage step or sine at a station's DC port)
TEST(DQsymFeatures, DcSourceTakesAVoltageEventAndStaysSymmetric) {
	DC_source src("Vs", "DC1", 2, std::vector<double>{ 200.0e3, -200.0e3 }, 0.001);
	double v = 0.0;
	ASSERT_TRUE(src.dqReference("V", v));
	EXPECT_DOUBLE_EQ(v, 200.0e3);
	EXPECT_FALSE(src.dqSetReference("P", 1.0));
	ASSERT_TRUE(src.dqSetReference("V", 198.0e3));
	std::vector<Eigen::MatrixXcd> out;
	src.simulateInputStep({}, 3, out);
	ASSERT_EQ(out.size(), 1u);
	EXPECT_NEAR(out[0](2, 0).real(), 198.0e3, 1e-6);    // first conductor, zero-sequence row, harmonic 0
	EXPECT_NEAR(out[0](5, 0).real(), -198.0e3, 1e-6);   // the second conductor keeps its ratio to the first
}

// ---- Source resistance in DQsym, event timing, signal columns, network frequency, areas ----
namespace {

/// Source G (230 V peak, series resistance rs) at S, 0.1 ohm + 15.7 ohm (50 mH) to L, a 10 ohm + 1 ohm (R-L) load at L.
/// With rs = 0 and rExt > 0 the resistance is an explicit resistor between the ideal source and S instead.
JSON sourceCase(const fs::path& out, double rs, double rExt, const std::string& events, double dt = 2e-5)
{
	const std::string gBus = rExt > 0.0 ? "G0" : "S";
	std::string comps = R"(
	    { "id": "G", "location": "AC1", "type": "ac_source", "pins": 3, "voltage": 230.0, "values": [)" + std::to_string(rs) + R"(],
	      "connected_buses": [ { "bus_id": ")" + gBus + R"(", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] },
	    { "id": "X", "location": "AC1", "type": "impedance", "pins": 3, "complex": [0.1, 15.70796],
	      "connected_buses": [ { "bus_id": "S", "terminal": 1 }, { "bus_id": "L", "terminal": 2 } ] },
	    { "id": "Load", "location": "AC1", "type": "impedance", "pins": 3, "complex": [10.0, 1.0],
	      "connected_buses": [ { "bus_id": "L", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] })";
	if (rExt > 0.0) {
		const std::string r = std::to_string(rExt);
		comps += R"(,
	    { "id": "Rs", "location": "AC1", "type": "resistor", "pins": 3, "values": [)" + r + "," + r + "," + r + R"(],
	      "connected_buses": [ { "bus_id": "G0", "terminal": 1 }, { "bus_id": "S", "terminal": 2 } ] })";
	}
	const std::string extraBus = rExt > 0.0 ? R"(, { "id": "G0", "location": "AC1", "pins": 3 })" : "";
	return JSON::parse(R"({
	  "simulation": { "title": "src", "output_directory": ")" + out.generic_string() + R"(", "omega": 314.1592653589793 },
	  "buses": [ { "id": "gnd", "location": "GND", "pins": 1 }, { "id": "S", "location": "AC1", "pins": 3 },
	             { "id": "L", "location": "AC1", "pins": 3 })" + extraBus + R"( ],
	  "components": [)" + comps + R"( ],
	  "computations": [ { "type": "dqsym", "dt": )" + std::to_string(dt) + R"(, "t_start": 0.0, "t_end": 0.12, "frequency": 50.0, "n_keep": 2,
	    "switch_count": 0, "switch_on_resistance": [], "switch_off_resistance": [], "switch_types": [],
	    "output_bus_ids": ["L"], "initial_state": "zero", "plot": false, "output_step": )" + std::to_string(dt) + R"(,
	    "signals_file": "signals.csv", "signal_bus_ids": ["S", "L"], "signal_element_ids": ["Load"],
	    "setpoint_events": )" + events + R"( } ]
	})");
}

/// Header names and numeric rows of a signals file.
struct Signals { std::vector<std::string> names; std::vector<std::vector<double>> rows; };

Signals runSignals(const fs::path& dir, const JSON& c)
{
	fs::create_directories(dir);
	std::ofstream(dir / "case.json") << c.dump(1);
	Signals s;
	if (runJsonSimulation(dir / "case.json", false, false) != 0) return s;
	std::ifstream f(dir / "signals.csv");
	std::string line, cell;
	if (std::getline(f, line)) { std::stringstream h(line); while (std::getline(h, cell, ',')) s.names.push_back(cell); }
	while (std::getline(f, line)) {
		if (line.empty()) continue;
		std::stringstream r(line);
		std::vector<double> v;
		while (std::getline(r, cell, ',')) v.push_back(std::stod(cell));
		s.rows.push_back(v);
	}
	return s;
}

int column(const Signals& s, const std::string& name)
{
	for (size_t i = 0; i < s.names.size(); ++i) if (s.names[i] == name) return static_cast<int>(i);
	return -1;
}

} // namespace

TEST(DQsymFeatures, SeriesSourceAddsItsVoltage) {
	// A source between two buses is a series EMF: 115 V to ground at M plus 115 V from M to S (terminal 1 at S)
	// must give the waveform of one 230 V source at S.
	const fs::path dir = fs::temp_directory_path() / "harmony_test_series_source";
	const Signals one = runSignals(dir / "one", sourceCase(dir / "one", 0.0, 0.0, "[]"));
	JSON two = sourceCase(dir / "two", 0.0, 0.0, "[]");
	two["buses"].push_back(JSON{ { "id", "M" }, { "location", "AC1" }, { "pins", 3 } });
	for (auto& c : two["components"])
		if (c["id"] == "G") {
			c["voltage"] = 115.0;
			c["connected_buses"][0]["bus_id"] = "M";
		}
	two["components"].push_back(JSON::parse(R"({ "id": "F", "location": "AC1", "type": "ac_source", "pins": 3,
	    "voltage": 115.0, "values": [0.0],
	    "connected_buses": [ { "bus_id": "S", "terminal": 1 }, { "bus_id": "M", "terminal": 2 } ] })"));
	two["simulation"]["output_directory"] = (dir / "two").generic_string();
	const Signals ser = runSignals(dir / "two", two);
	ASSERT_FALSE(one.rows.empty() || ser.rows.empty());
	ASSERT_EQ(one.rows.size(), ser.rows.size());
	const int a1 = column(one, "L_a"), a2 = column(ser, "L_a");
	ASSERT_GE(a1, 0);
	ASSERT_GE(a2, 0);
	double maxDiff = 0.0, maxAbs = 0.0;
	for (size_t k = 0; k < one.rows.size(); ++k) {
		maxDiff = std::max(maxDiff, std::abs(one.rows[k][a1] - ser.rows[k][a2]));
		maxAbs = std::max(maxAbs, std::abs(one.rows[k][a1]));
	}
	EXPECT_GT(maxAbs, 50.0);
	EXPECT_LT(maxDiff, 1e-6 * maxAbs);
}

TEST(DQsymFeatures, SourceResistanceActsInTheTimeDomain) {
	// The source's own series resistance must give the same waveform as the same resistance drawn as a resistor
	// between an ideal source and the bus (DQsym uses it as the frequency domain does).
	const fs::path dir = fs::temp_directory_path() / "harmony_test_source_r";
	const Signals own = runSignals(dir / "own", sourceCase(dir / "own", 3.0, 0.0, "[]"));
	const Signals ext = runSignals(dir / "ext", sourceCase(dir / "ext", 0.0, 3.0, "[]"));
	ASSERT_FALSE(own.rows.empty() || ext.rows.empty());
	ASSERT_EQ(own.rows.size(), ext.rows.size());
	const int a1 = column(own, "L_a"), a2 = column(ext, "L_a");
	ASSERT_GE(a1, 0);
	ASSERT_GE(a2, 0);
	double maxDiff = 0.0, maxAbs = 0.0;
	for (size_t k = own.rows.size() / 2; k < own.rows.size(); ++k) {
		maxDiff = std::max(maxDiff, std::abs(own.rows[k][a1] - ext.rows[k][a2]));
		maxAbs = std::max(maxAbs, std::abs(ext.rows[k][a2]));
	}
	EXPECT_GT(maxAbs, 50.0);
	EXPECT_LT(maxDiff, 1e-6 * maxAbs);
	// and it is not the ideal-source result: 3 ohm in series with about 10 + j17 ohm lowers the load voltage
	const Signals ideal = runSignals(dir / "ideal", sourceCase(dir / "ideal", 0.0, 0.0, "[]"));
	ASSERT_FALSE(ideal.rows.empty());
	const int ai = column(ideal, "L_a");
	ASSERT_GE(ai, 0);
	double maxIdeal = 0.0;
	for (size_t k = ideal.rows.size() / 2; k < ideal.rows.size(); ++k) maxIdeal = std::max(maxIdeal, std::abs(ideal.rows[k][ai]));
	EXPECT_LT(maxAbs, 0.95 * maxIdeal);
}

TEST(DQsymFeatures, SetpointEventActsInItsOwnStep) {
	// A source-voltage step at t0 acts at t0 (as PSCAD's u(t - t0)), not one step later; the sample before t0 is
	// unchanged. The trapezoidal network model reads the samples as a piecewise-linear input, so the sample at t0
	// carries half of the jump and the next one all of it (a whole jump in the sample at t0 acted at t0 - dt/2, first
	// order in dt). An event between two samples gives the sample at t_k the part 1/2 - (t0 - t_k)/dt.
	// (Corrected test: it asserted the whole jump in the sample at t0 and the same samples for an event 0.4 dt early.)
	const double dt = 2e-5, t0 = 0.1;
	const fs::path dir = fs::temp_directory_path() / "harmony_test_event_step";
	auto event = [](double t) {
		std::ostringstream o;
		o << std::setprecision(17) << R"([ { "component": "G", "quantity": "V", "time": )" << t << R"(, "value": 115.0 } ])";
		return o.str();
	};
	const Signals base = runSignals(dir / "base", sourceCase(dir / "base", 0.001, 0.0, "[]", dt));
	const Signals step = runSignals(dir / "step", sourceCase(dir / "step", 0.001, 0.0, event(t0), dt));
	const Signals near = runSignals(dir / "near", sourceCase(dir / "near", 0.001, 0.0, event(t0 - 0.4 * dt), dt));
	ASSERT_FALSE(base.rows.empty() || step.rows.empty() || near.rows.empty());
	ASSERT_EQ(base.rows.size(), step.rows.size());
	ASSERT_EQ(near.rows.size(), step.rows.size());
	const int c = column(step, "S_a");
	ASSERT_GE(c, 0);
	int k0 = -1;
	for (size_t k = 0; k < step.rows.size(); ++k)
		if (std::abs(step.rows[k][0] - t0) < 0.5 * dt) { k0 = static_cast<int>(k); break; }
	ASSERT_GT(k0, 0);
	ASSERT_LT(static_cast<size_t>(k0 + 1), step.rows.size());
	EXPECT_NEAR(step.rows[k0 - 1][c], base.rows[k0 - 1][c], 1e-9);   // before t0: no change
	// the source bus (behind 1 mOhm; tolerance 0.1 % of the 230 V amplitude for the drop on it): at t0 half of the
	// jump 230 -> 115 V (0.75 of the base value), from the next sample the new voltage (0.5 of the base value)
	EXPECT_NEAR(step.rows[k0][c], 0.75 * base.rows[k0][c], 1e-3 * 230.0);
	EXPECT_NEAR(step.rows[k0 + 1][c], 0.5 * base.rows[k0 + 1][c], 1e-3 * 230.0);
	// event 0.4 dt before t0: the sample at t0 carries 0.9 of the jump, the next one all of it
	EXPECT_NEAR(near.rows[k0 - 1][c], base.rows[k0 - 1][c], 1e-9);
	EXPECT_NEAR(near.rows[k0][c], 0.55 * base.rows[k0][c], 1e-3 * 230.0);
	EXPECT_NEAR(near.rows[k0 + 1][c], 0.5 * base.rows[k0 + 1][c], 1e-3 * 230.0);
}

TEST(DQsymFeatures, ZeroStartSwitchesTheSourcesOnAtTheStart) {
	// Zero start: the network is at rest before t_start and the sources are switched on at t_start. As for a source
	// step, the first sample carries half of the source value (second order: the switch-on acts at t_start, not at
	// t_start - dt/2), the next sample the full value. Source bus behind 1 mOhm, phase b (non-zero at t = 0).
	const double dt = 2e-5, w = 2.0 * M_PI * 50.0;
	const fs::path dir = fs::temp_directory_path() / "harmony_test_zero_start";
	const Signals s = runSignals(dir, sourceCase(dir, 0.001, 0.0, "[]", dt));
	ASSERT_GE(s.rows.size(), 3u);
	const int c = column(s, "S_b");
	ASSERT_GE(c, 0);
	EXPECT_NEAR(s.rows[0][0], 0.0, 1e-12);
	EXPECT_NEAR(s.rows[0][c], 0.5 * 230.0 * std::sin(-2.0 * M_PI / 3.0), 1e-3 * 230.0);
	EXPECT_NEAR(s.rows[1][c], 230.0 * std::sin(w * dt - 2.0 * M_PI / 3.0), 1e-3 * 230.0);
}

TEST(DQsymFeatures, OpeningAnInductiveImpedanceInterruptsItsCurrent) {
	// Source 1000 V, 1 ohm, breaker Zb = 5 + j3.14 ohm (10 mH), 20 ohm to ground: closed from 0.02 s to 0.05 s.
	// After the opening the load voltage (20 ohm x current) must vanish within a step; before the fix (open = 1e6 Z)
	// the current decayed with the breaker's own L/R (about 33 A one step after the opening).
	const double dt = 5e-5;
	const fs::path dir = fs::temp_directory_path() / "harmony_test_breaker_open";
	const JSON c = JSON::parse(R"({
	  "simulation": { "title": "open", "output_directory": ")" + dir.generic_string() + R"(", "omega": 314.1592653589793 },
	  "buses": [ { "id": "gnd", "location": "GND", "pins": 1 }, { "id": "B1", "location": "AC1", "pins": 3 },
	             { "id": "B2", "location": "AC1", "pins": 3 }, { "id": "B3", "location": "AC1", "pins": 3 } ],
	  "components": [
	    { "id": "Vs", "location": "AC1", "type": "ac_source", "pins": 3, "voltage": 1000.0, "values": [0.0],
	      "connected_buses": [ { "bus_id": "B1", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] },
	    { "id": "R1", "location": "AC1", "type": "resistor", "pins": 3, "values": [1.0, 1.0, 1.0],
	      "connected_buses": [ { "bus_id": "B1", "terminal": 1 }, { "bus_id": "B2", "terminal": 2 } ] },
	    { "id": "Zb", "location": "AC1", "type": "impedance", "pins": 3, "complex": [5.0, 3.141592653589793],
	      "connected_buses": [ { "bus_id": "B2", "terminal": 1 }, { "bus_id": "B3", "terminal": 2 } ] },
	    { "id": "R2", "location": "AC1", "type": "resistor", "pins": 3, "values": [20.0, 20.0, 20.0],
	      "connected_buses": [ { "bus_id": "B3", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] } ],
	  "computations": [ { "type": "dqsym", "dt": 5e-05, "t_start": 0.0, "t_end": 0.08, "frequency": 50.0, "n_keep": 2,
	    "switch_count": 0, "switch_on_resistance": [], "switch_off_resistance": [], "switch_types": [],
	    "output_bus_ids": ["B3"], "initial_state": "zero", "plot": false, "output_step": 5e-05,
	    "signals_file": "signals.csv", "signal_bus_ids": ["B3"], "signal_element_ids": [],
	    "switch_events": [ { "component": "Zb", "time": 0.02, "closed": true },
	                       { "component": "Zb", "time": 0.05, "closed": false } ] } ]
	})");
	const Signals s = runSignals(dir, c);
	ASSERT_FALSE(s.rows.empty());
	const int a = column(s, "B3_a"), b = column(s, "B3_b"), cc = column(s, "B3_c");
	ASSERT_GE(a, 0);
	ASSERT_GE(b, 0);
	ASSERT_GE(cc, 0);
	double closedMax = 0.0, openMax = 0.0;
	for (const auto& r : s.rows) {
		const double v = std::max({ std::abs(r[a]), std::abs(r[b]), std::abs(r[cc]) });
		if (r[0] > 0.04 && r[0] < 0.05 - 0.5 * dt) closedMax = std::max(closedMax, v);
		if (r[0] > 0.05 + 1.5 * dt) openMax = std::max(openMax, v);
	}
	EXPECT_GT(closedMax, 500.0);            // about 20 ohm x 35 A
	EXPECT_LT(openMax, 1e-3 * closedMax);   // open: 20 ohm / (10^6 |Z|) of the source voltage
}

TEST(DQsymFeatures, ThreePhaseElementToGroundHasThreeSignalColumns) {
	const fs::path dir = fs::temp_directory_path() / "harmony_test_signal_cols";
	const Signals s = runSignals(dir, sourceCase(dir, 0.0, 0.0, "[]"));
	ASSERT_FALSE(s.names.empty());
	EXPECT_GE(column(s, "Load_a"), 0);
	EXPECT_GE(column(s, "Load_b"), 0);
	EXPECT_GE(column(s, "Load_c"), 0);
	EXPECT_LT(column(s, "Load"), 0);
}

TEST(DQsymFeatures, SourceIdealFlagFollowsTheResistance) {
	AC_source ideal("G", "AC1", 3, 230.0, 0.0), behindR("G", "AC1", 3, 230.0, 0.5);
	EXPECT_TRUE(ideal.isIdealSource());
	EXPECT_FALSE(behindR.isIdealSource());
	EXPECT_DOUBLE_EQ(behindR.seriesResistance(2), 0.5);
}

TEST(NetworkFrequency, ElementsTakeTheNetworkFrequency) {
	for (const double f : { 50.0, 60.0 }) {
		JSON c = sourceCase(fs::temp_directory_path(), 0.0, 0.0, "[]");
		c["simulation"]["omega"] = 2.0 * M_PI * f;
		Network net;
		SimulationBuilder b;
		ASSERT_NO_THROW(b.buildFromJSON(c, net));
		for (const auto& [name, e] : net.getElements())
			EXPECT_NEAR(e->nominalAngularFrequency(), 2.0 * M_PI * f, 1e-9) << name;
		auto* z = dynamic_cast<Impedance*>(net.getElements().at("X"));
		ASSERT_NE(z, nullptr);
		EXPECT_NEAR(z->nominalFrequency(), f, 1e-9);
	}
}

TEST(NetworkFrequency, DqTransformUsesTheNetworkFrequency) {
	// Y_dq of a series inductor is built from Y(w - w0) and Y(w + w0). Scaling f and f0 by the same factor k scales
	// it by 1/k, and the same f with a different f0 gives a different value.
	auto ydq = [](double f0, double f) {
		Inductor l("L1", "AC1", 3, std::vector<double>{ 0.01, 0.01, 0.01 });
		l.setTransformation(true);
		l.setNominalAngularFrequency(2.0 * M_PI * f0);
		return l.compute_y_parameters(f);
	};
	const auto y50 = ydq(50.0, 10.0), y60 = ydq(60.0, 12.0);
	ASSERT_FALSE(y50.empty() || y60.empty());
	EXPECT_NEAR(std::abs(y60[0][0]) * 1.2, std::abs(y50[0][0]), 1e-9 * std::abs(y50[0][0]));
	EXPECT_GT(std::abs(ydq(60.0, 10.0)[0][0] - y50[0][0]), 1e-3 * std::abs(y50[0][0]));
}

TEST(Location, AreaNumberReadsEveryDigit) {
	EXPECT_EQ(locationAreaNumber("AC1"), 1);
	EXPECT_EQ(locationAreaNumber("AC12"), 12);
	EXPECT_EQ(locationAreaNumber("AC10_DC2"), 10);
	EXPECT_EQ(locationAreaNumber("DC3"), 3);
	EXPECT_EQ(locationAreaNumber("GND"), 1);
}

TEST(DQsymFeatures, ElementWithoutTimeDomainModelStopsTheRun) {
	// An admittance is a Y-matrix only; DQsym must stop with a message, not leave it out of the network silently.
	JSON c = sourceCase(fs::temp_directory_path() / "harmony_test_no_td", 0.0, 0.0, "[]");
	c["components"].push_back(JSON::parse(R"({ "id": "Ysh", "location": "AC1", "type": "admittance", "pins": 3,
	  "values": [0.01, 0.01, 0.01], "connected_buses": [ { "bus_id": "L", "terminal": 1 }, { "bus_id": "gnd", "terminal": 2 } ] })"));
	Network net;
	SimulationBuilder b;
	ASSERT_NO_THROW(b.buildFromJSON(c, net));
	testing::internal::CaptureStdout();
	testing::internal::CaptureStderr();
	EXPECT_NE(b.runComputationsWithStatus(c, net, false), 0);
	const std::string out = testing::internal::GetCapturedStdout() + testing::internal::GetCapturedStderr();
	EXPECT_NE(out.find("no time-domain model for Ysh"), std::string::npos) << out;
}
