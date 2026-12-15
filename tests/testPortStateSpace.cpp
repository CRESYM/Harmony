// Port state-space models (loads, transformers) must reproduce the element's abc Y(s).
#include <gtest/gtest.h>
#include <memory>
#include <complex>
#include "Solver/Helper_Functions/Differential_equations.h"
#include "Elements/Load/Load.h"
#include "Elements/Transformer/Transformer_Y_Y.h"
#include "Elements/Transformer/Transformer_Y_Delta.h"
#include "Elements/Transformer/Transformer_Delta_Y.h"
#include "Elements/Transformer/Transformer_Delta_Delta.h"
#include "Elements/Transformer/Transformer_Y_Y_real.h"
#include "Elements/Transformer/Transformer_Y_Delta_real.h"
#include "Elements/Transformer/Transformer_Delta_Y_real.h"
#include "Elements/Transformer/Transformer_Delta_Delta_real.h"

namespace {
double maxRelError(Element& e) {
    Eigen::MatrixXd A, B, C, D;
    EXPECT_TRUE(e.portStateSpace(A, B, C, D));
    double worst = 0.0;
    for (double f : { 0.3, 5.0, 50.0, 157.0, 1000.0, 7000.0 }) {
        const std::complex<double> s(0.0, 2.0 * kPi * f);
        Eigen::MatrixXcd Yss = D.cast<std::complex<double>>();
        if (A.rows() > 0) {
            Eigen::MatrixXcd M = -A.cast<std::complex<double>>();
            M.diagonal().array() += s;
            Yss += C.cast<std::complex<double>>() * M.partialPivLu().solve(B.cast<std::complex<double>>());
        }
        const auto Y = e.compute_y_parameters_abc(f);
        double ref = 0.0, err = 0.0;
        for (int i = 0; i < Yss.rows(); ++i)
            for (int j = 0; j < Yss.cols(); ++j) {
                ref = std::max(ref, std::abs(Y[i][j]));
                err = std::max(err, std::abs(Y[i][j] - Yss(i, j)));
            }
        worst = std::max(worst, err / ref);
    }
    return worst;
}
}  // namespace

TEST(PortStateSpace, LoadVariants) {
    Load rlc("Lrlc", "AC1", 3, { 2.0, 5e-3, 40e-6 });
    Load rl("Lrl", "AC1", 3, { 2.0, 5e-3, 0.0 });
    Load rc("Lrc", "AC1", 3, { 2.0, 0.0, 40e-6 });
    Load r("Lr", "AC1", 3, { 2.0, 0.0, 0.0 });
    Load perPhase("Lpp", "AC1", 3, { 1.0, 2.0, 3.0, 1e-3, 2e-3, 3e-3, 10e-6, 20e-6, 30e-6 });
    for (Load* l : { &rlc, &rl, &rc, &r, &perPhase })
        EXPECT_LT(maxRelError(*l), 1e-9) << l->getElementSymbol();
    EXPECT_EQ(rlc.getNumberOfPlantStates(), 6);
    EXPECT_EQ(rl.getNumberOfPlantStates(), 3);
    EXPECT_EQ(rc.getNumberOfPlantStates(), 3);
    EXPECT_EQ(r.getNumberOfPlantStates(), 0);
}

TEST(PortStateSpace, ClassicTransformers) {
    const std::vector<double> v = { 0.5, 0.2, 0.05, 0.02, 0.06 };   // Rp, Lp, Rs, Ls, M
    std::vector<std::unique_ptr<Element>> t;
    t.emplace_back(std::make_unique<TransformerYY>("Tyy", "AC1", 3, v));
    t.emplace_back(std::make_unique<TransformerYDelta>("Tyd", "AC1", 3, v));
    t.emplace_back(std::make_unique<TransformerDeltaY>("Tdy", "AC1", 3, v));
    t.emplace_back(std::make_unique<TransformerDeltaDelta>("Tdd", "AC1", 3, v));
    for (auto& e : t) {
        EXPECT_LT(maxRelError(*e), 1e-9) << e->getElementSymbol();
        EXPECT_EQ(e->getNumberOfPlantStates(), 6);
    }
}

