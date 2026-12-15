// DQsym with DC / single-phase elements: their states are expanded into groups of three
// identical copies (zero sequence) so that the abc -> sequence transform applies.
#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"
#include "Solver/DQsym/DQsym.h"
#include "Solver/State_Space_Model/State_Space_Model.h"
#include "Solver/Helper_Functions/DQsym_Conversion_Functions.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

struct DcNet {
	std::unique_ptr<Network> net = std::make_unique<Network>();
	Bus* add(const std::string& id, const std::string& loc, int pins) {
		auto bus = std::make_unique<Bus>(id, loc, pins);
		Bus* view = bus.get();
		net->addBus(view->getBusName(), std::move(bus));
		return view;
	}
	void connect(std::unique_ptr<Element> elem, Bus* b1, Bus* b2) {
		Element* e = elem.get();
		net->addElement(e->getElementSymbol(), std::move(elem));
		net->connectElementToBus(e, 1, b1);
		if (b2) net->connectElementToBus(e, 2, b2);
	}
};

DQsymResult runDq(Network& net, std::vector<Bus*> out, double dt, double tEnd) {
	DQsym dq;
	dq.initialize(&net);
	Config cfg;
	cfg.dt = dt;
	cfg.t_start = 0.0;
	cfg.t_end = tEnd;
	cfg.f = 50.0;
	cfg.omega = 2.0 * M_PI * cfg.f;
	cfg.nKeep = 2;
	cfg.swOnRes = Eigen::VectorXd();
	cfg.swOffRes = Eigen::VectorXd();
	cfg.swType = Eigen::VectorXi();
	cfg.initSteadyState = false;
	cfg.breakerFunction = nullptr;
	cfg.outputBuses = std::move(out);
	return dq.run(cfg);
}

} // namespace

TEST(DQsymDC, RlStepMatchesAnalytic) {
	// +-200 V bipolar source, 10 Ohm series, 0.1 H to ground: i(t) = 20 (1 - exp(-t/0.01)) A per pole.
	DcNet n;
	Bus* gnd = n.add("gnd", "GND", 1);
	Bus* b1 = n.add("DC1", "DC1", 2);
	Bus* b2 = n.add("DC2", "DC1", 2);
	n.connect(std::make_unique<DC_source>("Vs", "DC1", 2, std::vector<double>{ 200.0, -200.0 }, 0.0), b1, gnd);
	n.connect(std::make_unique<Resistor>("R", "DC1", 2, std::vector<double>{ 10.0, 10.0 }), b1, b2);
	n.connect(std::make_unique<Inductor>("L", "DC1", 2, std::vector<double>{ 0.1, 0.1 }), b2, gnd);

	StateSpaceModel ssm;
	ssm.formState(n.net.get(), { b2 }, SSMMode::DQsym);
	EXPECT_EQ(ssm.numberOfScalarStates(), 2);
	EXPECT_EQ(ssm.getA().rows(), 6);

	const double dt = 1e-5;
	const DQsymResult r = runDq(*n.net, { b2 }, dt, 0.1);
	ASSERT_FALSE(r.DSSabcHist.empty());
	const Eigen::MatrixXd& g = r.DSSabcHist[0];   // + pole inductor current, three equal copies
	double err = 0.0;
	for (int k = 0; k < g.rows(); ++k) {
		const double t = r.time[static_cast<size_t>(k)] + dt;   // output after the step
		const double ia = 20.0 * (1.0 - std::exp(-t / 0.01));
		err = std::max(err, std::abs(std::abs(g(k, 0)) - ia));
		EXPECT_NEAR(g(k, 0), g(k, 1), 1e-9);
		EXPECT_NEAR(g(k, 0), g(k, 2), 1e-9);
	}
	EXPECT_LT(err, 0.02);   // trapezoidal discretisation, 20 A final value
}

TEST(DQsymDC, DcLineSettlesAtResistiveCurrent) {
	DcNet n;
	Bus* gnd = n.add("gnd", "GND", 1);
	Bus* b1 = n.add("DC1", "DC1", 2);
	Bus* b2 = n.add("DC2", "DC1", 2);
	n.connect(std::make_unique<DC_source>("Vs", "DC1", 2, std::vector<double>{ 200.0, -200.0 }, 0.0), b1, gnd);
	n.connect(std::make_unique<TransmissionLine>("TL", "DC1", 2, std::vector<double>{ 3e-5, 1e-6, 0.0, 1.2e-11, 1e5 }), b1, b2);
	n.connect(std::make_unique<Load>("Ld", "DC1", 2, std::vector<double>{ 50.0, 0.05, 0.0 }), b2, nullptr);
	const DQsymResult r = runDq(*n.net, { b2 }, 1e-5, 0.1);
	ASSERT_FALSE(r.DSSabcHist.empty());
	const double i_end = std::abs(r.DSSabcHist[0](r.DSSabcHist[0].rows() - 1, 0));
	EXPECT_NEAR(i_end, 200.0 / 53.0, 2e-3);   // 50 Ohm load + 3 Ohm line
}

