// Pi line (PiLine): one nominal pi section, the same model in the OPF, the frequency domain and the state space.
#include <gtest/gtest.h>

#include <Eigen/Dense>
#include <complex>
#include <map>
#include <memory>
#include <vector>

#include "Solver/State_Space_Model/State_Space_Model.h"
#include "network/network.h"
#include "network/Bus.h"
#include "core/Include_components.h"

using namespace std;
using namespace Eigen;

namespace {
using cd = std::complex<double>;
const double kTwoPi = 6.283185307179586;

// 100 km: R' = 30 mOhm/km, L' = 1 mH/km, C' = 12 nF/km
const std::vector<double>& kLine() {
	static const std::vector<double> line = { 3e-5, 1e-6, 0.0, 1.2e-11, 1e5 };
	return line;
}
const double kR = 3.0, kL = 0.1, kC = 1.2e-6;

// V(out)/V(source), phase a, of a state-space model at s = j 2 pi f
cd transfer(StateSpaceModel& m, double f) {
	const cd s(0.0, kTwoPi * f);
	MatrixXcd M = -m.getA().cast<cd>();
	M.diagonal().array() += s;
	const MatrixXcd H = m.getC().cast<cd>() * M.partialPivLu().solve(m.getB().cast<cd>()) + m.getD().cast<cd>();
	return H(0, 0);
}
}  // namespace

TEST(PiLine, AdmittanceIsTheNominalPiSection) {
	PiLine pi("PI", "AC1", 3, kLine());
	for (double f : { 50.0, 500.0, 5000.0 }) {
		const cd s(0.0, kTwoPi * f);
		const cd yser = 1.0 / (kR + s * kL), yend = s * kC / 2.0;
		const auto Y = pi.compute_y_parameters_abc(f);
		ASSERT_EQ(Y.size(), 6u);
		for (int p = 0; p < 3; ++p) {
			EXPECT_LT(std::abs(Y[p][p] - (yser + yend)), 1e-12 * std::abs(yser)) << f;
			EXPECT_LT(std::abs(Y[3 + p][3 + p] - (yser + yend)), 1e-12 * std::abs(yser)) << f;
			EXPECT_LT(std::abs(Y[p][3 + p] + yser), 1e-12 * std::abs(yser)) << f;
			EXPECT_LT(std::abs(Y[3 + p][p] + yser), 1e-12 * std::abs(yser)) << f;
		}
		EXPECT_EQ(Y[0][1], cd(0.0, 0.0));
	}
	EXPECT_FALSE(pi.hasDistributedModel());
}

TEST(PiLine, OpfBranchHasTheChargingOfTheElement) {
	// r, x, b in per unit from the element itself: b = omega C Zbase, no OPF data needed
	PiLine pi("PI", "AC1", 3, kLine());
	const double w = kTwoPi * 50.0, zb = 400.0 * 400.0 / 100.0;
	std::map<std::string, double> br, g{ {"ACZbase", zb}, {"omega", w} };
	pi.computePowerFlow(br, g);
	EXPECT_NEAR(br.at("r"), kR / zb, 1e-12);
	EXPECT_NEAR(br.at("x"), w * kL / zb, 1e-12);
	EXPECT_NEAR(br.at("b"), w * kC * zb, 1e-12);
	EXPECT_NEAR(br.at("b_fr"), 0.5 * w * kC * zb, 1e-12);
}

TEST(PiLine, LineChargingIsNotOpfData) {
	// the former route (b in the OPF data of a series impedance) is refused, also for a pi line
	Impedance z("Z", "AC1", 3, cd(1.0, 10.0));
	std::map<std::string, double> info{ {"b", 0.1}, {"rateA", 100.0} };
	EXPECT_THROW(z.setOPFInfo(info), std::invalid_argument);
	info.erase("b");
	EXPECT_NO_THROW(z.setOPFInfo(info));
}

TEST(PiLine, RejectsUnusableData) {
	EXPECT_THROW(PiLine("PI", "AC1", 3, { 0.0, 0.0, 0.0, 1e-11, 1e5 }), std::invalid_argument);   // no series impedance
	EXPECT_THROW(PiLine("PI", "AC1", 3, { 3e-5, 1e-6, 0.0, -1e-11, 1e5 }), std::invalid_argument); // negative C
	EXPECT_THROW(PiLine("PI", "AC1", 3, { 3e-5, 1e-6, 0.0, 1e-11, 0.0 }), std::invalid_argument);  // no length
	EXPECT_THROW(PiLine("PI", "AC1", 3, { 3e-5, 1e-6, 0.0, 1e-11 }), std::invalid_argument);
}