TEST(PortStateSpace, RealTransformers) {
    const std::vector<double> v6 = { 0.4, 0.03, 0.01, 1e-3, 5.0, 0.0 };                  // Rp, Lp, Rs, Ls, a, phi
    const std::vector<double> v8 = { 0.4, 0.03, 0.01, 1e-3, 2000.0, 8.0, 5.0, 0.0 };     // + Rm, Lm
    std::vector<std::unique_ptr<Element>> t;
    t.emplace_back(std::make_unique<TransformerYY_real>("Ryy6", "AC1", 3, v6));
    t.emplace_back(std::make_unique<TransformerYDelta_real>("Ryd6", "AC1", 3, v6));
    t.emplace_back(std::make_unique<TransformerDeltaY_real>("Rdy6", "AC1", 3, v6));
    t.emplace_back(std::make_unique<TransformerDeltaDelta_real>("Rdd6", "AC1", 3, v6));
    t.emplace_back(std::make_unique<TransformerYY_real>("Ryy8", "AC1", 3, v8));
    t.emplace_back(std::make_unique<TransformerYDelta_real>("Ryd8", "AC1", 3, v8));
    t.emplace_back(std::make_unique<TransformerDeltaY_real>("Rdy8", "AC1", 3, v8));
    t.emplace_back(std::make_unique<TransformerDeltaDelta_real>("Rdd8", "AC1", 3, v8));
    for (auto& e : t)
        EXPECT_LT(maxRelError(*e), 1e-9) << e->getElementSymbol();
}

// A phase shift is made by the windings (real matrix between the phases), so the time-domain model exists and
// reproduces Y(s) for every connection; one phase alone has only the complex ratio of the frequency domain.
TEST(PortStateSpace, PhaseShiftingTransformers) {
    for (double phi : { 0.5, -0.2, kPi / 2.0, 2.5 }) {
        const std::vector<double> v6 = { 0.4, 0.03, 0.01, 1e-3, 5.0, phi };
        const std::vector<double> v8 = { 0.4, 0.03, 0.01, 1e-3, 2000.0, 8.0, 5.0, phi };
        std::vector<std::unique_ptr<Element>> t;
        t.emplace_back(std::make_unique<TransformerYY_real>("Syy6", "AC1", 3, v6));
        t.emplace_back(std::make_unique<TransformerYDelta_real>("Syd6", "AC1", 3, v6));
        t.emplace_back(std::make_unique<TransformerDeltaY_real>("Sdy6", "AC1", 3, v6));
        t.emplace_back(std::make_unique<TransformerDeltaDelta_real>("Sdd6", "AC1", 3, v6));
        t.emplace_back(std::make_unique<TransformerYY_real>("Syy8", "AC1", 3, v8));
        t.emplace_back(std::make_unique<TransformerYDelta_real>("Syd8", "AC1", 3, v8));
        t.emplace_back(std::make_unique<TransformerDeltaY_real>("Sdy8", "AC1", 3, v8));
        t.emplace_back(std::make_unique<TransformerDeltaDelta_real>("Sdd8", "AC1", 3, v8));
        for (auto& e : t)
            EXPECT_LT(maxRelError(*e), 1e-9) << e->getElementSymbol() << " phi " << phi;
    }
    Transformer_real onePhase("S1", "AC1", 1, { 0.4, 0.03, 0.01, 1e-3, 5.0, 0.5 });
    Eigen::MatrixXd A, B, C, D;
    EXPECT_THROW(onePhase.portStateSpace(A, B, C, D), std::runtime_error);
}

#include "Solver/Helper_Functions/Differential_equations.h"

// discretizeABCD must give the same result when an output aliases an input (DQsym passes C as Cd).
TEST(PortStateSpace, DiscretizeIsAliasSafe) {
    Eigen::MatrixXd A(2, 2), B(2, 1), C = Eigen::MatrixXd::Identity(2, 2), D = Eigen::MatrixXd::Zero(2, 1);
    A << -100.0, 20.0, -5.0, -40.0;
    B << 3.0, -1.0;
    Eigen::MatrixXd Ad, Bd, Cd, Dd;
    discretizeABCD(A, B, C, D, 1e-3, Ad, Bd, Cd, Dd);
    Eigen::MatrixXd Ad2, Bd2, C2 = C, D2 = D;
    discretizeABCD(A, B, C2, D2, 1e-3, Ad2, Bd2, C2, D2);   // aliased C/Cd and D/Dd
    EXPECT_LT((Cd - C2).norm(), 1e-14);
    EXPECT_LT((Dd - D2).norm(), 1e-14);
    EXPECT_GT(Dd.norm(), 1e-6);   // the half-step feed-through term is present
}


