/**
 * @file DQsym.cpp
 * @brief Implementation of Dynamic phasor (DQsym) time-domain solver with switch handling.
 */
#include "DQsym.h"
#include "core/Constants.h"

#include "network/network.h"      // For access to the Network class and its members
#include "Elements/Element.h"
#include "Elements/Impedance/Inductor.h"
#include "Elements/Source/AC_source.h"
#include "Elements/Machine/Generator.h"
#include "Elements/Converter/MMC.h"
#include "Elements/Converter/TwoLC.h"
#include "Solver/State_Space_Model/State_Space_Model.h"
#include "ui/Visualization.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"

#include <set>
#include <algorithm>
#include <limits>
#include <functional>
#include <map>
#include <unordered_set>
#include <sstream>
#include <fstream>
#include <iomanip>
#include <filesystem>
#include <chrono>
#include <memory>
#include <Eigen/SparseLU>
#include "core/Output_paths.h"

#include "DQsym_detail.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

using namespace dqsym_detail;

namespace dqsym_detail {


constexpr int kSparseMinRows = 36;
constexpr double kSparseMaxDensity = 0.25;
constexpr double kSparseDrop = 1e-13;

bool fillSparseIfWorthwhile(const MatrixXcd& dense,
    Eigen::SparseMatrix<std::complex<double>>& sparse, const Eigen::VectorXd* rowWeight)
{
    const int r = static_cast<int>(dense.rows());
    const int c = static_cast<int>(dense.cols());
    if (r < kSparseMinRows || c <= 0)
        return false;

    // Entries that cannot matter are left out: at most kSparseDrop / weight of their row (refreshSparse); exact zeros always.
    const bool weighted = rowWeight && rowWeight->size() == r;
    std::vector<Eigen::Triplet<std::complex<double>>> triplets;
    triplets.reserve(static_cast<size_t>(r) * static_cast<size_t>(c) / 8);
    for (int j = 0; j < c; ++j) {
        for (int i = 0; i < r; ++i) {
            const auto v = dense(i, j);
            const double tol = weighted ? kSparseDrop / std::max(1.0, (*rowWeight)(i)) : kSparseDrop;
            if (std::abs(v) > tol)
                triplets.emplace_back(i, j, v);
        }
    }
    const double dens = static_cast<double>(triplets.size())
        / (static_cast<double>(r) * static_cast<double>(c));
    if (dens >= kSparseMaxDensity)
        return false;

    sparse.resize(r, c);
    sparse.setFromTriplets(triplets.begin(), triplets.end());
    sparse.makeCompressed();
    return true;
}

void refreshSparse(DSSState& st)
{
    ++st.version;
    // An entry is left out of a sparse copy when it cannot matter in a node voltage. A node voltage can have very
    // large coefficients on a few states: at a node without capacitance at transformer windings 1e10 ... 1e11 V/A on
    // the winding currents, which cancel. With entries below 1e-13 left out of every row, 1 % of a source voltage
    // stayed in the measured bus voltage, differently in each phase (a negative-sequence voltage that is not in the
    // network). So the rows of Cd and Dd (the physical states) are weighted with the largest voltage coefficient of
    // their state (outputScale, per group of three), and the rows of Ad and Bd with the largest weighted entry of
    // their column in Cd. Rows with weight 1 keep the plain 1e-13, without which the matrices of a large network are
    // several times fuller (CIGRE DC grid, 2787 states: 954 000 instead of 162 000 entries in Ad).
    Eigen::VectorXd wy, wx;
    if (st.outputScale.size() > 0 && st.outputScale.size() <= st.Cds.rows()) {
        wy = Eigen::VectorXd::Ones(st.Cds.rows());
        const Eigen::Index n = st.outputScale.size();
        for (Eigen::Index g = 0; g < n; g += 3) {   // the phasor transformation mixes the three states of a group
            const Eigen::Index len = std::min<Eigen::Index>(3, n - g);
            wy.segment(g, len).setConstant(std::max(1.0, st.outputScale.segment(g, len).maxCoeff()));
        }
        if (st.Cds.cols() == st.Ads.rows())
            wx = (wy.asDiagonal() * st.Cds.cwiseAbs()).colwise().maxCoeff().transpose();
    }
    st.useSparseA = fillSparseIfWorthwhile(st.Ads, st.Ads_sp, wx.size() ? &wx : nullptr);
    st.useSparseB = fillSparseIfWorthwhile(st.Bds, st.Bds_sp, wx.size() ? &wx : nullptr);
    st.useSparseC = fillSparseIfWorthwhile(st.Cds, st.Cds_sp, wy.size() ? &wy : nullptr);
    st.useSparseD = fillSparseIfWorthwhile(st.Dds, st.Dds_sp, wy.size() ? &wy : nullptr);
}

} // namespace dqsym_detail

void DQsym::initialize(Network* net)
{
    net_ = net;
    ac_grid_names.clear();
    dc_grid_names.clear();
    ac_grids.clear();
    dc_grids.clear();
    converters.clear();

	net->is_area_empty() ? net->add_areas() : void();

	ac_grids = net->get_ac_grids();
	dc_grids = net->get_dc_grids();
	ac_grid_names = net->get_ac_grid_names();
	dc_grid_names = net->get_dc_grid_names();
	converters = net->get_converters();
}

/**
 * @brief Solves the discrete-time state-space system with switch-dependent matrices.
 *
 * This function computes the output of a discrete-time state-space system for a given
 * sequence of inputs. It supports dynamic changes in the system matrices based on the
 * state of switches (breakers). The state-space model is updated whenever the switch
 * configuration changes.
 *
 * The core calculation is performed in the phasor domain. The state vector is rotated
 * at each time step to account for the system's fundamental frequency, and the final
 * output is computed based on the updated state.
 *
 * @note This implementation does not include a half-step predictor/corrector.
 *
 * @param Ad The discrete-time state matrix.
 * @param Bd The discrete-time input matrix.
 * @param Cd The discrete-time output matrix.
 * @param Dd The discrete-time feed-through matrix.
 * @param swOnRes A vector of ON-resistances for the switches.
 * @param swOffRes A vector of OFF-resistances for the switches.
 * @param swType A vector indicating the type of each switch.
 * @param brkVec A vector representing the current state of the breakers (switches).
 * @param u The input matrix over the simulation time.
 * @param xo The initial state vector.
 * @param dt The time step for the simulation.
 * @param f0 The fundamental frequency of the system.
 * @return A matrix representing the system's output over the simulation time.
 */
 // ===================================================================
 //  DSSS — operates directly on the supplied DSSState
 // ===================================================================

namespace dqsym_detail {
/// Output of the network state with the input @p u, before the advance: y = Cd w + Dd u (the consistent
/// bilinear output at the time of the state). Empty when the state and the matrices do not fit.
void dsssOutputAt(const DSSState& st, const MatrixXcd& u, MatrixXcd& y)
{
    if (st.Cds.cols() != st.x_old.rows() || st.Dds.cols() != u.rows() || st.x_old.cols() != u.cols() || st.Cds.rows() != st.Dds.rows()) {
        y.resize(0, 0);
        return;
    }
    if (st.useSparseC) y = st.Cds_sp * st.x_old; else y.noalias() = st.Cds * st.x_old;
    if (st.useSparseD) y += st.Dds_sp * u; else y.noalias() += st.Dds * u;
}
} // namespace dqsym_detail

MatrixXcd DQsym::DSSS(
    DSSState& st,
    const MatrixXcd& Ad, const MatrixXcd& Bd,
    const MatrixXcd& Cd, const MatrixXcd& Dd,
    const VectorXd& swOnRes, const VectorXd& swOffRes,
    const VectorXi& swType, const VectorXi& brkVec,
    const MatrixXcd& u, const VectorXcd& xo,
    double dt, double f0)
{
    const int T = static_cast<int>(u.cols());
    const int nx = static_cast<int>(Ad.rows());
    const int ny = static_cast<int>(Cd.rows());

    if (!st.hasPhasorBase) {
        convertToPhasor(Ad, Bd, Cd, Dd, st.A0, st.B0, st.C0, st.D0);
        st.hasPhasorBase = true;
    }

    if (!st.initialized) {
        st.nStates = nx;
        st.nInputs = static_cast<int>(Bd.cols());
        st.nOutputs = ny;
        st.nSwitches = static_cast<int>((swType.array() == 1).count());

        if (st.x_old.rows() != nx || st.x_old.cols() != T) {
            st.x_old = MatrixXcd::Zero(nx, T);
            if (xo.size() == nx && T > 0)
                st.x_old.col(0) = xo;
        }

        st.swVec = brkVec;
        st.swVecOld = st.swVec;
        st.yswitch = VectorXcd::Zero(st.nSwitches);

        buildMatricesForState(st.A0, st.B0, st.C0, st.D0,
            st.swVec, swType, swOnRes, swOffRes,
            st.Ads, st.Bds, st.Cds, st.Dds);
        refreshSparse(st);
        st.initialized = true;
        if (st.useSparseA || st.useSparseB || st.useSparseC || st.useSparseD) {
            std::cout << "[DQsym] Sparse DSSS multiply enabled (A=" << st.useSparseA
                << " B=" << st.useSparseB << " C=" << st.useSparseC
                << " D=" << st.useSparseD << ", nx=" << nx << ")\n";
        }
    }

    if (st.matricesChanged) {
        // timed breaker: new network matrices, same physical states.
        // The discrete state is not the physical one (y = Cd x + Dd u, Cd not the identity), so the
        // state vector is mapped: the outputs (the physical states, C = I) are kept across the switching instant.
        // the first nx outputs are the states (C = [I; output-bus rows])
        const bool haveOld = st.x_old.rows() == st.Cds.cols() && st.x_old.cols() == u.cols() && st.Cds.rows() >= st.Cds.cols();
        MatrixXcd yKeep;
        if (haveOld) yKeep = st.Cds.topRows(nx) * st.x_old + st.Dds.topRows(nx) * u;
        // an opened breaker interrupts the current of its inductors (the open impedance is R-L with a large R:
        // a current kept across the instant would ring under the trapezoidal rule instead of being interrupted)
        if (haveOld)
            for (int r : st.zeroOnSwitch)
                if (r >= 0 && r < yKeep.rows()) yKeep.row(r).setZero();
        st.zeroOnSwitch.clear();
        convertToPhasor(Ad, Bd, Cd, Dd, st.A0, st.B0, st.C0, st.D0);
        buildMatricesForState(st.A0, st.B0, st.C0, st.D0,
            st.swVec, swType, swOnRes, swOffRes,
            st.Ads, st.Bds, st.Cds, st.Dds);
        refreshSparse(st);
        if (haveOld && st.Cds.rows() >= nx && st.Cds.cols() == nx)
            st.x_old = MatrixXcd(st.Cds.topRows(nx)).partialPivLu().solve(yKeep - st.Dds.topRows(nx) * u);
        st.matricesChanged = false;
    }

    if (st.resumePhysical) {
        // resumed run: x_old holds the physical states (the first nx outputs, y = Cd w + Dd u), not w
        if (st.Cds.rows() >= nx && st.Cds.cols() == nx && st.x_old.rows() == nx && st.x_old.cols() == u.cols())
            st.x_old = MatrixXcd(st.Cds.topRows(nx)).partialPivLu().solve(st.x_old - st.Dds.topRows(nx) * u);
        else
            std::cerr << "[WARN] DQsym: the resumed state does not fit the network model; it is used as it is.\n";
        st.resumePhysical = false;
    }

    if ((swType.array() != 0).any())
        st.swVec = brkVec;

    if ((swType.array() != 0).any() &&
        (st.swVecOld.array() != st.swVec.array()).any())
    {
        buildMatricesForState(st.A0, st.B0, st.C0, st.D0,
            st.swVec, swType, swOnRes, swOffRes,
            st.Ads, st.Bds, st.Cds, st.Dds);
        refreshSparse(st);
        st.swVecOld = st.swVec;
    }

    if (st.expT != T || st.expDt != dt || st.expF0 != f0) {
        st.expVec.resize(T);
        for (int k = 0; k < T; ++k)
            st.expVec(k) = std::exp(std::complex<double>(0.0, -2.0 * M_PI * f0 * dt * k));
        st.expT = T;
        st.expDt = dt;
        st.expF0 = f0;
    }

    if (st.initSteadyPending || !st.presetDc.empty()) {
        // Fixed point of x = e_k (Ad x + Bd u) for every harmonic column k (steady-state start).
        // Rows in presetDc are held at their given value in the DC column (k = 0): the MMC
        // capacitor states are pure integrators there, so the DC fixed point is solved for the other
        // states only (DC lines charged, arm currents consistent). With a zero start and presets,
        // only the DC column is solved (pre-charged DC side, AC side from zero).
        const MatrixXcd Bu = st.Bds * u;
        // held rows: the dynamic equation of state row r is replaced by the output equation
        // y_r = C_r x + D_r u = value (the outputs are the physical quantities)
        const MatrixXcd Du = st.Dds * u;
        for (int k = 0; k < T; ++k) {
            if (k > 0 && !st.initSteadyPending) break;
            MatrixXcd M = -st.expVec(k) * st.Ads;
            M.diagonal().array() += 1.0;
            VectorXcd rhs = st.expVec(k) * Bu.col(k);
            if (k > 0 || st.presetDc.empty()) {
                st.x_old.col(k) = M.partialPivLu().solve(rhs);
                continue;
            }
            if (st.presetOnly) {
                // cold start: only the preset states (the charged submodule capacitors); the DC network stays at zero.
                // The outputs are y = Cd x + Dd u, and the discretised Cd is not diagonal: setting the
                // capacitor states alone (x_r = v / Cd_rr) would put currents on the other outputs. Solve for the
                // state that gives exactly the preset outputs and zero elsewhere.
                if (st.Cds.rows() >= nx && st.Cds.cols() == nx) {   // first nx outputs: the states
                    VectorXcd yt = -Du.col(0).head(nx);
                    for (const auto& [row, val] : st.presetDc)
                        if (row >= 0 && row < nx) yt(row) = val - Du(row, 0);
                    st.x_old.col(0) = MatrixXcd(st.Cds.topRows(nx)).partialPivLu().solve(yt);
                }
                else
                    for (const auto& [row, val] : st.presetDc) {
                        if (row < 0 || row >= nx || row >= st.Cds.rows()) continue;
                        const std::complex<double> c = st.Cds(row, row);
                        if (std::abs(c) > 1e-12) st.x_old(row, 0) = (val - Du(row, 0)) / c;
                    }
                break;
            }
            for (const auto& [row, val] : st.presetDc) {
                if (row < 0 || row >= nx || row >= st.Cds.rows()) continue;
                M.row(row) = st.Cds.row(row);
                rhs(row) = val - Du(row, 0);
            }
            st.x_old.col(0) = M.colPivHouseholderQr().solve(rhs);
        }
        st.initSteadyPending = false;
        st.presetDc.clear();
        st.presetOnly = false;
        if (st.postInit) {
            MatrixXcd y0 = st.Cds * st.x_old + st.Dds * u;
            st.postInit([&](int row, double val) {
                if (row < 0 || row >= nx || row >= st.Cds.rows()) return;
                const std::complex<double> c = st.Cds(row, row);
                if (std::abs(c) > 1e-12) st.x_old(row, 0) += (val - y0(row, 0)) / c;   // output row -> its own state
            }, y0, u);
            st.postInit = nullptr;
        }
    }

    // Consistent bilinear output at t_k, before the advance: y_pre = Cd w(k) + Dd u(k). The returned y is
    // Cd w(k+1) + Dd u(k), the state of t_k+1 with the input of t_k in the feed-through, so values taken at
    // t_k together with u(k) (exports, bus-voltage probes) use y_pre.
    if (st.want_pre) dsssOutputAt(st, u, st.y_pre);
    else st.y_pre.resize(0, 0);

    st.x_buf.resize(nx, T);
    // Harmonic columns whose state and input are both zero stay zero (x' = e (Ad x + Bd u)),
    // so only the others are multiplied. A balanced network without harmonic sources has one active
    // column of the default five.
    {
        std::vector<int> act;
        act.reserve(static_cast<size_t>(T));
        for (int k = 0; k < T; ++k)
            if (st.x_old.col(k).squaredNorm() != 0.0 || (k < u.cols() && u.col(k).squaredNorm() != 0.0))
                act.push_back(k);
        const int na = static_cast<int>(act.size());
        if (na < T) {
            MatrixXcd xa(nx, na), ua(u.rows(), na);
            for (int a = 0; a < na; ++a) { xa.col(a) = st.x_old.col(act[a]); ua.col(a) = u.col(act[a]); }
            MatrixXcd xn = st.useSparseA ? MatrixXcd(st.Ads_sp * xa) : MatrixXcd(st.Ads * xa);
            if (st.useSparseB) xn += st.Bds_sp * ua; else xn.noalias() += st.Bds * ua;
            st.x_buf.setZero();
            for (int a = 0; a < na; ++a) st.x_buf.col(act[a]) = xn.col(a) * st.expVec(act[a]);
            st.x_old.swap(st.x_buf);
            MatrixXcd yn = st.useSparseC ? MatrixXcd(st.Cds_sp * xn) : MatrixXcd(st.Cds * xn);
            st.y_buf.setZero(ny, T);
            for (int a = 0; a < na; ++a) yn.col(a) *= st.expVec(act[a]);
            if (st.useSparseD) yn += st.Dds_sp * ua; else yn.noalias() += st.Dds * ua;
            for (int a = 0; a < na; ++a) st.y_buf.col(act[a]) = yn.col(a);
            return st.y_buf;
        }
    }
    if (st.useSparseA)
        st.x_buf = st.Ads_sp * st.x_old;
    else
        st.x_buf.noalias() = st.Ads * st.x_old;

    if (st.useSparseB)
        st.x_buf += st.Bds_sp * u;
    else
        st.x_buf.noalias() += st.Bds * u;

    for (int k = 0; k < T; ++k)
        st.x_buf.col(k) *= st.expVec(k);
    st.x_old.swap(st.x_buf);

    st.y_buf.resize(ny, T);
    if (st.useSparseC)
        st.y_buf = st.Cds_sp * st.x_old;
    else
        st.y_buf.noalias() = st.Cds * st.x_old;

    if (st.useSparseD)
        st.y_buf += st.Dds_sp * u;
    else
        st.y_buf.noalias() += st.Dds * u;

    return st.y_buf;
}