TEST(DQsymDC, AcNetworkUnchanged) {
	// No DC/single-phase states: no expansion.
	DcNet n;
	Bus* gnd = n.add("gnd", "GND", 1);
	Bus* b1 = n.add("B1", "AC1", 3);
	n.connect(std::make_unique<AC_source>("Vs", "AC1", 3, 1000.0, 0.0), b1, gnd);
	n.connect(std::make_unique<Load>("Ld", "AC1", 3, std::vector<double>{ 50.0, 0.05, 0.0 }), b1, nullptr);
	StateSpaceModel ssm;
	ssm.formState(n.net.get(), { b1 }, SSMMode::DQsym);
	EXPECT_EQ(ssm.numberOfScalarStates(), 0);
}

// The sequence transform of convertToPhasor uses the exact a = e^{j 2 pi/3}: a circulant (symmetric-component) abc
// block becomes exactly diagonal. With the historical 0.866 the off-diagonal terms were about 3e-6 of the block.
TEST(DQsymDC, SequenceTransformDiagonalisesCirculantBlocksExactly) {
	Eigen::MatrixXcd M(3, 3);
	M << 4.0, 1.0, 2.0,
	     2.0, 4.0, 1.0,
	     1.0, 2.0, 4.0;
	Eigen::MatrixXcd A, B, C, D;
	convertToPhasor(M, M, M, M, A, B, C, D);
	double off = 0.0;
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			if (i != j) off = std::max(off, std::abs(A(i, j)));
	EXPECT_LT(off, 1e-14 * 7.0);
	EXPECT_NEAR(std::abs(A(2, 2)), 7.0, 1e-13);   // zero sequence: row sum
}

// dq_integrate: trapezoidal rule also for the harmonic columns (second order). Input phasor x(t) = t in harmonic 1:
// z' = x - j w z, z(0) = 0, z(t) = -j t / w + (1 - e^{-j w t}) / w^2.
TEST(DQsymDC, DqIntegrateIsSecondOrderInTheHarmonics) {
	const double w = 2.0 * M_PI * 50.0, tEnd = 0.01;
	auto error = [&](double dt) {
		Eigen::MatrixXcd Zold = Eigen::MatrixXcd::Zero(3, 2), Xold = Eigen::MatrixXcd::Zero(3, 2), Z;
		const int n = static_cast<int>(std::lround(tEnd / dt));
		for (int k = 1; k <= n; ++k) {
			Eigen::MatrixXcd X = Eigen::MatrixXcd::Zero(3, 2);
			X.col(1).setConstant(std::complex<double>(k * dt, 0.0));
			Z = dq_integrate(Zold, Xold, X, dt, w);
		}
		const std::complex<double> j(0.0, 1.0);
		const std::complex<double> exact = -j * tEnd / w + (1.0 - std::exp(-j * w * tEnd)) / (w * w);
		return std::abs(Z(0, 1) - exact) / std::abs(exact);
	};
	const double e1 = error(1e-4), e2 = error(5e-5);
	EXPECT_LT(e1, 1e-3);
	EXPECT_GT(e1 / e2, 3.5);   // second order: ratio 4 (first order: 2)
}

// "Continue from t*" (GUI): a run resumed from the stored state xHist[k] (the physical states, not the bilinear
// state w of the trapezoidal step) continues the original run. With constant source phasors the continuation is exact.
TEST(DQsymDC, ResumeFromStoredStateContinuesTheRun) {
	DcNet n;
	Bus* gnd = n.add("gnd", "GND", 1);
	Bus* b1 = n.add("B1", "AC1", 3);
	Bus* b2 = n.add("B2", "AC1", 3);
	n.connect(std::make_unique<AC_source>("Vs", "AC1", 3, 1000.0, 0.0), b1, gnd);
	n.connect(std::make_unique<Resistor>("R", "AC1", 3, std::vector<double>{ 10.0, 10.0, 10.0 }), b1, b2);
	n.connect(std::make_unique<Inductor>("L", "AC1", 3, std::vector<double>{ 0.05, 0.05, 0.05 }), b2, gnd);
	const double dt = 2e-5;
	const DQsymResult full = runDq(*n.net, { b2 }, dt, 0.02);   // zero start, L/R = 5 ms: still in the transient
	const int k = 250;                                          // t = 5 ms
	ASSERT_GT(static_cast<int>(full.xHist.size()), k + 100);
	DQsym dq;
	dq.initialize(n.net.get());
	Config cfg;
	cfg.dt = dt;
	cfg.t_start = full.time[static_cast<size_t>(k)] + dt;
	cfg.t_end = 0.02;
	cfg.f = 50.0;
	cfg.omega = 2.0 * M_PI * cfg.f;
	cfg.nKeep = 2;
	cfg.outputBuses = { b2 };
	cfg.resumeX = full.xHist[static_cast<size_t>(k)];
	const DQsymResult more = dq.run(cfg);
	ASSERT_GE(more.xHist.size(), 50u);
	double maxDiff = 0.0, maxAbs = 0.0;
	for (size_t j = 0; j < 50; ++j) {
		const Eigen::MatrixXcd& a = more.xHist[j];
		const Eigen::MatrixXcd& b = full.xHist[static_cast<size_t>(k) + 1 + j];
		ASSERT_EQ(a.rows(), b.rows());
		ASSERT_EQ(a.cols(), b.cols());
		maxDiff = std::max(maxDiff, (a - b).cwiseAbs().maxCoeff());
		maxAbs = std::max(maxAbs, b.cwiseAbs().maxCoeff());
	}
	EXPECT_GT(maxAbs, 1.0);
	EXPECT_LT(maxDiff, 1e-9 * maxAbs);
}