// ---------------------------------------------------------------------------
// Lines: lumped T-section ladder vs the distributed-parameter Y (same R', L', G', C').
// ---------------------------------------------------------------------------
#include <fstream>
#include "Elements/Transmission_Line/Transmissionline.h"
#include "json/simulation_builder.h"
#include "network/network.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {
double ladderError(Element& e, double f) {
    Eigen::MatrixXd A, B, C, D;
    EXPECT_TRUE(e.portStateSpace(A, B, C, D));
    const std::complex<double> s(0.0, 2.0 * kPi * f);
    Eigen::MatrixXcd M = -A.cast<std::complex<double>>();
    M.diagonal().array() += s;
    const Eigen::MatrixXcd Yss = C.cast<std::complex<double>>() * M.partialPivLu().solve(B.cast<std::complex<double>>());
    const auto Y = e.compute_y_parameters_abc(f);
    double ref = 0.0, err = 0.0;
    for (int i = 0; i < Yss.rows(); ++i)
        for (int j = 0; j < Yss.cols(); ++j) {
            ref = std::max(ref, std::abs(Y[i][j]));
            err = std::max(err, std::abs(Y[i][j] - Yss(i, j)));
        }
    return err / ref;
}

Element* buildExampleElement(const std::string& file, const std::string& id, Network& net) {
    const auto path = std::filesystem::path(__FILE__).parent_path().parent_path() / "src" / "examples" / "json" / file;
    std::ifstream in(path);
    const JSON cfg = JSON::parse(in);
    SimulationBuilder builder;
    builder.validateJSON(cfg);
    builder.buildFromJSON(cfg, net);
    auto elems = net.getElements();
    return elems.count(id) ? elems.at(id) : nullptr;
}
}  // namespace

TEST(PortStateSpace, TransmissionLineLadderConverges) {
    // 100 km, 3 phases: R' = 30 mOhm/km, L' = 1 mH/km, C' = 12 nF/km
    TransmissionLine tl("TL", "AC1", 3, { 3e-5, 1e-6, 0.0, 1.2e-11, 1e5 });
    tl.setLadderOptions(5, 50.0);
    const double e5 = ladderError(tl, 50.0);
    tl.setLadderOptions(40, 50.0);
    const double e40 = ladderError(tl, 50.0);
    EXPECT_LT(e40, 1e-3);
    EXPECT_LT(e40, e5 / 20.0);   // second-order convergence in the section length
    tl.setLadderOptions(0, 50.0);
    EXPECT_EQ(tl.getNumberOfPlantStates() % 3, 0);
    EXPECT_LT(ladderError(tl, 500.0), 5e-2);   // automatic sections resolve 500 Hz
}

TEST(PortStateSpace, OverheadLineAndCableLadders) {
    for (const auto& [file, id] : { std::pair<std::string, std::string>{ "ohl.json", "ohl" },
                                    std::pair<std::string, std::string>{ "cable.json", "cable" } }) {
        Network net;
        Element* e = nullptr;
        try { e = buildExampleElement(file, id, net); }
        catch (const std::exception& ex) { GTEST_SKIP() << "example " << file << " not available: " << ex.what(); }
        if (!e) {
            auto elems = net.getElements();
            for (auto& [name, el] : elems) if (dynamic_cast<LadderLine*>(el)) e = el;
        }
        ASSERT_NE(e, nullptr) << file;
        auto* ladder = dynamic_cast<LadderLine*>(e);
        ASSERT_NE(ladder, nullptr);
        ladder->setLadderOptions(80, 50.0);
        // At the fit frequency only the lumping error remains.
        EXPECT_LT(ladderError(*e, 50.0), 2e-3) << file;
    }
}

TEST(PortStateSpace, FrontDampingActsOnlyNearTheLadderCutOff) {
    // "front_damping" damps the lumped ladder's own cut-off (the overshoot at a travelling-wave front)
    // and leaves the response below it unchanged.
    Network net;
    Element* e = nullptr;
    try { e = buildExampleElement("ohl.json", "ohl", net); }
    catch (const std::exception& ex) { GTEST_SKIP() << "example ohl.json not available: " << ex.what(); }
    if (!e) {
        auto elems = net.getElements();
        for (auto& [name, el] : elems) if (dynamic_cast<LadderLine*>(el)) e = el;
    }
    ASSERT_NE(e, nullptr);
    auto* line = dynamic_cast<LadderLine*>(e);
    ASSERT_NE(line, nullptr);
    line->setLadderOptions(30, 50.0);
    line->setLineModel(true, 5e3);
    auto leastDamping = [&](int& states) {
        Eigen::MatrixXd A, B, C, D;
        EXPECT_TRUE(e->portStateSpace(A, B, C, D));
        states = static_cast<int>(A.rows());
        const Eigen::VectorXcd ev = Eigen::EigenSolver<Eigen::MatrixXd>(A, false).eigenvalues();
        double wmax = 0.0;
        for (int k = 0; k < ev.size(); ++k) wmax = std::max(wmax, std::abs(ev(k).imag()));
        double zmin = 1.0;   // least-damped mode in the upper half of the ladder's band
        for (int k = 0; k < ev.size(); ++k)
            if (std::abs(ev(k).imag()) > 0.5 * wmax) zmin = std::min(zmin, -ev(k).real() / std::abs(ev(k)));
        EXPECT_LT(ev.real().maxCoeff(), 1e-6);
        return zmin;
    };
    int n0 = 0, n1 = 0;
    const double z0 = leastDamping(n0), e50 = ladderError(*e, 50.0), e500 = ladderError(*e, 500.0);
    line->setFrontDamping(0.1);
    const double z1 = leastDamping(n1);
    EXPECT_GT(n1, n0);                                  // one more Foster term per series branch
    EXPECT_GT(z1, 5.0 * z0);                            // the cut-off modes are damped
    EXPECT_GT(z1, 0.02);
    EXPECT_LT(std::abs(ladderError(*e, 50.0) - e50), 2e-3);    // 50 Hz unchanged
    EXPECT_LT(ladderError(*e, 500.0), e500 + 0.02);
}