// ===================================================================
//  buildMatricesForState
// ===================================================================

void DQsym::buildMatricesForState(
    const MatrixXcd& A0, const MatrixXcd& B0,
    const MatrixXcd& C0, const MatrixXcd& D0,
    const VectorXi& swVec_in, const VectorXi& swType,
    const VectorXd& swOnRes, const VectorXd& swOffRes,
    MatrixXcd& Ao, MatrixXcd& Bo, MatrixXcd& Co, MatrixXcd& Do)
{
    Ao = A0;  Bo = B0;  Co = C0;  Do = D0;

    if (!(swType.array() != 0).any() || (swVec_in.array() == 0).all())
        return;

    int ns = A0.rows();
    int no = C0.rows();
    int nsw = (swType.array() == 1).count();

    VectorXcd ysw(nsw);
    for (int s = 0; s < nsw; ++s)
        ysw(s) = (swVec_in(s) == 1)
        ? std::complex<double>(1.0 / swOnRes(s), 0.0)
        : std::complex<double>(1.0 / swOffRes(s), 0.0);

    VectorXcd DxCol(no);
    VectorXcd BDcol(ns);

    for (int s = 0; s < nsw; ++s)
    {
        int kSw = swVec_in(s);
        if (kSw == 0) continue;

        std::complex<double> tmp = Do(s, s) * ysw(s);
        std::complex<double> temp = 1.0 / (1.0 - tmp * static_cast<double>(kSw));
        std::complex<double> t2 = ysw(s) * temp * static_cast<double>(kSw);

        for (int i = 0; i < no; ++i) DxCol(i) = Do(i, s) * t2;
        DxCol(s) = temp;

        for (int i = 0; i < ns; ++i)
            BDcol(i) = Bo(i, s) * ysw(s) * static_cast<double>(kSw);

        RowVectorXcd rowC = Co.row(s);
        RowVectorXcd rowD = Do.row(s);
        Co.row(s).setZero();
        Do.row(s).setZero();

        for (int i = 0; i < no; ++i) {
            Co.row(i) += DxCol(i) * rowC;
            Do.row(i) += DxCol(i) * rowD;
        }
        for (int i = 0; i < ns; ++i) {
            Ao.row(i) += BDcol(i) * Co.row(s);
            Bo.row(i) += BDcol(i) * Do.row(s);
        }
    }
}


// ===================================================================
//  run — assembles global state-space, discretizes, DSSS loop
// ===================================================================

namespace dqsym_detail {
/**
 * Every AC area that holds a grid-following device (PLL-synchronised converter,
 * PV / wind plant) needs an element that forms the AC voltage: an AC source, a synchronous
 * generator or a grid-forming MMC. Without one the time-domain problem has no voltage or
 * frequency reference (the PLL locks onto the converter's own voltage) and the run diverges.
 * Returns a readable description of every such area; empty when all areas are well posed.
 */
std::string missingVoltageFormingAreas(Network* net,
    const std::unordered_map<std::string, Element*>& converters)
{
    if (!net) return {};
    const auto& busElems = net->getConnections();
    auto isAcBus = [](Bus* b) { return b && b->getPinNumber() == 3; };
    auto isConverterLike = [&](Element* e) {
        for (const auto& [n, c] : converters) if (c == e) return true;
        return false;
    };
    auto forms = [&](Element* e) -> bool {
        if (dynamic_cast<AC_source*>(e) || dynamic_cast<Generator*>(e)) return true;
        if (auto* m = dynamic_cast<MMC*>(e)) return m->hasGfm();
        return false;
    };
    // AC area = buses joined by passive (non-converter) elements
    std::unordered_map<Bus*, Bus*> parent;
    std::function<Bus*(Bus*)> find = [&](Bus* x) -> Bus* {
        auto it = parent.find(x);
        if (it == parent.end()) { parent[x] = x; return x; }
        if (it->second == x) return x;
        return it->second = find(it->second);
    };
    for (const auto& [bus, elems] : busElems) {
        if (!isAcBus(bus)) continue;
        find(bus);
        for (Element* e : elems) {
            if (!e || isConverterLike(e)) continue;
            for (const auto& [b2, t] : static_cast<const Element*>(e)->getConnections()) {
                (void)t;
                if (isAcBus(b2)) parent[find(b2)] = find(bus);
            }
        }
    }
    std::map<Bus*, std::vector<std::string>> following;  // area root -> grid-following devices
    std::unordered_set<Bus*> formed, passive;
    for (const auto& [bus, elems] : busElems) {
        if (!isAcBus(bus)) continue;
        for (Element* e : elems) {
            if (e && forms(e)) formed.insert(find(bus));
            else if (e && !isConverterLike(e)) passive.insert(find(bus));
        }
    }
    for (const auto& [name, e] : converters) {
        if (!e || forms(e)) continue;
        for (const auto& [b, t] : static_cast<const Element*>(e)->getConnections()) {
            (void)t;
            if (isAcBus(b)) { following[find(b)].push_back(name); break; }
        }
    }
    std::ostringstream os;
    for (auto& [root, devs] : following) {
        // one plant alone at its bus (single-device test bench) runs against its operating-point voltage;
        // an MMC needs a network on its AC side
        bool loneMmc = false;
        if (devs.size() == 1) {
            const auto it = converters.find(devs.front());
            loneMmc = it != converters.end() && dynamic_cast<MMC*>(it->second) != nullptr;
        }
        if (formed.count(root) || (!passive.count(root) && devs.size() == 1 && !loneMmc)) continue;
        std::vector<std::string> buses;
        for (const auto& [bus, elems] : busElems)
            if (isAcBus(bus) && find(bus) == root) buses.push_back(bus->getBusName());
        std::sort(buses.begin(), buses.end());
        std::sort(devs.begin(), devs.end());
        if (os.tellp() > 0) os << "; ";
        os << "AC area {";
        for (size_t i = 0; i < buses.size(); ++i) os << (i ? ", " : "") << buses[i];
        os << "} has grid-following ";
        for (size_t i = 0; i < devs.size(); ++i) os << (i ? ", " : "") << devs[i];
        os << " but no AC source, generator or grid-forming converter";
    }
    return os.str();
}
} // namespace dqsym_detail

// A run that loses its MMC states within the first cycle (controller loops stepped explicitly:
// a DC-voltage loop faster than about 1 / step diverges at once) is repeated with half the step, up to
// three times; the results keep the requested step. Later failures are reported as they are.
namespace {
// Single-device bench: a plant or machine alone at its bus (nothing else connected) runs
// against its operating-point voltage, as the frequency-domain device studies do. With only the
// plant's own Norton conductance at the bus the voltage collapses, and a PV plant or a generator
// alone leaves a network without states. The bench is an ideal source behind 1 uH on its own bus,
// added for the run and removed afterwards.
struct BenchSources {
    Network* net = nullptr;
    std::vector<std::pair<std::string, std::string>> added;   // element ids, bus names
    ~BenchSources() {
        if (!net) return;
        for (const auto& [src, bus] : added) {
            try { net->deleteElement(src); } catch (...) {}
            try { net->deleteElement(src + "_L"); } catch (...) {}
            try { net->deleteBus(bus); } catch (...) {}
        }
    }
};
void addBenchSources(Network* net, BenchSources& bench)
{
    bench.net = net;
    std::vector<std::pair<std::string, Element*>> lone;
    for (const auto& [name, e] : net->getElements()) {
        if (!e || !e->hasDqInjection()) continue;
        Bus* bus = nullptr;
        for (const auto& [b, terminal] : static_cast<const Element*>(e)->getConnections())
            if (terminal == 1) bus = b;
        if (!bus || bus->isGround() || bus->getPinNumber() != 3) continue;
        const auto it = net->getConnections().find(bus);
        if (it == net->getConnections().end()) continue;
        bool alone = true;
        for (Element* other : it->second) alone = alone && (other == e);
        if (alone) lone.emplace_back(name, e);
    }
    std::sort(lone.begin(), lone.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [name, e] : lone) {
        Bus* bus = nullptr;
        for (const auto& [b, terminal] : static_cast<const Element*>(e)->getConnections())
            if (terminal == 1) bus = b;
        double V = std::abs(e->dqInjectionVoltage());
        if (!(V > 0.0)) {   // operating point not solved yet
            try { e->dqInjectionStart(1e-5); } catch (...) {}
            V = std::abs(e->dqInjectionVoltage());
        }
        if (!(V > 0.0)) continue;
        const std::string srcId = name + "__bench", busId = name + "__bench_bus";
        auto* b = new Bus(busId, bus->getBusLocation(), 3);
        net->addBus(busId, std::unique_ptr<Bus>(b));
        auto* src = new AC_source(srcId, e->getElementLocation(), 3, V, 0.0);
        net->addElement(srcId, std::unique_ptr<Element>(src));
        net->connectElementToBus(src, 1, b);
        auto* L = new Inductor(srcId + "_L", e->getElementLocation(), 3, { 1e-6 });
        net->addElement(srcId + "_L", std::unique_ptr<Element>(L));
        net->connectElementToBus(L, 1, b);
        net->connectElementToBus(L, 2, bus);
        bench.added.emplace_back(srcId, busId);
        cout << "[DQsym] " << name << " is alone at its bus: single-device bench, an ideal source at the operating-point voltage ("
             << V << " V peak, phase) behind 1 uH\n";
    }
}
} // namespace

const DQsymResult& DQsym::run(Config& cfg)
{
    BenchSources bench;
    if (net_) addBenchSources(net_, bench);
    struct InjectorReset {   // the DC coupling and the step-dependent G_N belong to this run only
        Network* net;
        ~InjectorReset() {
            if (!net) return;
            for (const auto& [name, e] : net->getElements())
                if (e && e->hasDqInjection()) { e->dqInjectionCoupleDc(false); e->dqInjectionTimeStep(0.0); }
        }
    } injectorReset{ net_ };
    const double dtAsked = cfg.dt, t0 = cfg.t_start;
    std::string first;
    for (int attempt = 0;; ++attempt) {
        try {
            return runImpl(cfg);
        }
        catch (const std::runtime_error& e) {
            const std::string what = e.what();
            if (first.empty()) first = what;
            const bool early = lastStepTime_ - t0 < 0.02;
            if (what.find("state derivative contains NaN or Inf") == std::string::npos || !early || attempt >= 3 || cfg.operatingPointOnly)
                throw std::runtime_error(attempt == 0 ? what
                    : first + " The run was repeated with steps down to " + std::to_string(cfg.dt * 1e6) + " us without success.");
            if (cfg.outputStep <= 0.0) cfg.outputStep = dtAsked;
            if (cfg.breakerFunction) {
                const auto bf = cfg.breakerFunction;
                cfg.breakerFunction = [bf](int k, double t) { return bf(k / 2, t); };
            }
            cfg.dt /= 2.0;
            cfg.dcHolderPower.clear();
            cfg.dcTerminalVoltage.clear();
            cfg.dcBalancePass = 0;
            { const Eigen::VectorXd keepScale = dssState_.outputScale; dssState_ = DSSState{}; dssState_.outputScale = keepScale; }
            cout << "[DQsym] the converter states diverged in the first cycle (" << what
                << " at t = " << lastStepTime_ << " s); repeating with a step of " << cfg.dt << " s, results stored every " << cfg.outputStep << " s\n";
        }
    }
}