TEST(PiLine, StateSpaceMatchesTheFrequencyDomain) {
	// source - Rs - bus2 - pi - bus3 - RL: inductor currents and one capacitor state at each end bus
	Network net;
	Bus* gnd = new Bus("gnd", "AC1", 3);
	Bus* b1 = new Bus("1", "AC1", 3);
	Bus* b2 = new Bus("2", "AC1", 3);
	Bus* b3 = new Bus("3", "AC1", 3);
	for (Bus* b : { gnd, b1, b2, b3 }) net.addBus(b->getBusName(), b);
	const double Rs = 5.0, RL = 400.0;
	auto connect = [&](std::unique_ptr<Element> elem, Bus* a, Bus* b) {
		Element* e = elem.get();
		net.addElement(e->getElementSymbol(), std::move(elem));
		net.connectElementToBus(e, 1, a);
		net.connectElementToBus(e, 2, b);
	};
	connect(std::make_unique<AC_source>("V", "AC1", 3, 345e3, 0.0), b1, gnd);
	connect(std::make_unique<Resistor>("Rs", "AC1", 3, std::vector<double>{ Rs }), b1, b2);
	connect(std::make_unique<PiLine>("PI", "AC1", 3, kLine()), b2, b3);
	connect(std::make_unique<Resistor>("RL", "AC1", 3, std::vector<double>{ RL }), b3, gnd);

	StateSpaceModel m;
	m.formState(&net, { b3 });
	EXPECT_EQ(m.getA().rows(), 9);   // 3 series currents, 3 + 3 end capacitor voltages
	for (double f : { 5.0, 50.0, 400.0, 3000.0 }) {
		const cd s(0.0, kTwoPi * f);
		const cd yser = 1.0 / (kR + s * kL), yend = s * kC / 2.0;
		Matrix2cd Y;
		Y << 1.0 / Rs + yend + yser, -yser, -yser, yser + yend + 1.0 / RL;
		const Vector2cd v = Y.partialPivLu().solve(Vector2cd(cd(1.0 / Rs), cd(0.0)));
		EXPECT_LT(std::abs(transfer(m, f) - v(1)), 1e-9 * std::abs(v(1))) << f << " Hz";
	}
}

TEST(PiLine, EndCapacitorsOfOneBusShareOneState) {
	// source - Rs - bus2 - pi A - bus3 - pi B - bus4 - RL, capacitor Cx at bus4: one capacitor state per node
	// (bus3: both line ends in one of the lines; bus4: the line end in the capacitor element)
	Network net;
	Bus* gnd = new Bus("gnd", "AC1", 3);
	Bus* b1 = new Bus("1", "AC1", 3);
	Bus* b2 = new Bus("2", "AC1", 3);
	Bus* b3 = new Bus("3", "AC1", 3);
	Bus* b4 = new Bus("4", "AC1", 3);
	for (Bus* b : { gnd, b1, b2, b3, b4 }) net.addBus(b->getBusName(), b);
	const double Rs = 5.0, RL = 400.0, Cx = 2e-6;
	auto connect = [&](std::unique_ptr<Element> elem, Bus* a, Bus* b) {
		Element* e = elem.get();
		net.addElement(e->getElementSymbol(), std::move(elem));
		net.connectElementToBus(e, 1, a);
		net.connectElementToBus(e, 2, b);
	};
	connect(std::make_unique<AC_source>("V", "AC1", 3, 345e3, 0.0), b1, gnd);
	connect(std::make_unique<Resistor>("Rs", "AC1", 3, std::vector<double>{ Rs }), b1, b2);
	connect(std::make_unique<PiLine>("PIA", "AC1", 3, kLine()), b2, b3);
	connect(std::make_unique<PiLine>("PIB", "AC1", 3, kLine()), b3, b4);
	connect(std::make_unique<Capacitor>("Cx", "AC1", 3, std::vector<double>{ Cx }), b4, gnd);
	connect(std::make_unique<Resistor>("RL", "AC1", 3, std::vector<double>{ RL }), b4, gnd);

	StateSpaceModel m;
	m.formState(&net, { b4 });
	EXPECT_EQ(m.getA().rows(), 15);   // 2 x 3 series currents, capacitor voltages of buses 2, 3 and 4
	EXPECT_TRUE(m.getA().allFinite());
	for (double f : { 5.0, 50.0, 400.0, 3000.0 }) {
		const cd s(0.0, kTwoPi * f);
		const cd yser = 1.0 / (kR + s * kL), yend = s * kC / 2.0;
		Matrix3cd Y = Matrix3cd::Zero();
		Y(0, 0) = 1.0 / Rs + yend + yser; Y(0, 1) = Y(1, 0) = -yser;
		Y(1, 1) = 2.0 * (yser + yend); Y(1, 2) = Y(2, 1) = -yser;
		Y(2, 2) = yser + yend + s * Cx + 1.0 / RL;
		const Vector3cd v = Y.partialPivLu().solve(Vector3cd(cd(1.0 / Rs), cd(0.0), cd(0.0)));
		EXPECT_LT(std::abs(transfer(m, f) - v(2)), 1e-9 * std::abs(v(2))) << f << " Hz";
	}
	// a second run (DQsym rebuilds the model at a breaker event) gives the same model
	const MatrixXd A1 = m.getA();
	m.formState(&net, { b4 });
	EXPECT_EQ((m.getA() - A1).norm(), 0.0);
}