TEST(PortStateSpace, WidebandLineFollowsFrequencyDependence) {
    // The frozen ladder is exact only near its fit frequency; the wideband series impedance follows
    // skin effect / earth return, so the port admittance stays close to the exact line over the band.
    for (const auto& [file, id] : { std::pair<std::string, std::string>{ "ohl.json", "ohl" },
                                    std::pair<std::string, std::string>{ "cable.json", "cable" } }) {
        Network net;
        Element* e = nullptr;
        try { e = buildExampleElement(file, id, net); }
        catch (const std::exception& ex) { GTEST_SKIP() << "example " << file << " not available: " << ex.what(); }
        if (!e) {
            auto elems = net.getElements();
            for (auto& [name, el] : elems) if (dynamic_cast<LadderLine*>(el)) e = el;
        }
        ASSERT_NE(e, nullptr) << file;
        auto* line = dynamic_cast<LadderLine*>(e);
        ASSERT_NE(line, nullptr);
        const std::vector<double> freqs = { 1.0, 5.0, 50.0, 200.0, 500.0 };
        line->setLadderOptions(0, 50.0);
        line->setLineModel(false);
        std::vector<double> frozen, wide;
        for (double f : freqs) frozen.push_back(ladderError(*e, f));
        line->setLineModel(true, 5e3);
        for (double f : freqs) wide.push_back(ladderError(*e, f));
        const WidebandSeriesFit& fit = line->widebandFit();
        std::cout << file << ": fit error " << 100.0 * fit.maxRelError << " %, poles " << fit.poles.size() << "\n";
        for (size_t k = 0; k < freqs.size(); ++k)
            std::cout << "  f = " << freqs[k] << " Hz: ladder " << 100.0 * frozen[k] << " %, wideband " << 100.0 * wide[k] << " %\n";
        // passive by construction
        EXPECT_GT(Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(fit.Linf).eigenvalues().minCoeff(), 0.0);
        EXPECT_GE(Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(fit.R0).eigenvalues().minCoeff(), -1e-12);
        for (const auto& R : fit.Rm) EXPECT_GE(Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(R).eigenvalues().minCoeff(), -1e-12);
        Eigen::MatrixXd A, B, C, D;
        ASSERT_TRUE(e->portStateSpace(A, B, C, D));
        EXPECT_LT(Eigen::EigenSolver<Eigen::MatrixXd>(A, false).eigenvalues().real().maxCoeff(), 1e-6);
        EXPECT_LT(fit.maxRelError, 0.10) << file;
        double worstWide = 0.0, worstFrozen = 0.0;
        for (size_t k = 0; k < freqs.size(); ++k) { worstWide = std::max(worstWide, wide[k]); worstFrozen = std::max(worstFrozen, frozen[k]); }
        EXPECT_LT(worstWide, worstFrozen) << file;
    }
}