namespace {
/// Wall-clock time of the phases of a DQsym run (off: no clock reads). lap(p) adds the time since the last lap to p.
class StepTimer {
public:
    enum Phase { SetupModel, SetupResonance, SetupDiscretise, Setup, Events, Inputs, MmcControllers, Network, Coupling,
        Devices, States, Output, Finish, Count };
    explicit StepTimer(bool on) : on_(on), last_(std::chrono::steady_clock::now()) {}
    void lap(Phase p) {
        if (!on_) return;
        const auto now = std::chrono::steady_clock::now();
        t_[p] += std::chrono::duration<double>(now - last_).count();
        last_ = now;
    }
    void report(int steps) const {
        if (!on_) return;
        static const char* names[Count] = { "setup: state-space model", "setup: resonance check", "setup: discretisation",
            "setup: start (power flow, equilibria, steady state)", "breakers and set-point events",
            "input vector", "MMC controllers and measurements", "network step (DSSS)", "plant-network coupling",
            "plants, machines, 2LC (injectors)", "state extraction (MMC, plants)", "output (abc, signals file)",
            "results (copies, after the loop)" };
        double total = 0.0;
        for (double v : t_) total += v;
        std::cout << "[DQsym timing] " << steps << " steps, " << total << " s";
        const double setup = t_[SetupModel] + t_[SetupResonance] + t_[SetupDiscretise] + t_[Setup];
        if (steps > 0) std::cout << " (" << 1e3 * (total - setup - t_[Finish]) / steps << " ms per step)";
        std::cout << "\n";
        for (int i = 0; i < Count; ++i)
            std::cout << "  " << std::left << std::setw(40) << names[i] << std::right << std::setw(10) << std::fixed
                      << std::setprecision(3) << t_[i] << " s " << std::setw(6) << std::setprecision(1)
                      << (total > 0.0 ? 100.0 * t_[i] / total : 0.0) << " %\n" << std::defaultfloat;
    }
private:
    bool on_;
    std::chrono::steady_clock::time_point last_;
    double t_[Count] = {};
};
} // namespace