// Named signals are written during the run; without the stored history the result holds no network states.
TEST(DQsymDC, NamedSignalsFileWithoutHistory) {
	DcNet n;
	Bus* gnd = n.add("gnd", "GND", 1);
	Bus* b1 = n.add("DC1", "DC1", 2);
	Bus* b2 = n.add("DC2", "DC1", 2);
	n.connect(std::make_unique<DC_source>("Vs", "DC1", 2, std::vector<double>{ 200.0, -200.0 }, 0.0), b1, gnd);
	n.connect(std::make_unique<TransmissionLine>("TL", "DC1", 2, std::vector<double>{ 3e-5, 1e-6, 0.0, 1.2e-11, 1e5 }), b1, b2);
	n.connect(std::make_unique<Load>("Ld", "DC1", 2, std::vector<double>{ 50.0, 0.05, 0.0 }), b2, nullptr);
	const std::string file = (std::filesystem::temp_directory_path() / "harmony_test_signals" / "dc_signals.csv").string();
	auto run = [&](bool history) {
		DQsym dq;
		dq.initialize(n.net.get());
		Config cfg;
		cfg.dt = 1e-5;
		cfg.t_end = 0.1;
		cfg.f = 50.0;
		cfg.omega = 2.0 * M_PI * cfg.f;
		cfg.nKeep = 2;
		cfg.outputBuses = { b2 };
		cfg.outputStep = 1e-3;
		cfg.signalsFile = file;
		cfg.signalBuses = { { "DC1", b1 }, { "DC2", b2 } };
		cfg.signalElements = { "TL" };
		cfg.storeHistory = history;
		return dq.run(cfg);
	};
	const DQsymResult full = run(true);
	std::ifstream f1(file);
	const std::string all1((std::istreambuf_iterator<char>(f1)), std::istreambuf_iterator<char>());
	const DQsymResult lean = run(false);
	std::ifstream f2(file);
	const std::string all2((std::istreambuf_iterator<char>(f2)), std::istreambuf_iterator<char>());
	EXPECT_EQ(all1, all2);                       // the file does not depend on the stored history
	EXPECT_FALSE(full.DSSabcHist.empty());
	EXPECT_TRUE(lean.DSSabcHist.empty());
	EXPECT_TRUE(lean.xHist.empty());
	EXPECT_EQ(lean.time.size(), 101u);

	std::istringstream in(all2);
	std::string header, line, last;
	std::getline(in, header);
	EXPECT_EQ(header.rfind("t,DC1_p,DC1_n,DC2_p,DC2_n,TL_s1,TL_s2,", 0), 0u) << header;
	int rows = 0;
	while (std::getline(in, line)) { if (!line.empty()) { last = line; ++rows; } }
	EXPECT_EQ(rows, 101);
	std::vector<double> v;
	std::istringstream ls(last);
	for (std::string tok; std::getline(ls, tok, ',');) v.push_back(std::stod(tok));
	ASSERT_GE(v.size(), 5u);
	EXPECT_NEAR(v[1], 200.0, 1e-6);              // source bus
	EXPECT_NEAR(v[2], -200.0, 1e-6);
	EXPECT_NEAR(v[3] - v[4], 400.0 * 50.0 / 53.0, 10.0);  // load bus: 50 Ohm of 53 Ohm; the lossless line still rings

	Config bad;
	bad.dt = 1e-5; bad.t_end = 1e-3; bad.f = 50.0; bad.omega = 2.0 * M_PI * 50.0; bad.nKeep = 2;
	bad.signalsFile = file;
	bad.signalElements = { "nothing" };
	DQsym dq;
	dq.initialize(n.net.get());
	EXPECT_THROW(dq.run(bad), std::runtime_error);
}