TEST(PortStateSpace, WidebandDcResistanceScale) {
    // dc_resistance_scale multiplies only R0 of the wideband fit (PSCAD's DC-corrected cable: 0.979).
    Network net;
    Element* e = nullptr;
    try { e = buildExampleElement("cable.json", "cable", net); }
    catch (const std::exception& ex) { GTEST_SKIP() << "example cable.json not available: " << ex.what(); }
    if (!e) for (auto& [name, el] : net.getElements()) if (dynamic_cast<LadderLine*>(el)) e = el;
    ASSERT_NE(e, nullptr);
    auto* line = dynamic_cast<LadderLine*>(e);
    ASSERT_NE(line, nullptr);
    line->setLadderOptions(0, 50.0);
    line->setLineModel(true, 5e3);
    ladderError(*e, 50.0);
    const WidebandSeriesFit a = line->widebandFit();
    line->setDcResistanceScale(0.9);
    ladderError(*e, 50.0);
    const WidebandSeriesFit& b = line->widebandFit();
    ASSERT_EQ(a.R0.rows(), b.R0.rows());
    ASSERT_GT(a.R0.norm(), 0.0);
    EXPECT_LT((b.R0 - 0.9 * a.R0).norm(), 1e-9 * a.R0.norm());
    EXPECT_LT((b.Linf - a.Linf).norm(), 1e-9 * a.Linf.norm());
}

// ---------------------------------------------------------------------------
// Line models (audit Dec 2026): screen merge, loop transformation, aerial earth, long lines,
// arrangements, transmission_line at w = 0 and its DC loop in the OPF.
// ---------------------------------------------------------------------------
#include "Elements/Transmission_Line/Cable.h"
#include "Elements/Transmission_Line/overhead_line.h"

namespace {
// Three-layer single cable (core, sheath, armour, each with its insulation), as src/examples/json/cable.json.
std::unique_ptr<Cable> makeTestCable(const std::string& type, bool eliminate, double y) {
    std::map<std::string, Cable::Conductor*> c = {
        { "C1", new Cable::Conductor(0.0, 0.02425, 1.72e-8) },
        { "C2", new Cable::Conductor(0.04175, 0.04625, 2.2e-7) },
        { "C3", new Cable::Conductor(0.04975, 0.06055, 1.8e-7, 10.0) } };
    std::map<std::string, Cable::Insulator*> ins = {
        { "I1", new Cable::Insulator(0.02425, 0.04175, 2.3) },
        { "I2", new Cable::Insulator(0.04625, 0.04975, 2.3) },
        { "I3", new Cable::Insulator(0.06055, 0.06575, 2.3) } };
    return std::make_unique<Cable>("cab", "DC1", 1, type, 1e5, std::make_tuple(1.0, 1.0, 100.0), c, ins,
        std::vector<std::pair<double, double>>{ { 0.0, y } }, eliminate);
}

std::unique_ptr<Overhead_Line> makeTestOhl(const std::string& org, std::vector<int> nb, std::vector<double> geo,
    double length = 50e3, std::tuple<std::vector<double>, std::vector<double>> pos = { {}, {} }) {
    return std::make_unique<Overhead_Line>("ohl", "AC1", length, std::make_tuple(1.0, 1.0, 100.0),
        std::make_tuple(org, nb, geo, 0.015, 0.063, 10.0, 0.0), std::make_tuple(0, std::vector<double>{}, 1.0), pos);
}

double maxRelDiff(const std::vector<std::vector<std::complex<double>>>& A, const std::vector<std::vector<std::complex<double>>>& B) {
    double ref = 0.0, err = 0.0;
    for (size_t i = 0; i < A.size(); ++i)
        for (size_t j = 0; j < A[i].size(); ++j) {
            ref = std::max(ref, std::abs(B[i][j]));
            err = std::max(err, std::abs(A[i][j] - B[i][j]));
        }
    return err / ref;
}
}  // namespace

TEST(LineModels, CableScreenIsMergedInParallelWithTheSheath) {
    // Cu wire screen (area 100 mm2) under a Pb sheath: the merged tube has the DC resistance of the two in
    // parallel (it kept the sheath resistivity, 13 times too high).
    const double rhoSC = 1.72e-8, rhoC2 = 2.14e-7, aSC = 1e-4;
    std::map<std::string, Cable::Conductor*> c = {
        { "C1", new Cable::Conductor(0.0, 0.02, 1.72e-8) },
        { "SC", new Cable::Conductor(0.040, 0.041, rhoSC, 1.0, aSC) },
        { "C2", new Cable::Conductor(0.041, 0.043, rhoC2) } };
    std::map<std::string, Cable::Insulator*> ins = {
        { "I1", new Cable::Insulator(0.02, 0.040, 2.3) },
        { "I2", new Cable::Insulator(0.043, 0.047, 2.3) } };
    Cable cab("cab", "DC1", 1, "underground", 1e4, std::make_tuple(1.0, 1.0, 100.0), c, ins,
        std::vector<std::pair<double, double>>{ { 0.0, 1.0 } });
    EXPECT_EQ(cab.getConductor("SC"), nullptr);
    const Cable::Conductor* s = cab.getConductor("C2");
    ASSERT_NE(s, nullptr);
    const double gMerged = kPi * (s->ro * s->ro - s->ri * s->ri) / s->resistivity;            // 1/R' [S m]
    const double gParallel = aSC / rhoSC + kPi * (0.043 * 0.043 - 0.041 * 0.041) / rhoC2;
    EXPECT_NEAR(gMerged / gParallel, 1.0, 1e-12);
    EXPECT_NEAR(cab.getInsulator("I1")->ro, s->ri, 1e-15);
    EXPECT_NEAR(cab.getInsulator("I2")->ri, s->ro, 1e-15);
}