const DQsymResult& DQsym::runImpl(Config& cfg)
{
    // Wall-clock time per phase of the run (HARMONY_DQSYM_TIMING set: printed at the end of the run).
    StepTimer timer(std::getenv("HARMONY_DQSYM_TIMING") != nullptr);
    if (!net_)
        throw std::runtime_error("DQsym::run(): call initialize(Network*) first.");

    // MMCs are coupled explicitly to the network and their controls need a step of 50 us or
    // less (at 100 us they diverge in the first cycles). A larger step is divided for the integration; the
    // results keep the requested step.
    if (!cfg.operatingPointOnly && cfg.dt > 5.0001e-5) {
        bool hasMmc = false;
        for (const auto& [name, e] : net_->getElements()) hasMmc = hasMmc || dynamic_cast<MMC*>(e) != nullptr;
        if (hasMmc) {
            const int n = static_cast<int>(std::ceil(cfg.dt / 5e-5 - 1e-9));
            cout << "[DQsym] step " << cfg.dt << " s is too large for the MMC models: integrating with "
                << cfg.dt / n << " s (" << n << " sub-steps), results stored every " << (cfg.outputStep > 0.0 ? cfg.outputStep : cfg.dt) << " s\n";
            if (cfg.outputStep <= 0.0) cfg.outputStep = cfg.dt;
            if (cfg.breakerFunction) {
                const auto f = cfg.breakerFunction;
                cfg.breakerFunction = [f, n](int k, double t) { return f(k / n, t); };
            }
            cfg.dt /= n;
        }
    }

    // the Norton conductance of a converter injector depends on the step (stamped below); a 2LC
    // draws its DC current from the DC network when its DC bus has other elements
    for (const auto& [name, e] : net_->getElements()) {
        if (!e->hasDqInjection()) continue;
        e->dqInjectionTimeStep(cfg.dt);
        bool other = false;
        if (Bus* b = dcTerminalBus(e)) {
            const auto it = net_->getConnections().find(b);
            if (it != net_->getConnections().end())
                for (Element* o : it->second) other = other || (o && o != e);
        }
        e->dqInjectionCoupleDc(other);
    }

    // ---- Timed breakers: state before the first event of each element ----
    std::vector<char> switchDone(cfg.switchEvents.size(), 0);
    {
        std::map<std::string, const Config::SwitchEvent*> first;
        for (const auto& ev : cfg.switchEvents)
            if (!first.count(ev.component) || ev.time < first[ev.component]->time) first[ev.component] = &ev;
        for (const auto& [id, ev] : first) {
            const auto it = net_->getElements().find(id);
            if (it == net_->getElements().end() || !it->second)
                throw std::runtime_error("switch_events: no component '" + id + "' in the network.");
            if (!it->second->setSwitchedOpen(ev->closed))
                throw std::runtime_error("switch_events: '" + id + "' cannot be switched (only impedances given by a numeric value).");
        }
    }

    // ---- Step 0: state-space with DQsym mode (B columns in groups of 3) ----
    StateSpaceModel::requireTimeDomainModels(net_, "DQsym");
    StateSpaceModel ssm;
    // Decay rate of a violated current constraint at nodes with only inductive branches (K dx/dt = -alpha K x).
    // The start (fixed point of the step with the preset DC currents of the power-controlled stations) leaves
    // K x = lambda / alpha at such a node, lambda being the di/dt that the missing node voltage would cause: with
    // alpha = 2 / dt this is the current change of half a step, so the start is the DC solution of the network (the
    // DC-voltage station carries the balance, the lines their steady currents). 2 / dt is also the rate at which the
    // trapezoidal rule removes a violation in exactly one step ((1 - alpha dt / 2) / (1 + alpha dt / 2) = 0).
    if (cfg.dt > 0.0) ssm.setConstraintDecay(2.0 / cfg.dt);
    ssm.formState(net_, cfg.outputBuses, SSMMode::DQsym);

	cout << "[DQsym] State-space model formed with DQsym mode.\n";
    timer.lap(StepTimer::SetupModel);
    // The states of DC and single-phase elements are three equal copies in the DQsym model (zero sequence);
    // their other combinations are decoupled (zero rows and columns of A). The resonance check and the
    // discretisation (dense, n^3) work on the raw states and the result is expanded exactly.
    const std::vector<int>& rawRow = ssm.expandedRowOfRawState();
    const int nxExp = static_cast<int>(ssm.getA().rows());
    const bool reduced = ssm.numberOfScalarStates() > 0 && !rawRow.empty();
    std::vector<int> rawOf;          // raw state of each expanded row
    std::vector<double> copyWeight;  // 1 / number of copies of that raw state
    Eigen::MatrixXd Araw, Braw;
    if (reduced) {
        const int nr = static_cast<int>(rawRow.size());
        rawOf.assign(static_cast<size_t>(nxExp), -1);
        copyWeight.assign(static_cast<size_t>(nxExp), 1.0);
        for (int k = 0; k < nr; ++k) {
            const int r0 = rawRow[static_cast<size_t>(k)], r1 = (k + 1 < nr) ? rawRow[static_cast<size_t>(k + 1)] : nxExp;
            for (int i = r0; i < r1; ++i) { rawOf[static_cast<size_t>(i)] = k; copyWeight[static_cast<size_t>(i)] = 1.0 / (r1 - r0); }
        }
        // raw A(k, l) = sum over the copies of l in the first row of k; raw B = the first row of k
        const Eigen::MatrixXd& Ae = ssm.getA();
        const Eigen::MatrixXd& Be = ssm.getB();
        Araw = Eigen::MatrixXd::Zero(nr, nr);
        Braw.resize(nr, Be.cols());
        for (int k = 0; k < nr; ++k) {
            const int rk = rawRow[static_cast<size_t>(k)];
            for (int j = 0; j < nxExp; ++j) Araw(k, rawOf[static_cast<size_t>(j)]) += Ae(rk, j);
            Braw.row(k) = Be.row(rk);
        }
    }

    // Note on a lightly damped network resonance that the step does not resolve. The converters are
    // coupled explicitly (one step of delay), which adds damping of the order of omega dt at such a
    // resonance: in opf_all_components with a 10 nF shunt capacitor the 4.5 kHz mode decays at 5 us and
    // grows at 1 us and below (closed-loop eigenvalue of the dq models +368 1/s, Nyquist count Z = 2).
    const Eigen::MatrixXd& Acheck = reduced ? Araw : ssm.getA();
    if (!cfg.operatingPointOnly && cfg.dcBalancePass == 0 && Acheck.rows() > 0 && Acheck.rows() <= 3000) {
        bool ok = true;
        const Eigen::VectorXcd ev = balancedEigenvalues(Acheck, nullptr, &ok);
        double worstF = 0.0, worstZeta = 1.0;
        for (int i = 0; ok && i < ev.size(); ++i) {
            const double w = std::abs(ev(i).imag()), mag = std::abs(ev(i));
            if (w * cfg.dt <= 0.1 || mag <= 0.0) continue;
            const double zeta = -ev(i).real() / mag;
            if (zeta < 0.05 && (worstF == 0.0 || zeta < worstZeta)) { worstF = w / (2.0 * M_PI); worstZeta = zeta; }
        }
        if (worstF > 0.0) {
            const double dtOk = 0.03 / (2.0 * M_PI * worstF);
            cout << "[DQsym] note: the network has a lightly damped resonance at " << worstF / 1e3 << " kHz (damping ratio "
                 << worstZeta << ") that the step of " << cfg.dt * 1e6 << " us does not resolve (omega dt > 0.1). The explicit "
                 << "converter coupling damps it numerically; whether it is stable needs a step of about " << dtOk * 1e6
                 << " us or less (or the frequency-domain count).\n";
        }
    }

    timer.lap(StepTimer::SetupResonance);
    int nx = ssm.getA().rows();
    int nu = ssm.getB().cols();   // B_dqsym columns (all groups of 3)

    // ---- Step 1: discretize ----
    MatrixXd Cd_id = Eigen::MatrixXd::Identity(nx, nx);
    MatrixXd Dd_z = Eigen::MatrixXd::Zero(nx, nu);
    MatrixXd Ad_r, Bd_r;

    if (reduced) {
        // bilinear form of the raw model, expanded: Ad = E Ad_r P + Q, Cd = E Cd_r P + sqrt(dt) Q, Bd = E Bd_r,
        // Dd = E Dd_r, with E the copy and P the average of the copies, Q = I - E P (the decoupled combinations,
        // A = 0 there)
        const int nr = static_cast<int>(Araw.rows());
        Eigen::MatrixXd Adr, Bdr, Cdr = Eigen::MatrixXd::Identity(nr, nr), Ddr = Eigen::MatrixXd::Zero(nr, nu);
        discretizeABCD(Araw, Braw, Cdr, Ddr, cfg.dt, Adr, Bdr, Cdr, Ddr);
        const double sq = std::sqrt(cfg.dt);
        Ad_r.resize(nx, nx); Cd_id.resize(nx, nx); Bd_r.resize(nx, nu); Dd_z.resize(nx, nu);
        for (int j = 0; j < nx; ++j) {
            const int rj = rawOf[static_cast<size_t>(j)];
            const double wj = copyWeight[static_cast<size_t>(j)];
            for (int i = 0; i < nx; ++i) {
                const int ri = rawOf[static_cast<size_t>(i)];
                const double q = (i == j ? 1.0 : 0.0) - (ri == rj ? wj : 0.0);
                Ad_r(i, j) = Adr(ri, rj) * wj + q;
                Cd_id(i, j) = Cdr(ri, rj) * wj + sq * q;
            }
        }
        for (int i = 0; i < nx; ++i) {
            Bd_r.row(i) = Bdr.row(rawOf[static_cast<size_t>(i)]);
            Dd_z.row(i) = Ddr.row(rawOf[static_cast<size_t>(i)]);
        }
    }
    else
        discretizeABCD(ssm.getA(), ssm.getB(), Cd_id, Dd_z,
            cfg.dt, Ad_r, Bd_r, Cd_id, Dd_z);
    timer.lap(StepTimer::SetupDiscretise);

    MatrixXcd AdC = Ad_r.cast<std::complex<double>>();
    MatrixXcd BdC = Bd_r.cast<std::complex<double>>();
    MatrixXcd CdC = Cd_id.cast<std::complex<double>>();
    MatrixXcd DdC = Dd_z.cast<std::complex<double>>();

    int ny = CdC.rows();
    const int nGroupsAll = (ny + 2) / 3;
    VectorXcd xo = VectorXcd::Zero(nx);

    const std::vector<int> abcGroupIdx = abcGroupsForOutputs(ssm, net_, cfg.outputBuses, ny, nGroupsAll);
    const int nAbc = static_cast<int>(abcGroupIdx.size());

    // ---- Step 2: allocate ----
    const int N = static_cast<int>((cfg.t_end - cfg.t_start) / cfg.dt) + 1;
    // Long runs store every M-th step only ("output_step"); the integration itself keeps dt.
    // Without a value the stored points are limited to 200000 (memory).
    int M = cfg.outputStep > 0.0 ? std::max(1, static_cast<int>(std::lround(cfg.outputStep / cfg.dt))) : 1;
    if (cfg.outputStep <= 0.0 && N > 200000) {
        M = (N + 199999) / 200000;
        cout << "[DQsym] " << N << " steps: results stored every " << M << " steps (" << M * cfg.dt
            << " s); set \"output_step\" to choose the stored step\n";
    }
    const int Ns = (N - 1) / M + 1;

    DQsymResult result;
    result.time.resize(Ns);
    if (cfg.storeHistory) {
        result.DSSabcHist.assign(nAbc, Eigen::MatrixXd::Zero(Ns, 3));
        result.xHist.assign(Ns, MatrixXcd());
    }
    result.brkHistory = Eigen::MatrixXi::Zero(Ns, cfg.swType.size());

    // Named signals ("signals_file"), written row by row during the run
    struct SignalProbe { std::vector<std::string> names; MatrixXcd Cs, Ds; int group = -1; bool dc = false; Bus* bus = nullptr; int pin = -1; };
    std::vector<SignalProbe> signalProbes;
    if (!cfg.signalsFile.empty() && !cfg.operatingPointOnly) {
        for (const auto& [id, bus] : cfg.signalBuses) {
            Eigen::MatrixXd Cb, Db;
            if (!bus || !ssm.busVoltageRows(bus, Cb, Db) || Cb.rows() < 1)
                throw std::runtime_error("[DQsym] signals_file: bus '" + id + "' has no voltage in the network model (ground or unknown).");
            auto phasor = [](const Eigen::MatrixXd& C3, const Eigen::MatrixXd& D3, SignalProbe& p) {
                MatrixXcd t1, t2;
                convertToPhasor(C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(),
                    C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(), p.Cs, p.Ds, t1, t2);
            };
            if (Cb.rows() == 3) {
                SignalProbe p;
                p.bus = bus;
                p.names = { id + "_a", id + "_b", id + "_c" };
                phasor(Cb, Db, p);
                signalProbes.push_back(std::move(p));
                continue;
            }
            for (int r = 0; r < Cb.rows(); ++r) {   // DC bus: each pin as a zero-sequence quantity
                SignalProbe p;
                p.dc = true;
                p.bus = bus;
                p.pin = r;
                p.names = { Cb.rows() == 1 ? id : id + (r == 0 ? "_p" : r == 1 ? "_n" : "_" + std::to_string(r + 1)) };
                Eigen::MatrixXd C3(3, Cb.cols()), D3(3, Db.cols());
                for (int q = 0; q < 3; ++q) { C3.row(q) = Cb.row(r); D3.row(q) = Db.row(r); }
                phasor(C3, D3, p);
                signalProbes.push_back(std::move(p));
            }
        }
        for (const std::string& id : cfg.signalElements) {
            std::vector<int> gs;
            for (const auto& m : ssm.getStateMap())
                if (m.elementName == id && m.aRowIndex % 3 == 0 && m.aRowIndex + 2 < ny) gs.push_back(m.aRowIndex / 3);
            if (gs.empty())
                throw std::runtime_error("[DQsym] signals_file: element '" + id + "' has no state in the network model (an inductor, capacitor, line, cable or transformer has).");
            // a DC or single-phase element is held as three equal copies: one column per state.
            // The ground bus (one pin, also for a three-phase element) does not decide it.
            bool scalar = false;
            if (const auto it = net_->getElements().find(id); it != net_->getElements().end() && it->second)
                for (const auto& [bus, terminal] : static_cast<const Element*>(it->second)->getConnections()) {
                    (void)terminal;
                    if (bus && !bus->isGround() && bus->getPinNumber() != 3) scalar = true;
                }
            for (size_t i = 0; i < gs.size(); ++i) {
                SignalProbe p;
                p.group = gs[i];
                p.dc = scalar;
                const std::string base = gs.size() == 1 ? id : id + "_s" + std::to_string(i + 1);
                if (scalar) p.names = { base };
                else p.names = { base + "_a", base + "_b", base + "_c" };
                signalProbes.push_back(std::move(p));
            }
        }
        if (signalProbes.empty())
            throw std::runtime_error("[DQsym] signals_file needs signal_bus_ids or signal_element_ids.");
    }
    std::ofstream signalsOut;
    std::string signalsPath;
    result.cfg = cfg;
    result.cfg.resumeX = MatrixXcd();

    dssState_ = DSSState{};
    dssState_.outputScale = ssm.busVoltageStateScale();

    std::vector<PlantExtract> plantExtracts;
    std::vector<MmcStepInfo> mmcInfos;

    std::map<std::string, std::vector<MatrixXcd>> elementStates;
    for (const auto& [name, elem] : converters) {
        int nStates = elem->getNumberOfPlantStates();
        if (nStates <= 0) continue;
        int nStateGroups = nStates / 3;
        int startRow = ssm.getStateIndex(name, 0);
        elementStates[name] = std::vector<MatrixXcd>(
            nStateGroups, MatrixXcd::Zero(3, cfg.nKeep));
        plantExtracts.push_back({ name, elem, startRow, nStateGroups });

        MMC* mmc = dynamic_cast<MMC*>(elem);
        if (!mmc) continue;

        const int nFull = elem->getNumberOfInternalStates();
        result.mmcNames.insert(name);
        result.stateHist[name] = Eigen::MatrixXd::Zero(nFull, Ns);
        result.inputHist[name] = Eigen::MatrixXd::Zero(3, Ns);

        MmcStepInfo info;
        info.name = name;
        info.mmc = mmc;
        mmc->setDqsymStartRamp(cfg.mmcStartRamp);   // 0 = off
        mmc->setDqsymPllRelease(cfg.mmcPllRelease);   // 0 = off
        info.stateStartRow = startRow;
        info.nPlantStates = nStates;
        info.nStateGroups = nStateGroups;

        Bus* ac_bus = nullptr;
        const auto& mmcConns = static_cast<const Element*>(mmc)->getConnections();
        for (const auto& [bus, terminal] : mmcConns) {
            if (terminal == 1) { ac_bus = bus; break; }
        }
        info.acBus = ac_bus;
        if (ac_bus) {
            for (const auto& g : ssm.getInputGroups()) {
                if (g.isVirtual || !g.element) continue;
                // Only an ideal source fixes the bus voltage; behind its internal resistance the
                // MMC reads the bus voltage from the network (probe below).
                if (const auto* src = dynamic_cast<const Source_base*>(g.element); src && !src->isIdealSource()) continue;
                bool found = false;
                const auto& srcConns = static_cast<const Element*>(g.element)->getConnections();
                for (const auto& [bus, terminal] : srcConns) {
                    (void)terminal;
                    if (bus == ac_bus) { found = true; break; }
                }
                if (!found) continue;
                info.vgCol = g.dqsymStartCol;
                break;
            }
            {
                // AC terminal voltage probe (the controllers' Vg when no source sits at the bus)
                Eigen::MatrixXd Cb, Db;
                if (ssm.busVoltageRows(ac_bus, Cb, Db) && Cb.rows() == 3) {
                    MatrixXcd t1, t2;
                    convertToPhasor(Cb.cast<std::complex<double>>(), Db.cast<std::complex<double>>(),
                        Cb.cast<std::complex<double>>(), Db.cast<std::complex<double>>(), info.Cs, info.Ds, t1, t2);
                }
            }
        }
        {
            // DC terminal voltage probe, unless a DC source fixes the DC bus
            Bus* dc_bus = nullptr;
            for (const auto& [bus, terminal] : mmcConns)
                if (terminal == 2) { dc_bus = bus; break; }
            bool dcSource = false;
            for (const auto& g : ssm.getInputGroups()) {
                if (g.isVirtual || !g.element || !dc_bus) continue;
                for (const auto& [bus, terminal] : static_cast<const Element*>(g.element)->getConnections()) {
                    (void)terminal;
                    dcSource = dcSource || bus == dc_bus;
                }
            }
            for (const auto& g : ssm.getInputGroups())
                if (g.isVirtual && g.element == static_cast<Element*>(info.mmc)) info.emfCol = g.dqsymStartCol;
            info.dcSourceAtBus = dcSource;
            if (dc_bus) info.dcGrid = dc_bus->getBusLocation();
            info.dcBus = dc_bus;
            Eigen::MatrixXd Cb, Db;
            if (dc_bus && ssm.busVoltageRows(dc_bus, Cb, Db) && Cb.rows() == 2) {
                Eigen::MatrixXd C3(3, Cb.cols()), D3(3, Db.cols());
                for (int r = 0; r < 3; ++r) { C3.row(r) = Cb.row(0) - Cb.row(1); D3.row(r) = Db.row(0) - Db.row(1); }
                MatrixXcd t1, t2;
                convertToPhasor(C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(),
                    C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(), info.CsDc, info.DsDc, t1, t2);
            }
        }
        mmcInfos.push_back(std::move(info));
    }

    if (!std::getenv("HARMONY_DQ_NO_AREA_CHECK")) {
        const std::string bad = missingVoltageFormingAreas(net_, converters);
        if (!bad.empty())
            throw std::runtime_error("DQsym: " + bad + ". The time-domain run has no AC voltage or "
                "frequency reference there (a PLL cannot lock onto a passive network). Add an ac_source "
                "(Thevenin equivalent of the grid) at one of these buses, a generator, or use grid-forming "
                "control for one converter. Frequency-domain studies (Y matrix, stability, eigenvalues) "
                "are not affected: they linearise at the power-flow point.");
    }
    const bool resume = cfg.resumeX.rows() >= nx && cfg.resumeX.cols() == cfg.nKeep;
    if (cfg.resumeX.size() > 0 && !resume)
        std::cerr << "[WARN] DQsym: the state to resume from (" << cfg.resumeX.rows() << " x " << cfg.resumeX.cols()
                  << ") does not fit the network model (" << nx << " x " << cfg.nKeep << "); the run starts anew.\n";
    if (resume) {
        // resumeX holds physical states (the stored network output); DSSS maps them to the bilinear state w
        dssState_.x_old = cfg.resumeX.topRows(nx);
        dssState_.resumePhysical = true;
        for (const auto& pe : plantExtracts) {
            if (pe.startRow < 0) continue;
            std::vector<MatrixXcd> groups(pe.nStateGroups);
            for (int g = 0; g < pe.nStateGroups; ++g)
                groups[g] = cfg.resumeX.block(pe.startRow + 3 * g, 0, 3, cfg.nKeep);
            elementStates[pe.name] = groups;
        }
        cout << "[DQsym] Resuming from stored phasor state ("
            << nx << " x " << cfg.nKeep << ").\n";
    }

    // ---- Nonlinear current injectors (RES plants): terminal-voltage probes ----
    std::vector<Injector> injectors;
    for (const auto& [name, elem] : net_->getElements()) {
        if (!elem || !elem->hasDqInjection()) continue;
        Bus* bus = nullptr;
        for (const auto& [b, terminal] : static_cast<const Element*>(elem)->getConnections())
            if (terminal == 1) bus = b;
        Eigen::MatrixXd Cb, Db;
        if (!ssm.busVoltageRows(bus, Cb, Db) || Cb.rows() != 3)
            throw std::runtime_error("[DQsym] " + name + ": the plant terminal must be a 3-pin bus.");
        // The plant's dq frame rotates at its rated frequency; the DQsym phasors at cfg.f.
        const double w_plant = elem->dqInjectionOmega();
        const double w_net = 2.0 * M_PI * cfg.f;
        if (w_plant > 0.0 && std::abs(w_plant - w_net) > 1e-6 * w_net) {
            std::ostringstream msg;
            msg << "[DQsym] " << name << " is rated for " << w_plant / (2.0 * M_PI) << " Hz but the DQsym run uses "
                << cfg.f << " Hz; set \"frequency\" of the computation (or the plant frequency) so that they match.";
            throw std::runtime_error(msg.str());
        }
        Injector in{ name, elem, MatrixXcd(), MatrixXcd(), MatrixXcd(), MatrixXcd(), std::string() };
        in.bus = bus;
        if (Bus* dcb = dcTerminalBus(elem); dcb && elem->dqInjectionDcCoupled()) {
            in.dcBus = dcb;
            // DC voltage probe (pole to pole, zero sequence, harmonic 0), as for the MMC
            Eigen::MatrixXd Cd, Dd;
            if (ssm.busVoltageRows(dcb, Cd, Dd) && (Cd.rows() == 1 || Cd.rows() == 2)) {
                Eigen::MatrixXd C3(3, Cd.cols()), D3(3, Dd.cols());
                for (int r = 0; r < 3; ++r) {
                    C3.row(r) = Cd.rows() == 2 ? Eigen::MatrixXd(Cd.row(0) - Cd.row(1)) : Eigen::MatrixXd(Cd.row(0));
                    D3.row(r) = Dd.rows() == 2 ? Eigen::MatrixXd(Dd.row(0) - Dd.row(1)) : Eigen::MatrixXd(Dd.row(0));
                }
                MatrixXcd t1, t2;
                convertToPhasor(C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(),
                    C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(), in.CsDc, in.DsDc, t1, t2);
                in.dcGrid = dcb->getBusLocation();
                cout << "[DQsym] " << name << ": DC current drawn from the DC network at " << dcb->getBusName() << "\n";
            }
        }
        else if (dynamic_cast<TwoLC*>(elem))
            cout << "[DQsym] " << name << ": nothing else at its DC bus; the 2LC holds its DC voltage at "
                 << static_cast<TwoLC*>(elem)->getVdc() << " V\n";
        MatrixXcd t1, t2;
        convertToPhasor(Cb.cast<std::complex<double>>(), Db.cast<std::complex<double>>(),
            Cb.cast<std::complex<double>>(), Db.cast<std::complex<double>>(), in.Cs, in.Ds, t1, t2);
        injectors.push_back(std::move(in));
    }
    {
        // MMCs whose AC bus voltage comes from the network join the power flow for a steady-state start
        std::vector<MmcStepInfo*> pfMmcs;
        if (cfg.initSteadyState && !std::getenv("HARMONY_DQ_NO_MMC_OP"))
            for (auto& info : mmcInfos)
                if (info.vgCol < 0 && info.Cs.rows() > 0 && !info.mmc->hasGfm()) pfMmcs.push_back(&info);
        if ((!injectors.empty() || !pfMmcs.empty()) && cfg.resOperatingPointFromPowerFlow && !resume)
            resPowerFlow(ssm, injectors, elementStates, cfg, pfMmcs);
    }
    struct CouplingCache {
        bool valid = false;
        Eigen::VectorXi brk;
        std::vector<int> row;   ///< input row of each plant's Norton source (harmonic column 1)
        std::vector<VectorXcd> Sy;   ///< network output per unit source change of this step (Dd column)
        MatrixXcd Z;   ///< plant terminal voltage per unit source change
    } cpl;
    for (auto& in : injectors) {
        const std::string& name = in.name;
        Element* elem = in.elem;
        elem->dqInjectionStart(cfg.dt);
        const std::complex<double> V0 = elem->dqInjectionVoltage();
        cout << "[DQsym] " << name << ": nonlinear dq plant, operating-point terminal voltage |V| = "
            << std::abs(V0) << " V (peak, phase), angle " << std::arg(V0) * 180.0 / M_PI << " deg, Norton G = "
            << elem->dqInjectionConductance() << " S\n";
        result.injectionHist[name] = Eigen::MatrixXd::Zero(4, Ns);
    }
    if (cfg.initSteadyState && !resume)
        dssState_.initSteadyPending = true;
    dssState_.presetOnly = !cfg.initSteadyState && !resume && cfg.mmcStartRamp > 0.0;
    // Steady-state start -> MMC controllers and modulation at the operating point
    if (cfg.initSteadyState && !resume && !std::getenv("HARMONY_DQ_NO_MMC_OP"))
        for (const auto& info : mmcInfos)
            if (!info.mmc->dqsymStartAtOperatingPoint(cfg.nKeep)) {
                cout << "[DQsym] " << info.name << ": no operating point found; controllers start from zero (DQsym start fallback)\n";
                std::cerr << "[WARN] DQsym start fallback: " << info.name << ": no operating point found; its controllers "
                    "start from zero (no steady-state start for this converter).\n";
            }
    std::vector<const MmcStepInfo*> dcCurrentType;
    std::set<std::string> rippleStarted;   ///< MMCs whose start carries the capacitor-voltage ripple
    bool anyDcVoltageHolder = false;
    // A station with P–V_dc droop (control_options.dc_droop_W_per_V) sets the DC voltage as well, so a DC grid held
    // only by droop stations (CIGRE DCS2: B2, B3) has a holder: the droop stations take the holder's part at the start
    // (no current preset) and the DC currents of the other stations are preset at a steady-state start.
    for (const auto& info : mmcInfos)
        anyDcVoltageHolder = anyDcVoltageHolder || info.mmc->controlsDcVoltage() || info.mmc->hasDcDroop() || info.dcSourceAtBus;
    // An MMC whose DC bus has no DC source starts with pre-charged submodule capacitors
    // (sum capacitor voltage = V_dc), as after the pre-charging sequence of a real station; the
    // averaged model has no diodes to charge them from zero.
    if (!resume)
        for (const auto& info : mmcInfos) {
            Bus* dcBus = nullptr;
            for (const auto& [bus, terminal] : static_cast<const Element*>(info.mmc)->getConnections())
                if (terminal == 2) { dcBus = bus; break; }
            bool dcSource = false;
            for (const auto& g : ssm.getInputGroups()) {
                if (g.isVirtual || !g.element || !dcBus) continue;
                for (const auto& [bus, terminal] : static_cast<const Element*>(g.element)->getConnections()) {
                    (void)terminal;
                    dcSource = dcSource || bus == dcBus;
                }
            }
            if ((dcSource && !cfg.initSteadyState) || info.stateStartRow < 0 || info.nStateGroups < 4) continue;
            double vc = info.mmc->getVdc();
            if (!cfg.initSteadyState && cfg.mmcPrechargeVoltage > 0.0) vc = cfg.mmcPrechargeVoltage;
            const int row = info.stateStartRow + 3 * 3 + 2;   // vCSigma, zero sequence, DC column
            // Ripple quantities (fundamental of i_Delta and v_CDelta, second harmonic of i_Sigma and
            // v_CSigma) and the mean sum capacitor voltage from the dq equilibrium, so the first input vector
            // carries the operating products and the harmonic columns of the start are consistent with them.
            bool rippleStart = false;
            {
                auto& gr0 = elementStates[info.name];
                if (cfg.initSteadyState && !std::getenv("HARMONY_DQ_NO_RIPPLE_START") && !std::getenv("HARMONY_DQ_NO_MMC_OP")
                    && info.mmc->seedHarmonicsFromEquilibrium(gr0)) {
                    rippleStart = true;
                    vc = gr0[3](2, 0).real();
                }
            }
            // capacitor states (rows 6..11 of the MMC block) are held in the DC column: sum zero sequence at V_dc
            for (int r = 6; r < 12; ++r)
                dssState_.presetDc.push_back({ info.stateStartRow + r, std::complex<double>(r == 11 ? vc : 0.0, 0.0) });
            // A power-controlled MMC is a DC current source at the start (i_Sigma,z = P_dc / (3 V_dc) from its
            // operating point); the MMC that controls the DC voltage (or a DC source) sets the voltage.
            if (cfg.initSteadyState && anyDcVoltageHolder && !info.mmc->controlsDcVoltage() && !info.mmc->hasDcDroop()) {
                // with the converter losses, at the solved DC terminal voltage once known (second pass)
                const auto vt = cfg.dcTerminalVoltage.find(info.name);
                const double vterm = vt != cfg.dcTerminalVoltage.end() ? vt->second : info.mmc->getVdc();
                const double isz = mmcDcPowerIn(info.mmc, cfg.omega, vterm) / (3.0 * std::max(1.0, std::abs(vterm)));
                for (int r = 3; r < 6; ++r)
                    dssState_.presetDc.push_back({ info.stateStartRow + r, std::complex<double>(r == 5 ? isz : 0.0, 0.0) });
                dcCurrentType.push_back(&info);
            }
            auto& gr = elementStates[info.name];
            if (gr.size() >= 4 && gr[3].rows() > 2 && gr[3].cols() > 0) gr[3](2, 0) = vc;
            if (rippleStart) rippleStarted.insert(info.name);
            cout << "[DQsym] " << info.name << (dcSource ? ": steady-state start" : ": no DC source at its DC bus") << "; submodule capacitors start pre-charged (sum "
                << vc << " V per arm)\n";
        }
    if (!dcCurrentType.empty())
        dssState_.postInit = [dcCurrentType, rippleStarted](const std::function<void(int, double)>& set, const MatrixXcd& y0, const MatrixXcd& u0) {
            // open-loop sum modulation (m_Sigma = 1): v_CSigma,z = V_bus - 2 R_arm i_Sigma,z keeps the DC current
            for (const MmcStepInfo* info : dcCurrentType) {
                if (info->mmc->hasZeroSequenceCurrentControl() || info->CsDc.rows() != 3) continue;
                if (y0.rows() != info->CsDc.cols() || u0.rows() != info->DsDc.cols()) continue;
                const double vbus = (info->CsDc * y0.col(0) + info->DsDc * u0.col(0))(2).real();
                if (std::getenv("HARMONY_DQ_MMC_DEBUG"))
                    std::cout << "[DQsym MMC init] " << info->name << " vbus=" << vbus << " iSz(y)=" << y0(info->stateStartRow + 5, 0)
                        << " rows3-5=" << y0(info->stateStartRow + 3, 0) << "," << y0(info->stateStartRow + 4, 0) << " isz_op=" << info->mmc->operatingSigmaZ() << "\n";
                set(info->stateStartRow + 11, vbus - 2.0 * info->mmc->armResistance() * info->mmc->operatingSigmaZ()
                    - (rippleStarted.count(info->name) ? info->mmc->equilibriumRippleDcOffset() : 0.0));
            }
        };
    if (!injectors.empty() && !cfg.initSteadyState && !resume)
        cout << "[DQsym] RES plants start at their operating point while the network starts from zero;"
            << " set \"initial_state\": \"steady_state\" to avoid the start-up transient.\n";

    std::vector<Eigen::Vector2d> vg_dq_step(mmcInfos.size(), Eigen::Vector2d::Zero());
    auto predStates = elementStates;
    std::map<std::string, std::vector<MatrixXcd>> prevStates;
    int prevValid = 0;
    const bool usePredictor = cfg.mmcPredictor && !std::getenv("HARMONY_DQ_NO_PREDICTOR");
    std::vector<char> eventStarted(cfg.setpointEvents.size(), 0), eventDone(cfg.setpointEvents.size(), 0);
    std::vector<char> eventSplit(cfg.setpointEvents.size(), 0);   // source step: the event sample was given its part
    std::vector<double> eventFrom(cfg.setpointEvents.size(), 0.0), eventTo(cfg.setpointEvents.size(), 0.0);
    for (const auto& ev : cfg.setpointEvents) {
        const auto it = net_->getElements().find(ev.component);
        double now = 0.0;
        if (it == net_->getElements().end() || !it->second)
            throw std::runtime_error("setpoint_events: no component '" + ev.component + "' in the network.");
        if (ev.quantity == "block_reset") {
            if (!dynamic_cast<MMC*>(it->second))
                throw std::runtime_error("setpoint_events: block_reset needs an MMC ('" + ev.component + "').");
            continue;
        }
        if (!it->second->dqReference(ev.quantity, now))
            throw std::runtime_error("setpoint_events: '" + ev.component + "' has no reference '" + ev.quantity
                + "' (MMC: P, Q, Vdc, block_reset; PV / WT4 plant: P, Q; WT3 plant: Q; generator: P, V).");
    }
    std::vector<double> vdc_step(mmcInfos.size(), std::numeric_limits<double>::quiet_NaN());
    // Measurement filters (two cascaded first-order stages) on network-probed voltages
    struct MeasFilter { Eigen::Vector2d a = Eigen::Vector2d::Zero(), b = Eigen::Vector2d::Zero(); double d1 = 0, d2 = 0; bool acInit = false, dcInit = false; };
    std::vector<MeasFilter> measFilters(mmcInfos.size());
    const double measAlpha = cfg.mmcMeasurementFilterHz > 0.0
        ? 1.0 - std::exp(-2.0 * M_PI * cfg.mmcMeasurementFilterHz * cfg.dt) : 1.0;
    // Bus voltages the MMC controllers measure at t_k: the consistent bilinear output of the network,
    // Cd w(k) + Dd u(k), with this step's input (empty before the first network step).
    // MMC measurement probes as rows of the network output: (Cs Cd) w + (Cs Dd + Ds) u, formed once per network
    // matrices (DSSState::version) and probe set (probeGen, rebuilt after a timed breaker), instead of the whole
    // output y = Cd w + Dd u of every step.
    struct ProbeRows { int version = -1, gen = -1; MatrixXcd Cx, Du, CxDc, DuDc; };
    std::vector<ProbeRows> probeRows(mmcInfos.size());
    int probeGen = 0;
    // block_reset: the state rows of Cd, factorised once per network matrices
    std::function<MatrixXcd(const MatrixXcd&)> resetSolve;
    int resetSolveVersion = -1;
    bool netStepped = false;
    // Two-point average of the DC terminal voltage probe. A DC terminal that reaches the DC grid only
    // through inductances has no capacitance: its voltage follows from the inductor equations, and under the
    // trapezoidal rule the start or an event leaves a sign-alternating component in the node
    // voltage that decays only over tens of ms (DCS1 C1: +-30 V at the start, 9 V after 60 ms; DCS2 F1: 12 V
    // after 30 ms). It is part of the network solution (the exported DC voltage carries it as well), not of the
    // probe timing; the average of two consecutive samples keeps it out of the measurement.
    std::vector<double> vdcRawPrev(mmcInfos.size(), 0.0);
    std::vector<char> vdcRawHas(mmcInfos.size(), 0);
    const bool steadyStart = cfg.initSteadyState && !resume;
    MatrixXcd ffStep;            ///< one-step response of the MMC bus voltages to the internal voltages
    Eigen::VectorXi ffStepBrk;   ///< breaker state it was measured for
    Vector3d abcOne = Vector3d::Zero();
    MatrixXcd u;

    // ---- Step 3: main loop ----
    timer.lap(StepTimer::Setup);   // everything before the step loop
    bool dcBalanceRedo = false;
    for (int k = 0; k < N; ++k)
    {
        double t = cfg.t_start + k * cfg.dt;
        double theta = 2.0 * M_PI * cfg.f * t;
        lastStepTime_ = t;
        const bool store = (k % M == 0);
        const int ks = k / M;
        if (store) result.time[ks] = t;

        Eigen::VectorXi brkVec = cfg.breakerFunction
            ? cfg.breakerFunction(k, t)
            : Eigen::VectorXi::Zero(cfg.swType.size());
        if (store) result.brkHistory.row(ks) = brkVec.transpose();

        // ---- Timed breakers: new network model, same states ----
        {
            bool changed = false;
            std::vector<std::string> opened;
            for (size_t e = 0; e < cfg.switchEvents.size(); ++e) {
                const auto& ev = cfg.switchEvents[e];
                if (switchDone[e] || t + 0.5 * cfg.dt < ev.time) continue;
                switchDone[e] = 1;
                net_->getElements().at(ev.component)->setSwitchedOpen(!ev.closed);
                cout << "[DQsym] t = " << t << " s: " << ev.component << (ev.closed ? " closed" : " opened") << "\n";
                changed = true;
                if (!ev.closed) opened.push_back(ev.component);
            }
            // Opened R-L impedances: their inductor currents are interrupted at the switching instant (DSSS maps the
            // state with these outputs set to zero). An R-C branch keeps its capacitor voltage (trapped charge).
            if (changed && !cfg.operatingPointOnly)
                for (const auto& id : opened) {
                    Eigen::MatrixXd Ap, Bp, Cp, Dp;
                    const Element* el = net_->getElements().at(id);
                    if (!el || !el->portStateSpace(Ap, Bp, Cp, Dp) || Ap.rows() == 0 || !Dp.isZero(0.0)) continue;
                    for (const auto& m : ssm.getStateMap()) {
                        if (m.elementName != id || m.aRowIndex < 0) continue;
                        if (reduced && m.aRowIndex < nxExp) {   // a DC / single-phase state: all three copies
                            const int rw = rawOf[static_cast<size_t>(m.aRowIndex)];
                            for (int i = 0; i < nxExp; ++i)
                                if (rawOf[static_cast<size_t>(i)] == rw) dssState_.zeroOnSwitch.push_back(i);
                        }
                        else dssState_.zeroOnSwitch.push_back(m.aRowIndex);
                    }
                }
            if (changed && !cfg.operatingPointOnly) {
                const int nxOld = static_cast<int>(AdC.rows()), nuOld = static_cast<int>(BdC.cols());
                ssm.formState(net_, cfg.outputBuses, SSMMode::DQsym);
                if (ssm.getA().rows() != nxOld || ssm.getB().cols() != nuOld)
                    throw std::runtime_error("switch_events: the switching changed the structure of the network model.");
                MatrixXd Ci = Eigen::MatrixXd::Identity(nxOld, nxOld), Dz = Eigen::MatrixXd::Zero(nxOld, nuOld), Ar, Br;
                discretizeABCD(ssm.getA(), ssm.getB(), Ci, Dz, cfg.dt, Ar, Br, Ci, Dz);
                AdC = Ar.cast<std::complex<double>>();
                BdC = Br.cast<std::complex<double>>();
                // The discrete C and D of the bilinear transform depend on A and B as well
                // (Cd = sqrt(T) (I - T A / 2)^-1, Dd = (I - T A / 2)^-1 T B / 2), so they are replaced too.
                CdC = Ci.cast<std::complex<double>>();
                DdC = Dz.cast<std::complex<double>>();
                dssState_.outputScale = ssm.busVoltageStateScale();
                dssState_.matricesChanged = true;
                cpl.valid = false;   // the coupling sensitivities belong to the old matrices
                // the bus voltages are algebraic in the states and inputs: rebuild every probe
                auto ac3 = [&](Bus* b, MatrixXcd& Cs, MatrixXcd& Ds) {
                    Eigen::MatrixXd Cb, Db;
                    if (!b || !ssm.busVoltageRows(b, Cb, Db) || Cb.rows() != 3) return;
                    MatrixXcd t1, t2;
                    convertToPhasor(Cb.cast<std::complex<double>>(), Db.cast<std::complex<double>>(),
                        Cb.cast<std::complex<double>>(), Db.cast<std::complex<double>>(), Cs, Ds, t1, t2);
                };
                auto dc3 = [&](Bus* b, int pin, MatrixXcd& Cs, MatrixXcd& Ds) {
                    Eigen::MatrixXd Cb, Db;
                    if (!b || !ssm.busVoltageRows(b, Cb, Db) || Cb.rows() < 1) return;
                    Eigen::MatrixXd C3(3, Cb.cols()), D3(3, Db.cols());
                    for (int r = 0; r < 3; ++r) {
                        if (pin >= 0) { C3.row(r) = Cb.row(pin); D3.row(r) = Db.row(pin); }
                        else if (Cb.rows() == 2) { C3.row(r) = Cb.row(0) - Cb.row(1); D3.row(r) = Db.row(0) - Db.row(1); }
                        else { C3.row(r) = Cb.row(0); D3.row(r) = Db.row(0); }
                    }
                    MatrixXcd t1, t2;
                    convertToPhasor(C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(),
                        C3.cast<std::complex<double>>(), D3.cast<std::complex<double>>(), Cs, Ds, t1, t2);
                };
                for (auto& info : mmcInfos) {
                    if (info.Cs.rows() > 0) ac3(info.acBus, info.Cs, info.Ds);
                    if (info.CsDc.rows() > 0) dc3(info.dcBus, -1, info.CsDc, info.DsDc);
                    ++probeGen;
                }
                for (auto& in : injectors) {
                    ac3(in.bus, in.Cs, in.Ds);
                    if (in.CsDc.rows() > 0) dc3(in.dcBus, -1, in.CsDc, in.DsDc);
                }
                for (auto& p : signalProbes)
                    if (p.bus) { if (p.pin < 0) ac3(p.bus, p.Cs, p.Ds); else dc3(p.bus, p.pin, p.Cs, p.Ds); }
                ffStep.resize(0, 0);   // one-step response of the MMC bus voltages: measure again
            }
        }

        // Half-step predictor for the MMC states. The modulation products and the controllers
        // act over [t_k, t_k+1] on states sampled at t_k; using x(t_k + dt/2) ~ 1.5 x_k - 0.5 x_k-1
        // removes the first-order lag of this explicit coupling (artificial damping ~ w^2 dt on
        // lightly damped modes).
        predStates = elementStates;
        if (usePredictor)
            for (const auto& info : mmcInfos) {
                auto cur = elementStates.find(info.name);
                auto prev = prevStates.find(info.name);
                if (cur == elementStates.end()) continue;
                if (prev != prevStates.end() && prevValid >= 2 && prev->second.size() == cur->second.size() && !info.mmc->dqsymHoldsFirstStep()) {
                    auto& pr = predStates[info.name];
                    for (size_t g = 0; g < pr.size(); ++g)
                        if (prev->second[g].rows() == pr[g].rows() && prev->second[g].cols() == pr[g].cols())
                            pr[g] = 1.5 * cur->second[g] - 0.5 * prev->second[g];
                }
                prevStates[info.name] = cur->second;
            }
        ++prevValid;

        // ---- set-point events (steps / ramps of the references) ----
        // Applied before the input vector of this step is built, so an event at t_k acts in the step from t_k:
        // the controllers step with the new reference, as an EMT program's u(t - t0) whose sample at t0 already
        // has the new value. The half-step tolerance (as for the timed breakers) keeps an event at k dt from
        // slipping to the next step through rounding of t.
        // A step of a network source ("V" of an AC or DC source) is an input of the bilinear network model, which
        // takes u(k) as the value at t_k of a piecewise-linear input: a jump placed whole in the sample k acts as
        // a step at t_k - dt/2 (first order in dt). The event sample therefore carries the weight
        // alpha = 1/2 - (t0 - t_k) / dt of the jump and the next sample the full value: the time integral of the
        // input equals that of a step at t0 (second order; alpha = 1/2 for an event on the grid).
        for (size_t e = 0; e < cfg.setpointEvents.size(); ++e) {
            const auto& ev = cfg.setpointEvents[e];
            if (t + 0.5 * cfg.dt < ev.time || eventDone[e]) continue;
            Element* target = nullptr;
            {
                const auto it = net_->getElements().find(ev.component);
                if (it != net_->getElements().end()) target = it->second;
            }
            if (!target) continue;
            // "block_reset" repeats a blocked step of the PSCAD B4 stations (the stations re-block for 1-4 steps
            // at 20 and 40 ms of the cold start; every PI_AntiWindUp is reset and the arm capacitor-sum integrators
            // are set to SumVc0). Here: the PI integrators to zero and the capacitor sums of
            // all six arms to the pre-charge voltage (mmc_precharge_voltage_V, else V_dc), arm currents unchanged.
            if (ev.quantity == "block_reset") {
                eventDone[e] = 1;
                MMC* mmc = dynamic_cast<MMC*>(target);
                if (!mmc) throw std::runtime_error("setpoint_events: block_reset needs an MMC ('" + ev.component + "').");
                mmc->dqSetReference("controller_reset", 0.0);
                const MmcStepInfo* info = nullptr;
                for (const auto& mi : mmcInfos) if (mi.name == ev.component) info = &mi;
                const auto gs = elementStates.find(ev.component);
                auto& st = dssState_;
                const int nx = st.nStates;
                if (info && info->stateStartRow >= 0 && gs != elementStates.end() && gs->second.size() >= 4
                    && st.Cds.rows() >= nx && st.Cds.cols() == nx && st.x_old.rows() == nx) {
                    const double vc = cfg.mmcPrechargeVoltage > 0.0 ? cfg.mmcPrechargeVoltage : mmc->getVdc();
                    MatrixXcd dy = MatrixXcd::Zero(nx, st.x_old.cols());
                    for (int g = 2; g < 4; ++g)          // v_CDelta, v_CSigma
                        for (int r = 0; r < 3; ++r)
                            for (int k = 0; k < st.x_old.cols() && k < gs->second[g].cols(); ++k) {
                                const std::complex<double> target_v = (g == 3 && r == 2 && k == 0) ? std::complex<double>(vc, 0.0) : 0.0;
                                dy(info->stateStartRow + 3 * g + r, k) = target_v - gs->second[g](r, k);
                            }
                    if (resetSolveVersion != st.version || !resetSolve) {
                        resetSolve = nullptr;
                        resetSolveVersion = st.version;
                        if (st.useSparseC) {
                            using SpC = Eigen::SparseMatrix<std::complex<double>>;
                            auto lu = std::make_shared<Eigen::SparseLU<SpC, Eigen::COLAMDOrdering<int>>>();
                            SpC top = st.Cds_sp.topRows(nx);
                            top.makeCompressed();
                            lu->compute(top);
                            if (lu->info() == Eigen::Success)
                                resetSolve = [lu](const MatrixXcd& b) { return MatrixXcd(lu->solve(b)); };
                        }
                        if (!resetSolve) {
                            auto lu = std::make_shared<Eigen::PartialPivLU<MatrixXcd>>(MatrixXcd(st.Cds.topRows(nx)));
                            resetSolve = [lu](const MatrixXcd& b) { return MatrixXcd(lu->solve(b)); };
                        }
                    }
                    st.x_old += resetSolve(dy);
                    prevValid = 0;   // no half-step prediction across the jump
                    cout << "[DQsym] t = " << t << " s: " << ev.component << " block_reset (PI integrators 0, arm capacitor sums "
                         << vc << " V)\n";
                }
                continue;
            }
            if (!eventStarted[e]) {
                double before = 0.0;
                if (!target->dqReference(ev.quantity, before))
                    throw std::runtime_error("setpoint_events: '" + ev.component + "' has no controller for '" + ev.quantity + "'.");
                eventFrom[e] = ev.hasFrom ? ev.from : before;
                eventTo[e] = ev.hasValue ? ev.value : before;
                eventStarted[e] = 1;
                cout << "[DQsym] t = " << t << " s: " << ev.component << " " << ev.quantity << " " << eventFrom[e] << " -> " << eventTo[e]
                     << (ev.tau > 0.0 ? " (lag " + std::to_string(ev.tau) + " s)" : ev.ramp > 0.0 ? " over " + std::to_string(ev.ramp) + " s" : std::string(" (step)")) << "\n";
            }
            // ramp: linear; tau: first-order lag (done once within 1e-6 of the target)
            const double te = std::max(0.0, t - ev.time);   // >= 0 also within the half-step tolerance
            double f = ev.tau > 0.0 ? 1.0 - std::exp(-te / ev.tau)
                : ev.ramp > 0.0 ? std::min(1.0, te / ev.ramp) : 1.0;
            if (!(ev.tau > 0.0) && !(ev.ramp > 0.0) && !eventSplit[e] && ev.quantity == "V"
                && dynamic_cast<Source_base*>(target)) {
                eventSplit[e] = 1;   // first sample of a source step: part of the jump (see above)
                f = std::min(1.0, std::max(0.0, 0.5 - (ev.time - t) / cfg.dt));
            }
            target->dqSetReference(ev.quantity, eventFrom[e] + f * (eventTo[e] - eventFrom[e]));
            if (f >= 1.0 - 1e-6) eventDone[e] = 1;
        }
        timer.lap(StepTimer::Events);
        ssm.buildInputVector(cfg.nKeep, predStates, u);
        timer.lap(StepTimer::Inputs);

        // ---- MMC controllers ----
        // A: measurements (AC bus voltage phasor, DC terminal voltage)
        const DSSState& sn = dssState_;
        const bool haveNet = netStepped && !mmcInfos.empty() && sn.x_old.rows() == sn.Cds.cols()
            && sn.x_old.cols() == u.cols() && sn.Dds.cols() == u.rows() && sn.Cds.rows() == sn.Dds.rows();
        if (haveNet)
            for (size_t i = 0; i < mmcInfos.size(); ++i) {
                ProbeRows& pr = probeRows[i];
                if (pr.version == sn.version && pr.gen == probeGen) continue;
                const MmcStepInfo& info = mmcInfos[i];
                auto rows = [&](const MatrixXcd& Cs, const MatrixXcd& Ds, MatrixXcd& Cx, MatrixXcd& Du) {
                    if (Cs.rows() == 0 || Cs.cols() != sn.Cds.rows() || Ds.cols() != u.rows()) { Cx.resize(0, 0); Du.resize(0, 0); return; }
                    Cx = sn.useSparseC ? MatrixXcd(Cs * sn.Cds_sp) : MatrixXcd(Cs * sn.Cds);
                    Du = (sn.useSparseD ? MatrixXcd(Cs * sn.Dds_sp) : MatrixXcd(Cs * sn.Dds)) + Ds;
                };
                rows(info.Cs, info.Ds, pr.Cx, pr.Du);
                rows(info.CsDc, info.DsDc, pr.CxDc, pr.DuDc);
                pr.version = sn.version;
                pr.gen = probeGen;
            }
        std::vector<double> vdcNow(mmcInfos.size(), std::numeric_limits<double>::quiet_NaN());
        std::vector<char> probed(mmcInfos.size(), 0);
        for (size_t i = 0; i < mmcInfos.size(); ++i) {
            const MmcStepInfo& info = mmcInfos[i];
            Eigen::Vector2d Vg_dq(0.0, 0.0);
            if (info.vgCol >= 0 && info.vgCol < u.rows() && u.cols() >= 2) {
                const std::complex<double> v_fund = u(info.vgCol, 1);
                Vg_dq(0) = v_fund.real();
                Vg_dq(1) = v_fund.imag();
            }
            else if (info.Cs.rows() > 0) {
                // Bus voltage at t_k from the network state and this step's input (operating point
                // before the first network step). The converter's own internal voltage in u is the one before
                // its controller step; the implicit feed-forward below replaces it with the controller output.
                if (haveNet && probeRows[i].Cx.rows() > 0 && u.cols() >= 2) {
                    const MatrixXcd v = probeRows[i].Cx * sn.x_old + probeRows[i].Du * u;
                    const std::complex<double> vraw = v(0, 1);
                    if (info.mmc->wantsInstantaneousMeasurement()) info.mmc->setInstantaneousMeasurement(&v, cfg.omega * t);
                    Vg_dq(0) = vraw.real();
                    Vg_dq(1) = vraw.imag();
                    probed[i] = 1;
                }
                else if (cfg.initSteadyState)
                    Vg_dq = info.mmc->operatingGridVoltageDq();   // before the first network step
                if (measAlpha < 1.0) {
                    MeasFilter& mf = measFilters[i];
                    if (!mf.acInit) { mf.a = mf.b = Vg_dq; mf.acInit = netStepped || cfg.initSteadyState; }
                    mf.a += measAlpha * (Vg_dq - mf.a);
                    mf.b += measAlpha * (mf.a - mf.b);
                    Vg_dq = mf.b;
                }
            }
            vg_dq_step[i] = Vg_dq;
            double Vdc_term = std::numeric_limits<double>::quiet_NaN();
            if (info.CsDc.rows() == 3) {
                if (haveNet && probeRows[i].CxDc.rows() == 3 && u.cols() >= 1) {
                    const double raw = (probeRows[i].CxDc * sn.x_old.col(0) + probeRows[i].DuDc * u.col(0))(2).real();
                    Vdc_term = (vdcRawHas[i] && !info.dcSourceAtBus) ? 0.5 * (raw + vdcRawPrev[i]) : raw;
                    vdcRawPrev[i] = raw;
                    vdcRawHas[i] = 1;
                }
                else
                    // before the first network step: the operating point, or zero at a cold start (the DC side
                    // is de-energised; the measurement filter must not start at the rated voltage)
                    Vdc_term = (cfg.initSteadyState || info.dcSourceAtBus) ? info.mmc->getVdc() : 0.0;
                if (!info.dcSourceAtBus && measAlpha < 1.0) {
                    MeasFilter& mf = measFilters[i];
                    if (!mf.dcInit) { mf.d1 = mf.d2 = Vdc_term; mf.dcInit = true; }
                    mf.d1 += measAlpha * (Vdc_term - mf.d1);
                    mf.d2 += measAlpha * (mf.d1 - mf.d2);
                    Vdc_term = mf.d2;
                }
            }
            vdcNow[i] = Vdc_term;
            vdc_step[i] = Vdc_term;
        }
        // B: without a measurement filter the voltage feed-forward is an algebraic loop (the bus voltage
        // depends on the internal voltages E through the inductive divider, V = Va + D E, and E = V + r).
        // It is solved exactly, as in the continuous-time dq model: (I - D) V = Va + D r.
        // The bus voltage of an MMC whose node reaches the rest of the grid only through
        // inductances is not an algebraic function of E in the state-space model (the node is closed by
        // a small conductance), so Ds holds no divider. In the bilinear network the voltage at t_k still
        // follows E(k) through the feed-through Dd (the inductive divider Lg / (Lg + Lmmc)); with a weak grid
        // that loop gain is close to 1 and an explicit feed-forward diverges within a few steps. The response
        // dV(t_k)/dE(k) = Cs Dd is measured on a copy of the network state (with this step's breakers) and
        // added to the divider.
        // Without MMCs ffStep stays empty, hence the mmcInfos check: the measurement costs a copy of the
        // whole network state and one extra network step.
        if (measAlpha >= 1.0 && k >= 1 && !mmcInfos.empty()
            && (ffStep.size() == 0 || !(brkVec.array() == ffStepBrk.array()).all())) {
            ffStep = MatrixXcd::Zero(mmcInfos.size(), mmcInfos.size());
            ffStepBrk = brkVec;
            if (u.cols() >= 2) {
                DSSState base = dssState_;
                DSSS(base, AdC, BdC, CdC, DdC, cfg.swOnRes, cfg.swOffRes, cfg.swType, brkVec, u, xo, cfg.dt, cfg.f);
                const MatrixXcd& y0 = base.y_pre;
                for (size_t c = 0; c < mmcInfos.size(); ++c) {
                    if (mmcInfos[c].emfCol < 0 || mmcInfos[c].emfCol >= u.rows()) continue;
                    DSSState tmp = dssState_;
                    MatrixXcd u2 = u;
                    const double de = 1.0e3;
                    u2(mmcInfos[c].emfCol, 1) += de;
                    DSSS(tmp, AdC, BdC, CdC, DdC, cfg.swOnRes, cfg.swOffRes, cfg.swType, brkVec, u2, xo, cfg.dt, cfg.f);
                    const MatrixXcd& y2 = tmp.y_pre;
                    for (size_t a = 0; a < mmcInfos.size(); ++a) {
                        if (mmcInfos[a].Cs.rows() == 0 || mmcInfos[a].Cs.cols() != y0.rows() || y2.rows() != y0.rows() || y2.cols() != y0.cols()) continue;
                        const MatrixXcd dv = mmcInfos[a].Cs * (y2 - y0);
                        if (dv.cols() > 1 && std::isfinite(dv(0, 1).real()) && std::isfinite(dv(0, 1).imag())) ffStep(a, c) = dv(0, 1) / de;
                    }
                }
            }
            if (std::getenv("HARMONY_DQ_MMC_DEBUG")) cout << "[DQsym MMC] one-step feed-forward gain =\n" << ffStep << "\n";
        }
        bool implicitFf = false;
        if (measAlpha >= 1.0) {
            std::vector<int> act;
            for (size_t i = 0; i < mmcInfos.size(); ++i)
                if (probed[i] && mmcInfos[i].emfCol >= 0 && !mmcInfos[i].mmc->dqsymHoldsFirstStep() && predStates.count(mmcInfos[i].name))
                    act.push_back(static_cast<int>(i));
            const int na = static_cast<int>(act.size());
            if (na > 0) {
                MatrixXcd D(na, na);
                VectorXcd Vraw(na), Eold(na), r(na);
                for (int a = 0; a < na; ++a) {
                    const MmcStepInfo& ia = mmcInfos[static_cast<size_t>(act[a])];
                    Vraw(a) = std::complex<double>(vg_dq_step[static_cast<size_t>(act[a])](0), vg_dq_step[static_cast<size_t>(act[a])](1));
                    Eold(a) = u(ia.emfCol, 1);   // the internal voltage the measurement above was taken with
                    for (int c = 0; c < na; ++c) D(a, c) = ia.Ds(0, mmcInfos[static_cast<size_t>(act[c])].emfCol);
                    // One-step response of the network to the internal voltages (see ffStep)
                    if (ffStep.rows() == static_cast<int>(mmcInfos.size()))
                        for (int c = 0; c < na; ++c) D(a, c) += ffStep(act[a], act[c]);
                    const std::complex<double> E0 = ia.mmc->dqsymPreviewEmf(cfg.dt, predStates[ia.name],
                        vg_dq_step[static_cast<size_t>(act[a])], vdcNow[static_cast<size_t>(act[a])]);
                    r(a) = E0 - Vraw(a);
                }
                if (k == 1 && std::getenv("HARMONY_DQ_MMC_DEBUG")) cout << "[DQsym MMC] feed-forward divider D =\n" << D << "\n";
                // Newton on V = Vfree + D E(V) with the real controller response E(V). E is not
                // simply V + r (PLL angle, power loops and limits depend on V); with a weak grid the divider
                // is close to 1 and that difference is amplified by 1 / (1 - D), so the slope dE/dV is taken
                // from the controllers (two extra previews per converter and iteration).
                const VectorXcd Vfree = Vraw - D * Eold;
                VectorXcd V = Vraw;
                (void)r;
                for (int itn = 0; itn < 4; ++itn) {
                    VectorXcd Ecur(na);
                    Eigen::MatrixXd Jf = Eigen::MatrixXd::Zero(2 * na, 2 * na);   // dE/dV (block diagonal, real 2x2)
                    for (int a = 0; a < na; ++a) {
                        const MmcStepInfo& ia = mmcInfos[static_cast<size_t>(act[a])];
                        const double vdcA = vdcNow[static_cast<size_t>(act[a])];
                        const Eigen::Vector2d v0(V(a).real(), V(a).imag());
                        Ecur(a) = ia.mmc->dqsymPreviewEmf(cfg.dt, predStates[ia.name], v0, vdcA);
                        const double h = 1e-4 * std::max(1.0, std::abs(V(a)));
                        for (int c = 0; c < 2; ++c) {
                            Eigen::Vector2d vp = v0;
                            vp(c) += h;
                            const std::complex<double> dE = (ia.mmc->dqsymPreviewEmf(cfg.dt, predStates[ia.name], vp, vdcA) - Ecur(a)) / h;
                            Jf(2 * a, 2 * a + c) = dE.real();
                            Jf(2 * a + 1, 2 * a + c) = dE.imag();
                        }
                    }
                    if (!Ecur.allFinite() || !Jf.allFinite()) { V = VectorXcd::Constant(na, std::numeric_limits<double>::quiet_NaN()); break; }
                    const VectorXcd F = V - Vfree - D * Ecur;
                    Eigen::MatrixXd Dr(2 * na, 2 * na);
                    for (int a = 0; a < na; ++a) for (int c = 0; c < na; ++c) {
                        Dr(2 * a, 2 * c) = D(a, c).real(); Dr(2 * a, 2 * c + 1) = -D(a, c).imag();
                        Dr(2 * a + 1, 2 * c) = D(a, c).imag(); Dr(2 * a + 1, 2 * c + 1) = D(a, c).real();
                    }
                    Eigen::VectorXd Fr(2 * na);
                    for (int a = 0; a < na; ++a) { Fr(2 * a) = F(a).real(); Fr(2 * a + 1) = F(a).imag(); }
                    // Weak grid. The loop gain D dE/dV at infinite frequency is Lg / (Lg + Lmmc) times
                    // the controllers' proportional paths (about 1 +- 2 %). At 1 or above the model has no
                    // robust solution (any measurement delay makes it unstable);
                    // close to 1 every error is amplified by 1 / (1 - gain) and the step must shrink with it.
                    // Only at a steady-state start: from zero the controllers are far from their operating point in
                    // the first steps and the gain measured there says nothing about the grid.
                    if (k == 2 && itn == 0 && steadyStart) {
                        const Eigen::VectorXcd ev = (Dr * Jf).eigenvalues();
                        double gain = 0.0;
                        int worst = 0;
                        for (int q = 0; q < ev.size(); ++q) if (ev(q).real() > gain) { gain = ev(q).real(); worst = q / 2; }
                        const std::string wname = mmcInfos[static_cast<size_t>(act[std::min(worst, na - 1)])].name;
                        if (gain >= 0.99) {
                            std::ostringstream msg;
                            msg << "MMC '" << wname << "': the grid is too weak for this grid-following control. The voltage feed-forward "
                                "loop gain is " << gain << " (grid inductance against the converter's series inductance: "
                                << std::abs(D(std::min(worst, na - 1), std::min(worst, na - 1))) << ", times the proportional control paths); above 0.99 "
                                "the run does not hold, and at 1 the converter has no robust operating point (any measurement delay makes it unstable). "
                                "Use a stronger grid (lower impedance to the source), a smaller converter series impedance, "
                                "or lower proportional gains of the outer loops.";
                            throw std::runtime_error(msg.str());
                        }
                        const double dtReq = 5e-5 * (1.0 - gain) / 0.045;
                        if (cfg.dt > 1.3 * dtReq && cfg.weakGridSubsteps == 0) {
                            const int nSub = std::min(50, static_cast<int>(std::ceil(cfg.dt / dtReq - 1e-9)));
                            cout << "[DQsym] " << wname << ": weak grid, voltage feed-forward loop gain " << gain
                                << "; integrating with " << cfg.dt / nSub << " s (" << nSub << " sub-steps), results stored every "
                                << (cfg.outputStep > 0.0 ? cfg.outputStep : cfg.dt) << " s\n";
                            if (cfg.outputStep <= 0.0) cfg.outputStep = cfg.dt;
                            if (cfg.breakerFunction) {
                                const auto bf = cfg.breakerFunction;
                                cfg.breakerFunction = [bf, nSub](int kk, double tt) { return bf(kk / nSub, tt); };
                            }
                            cfg.dt /= nSub;
                            cfg.weakGridSubsteps = nSub;
                            dssState_ = DSSState{};
                            return runImpl(cfg);
                        }
                    }
                    const Eigen::MatrixXd JF = Eigen::MatrixXd::Identity(2 * na, 2 * na) - Dr * Jf;
                    const Eigen::VectorXd dV = JF.fullPivLu().solve(-Fr);
                    if (k < 4 && std::getenv("HARMONY_DQ_MMC_DEBUG"))
                        cout << "[DQsym MMC] k=" << k << " it " << itn << " V = " << V.transpose() << " Vfree = " << Vfree.transpose() << " E = " << Ecur.transpose()
                             << " Eold = " << Eold.transpose() << " F = " << F.transpose() << "\n dE/dV =\n" << Jf << "\n";
                    if (!dV.allFinite()) { V = VectorXcd::Constant(na, std::numeric_limits<double>::quiet_NaN()); break; }
                    for (int a = 0; a < na; ++a) V(a) += std::complex<double>(dV(2 * a), dV(2 * a + 1));
                    if (dV.norm() <= 1e-9 * std::max(1.0, V.norm())) break;
                }
                if (V.allFinite()) {
                    for (int a = 0; a < na; ++a) vg_dq_step[static_cast<size_t>(act[a])] = Eigen::Vector2d(V(a).real(), V(a).imag());
                    implicitFf = true;
                }
            }
        }
        // C: advance the controllers
        for (size_t i = 0; i < mmcInfos.size(); ++i) {
            const MmcStepInfo& info = mmcInfos[i];
            auto it = predStates.find(info.name);
            if (it != predStates.end())
                info.mmc->stepControllers(cfg.dt, it->second, vg_dq_step[i], vdcNow[i]);
            if (std::getenv("HARMONY_DQ_MMC_DEBUG") && (k < 3 || k % 500 == 0))
                cout << "[DQsym MMC] k=" << k << " " << info.name << " Vdc_terminal=" << vdcNow[i] << "\n";
        }
        if (implicitFf) ssm.buildInputVector(cfg.nKeep, predStates, u);   // the solved internal voltages act in this step
        // Zero start: the network is at rest before t_start and the sources are switched on at t_start, a step of
        // the source inputs. With the zero state (u(-1) = 0) the bilinear model would read the whole value in u(0)
        // as a step at t_start - dt/2 (first order in dt); as for a source step of the set-point events, the first
        // sample carries half of it (second order, energisation at t_start as in an EMT program). When the DC column
        // starts in its steady state (pre-charged MMC capacitors without presetOnly: DSSS solves its fixed point with
        // this u), that column keeps the full value.
        if (k == 0 && !cfg.initSteadyState && !resume) {
            const int c0 = (!dssState_.presetDc.empty() && !dssState_.presetOnly) ? 1 : 0;
            for (const auto& g : ssm.getInputGroups())
                if (!g.isVirtual && g.dqsymStartCol >= 0 && g.dqsymStartCol + g.dqsymCols <= u.rows() && c0 < u.cols())
                    u.block(g.dqsymStartCol, c0, g.dqsymCols, u.cols() - c0) *= 0.5;
        }
        timer.lap(StepTimer::MmcControllers);

        dssState_.want_pre = store;
        MatrixXcd y = DSSS(dssState_, AdC, BdC, CdC, DdC,
            cfg.swOnRes, cfg.swOffRes, cfg.swType, brkVec,
            u, xo, cfg.dt, cfg.f);
        dssState_.want_pre = true;
        timer.lap(StepTimer::Network);
        // Exported values (output buses, signals file) at the step's own time t_k: the consistent output
        // y(t_k) = Cd w(k) + Dd u(k), with the same u in the bus-voltage probes.
        const bool usePre = dssState_.y_pre.rows() == y.rows() && dssState_.y_pre.cols() == y.cols();
        const MatrixXcd uExp = store ? u : MatrixXcd();
        const MatrixXcd yExp = !store ? MatrixXcd() : usePre ? MatrixXcd(dssState_.y_pre) : y;
        // coupling_order 2: implicit plant-network coupling. The bilinear (Tustin) form of the
        // network is w(k+1) = Ad w(k) + Bd u(k), y(k+1) = Cd w(k+1) + Dd u(k+1); the step above uses one u for both,
        // so a plant's Norton source of step k reaches the output only at step k+1: a one-step delay in the
        // plant-network loop, first order in dt (it damps the WT3 stator-flux transient in proportion to the step:
        // ripple 50 ms after the voltage step 0.044 MW at 100 us, 0.213 at 20 us, 0.284 at 2 us). Here the state
        // keeps the source of the last step (the u it was advanced with) and the output takes this step's source,
        // which is the plant's response to this step's voltage, J(V): V = V0 + Z (J(V) - J_old), Z = probe . Dd,
        // solved by fixed-point iteration on trial plant steps (0.285, 0.293, 0.2935 MW at 100, 20 and 5 us). The
        // next step's input carries J(V), so the state is advanced with it there. Without nonlinear switches only.
        bool implicitDone = false;
        if (cfg.couplingOrder == 2 && !injectors.empty() && u.cols() >= 2 && !(cfg.swType.array() != 0).any()) {
            const int ni = static_cast<int>(injectors.size());
            if (!cpl.valid || cpl.brk.size() != brkVec.size() || !(cpl.brk.array() == brkVec.array()).all()) {
                cpl = CouplingCache{};
                cpl.brk = brkVec;
                cpl.row.assign(static_cast<size_t>(ni), -1);
                for (int j = 0; j < ni; ++j) {
                    if (!injectors[static_cast<size_t>(j)].elem->dqInjectionHasTrial()) continue;
                    for (const auto& g : ssm.getInputGroups())
                        if (g.element == injectors[static_cast<size_t>(j)].elem) { cpl.row[static_cast<size_t>(j)] = g.dqsymStartCol; break; }
                }
                cpl.Sy.assign(static_cast<size_t>(ni), VectorXcd());
                cpl.Z = MatrixXcd::Zero(ni, ni);
                for (int m = 0; m < ni; ++m) {
                    const int r = cpl.row[static_cast<size_t>(m)];
                    if (r < 0 || r >= dssState_.Bds.cols()) continue;
                    cpl.Sy[static_cast<size_t>(m)] = dssState_.Dds.col(r);
                    for (int j = 0; j < ni; ++j) {
                        const Injector& ij = injectors[static_cast<size_t>(j)];
                        if (ij.Cs.rows() == 0 || ij.Cs.cols() != cpl.Sy[static_cast<size_t>(m)].size()) continue;
                        cpl.Z(j, m) = (ij.Cs.row(0) * cpl.Sy[static_cast<size_t>(m)])(0) + ij.Ds(0, r);
                    }
                }
                cpl.valid = true;
            }
            VectorXcd V0(ni), Jold(ni), dJ = VectorXcd::Zero(ni);
            for (int j = 0; j < ni; ++j) {
                const Injector& ij = injectors[static_cast<size_t>(j)];
                const MatrixXcd v = ij.Cs * y + ij.Ds * u;
                V0(j) = v.cols() > 1 ? v(0, 1) : std::complex<double>(0.0, 0.0);
                const int r = cpl.row[static_cast<size_t>(j)];
                Jold(j) = r >= 0 ? u(r, 1) : std::complex<double>(0.0, 0.0);
            }
            VectorXcd V = V0;
            for (int it = 0; it < 8; ++it) {
                VectorXcd dJn = VectorXcd::Zero(ni);
                for (int j = 0; j < ni; ++j)
                    if (cpl.row[static_cast<size_t>(j)] >= 0)
                        dJn(j) = injectors[static_cast<size_t>(j)].elem->dqInjectionTrial(cfg.dt, V(j)) - Jold(j);
                const VectorXcd Vn = V0 + cpl.Z * dJn;
                const double chg = (Vn - V).norm();
                V = Vn;
                dJ = dJn;
                if (!V.allFinite()) break;
                if (chg <= 1e-10 * std::max(1.0, V.norm())) break;
            }
            if (V.allFinite() && dJ.allFinite()) {
                for (int m = 0; m < ni; ++m) {
                    const int r = cpl.row[static_cast<size_t>(m)];
                    if (r < 0 || dJ(m) == std::complex<double>(0.0, 0.0)) continue;
                    y.col(1) += cpl.Sy[static_cast<size_t>(m)] * dJ(m);
                    u(r, 1) += dJ(m);
                }
                implicitDone = true;
            }
        }
        timer.lap(StepTimer::Coupling);
        if (store && cfg.storeHistory) result.xHist[ks] = y;
        netStepped = true;

        for (auto& in : injectors) {
            const MatrixXcd v = in.Cs * y + in.Ds * u;
            const std::complex<double> V = (v.cols() > 1) ? v(0, 1) : std::complex<double>(0.0, 0.0);
            // current the network carries in this step (implicit coupling: the plant's own current after the step)
            std::complex<double> Inet = implicitDone && in.elem->dqInjectionHasTrial() ? std::complex<double>() : in.elem->dqTerminalCurrentAt(V);
            if (in.CsDc.rows() == 3 && y.rows() == in.CsDc.cols() && u.cols() >= 1) {
                in.elem->dqInjectionSetDcVoltage((in.CsDc * y.col(0) + in.DsDc * u.col(0))(2).real());
            }
            in.elem->dqInjectionStep(cfg.dt, V);
            if (implicitDone && in.elem->dqInjectionHasTrial()) Inet = in.elem->dqTerminalCurrentAt(V);
            {
                // Stop when a plant or machine has left every operating range (loss of
                // synchronism, collapse) instead of filling the results with NaN.
                const std::complex<double> In = in.elem->dqTerminalCurrent();
                if (!std::isfinite(In.real()) || !std::isfinite(In.imag()) || !std::isfinite(V.real()) || !std::isfinite(V.imag())) {
                    std::ostringstream msg;
                    msg << "'" << in.name << "': the state is no longer finite at t = " << t
                        << " s (the device lost its operating point, e.g. loss of synchronism or voltage collapse). "
                           "Check the operating point (dispatch, ratings) and the controls; "
                           "the results up to this time show how it diverged.";
                    throw std::runtime_error(msg.str());
                }
            }
            if (!store) continue;
            auto& h = result.injectionHist[in.name];
            h(0, ks) = V.real(); h(1, ks) = V.imag(); h(2, ks) = Inet.real(); h(3, ks) = Inet.imag();
            // Plant state and input history for snapshot linearization at any t*.
            const Eigen::VectorXd xs = in.elem->dqSnapshotState();
            const Eigen::VectorXd us = in.elem->dqSnapshotInput();
            if (xs.size() > 0 && us.size() > 0) {
                auto& X = result.stateHist[in.name];
                auto& U = result.inputHist[in.name];
                if (X.rows() != xs.size() || X.cols() != Ns) X = Eigen::MatrixXd::Zero(xs.size(), Ns);
                if (U.rows() != us.size() || U.cols() != Ns) U = Eigen::MatrixXd::Zero(us.size(), Ns);
                X.col(ks) = xs;
                U.col(ks) = us;
            }
        }
        timer.lap(StepTimer::Devices);

        for (const auto& pe : plantExtracts) {
            if (pe.startRow < 0) continue;
            auto& groups = elementStates[pe.name];
            if (static_cast<int>(groups.size()) != pe.nStateGroups)
                groups.assign(pe.nStateGroups, MatrixXcd::Zero(3, cfg.nKeep));
            for (int g = 0; g < pe.nStateGroups; ++g)
                groups[g] = y.block(pe.startRow + 3 * g, 0, 3, cfg.nKeep);
        }

        for (size_t i = 0; i < mmcInfos.size(); ++i) {
            const MmcStepInfo& info = mmcInfos[i];
            if (!elementStates.count(info.name) || !result.stateHist.count(info.name))
                continue;

            const int nFull = info.mmc->getNumberOfInternalStates();
            Eigen::VectorXd x = Eigen::VectorXd::Zero(nFull);
            const int n_ctrl = nFull - 12;
            if (n_ctrl > 0 && info.mmc->x_ctrl_dqsym_.size() == n_ctrl)
                x.head(n_ctrl) = info.mmc->x_ctrl_dqsym_;
            info.mmc->fillPlantFromHarmonics(x, elementStates[info.name]);
            if (store) result.stateHist[info.name].col(ks) = x;

            const auto& groups = elementStates[info.name];
            double Vdc_meas = 0.0;
            if (groups.size() >= 4 && groups[3].rows() > 2 && groups[3].cols() > 0)
                Vdc_meas = 2.0 * groups[3](2, 0).real();
            const Eigen::Vector2d& Vg = vg_dq_step[i];
            // inputs of the dq model (snapshot linearization): DC terminal voltage, grid voltage in the model frame
            if (store) result.inputHist[info.name].col(ks) << (std::isfinite(vdc_step[i]) ? vdc_step[i] : info.mmc->getVdc()), Vg(0), -Vg(1);
            // DC terminal voltage and zero-sequence arm current at t_0 from the consistent output y(t_0) = Cd w(0) + Dd u(0)
            // (yExp): the returned y pairs the next state with this step's input, which is not a voltage of the
            // network once the terminal voltage depends on the converter's internal voltage (a node without
            // capacitance, its inductor currents constrained).
            const MatrixXcd& yStart = (yExp.rows() == y.rows() && yExp.cols() == y.cols()) ? yExp : y;
            double vtermNow = info.mmc->getVdc();
            if (k == 0 && info.CsDc.rows() == 3 && yStart.rows() == info.CsDc.cols() && u.cols() >= 1)
                vtermNow = (info.CsDc * yStart.col(0) + info.DsDc * u.col(0))(2).real();
            const double iszStart = (info.stateStartRow >= 0 && info.stateStartRow + 5 < yStart.rows())
                ? yStart(info.stateStartRow + 5, 0).real() : (groups.size() >= 2 ? groups[1](2, 0).real() : 0.0);
            if (k == 0 && cfg.initSteadyState && !resume && cfg.dcBalancePass < 4 && !info.dcSourceAtBus
                && !info.mmc->controlsDcVoltage() && !info.mmc->hasDcDroop() && !info.mmc->hasGfm() && anyDcVoltageHolder) {
                const auto vt = cfg.dcTerminalVoltage.find(info.name);
                const double used = vt != cfg.dcTerminalVoltage.end() ? vt->second : info.mmc->getVdc();
                if (std::abs(vtermNow - used) > 1e-4 * std::max(1.0, std::abs(info.mmc->getVdc()))) {
                    cfg.dcTerminalVoltage[info.name] = vtermNow;
                    dcBalanceRedo = true;
                }
            }
            if (k == 0 && cfg.initSteadyState && !resume && cfg.dcBalancePass < 4
                && info.mmc->controlsDcVoltage() && !info.dcSourceAtBus && !info.mmc->hasGfm() && groups.size() >= 2) {
                // The DC side is solved in the first step. The DC-voltage holder's AC power must
                // match what its DC terminals take (converter and DC line losses); otherwise the AC sources
                // (generators) start with a power mismatch and drift. Repeat the start with that power.
                const double vterm = vtermNow;
                const double isz = iszStart;
                const Eigen::Vector2d vop = info.mmc->operatingGridVoltageDq();
                const double Pset = info.mmc->getP();
                const double I = (2.0 / 3.0) * std::hypot(Pset, info.mmc->getQ()) / std::max(1.0, vop.norm());
                const double loss = 1.5 * info.mmc->acSeriesImpedance(cfg.omega).real() * I * I + 6.0 * info.mmc->armResistance() * isz * isz;
                const double Pneed = 3.0 * isz * vterm - loss;
                if (std::abs(Pneed - Pset) > 2e-4 * std::max(std::abs(Pset), 1e6)) {
                    cfg.dcHolderPower[info.name] = Pneed;
                    dcBalanceRedo = true;
                }
            }
            if (std::getenv("HARMONY_DQ_MMC_DEBUG") && (k < 40 || k % (std::getenv("HARMONY_DQ_MMC_EVERY") ? std::atoi(std::getenv("HARMONY_DQ_MMC_EVERY")) : 500) == 0))
                cout << "[DQsym MMC] k=" << k << " " << info.name << " Vdc=" << Vdc_meas << " Vg=" << Vg.transpose()
                     << " iS_z=" << groups[1](2, 0).real() << " iD=" << groups[0](0, 1)
                     << " |iS2|=" << (groups[1].cols() > 2 ? std::abs(groups[1](1, 2)) : 0.0)
                     << " |vCS2|=" << (groups[3].cols() > 2 ? std::abs(groups[3](1, 2)) : 0.0)
                     << " |vCD1|=" << (groups[2].cols() > 1 ? std::abs(groups[2](0, 1)) : 0.0) << "\n";
        }
        timer.lap(StepTimer::States);
        if (k == 0 && dcBalanceRedo) {
            ++cfg.dcBalancePass;
            for (const auto& [name, P] : cfg.dcHolderPower)
                cout << "[DQsym] " << name << ": AC power from the solved DC side " << P << " W; start power flow repeated\n";
            dssState_ = DSSState{};
            return runImpl(cfg);
        }
        if (k == 0 && cfg.operatingPointOnly) {
            // operating point only: the first step solved the DC side (losses), nothing is integrated further
            result.time.clear();
            result_ = std::move(result);
            return result_;
        }

        for (int gi = 0; store && cfg.storeHistory && gi < nAbc; ++gi) {
            dqn2abc_group_into(yExp, abcGroupIdx[static_cast<size_t>(gi)], theta, abcOne);
            result.DSSabcHist[static_cast<size_t>(gi)].row(ks) = abcOne.transpose();
        }
        if (store && !signalProbes.empty()) {   // named signals, written as the run advances
            if (!signalsOut.is_open()) {
                signalsPath = std::filesystem::path(cfg.signalsFile).has_parent_path()
                    ? cfg.signalsFile : harmony_output::file(cfg.signalsFile);
                if (std::filesystem::path(signalsPath).has_parent_path())
                    std::filesystem::create_directories(std::filesystem::path(signalsPath).parent_path());
                signalsOut.open(signalsPath);
                if (!signalsOut)
                    throw std::runtime_error("[DQsym] cannot write " + signalsPath);
                signalsOut << "t";
                for (const auto& p : signalProbes)
                    for (const auto& n : p.names) signalsOut << "," << n;
                signalsOut << "\n" << std::setprecision(10);
            }
            signalsOut << t;
            for (const auto& p : signalProbes) {
                if (p.group >= 0) {
                    dqn2abc_group_into(yExp, p.group, theta, abcOne);
                    if (p.dc) signalsOut << "," << abcOne(0);
                    else signalsOut << "," << abcOne(0) << "," << abcOne(1) << "," << abcOne(2);
                    continue;
                }
                const MatrixXcd v = p.Cs * yExp + p.Ds * uExp;
                if (p.dc) { signalsOut << "," << v(2, 0).real(); continue; }
                dqn2abc_group_into(v, 0, theta, abcOne);
                signalsOut << "," << abcOne(0) << "," << abcOne(1) << "," << abcOne(2);
            }
            signalsOut << "\n";
            if (ks % 1000 == 999) signalsOut.flush();
        }
        timer.lap(StepTimer::Output);
    }
    if (signalsOut.is_open()) {
        signalsOut.close();
        cout << "[DQsym] Wrote " << signalsPath << " (" << Ns << " rows)\n";
    }

    cout << "Simulation completed with " << N << " steps and "
        << nAbc << " abc groups.\n";

    result_ = std::move(result);   // the history is kept once, not copied
    hasRun_ = true;
    timer.lap(StepTimer::Finish);
    timer.report(N);
    return result_;
}



// ===================================================================
//  Results
// ===================================================================