TEST(LineModels, CableLoopToConductorTransformation) {
    // Z_cond = A^T Z_loop A: the armour's mutual impedance is the same with the core and with the sheath
    // (Z_loop has no core-armour term). The old column/row sums double-counted the armour for three layers.
    auto cab = makeTestCable("underground", false, 1.0);
    Eigen::MatrixXd Rp, Lp, Gp, Cp;
    cab->perUnitLength(Rp, Lp, Gp, Cp);
    ASSERT_EQ(Rp.rows(), 3);
    const double w = 2.0 * kPi * 50.0;
    auto z = [&](int i, int j) { return std::complex<double>(Rp(i, j), w * Lp(i, j)); };
    EXPECT_LT(std::abs(z(0, 2) - z(1, 2)), 1e-12 * std::abs(z(2, 2)));
    EXPECT_LT(std::abs(z(0, 1) - z(1, 0)), 1e-12 * std::abs(z(1, 1)));
    // All conductors at the same potential: only the jacket holds charge (buried: no air term).
    const double cJacket = 2.0 * kPi * epsilon_0 * 2.3 / std::log(0.06575 / 0.06055);
    EXPECT_NEAR(Cp.sum() / cJacket, 1.0, 1e-9);
    // Aerial at height y: the jacket in series with the conductor-over-earth capacitance.
    const double y = 1.0;
    auto air = makeTestCable("aerial", false, y);
    air->perUnitLength(Rp, Lp, Gp, Cp);
    const double cAir = 2.0 * kPi * epsilon_0 / std::log(2.0 * y / 0.06575);
    EXPECT_NEAR(Cp.sum() / (1.0 / (1.0 / cJacket + 1.0 / cAir)), 1.0, 1e-9);
}

TEST(LineModels, AerialCableUsesOverheadEarthReturn) {
    // aerial: complex-depth earth return of a conductor at height y; underground: Wedepohl-Wilcox.
    const double y = 1.0, rOut = 0.06575, rho = 100.0, w = 2.0 * kPi * 50.0, mu0 = 4e-7 * kPi;
    auto ug = makeTestCable("underground", false, y);
    auto air = makeTestCable("aerial", false, y);
    Eigen::MatrixXd Ru, Lu, Gu, Cu, Ra, La, Ga, Ca;
    ug->perUnitLength(Ru, Lu, Gu, Cu);
    air->perUnitLength(Ra, La, Ga, Ca);
    const std::complex<double> s(0.0, w);
    const std::complex<double> m = std::sqrt(s * mu0 / rho);
    const std::complex<double> zWW = s * mu0 / (2.0 * kPi)
        * (0.5 - std::log(std::exp(0.5772156649) * m * rOut / 2.0) - 2.0 / 3.0 * m * (2.0 * y));
    const std::complex<double> p = 1.0 / std::sqrt(s * mu0 * (1.0 / rho + s * epsilon_0));
    const std::complex<double> zAir = s * mu0 / (2.0 * kPi) * std::log((2.0 * y + 2.0 * p) / rOut);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            const std::complex<double> d(Ra(i, j) - Ru(i, j), w * (La(i, j) - Lu(i, j)));
            EXPECT_LT(std::abs(d - (zAir - zWW)), 1e-9 * std::abs(zAir - zWW)) << i << "," << j;
        }
}

TEST(LineModels, LongLineAdmittanceIsAccurateAtHighFrequency) {
    // 1000 km three-phase line: with exp(+Gamma l) the nodal Y was wrong by O(1) at 100 kHz. Reference:
    // modal decomposition of Z'Y' with the scalar coth/csch written in exp(-gamma l).
    const double len = 1e6;
    auto line = makeTestOhl("flat", { 3, 1 }, { 10.0, 30.0 }, len);
    for (double f : { 50.0, 1e4, 1e5 }) {
        line->setLadderOptions(0, f);   // perUnitLength at f
        Eigen::MatrixXd Rp, Lp, Gp, Cp;
        line->perUnitLength(Rp, Lp, Gp, Cp);
        const double w = 2.0 * kPi * f;
        const Eigen::MatrixXcd Z = Rp.cast<std::complex<double>>() + std::complex<double>(0.0, w) * Lp.cast<std::complex<double>>();
        const Eigen::MatrixXcd Yp = Gp.cast<std::complex<double>>() + std::complex<double>(0.0, w) * Cp.cast<std::complex<double>>();
        Eigen::ComplexEigenSolver<Eigen::MatrixXcd> es(Z * Yp);
        const Eigen::MatrixXcd T = es.eigenvectors();
        const Eigen::MatrixXcd Ti = T.inverse();
        Eigen::VectorXcd c11(3), c12(3);
        for (int k = 0; k < 3; ++k) {
            std::complex<double> g = std::sqrt(es.eigenvalues()(k));
            if (g.real() < 0.0) g = -g;
            const std::complex<double> e1 = std::exp(-g * len), e2 = e1 * e1;
            c11(k) = g * (1.0 + e2) / (1.0 - e2);
            c12(k) = g * 2.0 * e1 / (1.0 - e2);
        }
        const Eigen::MatrixXcd Zi = Z.inverse();
        const Eigen::MatrixXcd Y11 = Zi * T * c11.asDiagonal() * Ti;
        const Eigen::MatrixXcd Y12 = -Zi * T * c12.asDiagonal() * Ti;
        const auto Y = line->compute_y_parameters_abc(f);
        ASSERT_EQ(Y.size(), 6u);
        double err = 0.0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                err = std::max(err, std::abs(Y[i][j] - Y11(i, j)));
                err = std::max(err, std::abs(Y[i][j + 3] - Y12(i, j)));
                err = std::max(err, std::abs(Y[i + 3][j + 3] - Y11(i, j)));
            }
        EXPECT_LT(err / Y11.norm(), 1e-8) << "f = " << f;
    }
}

TEST(LineModels, OverheadArrangementsFollowTheDocumentedFigure) {
    const double a = 10.0, h = 30.0, v = 5.0, at = 2.0;
    auto same = [](Overhead_Line& x, Overhead_Line& y) {
        return maxRelDiff(x.compute_y_parameters_abc(50.0), y.compute_y_parameters_abc(50.0));
    };
    {   // delta: outer bundles at -a and +a, the middle one raised by v
        auto d = makeTestOhl("delta", { 3, 1 }, { a, h, v });
        auto r = makeTestOhl("absolute", { 3, 1 }, { a, h, v }, 50e3, { { -a, 0.0, a }, { h, h + v, h } });
        EXPECT_LT(same(*d, *r), 1e-12);
    }
    {   // vertical: lowest bundle at h
        auto d = makeTestOhl("vertical", { 3, 1 }, { a, h, v });
        auto r = makeTestOhl("absolute", { 3, 1 }, { a, h, v }, 50e3, { { a / 2, a / 2, a / 2 }, { h, h + v, h + 2 * v } });
        EXPECT_LT(same(*d, *r), 1e-12);
    }
    {   // offset: two side by side (at apart) at h, the third above the first
        auto d = makeTestOhl("offset", { 3, 1 }, { a, h, v, at });
        auto r = makeTestOhl("absolute", { 3, 1 }, { a, h, v, at }, 50e3, { { -at / 2, at / 2, -at / 2 }, { h, h, h + v } });
        EXPECT_LT(same(*d, *r), 1e-12);
    }
    // undefined arrangements and missing absolute positions are errors, not empty positions
    EXPECT_THROW(makeTestOhl("offset", { 6, 1 }, { a, h, v, at }), std::invalid_argument);
    EXPECT_THROW(makeTestOhl("delta", { 9, 1 }, { a, h, v, at }), std::invalid_argument);
    EXPECT_THROW(makeTestOhl("concentric", { 12, 1 }, { a, h, v, at }), std::invalid_argument);
    EXPECT_THROW(makeTestOhl("absolute", { 3, 1 }, { a, h }), std::invalid_argument);
}

TEST(LineModels, TransmissionLineAtZeroFrequencyAndDcLoopInOpf) {
    // G' = 0: finite Y at f = 0 (it was NaN), the series conductance 1/(R' l)
    const double R = 3e-5, len = 1e5;
    TransmissionLine dc2("TL2", "DC1", 2, { R, 1e-6, 0.0, 1.2e-11, len });
    const auto Y = dc2.compute_y_parameters_abc(0.0);
    ASSERT_EQ(Y.size(), 4u);
    for (const auto& row : Y)
        for (const auto& y : row) EXPECT_TRUE(std::isfinite(y.real()) && std::isfinite(y.imag()));
    EXPECT_NEAR(Y[0][0].real() * R * len, 1.0, 1e-6);
    EXPECT_NEAR(-Y[0][2].real() * R * len, 1.0, 1e-6);
    // OPF: a two-pin DC line is the bipolar loop (two conductors in series), as cables and OHLs
    std::map<std::string, double> branch, global = { { "DCZbase", 1.0 }, { "omega", 2.0 * kPi * 50.0 } };
    dc2.computePowerFlow(branch, global);
    EXPECT_NEAR(branch.at("r") / (2.0 * R * len), 1.0, 1e-3);
    TransmissionLine dc1("TL1", "DC1", 1, { R, 1e-6, 0.0, 1.2e-11, len });
    dc1.computePowerFlow(branch, global);
    EXPECT_NEAR(branch.at("r") / (R * len), 1.0, 1e-3);
}

TEST(PadeDelay, SecondAndThirdOrderApproximateTheDelay) {
	// e^{-sT}: gain +1 at s = 0 and close to e^{-jwT} while wT is small. (The second-order numerator had
	// the opposite sign: a converter with a control delay had its modulation inverted.)
	const double T = 150e-6;
	for (int order : { 2, 3 }) {
		Eigen::MatrixXd A = Eigen::MatrixXd::Zero(order, order), B = Eigen::MatrixXd::Zero(order, 1),
			C = Eigen::MatrixXd::Zero(1, order), D = Eigen::MatrixXd::Zero(1, 1);
		if (order == 2) padeDelaySystemMulti2(T, A, B, C, D, 1);
		else padeDelaySystemMulti3(T, A, B, C, D, 1);
		auto H = [&](double w) {
			Eigen::MatrixXcd M = -A.cast<std::complex<double>>();
			M.diagonal().array() += std::complex<double>(0.0, w);
			return (C.cast<std::complex<double>>() * M.partialPivLu().solve(B.cast<std::complex<double>>()))(0, 0) + D(0, 0);
		};
		EXPECT_NEAR(H(0.0).real(), 1.0, 1e-9) << "order " << order;
		EXPECT_NEAR(H(0.0).imag(), 0.0, 1e-9);
		for (double f : { 50.0, 500.0, 2000.0 }) {
			const double w = 2.0 * M_PI * f;
			const std::complex<double> exact = std::exp(std::complex<double>(0.0, -w * T));
			EXPECT_LT(std::abs(H(w) - exact), order == 2 ? 0.05 : 2e-3) << "order " << order << ", f = " << f;
		}
		const Eigen::VectorXcd ev = A.eigenvalues();
		for (int i = 0; i < ev.size(); ++i) EXPECT_LT(ev(i).real(), 0.0);
	}
}

TEST(BalancedEigenvalues, BadlyScaledDelayLoopIsNotCalledUnstable) {
	// First-order plant with a proportional loop through a 20 us Pade(2,2) delay, written with the
	// scaling of a converter model (plant gain 1e6, controller gain 1e-3). The loop is clearly stable
	// (crossover 1e3 rad/s, delay 20 us). Without balancing the QR iteration returned right-half-plane modes.
	const double T = 20e-6, g = 1.2e6, k = 1.3e-3;
	Eigen::MatrixXd Ad = Eigen::MatrixXd::Zero(2, 2), Bd = Eigen::MatrixXd::Zero(2, 1), Cd = Eigen::MatrixXd::Zero(1, 2), Dd = Eigen::MatrixXd::Zero(1, 1);
	padeDelaySystemMulti2(T, Ad, Bd, Cd, Dd, 1);
	// states: delay (2), plant i.  m = k i;  di/dt = -g (Cd xd + Dd m) - 5 i
	Eigen::MatrixXd A = Eigen::MatrixXd::Zero(3, 3);
	A.topLeftCorner(2, 2) = Ad;
	A.block(0, 2, 2, 1) = Bd * k;
	A.block(2, 0, 1, 2) = -g * Cd;
	A(2, 2) = -g * Dd(0, 0) * k - 5.0;
	Eigen::MatrixXcd V;
	bool ok = false;
	const Eigen::VectorXcd ev = balancedEigenvalues(A, &V, &ok);
	ASSERT_TRUE(ok);
	ASSERT_EQ(ev.size(), 3);
	for (int i = 0; i < 3; ++i) {
		EXPECT_LT(ev(i).real(), 0.0);
		// A v = lambda v in the original coordinates
		EXPECT_LT((A.cast<std::complex<double>>() * V.col(i) - ev(i) * V.col(i)).norm(), 1e-6 * std::abs(ev(i)));
	}
}
