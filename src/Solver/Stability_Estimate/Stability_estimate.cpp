/**
 * @file Stability_estimate.cpp
 * @brief MIMO impedance-based stability assessment via unified MNA.
 *
 * All port dimensions are derived at runtime from Bus::getPinNumber(), so
 * the implementation handles 1-pin (DC scalar), 2-pin (dq AC) and 3-pin
 * (abc AC) buses without any hard-coded dimension assumptions.
 */
#include <chrono>
#include <exception>
#include <mutex>
#include <atomic>
#include <thread>
#include "Stability_estimate.h"
#include <Eigen/SparseLU>
#include <Eigen/Eigenvalues>

#include "network/network.h"
#include "Elements/Element.h"
#include "Elements/Converter/Converter.h"
#include "Elements/Dynamic_device.h"
#include "Elements/RES/RES_base.h"
#include "Elements/Source/AC_source.h"
#include "Solver/State_Space_Model/State_Space_Model.h"
#include "network/Bus.h"
#include "ui/Visualization.h"
#include "core/Output_paths.h"
#include "Solver/State_Space_Model/State_Space_Model.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <functional>
#include <map>
#include <tuple>
#include <unordered_set>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <set>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// ─────────────────────────────────────────────────────────────────────────────
// Helpers
// ─────────────────────────────────────────────────────────────────────────────

/// True if the bus location string starts with the given prefix (case-insensitive).
static bool locStartsWith(Bus* bus, const char* prefix) {
    std::string loc = bus->getBusLocation();
    std::string pre(prefix);
    if (loc.size() < pre.size()) return false;
    for (size_t i = 0; i < pre.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(loc[i])) !=
            std::tolower(static_cast<unsigned char>(pre[i]))) return false;
    return true;
}

/// True if the string @p s starts with @p prefix (case-insensitive).
static bool strStartsWith(const std::string& s, const char* prefix) {
    std::string pre(prefix);
    if (s.size() < pre.size()) return false;
    for (size_t i = 0; i < pre.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) !=
            std::tolower(static_cast<unsigned char>(pre[i]))) return false;
    return true;
}

/// Number of solves whose matrix was non-finite (replaced by 1e-12 I below). The studies read it before
/// and after their sweeps and warn: such a result is not a result of the model.
static std::atomic<long> g_nonfiniteSolves{ 0 };

/// Solve A X = B. Ridge only if A is singular or non-finite (ideal source).
static MatrixXcd solveRegularized(const MatrixXcd& A, const MatrixXcd& B)
{
    if (A.size() == 0)
        throw std::runtime_error("solveRegularized: empty matrix.");
    if (A.rows() != A.cols())
        throw std::runtime_error("solveRegularized: A must be square.");
    if (B.rows() != A.rows())
        throw std::runtime_error("solveRegularized: right-hand side row mismatch.");
    MatrixXcd Ause = A;
    if (!Ause.allFinite()) {
        ++g_nonfiniteSolves;
        Ause = MatrixXcd::Identity(A.rows(), A.cols()) * 1e-12;
    }
    Eigen::FullPivLU<MatrixXcd> lu(Ause);
    if (!lu.isInvertible()) {
        Ause += MatrixXcd::Identity(Ause.rows(), Ause.cols()) * 1e-12;
        lu.compute(Ause);
    }
    return lu.solve(B);
}

/// Invert Y via LU solve against I (never form Y.inverse() explicitly).
static MatrixXcd invertRegularized(const MatrixXcd& Y)
{
    return solveRegularized(Y, MatrixXcd::Identity(Y.rows(), Y.cols()));
}

/// H = Yn · Yeq^{-1} by solving Yeq^T H^T = Yn^T.
static MatrixXcd mulRightInverse(const MatrixXcd& Yn, const MatrixXcd& Yeq)
{
    return solveRegularized(Yeq.transpose(), Yn.transpose()).transpose();
}

// ─────────────────────────────────────────────────────────────────────────────
// Per-cut evaluation cache
//
// Within one network cut (one frequency) the same element Y and the same
// passive port matrix are needed several times: for H and Zin, for each
// non-main converter, for the DC closing admittance. A CutCacheScope (opened by
// compute_cut_admittances and the sweep writers) memoises them; outside a
// scope nothing is cached, so results never go stale between calls.
// ─────────────────────────────────────────────────────────────────────────────
namespace {

struct CutCache {
    int depth = 0;
    std::map<std::tuple<const Element*, bool, double>,
             std::vector<std::vector<std::complex<double>>>> elementY;
    std::map<std::tuple<const SubNetwork*, bool, bool, bool, int, double>, MatrixXcd> portY;
    void clear() { elementY.clear(); portY.clear(); }
};

CutCache& cutCache() {
    // per thread: the exact count evaluates frequency points in parallel
    thread_local CutCache cache;
    return cache;
}

// Per-thread results of the last general cut (were members; the count runs in parallel).
thread_local double tl_last_rest_arg = 0.0;   ///< arg det of the eliminated (internal) nodal blocks
thread_local double tl_last_rest_log = 0.0;   ///< log |det| of the same blocks
thread_local bool tl_last_rest_valid = false;
thread_local bool tl_count_worker = false;    ///< worker thread of the count: leaves cut_labels_ alone

struct CutCacheScope {
    CutCacheScope() { ++cutCache().depth; }
    ~CutCacheScope() {
        if (--cutCache().depth == 0)
            cutCache().clear();
    }
    CutCacheScope(const CutCacheScope&) = delete;
    CutCacheScope& operator=(const CutCacheScope&) = delete;
};

std::vector<std::vector<std::complex<double>>> cachedElementY(Element* elem, double frequency, bool abc)
{
    CutCache& cache = cutCache();
    if (cache.depth == 0)
        return abc ? elem->compute_y_parameters_abc(frequency) : elem->compute_y_parameters(frequency);
    const auto key = std::make_tuple(static_cast<const Element*>(elem), abc, frequency);
    auto it = cache.elementY.find(key);
    if (it == cache.elementY.end())
        it = cache.elementY.emplace(key, abc ? elem->compute_y_parameters_abc(frequency)
                                             : elem->compute_y_parameters(frequency)).first;
    return it->second;
}

} // namespace

static std::complex<double> yAt(const std::vector<std::vector<std::complex<double>>>& Ye, int r, int c)
{
    if (r < 0 || c < 0 || r >= static_cast<int>(Ye.size()))
        return { 0.0, 0.0 };
    if (Ye[static_cast<size_t>(r)].empty() || c >= static_cast<int>(Ye[static_cast<size_t>(r)].size()))
        return { 0.0, 0.0 };
    return Ye[static_cast<size_t>(r)][static_cast<size_t>(c)];
}

// ─────────────────────────────────────────────────────────────────────────────
// add_areas / print_summary
// ─────────────────────────────────────────────────────────────────────────────

void StabilityEstimate::add_areas(Network* net) {
    if (net->is_area_empty())
        net->add_areas();
    ac_grid_names = net->get_ac_grid_names();
    dc_grid_names = net->get_dc_grid_names();
    ac_grids      = net->get_ac_grids();
    dc_grids      = net->get_dc_grids();
    converters    = net->get_converters();
}

void StabilityEstimate::print_summary() const {
    std::cout << "\n--- Stability assessment areas ---\n";
    std::cout << "AC grids: " << ac_grids.size()
              << ", DC grids: " << dc_grids.size()
              << ", converters: " << converters.size() << "\n";
    for (const auto& [name, sub] : ac_grids)  { (void)name; if (sub) sub->printInfo(); }
    for (const auto& [name, sub] : dc_grids)  { (void)name; if (sub) sub->printInfo(); }
}

// Network frequency of the Park transformation of a sub-network [Hz]: the omega_0 its elements use in
// Element::compute_y_parameters (set by the JSON builder; default 50 Hz).
static double parkF0Hz(const SubNetwork* subnet) {
    for (const auto& [name, elem] : subnet->getElements())
        if (elem) return elem->nominalAngularFrequency() / (2.0 * M_PI);
    return 50.0;
}

// ─────────────────────────────────────────────────────────────────────────────
// assemblePassivePortY
//
// Implements adjusted MNA eq. (2) of Lekic et al. (CIGRE 2026):
//
//   [ Y_ii  -I   Y_iv ] [ V_i ]   [ 0  ]
//   [ I      0    0   ] [ I_i ] = [ V1 ]
//   [ Y_vi   0   Y_vv ] [ V   ]   [ 0  ]
//
// Excites each output port pin with 1 V (others 0) and reads currents.
// Converters are skipped during element stamping.
// ─────────────────────────────────────────────────────────────────────────────

/// @p inject (current sources into buses, pins_per_port entries each) with @p portCurrent: the port currents they
/// cause with every port at zero voltage, so that I = Y V + portCurrent.
static MatrixXcd assemblePassivePortY(
        SubNetwork* subnet, double frequency, int pins_per_port, bool abc_y,
        const std::unordered_map<Bus*, VectorXcd>* inject = nullptr, VectorXcd* portCurrent = nullptr)
{
    // Ports in bus-name order (deterministic; the multi-cut assembly relies on the same order).
    const std::map<std::string, Bus*> output_buses(subnet->getOutputs().begin(), subnet->getOutputs().end());

    int pos = 0;
    std::unordered_map<Bus*, int> bus_pos;
    std::unordered_map<Bus*, int> bus_cur_pos;

    for (auto& [bname, bus] : output_buses) {
        bus_pos[bus]     = pos;  pos += pins_per_port;
        bus_cur_pos[bus] = pos;  pos += pins_per_port;
    }

    for (const auto& [bname, bus] : subnet->getBuses()) {
        if (bus->isGround()) continue;
        if (bus_pos.find(bus) == bus_pos.end()) {
            bus_pos[bus] = pos;
            pos += pins_per_port;
        }
    }

    Eigen::MatrixXcd Y = Eigen::MatrixXcd::Zero(pos, pos);
    Eigen::VectorXcd z = Eigen::VectorXcd::Zero(pos);

    std::unordered_set<Element*> done;
    for (const auto& [bname, bus] : subnet->getBuses()) {
        for (Element* elem : bus->getConnectedElements()) {
            if (!elem || dynamic_cast<Converter*>(elem) || dynamic_cast<RES_base*>(elem) || done.count(elem))
                continue;
            const auto& econn = elem->getConnections();
            if (econn.find(bus) == econn.end() || bus->isGround()) continue;

            Bus* other = elem->getOtherBus(bus);
            std::vector<std::vector<std::complex<double>>> Ye = cachedElementY(elem, frequency, abc_y);

            int bp = bus_pos.at(bus);
            int t  = econn.at(bus) - 1;
            int to = 1 - t;
            int p  = pins_per_port;
            if (abc_y && p == 3 && Ye.size() == 2 && Ye[0].size() == 2) {
                // 1-pin AC element in an abc stamp: the same admittance in each phase (as its dq form, apply_park_A0)
                std::vector<std::vector<std::complex<double>>> E(6, std::vector<std::complex<double>>(6, { 0.0, 0.0 }));
                for (int a = 0; a < 2; ++a)
                    for (int b = 0; b < 2; ++b)
                        for (int ph = 0; ph < 3; ++ph) E[static_cast<size_t>(3 * a + ph)][static_cast<size_t>(3 * b + ph)] = Ye[static_cast<size_t>(a)][static_cast<size_t>(b)];
                Ye = std::move(E);
            }

            for (int i = 0; i < p; ++i) {
                for (int j = 0; j < p; ++j) {
                    Y(bp + i, bp + j) += yAt(Ye, t * p + i, t * p + j);
                    if (other && !other->isGround()) {
                        int op = bus_pos.at(other);
                        Y(bp + i, op + j) += yAt(Ye, t  * p + i, to * p + j);
                        Y(op + i, bp + j) += yAt(Ye, to * p + i, t  * p + j);
                        Y(op + i, op + j) += yAt(Ye, to * p + i, to * p + j);
                    }
                }
            }
            done.insert(elem);
        }
    }

    for (auto& [bname, bus] : output_buses) {
        int bp = bus_pos.at(bus);
        int cp = bus_cur_pos.at(bus);
        for (int i = 0; i < pins_per_port; ++i) {
            Y(bp + i, cp + i) = -1.0;
            Y(cp + i, bp + i) =  1.0;
        }
    }

    int total_out_pins = static_cast<int>(output_buses.size()) * pins_per_port;
    MatrixXcd Y_params = MatrixXcd::Zero(total_out_pins, total_out_pins);
    if (inject && portCurrent) {
        for (const auto& [bus, cur] : *inject)
            if (bus && !bus->isGround() && bus_pos.count(bus)) z.segment(bus_pos.at(bus), pins_per_port) += cur;
        const VectorXcd sol = Y.partialPivLu().solve(z);
        *portCurrent = VectorXcd::Zero(total_out_pins);
        int row = 0;
        for (auto& [bname, bus] : output_buses) {
            portCurrent->segment(row, pins_per_port) = sol.segment(bus_cur_pos.at(bus), pins_per_port);
            row += pins_per_port;
        }
        z.setZero();
    }

    // Sparse LU. Y is a network matrix (a few entries per row); a dense LU with column-by-column
    // solves takes 90 % of the exact Nyquist count of a large network (IEEE 118:
    // 30 ms per frequency point, 37 000 points). All port pins are solved as one right-hand side
    // matrix. The dense path below stays as the fallback when the sparse factorisation fails.
    {
        const Eigen::SparseMatrix<std::complex<double>> Ys = Y.sparseView(1.0, 0.0);
        Eigen::SparseLU<Eigen::SparseMatrix<std::complex<double>>, Eigen::COLAMDOrdering<int>> slu;
        slu.analyzePattern(Ys);
        slu.factorize(Ys);
        if (slu.info() == Eigen::Success) {
            MatrixXcd B = MatrixXcd::Zero(pos, total_out_pins);
            int c = 0;
            for (auto& [bname, bus] : output_buses) {
                const int cp = bus_cur_pos.at(bus);
                for (int i = 0; i < pins_per_port; ++i) B(cp + i, c++) = 1.0;
            }
            const MatrixXcd X = slu.solve(B);
            if (slu.info() == Eigen::Success && X.allFinite()) {
                int row_idx = 0;
                for (auto& [bname2, bus2] : output_buses) {
                    const int cp2 = bus_cur_pos.at(bus2);
                    Y_params.middleRows(row_idx, pins_per_port) = X.middleRows(cp2, pins_per_port);
                    row_idx += pins_per_port;
                }
                return Y_params;
            }
        }
    }

    // Factorise once; every port pin is just another right-hand side.
    const Eigen::PartialPivLU<MatrixXcd> lu(Y);
    int col_idx = 0;
    for (auto& [bname, bus] : output_buses) {
        int cp = bus_cur_pos.at(bus);
        for (int i = 0; i < pins_per_port; ++i) {
            z.setZero();
            z(cp + i) = std::complex<double>(1.0, 0.0);
            Eigen::VectorXcd sol = lu.solve(z);

            int row_idx = 0;
            for (auto& [bname2, bus2] : output_buses) {
                int cp2 = bus_cur_pos.at(bus2);
                for (int j = 0; j < pins_per_port; ++j)
                    Y_params(row_idx + j, col_idx) = sol(cp2 + j);
                row_idx += pins_per_port;
            }
            ++col_idx;
        }
    }

    return Y_params;
}

MatrixXcd StabilityEstimate::compute_equivalent_admittance_parameters_num(
        SubNetwork* subnet, double frequency) {
    // periodic linearisation: band 0 from the same assembled abc block as the sidebands of periodicDeviceStamp
    // (block A0, whatever park_per_component says), with their zero-sequence condition (see the 4-argument form)
    return compute_equivalent_admittance_parameters_num(
        subnet, frequency, park_per_component_ && !periodic_linearisation_, yeff_);
}

MatrixXcd StabilityEstimate::compute_equivalent_admittance_parameters_num(
        SubNetwork* subnet, double frequency, bool park_per_component) {
    return compute_equivalent_admittance_parameters_num(
        subnet, frequency, park_per_component, false);
}

/// Zero sequence open at every port of an abc port admittance (3 rows per port): Y - Y U (U^H Y U)^-1 U^H Y, U the
/// per-port zero-sequence vectors. The ports then carry no zero-sequence current and their zero-sequence voltage is
/// free, as at a converter (no zero sequence in its dq model; Yd or ungrounded valve winding). A port without a
/// zero-sequence path (U^H Y U ~ 0, e.g. behind a delta winding) is left as it is.
static MatrixXcd zeroSequenceOpen(const MatrixXcd& Y) {
    const int n = static_cast<int>(Y.rows()) / 3;
    if (n == 0 || Y.rows() != 3 * n || Y.cols() != Y.rows()) return Y;
    MatrixXcd U = MatrixXcd::Zero(3 * n, n);
    for (int p = 0; p < n; ++p) U.block(3 * p, p, 3, 1).setConstant(1.0 / std::sqrt(3.0));
    const MatrixXcd YU = Y * U, UY = U.adjoint() * Y, Y00 = U.adjoint() * YU;
    const double scale = std::max(Y.norm(), 1e-300);
    Eigen::JacobiSVD<MatrixXcd> svd(Y00);
    if (svd.singularValues().minCoeff() <= 1e-12 * scale)
        return Y;      // no zero-sequence path at a port (delta, isolated star): the zero sequence is decoupled
    return Y - YU * Y00.fullPivLu().solve(UY);
}

static MatrixXcd uncachedPortY(
        SubNetwork* subnet, double frequency, bool park_per_component, bool yeff, bool yeff_zero_open, int yeff_order) {
    const std::string nm = subnet->getName();
    const bool is_dc = strStartsWith(nm, "DC") || strStartsWith(nm, "dc");

    if (is_dc)
        return assemblePassivePortY(subnet, frequency, 1, false);

    if (!subnet->getTransformation())
        return assemblePassivePortY(subnet, frequency, 3, true);

    // AC + Park: Yeff and block A0 assemble abc Y; per-component stamps dq Y.
    const double f0 = parkF0Hz(subnet);
    if (yeff) {
        // Yeff = A0 - C- A0(w - 2 wo)^-1 C+ - C+ A0(w + 2 wo)^-1 C-. Per port pair the kernels give C- = u u^T c,
        // C+ = conj(u) conj(u)^T c', A0 = u conj(u)^T alpha + conj(u) u^T beta (u = [1, -j], u^T u = 0): C- A0^-1 C+
        // keeps only the beta part of A0(w - 2 wo), i.e. Y(w - wo), and C+ A0^-1 C- only Y(w + wo). Y at w -+ 3 wo and
        // every band beyond the first cancel exactly, so yeff_order > 1 is the order-1 result (yeff_order accepted,
        // nothing to add for a passive LTI grid). Y(w -+ wo) stands in for Y(w -+ 3 wo); for a reciprocal grid its
        // alpha is the transpose of its beta, so A0(w -+ 2 wo) stays invertible whenever the result exists.
        (void)yeff_order;
        MatrixXcd Y_m1 = assemblePassivePortY(subnet, frequency - f0, 3, true);
        MatrixXcd Y_p1 = assemblePassivePortY(subnet, frequency + f0, 3, true);
        if (yeff_zero_open) {   // no zero-sequence current at the ports (yeff_zero_sequence "open", the default)
            Y_m1 = zeroSequenceOpen(Y_m1);
            Y_p1 = zeroSequenceOpen(Y_p1);
        }
        const auto vm1 = matrixToVector(Y_m1), vp1 = matrixToVector(Y_p1);
        return vectorToMatrix(apply_park_Yeff(vm1, vm1, vp1, vp1));
    }

    if (park_per_component)
        return assemblePassivePortY(subnet, frequency, 2, false);

    // block A0. yeff_zero_open here only with periodic_linearisation (the caller decides): band 0 then has the
    // zero-sequence condition of the sidebands. The plain block A0 keeps the abc admittance as it is.
    MatrixXcd Y_minus = assemblePassivePortY(subnet, frequency - f0, 3, true);
    MatrixXcd Y_plus  = assemblePassivePortY(subnet, frequency + f0, 3, true);
    if (yeff_zero_open) {
        Y_minus = zeroSequenceOpen(Y_minus);
        Y_plus  = zeroSequenceOpen(Y_plus);
    }
    return vectorToMatrix(apply_park_A0(matrixToVector(Y_minus), matrixToVector(Y_plus)));
}

/// Device stamp of a device linearised about its periodic operating point, reduced onto band 0.
/// T over the bands k = -K..K (ports `sel` of the device's Y per band, the dq pair last; a converter's DC port is
/// entry 0): the device's harmonic transfer function in load convention, plus the grid's dq blocks (A0 on the
/// diagonal, C-+ beside it) and the DC area's admittance in the sidebands. Band 0 of the grid and of the DC area is
/// stamped by the cut itself, so the stamp is
///   S = T_00 - T_0s T_ss^-1 T_s0,   T_00 the device's block alone.
/// arg and log|.| of det(T_ss) are added to restArg, restLog (the determinant of the cut is that of the lifted system).
static MatrixXcd periodicDeviceStamp(const DynamicDevice* dev, const std::vector<int>& sel, bool converter,
        SubNetwork* acSub, SubNetwork* dcSub, double frequency, int K, bool zero_open, double& restArg, double& restLog) {
    const int m = static_cast<int>(sel.size()), nb = 2 * K + 1, o = m * K, ns = m * (nb - 1);
    const MatrixXcd H = dev->compute_y_parameters_hss(frequency, K);
    const int p = static_cast<int>(H.rows()) / nb;
    MatrixXcd T(m * nb, m * nb);
    for (int k = 0; k < nb; ++k)
        for (int l = 0; l < nb; ++l)
            for (int i = 0; i < m; ++i)
                for (int j = 0; j < m; ++j)   // generator convention: the AC rows of a converter, every row of a plant
                    T(k * m + i, l * m + j) = ((!converter || sel[static_cast<size_t>(i)] >= 1) ? -1.0 : 1.0)
                        * H(p * k + sel[static_cast<size_t>(i)], p * l + sel[static_cast<size_t>(j)]);
    const double f0 = acSub ? parkF0Hz(acSub) : 50.0;
    if (acSub) {
        std::vector<std::vector<std::vector<std::complex<double>>>> Y_abc;
        for (int j = -K; j <= K + 1; ++j) {
            MatrixXcd Y = assemblePassivePortY(acSub, frequency + (2.0 * j - 1.0) * f0, 3, true);
            if (zero_open) Y = zeroSequenceOpen(Y);
            Y_abc.push_back(matrixToVector(Y));
        }
        const MatrixXcd G = vectorToMatrix(park_lifted_grid(Y_abc, K));
        const int off = m - 2;
        for (int k = 0; k < nb; ++k)
            for (int l = 0; l < nb; ++l)
                if (!(k == K && l == K))
                    T.block(k * m + off, l * m + off, 2, 2) += G.block(2 * k, 2 * l, 2, 2);
    }
    if (dcSub && converter && sel[0] == 0)
        for (int k = 0; k < nb; ++k) {
            if (k == K) continue;
            double fk = frequency + 2.0 * (k - K) * f0;
            if (std::abs(fk) < 1e-6) fk = 1e-6;
            T(k * m, k * m) += assemblePassivePortY(dcSub, fk, 1, false)(0, 0);
        }
    MatrixXcd T0s(m, ns), Ts0(ns, m), Tss(ns, ns);
    auto idx = [&](int i) { return i < o ? i : i + m; };
    for (int i = 0; i < ns; ++i) {
        T0s.col(i) = T.block(o, idx(i), m, 1);
        Ts0.row(i) = T.block(idx(i), o, 1, m);
        for (int j = 0; j < ns; ++j) Tss(i, j) = T(idx(i), idx(j));
    }
    const Eigen::PartialPivLU<MatrixXcd> lu(Tss);
    const MatrixXcd& U = lu.matrixLU();
    double arg = 0.0, logAbs = 0.0;
    for (int i = 0; i < U.rows(); ++i) { arg += std::arg(U(i, i)); logAbs += std::log(std::max(std::abs(U(i, i)), 1e-300)); }
    if (lu.permutationP().determinant() < 0) arg += M_PI;
    restArg += arg;
    restLog += logAbs;
    return T.block(o, o, m, m) - T0s * lu.solve(Ts0);
}

StabilityEstimate::PeriodicOperatingPoint StabilityEstimate::solvePeriodicOperatingPoint(DynamicDevice* dev, int points) {
    using cd = std::complex<double>;
    if (!dev) throw std::invalid_argument("[solvePeriodicOperatingPoint] no device.");
    const std::string who = dev->getElementSymbol();
    if (!dev->supportsPeriodicLinearisation())
        throw std::runtime_error("periodic_operating_point: '" + who + "' has no periodic linearisation.");

    // the device's areas and bus
    auto areaOf = [&](const std::unordered_map<std::string, SubNetwork*>& grids) -> SubNetwork* {
        for (const auto& [bus, terminal] : dev->getConnections()) {
            (void)terminal;
            for (const auto& [name, sub] : grids) {
                if (!sub) continue;
                for (const auto& [bname, out] : sub->getOutputs())
                    if (out == bus) {
                        if (sub->getOutputs().size() != 1)
                            throw std::runtime_error("periodic_operating_point: '" + who + "' must be the only device of area '"
                                + name + "' (" + std::to_string(sub->getOutputs().size()) + " device buses).");
                        return sub;
                    }
            }
        }
        return nullptr;
    };
    SubNetwork* acSub = areaOf(ac_grids);
    SubNetwork* dcSub = areaOf(dc_grids);
    if (!acSub || !acSub->getTransformation())
        throw std::runtime_error("periodic_operating_point: '" + who + "' has no AC area in the dq frame.");
    const double f0 = parkF0Hz(acSub);

    // the AC sources of the area as current sources behind their series resistance (positive sequence, peak)
    const cd a = std::polar(1.0, 2.0 * M_PI / 3.0);
    std::unordered_map<Bus*, VectorXcd> inject;
    for (const auto& [name, elem] : acSub->getElements()) {
        auto* src = dynamic_cast<AC_source*>(elem);
        if (!src || src->getInputPins() != 3) continue;
        const MatrixXcd Ys = vectorToMatrix(elem->compute_y_parameters_abc(f0)).topLeftCorner(3, 3);
        Vector3cd E;
        E << 1.0, a * a, a;
        const VectorXcd cur = Ys * (std::polar(src->getVg(), src->angle()) * E);
        for (const auto& [bus, terminal] : elem->getConnections()) {
            if (!bus || bus->isGround()) continue;
            auto it = inject.emplace(bus, VectorXcd::Zero(3)).first;
            it->second += (terminal == 1 ? 1.0 : -1.0) * cur;
        }
    }
    if (inject.empty())
        throw std::runtime_error("periodic_operating_point: area '" + acSub->getName() + "' of '" + who + "' has no ac_source.");

    // grid at the bus: abc admittance at w0 (with the current of the sources) and at 3 w0, zero sequence as the cut
    VectorXcd Jabc;
    MatrixXcd Y1 = assemblePassivePortY(acSub, f0, 3, true, &inject, &Jabc);
    MatrixXcd Y3 = assemblePassivePortY(acSub, 3.0 * f0, 3, true);
    if (yeff_zero_open_) {
        const Vector3cd u = Vector3cd::Constant(1.0 / std::sqrt(3.0));
        const cd y00 = u.dot(Y1 * u);      // u^H Y u
        if (std::abs(y00) > 1e-12 * std::max(Y1.norm(), 1e-300)) Jabc -= Y1 * u * (u.dot(Jabc) / y00);
        Y1 = zeroSequenceOpen(Y1);
        Y3 = zeroSequenceOpen(Y3);
    }
    // Park kernels of makeParkKernels: v_abc = Re{KA^T v_dq e^{j w0 t}}, v_dq = (1/3)(KA e^{j w0 t} + KC e^{-j w0 t}) v_abc
    Matrix<cd, 2, 3> KA, KC;
    KA << 1.0, a * a, a, cd(0.0, -1.0), cd(0.0, -1.0) * a * a, cd(0.0, -1.0) * a;
    KC = KA.conjugate();
    // dq harmonics x = x0 + Re{X e^{j 2 w0 t}}: current into the grid
    //   i0 = G00 v0 + Re{G01 U} + Re{S0 e},   I = 2 G10 v0 + G11 U + S1 e
    const Matrix2d G00 = ((KC * Y1 * KA.transpose()) / 3.0).real();
    const Matrix2cd G01 = (KC * Y1 * KC.transpose()) / 6.0;
    const Matrix2cd G10 = (KA * Y1 * KA.transpose()) / 6.0;
    const Matrix2cd G11 = (KA * Y1 * KC.transpose() + KC * Y3 * KA.transpose()) / 6.0;
    const Vector2cd S0 = (KC * Jabc) / 3.0, S1 = (KA * Jabc) / 3.0;
    // ports [dc, d, q] of a converter, [d, q] of a plant
    const bool dc = dcSub != nullptr && dynamic_cast<Converter*>(static_cast<Element*>(dev)) != nullptr;
    const cd Ydc = dc ? assemblePassivePortY(dcSub, 2.0 * f0, 1, false)(0, 0) : cd(0.0);

    const Vector2d V0 = dev->periodicMeanVoltage();
    const double Vn = V0.norm();
    if (!(Vn > 0.0)) throw std::runtime_error("periodic_operating_point: '" + who + "' has no terminal voltage.");
    // unknowns (V): e Vn (re, im), Ud, Uq (re, im) and, with a DC area, Udc (re, im)
    const int n = dc ? 8 : 6;
    struct Currents { VectorXd mean; VectorXcd phasor; };
    auto residual = [&](const VectorXd& z, const Currents& c) {
        const cd e(z(0) / Vn, z(1) / Vn);
        const Vector2cd U(cd(z(2), z(3)), cd(z(4), z(5)));
        const Vector2d r0 = G00 * V0 + (G01 * U).real() + (S0 * e).real() - c.mean.tail(2);
        const Vector2cd r1 = 2.0 * (G10 * V0.cast<cd>()) + G11 * U + S1 * e - c.phasor.tail(2);
        VectorXd F(n);
        F.head(6) << r0, r1(0).real(), r1(0).imag(), r1(1).real(), r1(1).imag();
        if (dc) {       // DC row: current into the converter
            const cd rdc = Ydc * cd(z(6), z(7)) + c.phasor(0);
            F(6) = rdc.real(); F(7) = rdc.imag();
        }
        return F;
    };
    // first model of the converter: its mean current at the equilibrium, its admittance at 2 w0
    dev->setPeriodicInput(0.0, 0.0);
    dev->solvePeriodicOrbit(points);
    Currents eq;
    dev->periodicPortCurrent(eq.mean, eq.phasor);
    const int p = static_cast<int>(eq.mean.size());
    const MatrixXcd Yd = vectorToMatrix(static_cast<Element*>(dev)->compute_y_parameters(2.0 * f0));
    if ((p != 2 && p != 3) || Yd.rows() != p || (dc && p != 3))
        throw std::runtime_error("periodic_operating_point: '" + who + "' needs the ports [dc, d, q] or [d, q].");
    auto linear = [&](const VectorXd& z) {
        VectorXcd U = VectorXcd::Zero(p);
        if (dc) U(0) = cd(z(6), z(7));
        U(p - 2) = cd(z(2), z(3));
        U(p - 1) = cd(z(4), z(5));
        Currents c{ eq.mean, VectorXcd(Yd * U) };
        return residual(z, c);
    };
    const VectorXd F0 = linear(VectorXd::Zero(n));
    MatrixXd J(n, n);
    for (int k = 0; k < n; ++k) J.col(k) = linear(VectorXd::Unit(n, k)) - F0;
    VectorXd z = -J.fullPivLu().solve(F0);

    PeriodicOperatingPoint op;
    Currents cur;
    VectorXd F, zPrev, FPrev;
    double best = 1e300;
    int stalled = 0;
    const double In = std::max(eq.mean.tail(2).norm(), 1e-9);
    for (op.iterations = 1; op.iterations <= 40; ++op.iterations) {
        dev->setPeriodicInput(cd(z(2), z(3)), cd(z(4), z(5)), dc ? cd(z(6), z(7)) : cd(0.0));
        op.orbit_iterations = dev->solvePeriodicOrbit(points);
        dev->periodicPortCurrent(cur.mean, cur.phasor);
        F = residual(z, cur);
        if (zPrev.size()) {     // Broyden
            const VectorXd dz = z - zPrev;
            if (dz.squaredNorm() > 0.0) J += (F - FPrev - J * dz) * dz.transpose() / dz.squaredNorm();
        }
        const VectorXd step = -J.fullPivLu().solve(F);
        op.step = step.cwiseAbs().maxCoeff() / Vn;
        op.residual = F.norm() / In;
        // the orbit's Jacobians are finite differences: the steps settle at their noise
        stalled = (op.iterations >= 3 && op.step > 0.5 * best) ? stalled + 1 : 0;
        best = std::min(best, op.step);
        if (op.step < 1e-9 || stalled >= 2) break;
        zPrev = z; FPrev = F;
        z += step;
    }
    if (!(best < 1e-5) || !z.allFinite())
        throw std::runtime_error("periodic_operating_point: '" + who + "' did not converge (last step "
            + std::to_string(op.step) + " of the mean voltage).");
    op.source_scale = cd(z(0) / Vn, z(1) / Vn);
    op.Ud = cd(z(2), z(3)); op.Uq = cd(z(4), z(5)); op.Udc = dc ? cd(z(6), z(7)) : cd(0.0);
    op.Idc = p == 3 ? cur.phasor(0) : cd(0.0); op.Id = cur.phasor(p - 2); op.Iq = cur.phasor(p - 1);
    op.V0 = V0; op.I0 = cur.mean.tail(2);
    // space vector d - j q: the e^{-j 2 w0 t} part is the negative-sequence fundamental, the e^{+j 2 w0 t} part the
    // positive-sequence third harmonic
    const cd j(0.0, 1.0);
    op.v_neg = 0.5 * std::abs(op.Ud + j * op.Uq);
    op.v_3rd = 0.5 * std::abs(op.Ud - j * op.Uq);
    op.i_neg = 0.5 * std::abs(op.Id + j * op.Iq);
    return op;
}

MatrixXcd StabilityEstimate::compute_equivalent_admittance_parameters_num(
        SubNetwork* subnet, double frequency, bool park_per_component, bool yeff) {

    if (!subnet)
        throw std::invalid_argument("Null SubNetwork pointer.");

    // yeff_zero_sequence acts on Yeff and, with periodic_linearisation, on the block A0 of band 0 (the sidebands of
    // periodicDeviceStamp follow it too); the plain block A0 and the per-component dq stamps do not use it.
    const bool zero_open = yeff_zero_open_ && (yeff || periodic_linearisation_);
    CutCache& cache = cutCache();
    if (cache.depth == 0)
        return uncachedPortY(subnet, frequency, park_per_component, yeff, zero_open, yeff_order_);
    const auto key = std::make_tuple(static_cast<const SubNetwork*>(subnet), park_per_component, yeff, zero_open, yeff_order_, frequency);
    auto it = cache.portY.find(key);
    if (it == cache.portY.end())
        it = cache.portY.emplace(key, uncachedPortY(subnet, frequency, park_per_component, yeff, zero_open, yeff_order_)).first;
    return it->second;
}

// ─────────────────────────────────────────────────────────────────────────────
// computeConverterDcAdmittance
//
// Generalised eqs. (10)-(12) of Lekic et al. for arbitrary port sizes.
//
// The converter Y-matrix is partitioned as:
//   Y_conv = [ Y_dc   B  ]   (p_dc rows)
//            [  A    Y_dq ]  (p_ac rows)
//
// The passive AC-grid admittance Y_eq,AC is obtained via
// compute_equivalent_admittance_parameters_num.  Then:
//
//   Y_eq,conv = Y_dc + B · (Y_eq,AC − Y_dq)^{-1} · A        (eq. 12)
//
// which is a p_dc × p_dc matrix.
// ─────────────────────────────────────────────────────────────────────────────

MatrixXcd StabilityEstimate::computeConverterDcAdmittance(
        Converter* conv, SubNetwork* ac_subnet, double frequency) {

    // Identify AC and DC buses of the converter
    Bus* ac_bus = nullptr;
    Bus* dc_bus = nullptr;
    for (const auto& [bus, terminal] : conv->getConnections()) {
        if (!bus) continue;
        if (locStartsWith(bus, "AC") || locStartsWith(bus, "ac"))
            ac_bus = bus;
        else
            dc_bus = bus;
    }
    if (!ac_bus || !dc_bus)
        throw std::runtime_error("Converter missing AC or DC bus.");

    // Use 2 for dq-transformed AC subnets, otherwise use the physical pin count.
    // DC port is always 1 (scalar) in the current converter model.
    int p_ac = (ac_subnet && ac_subnet->getTransformation()) ? 2 : ac_bus->getPinNumber();
    int p_dc = 1;

    // Passive AC-grid multi-port admittance
    MatrixXcd Y_eq_AC = compute_equivalent_admittance_parameters_num(ac_subnet, frequency);

    // Converter Y-parameters  (p_dc + p_ac) × (p_dc + p_ac)
    MatrixXcd Yc = vectorToMatrix(cachedElementY(conv, frequency, false));
    if (!Yc.allFinite()) {
        return MatrixXcd::Zero(p_dc, p_dc);
    }
    if (Yc.rows() < p_dc + p_ac || Yc.cols() < p_dc + p_ac) {
        throw std::runtime_error("Converter Y-matrix is smaller than p_dc+p_ac.");
    }
    if (Y_eq_AC.rows() != p_ac || Y_eq_AC.cols() != p_ac) {
        throw std::runtime_error(
            "AC equivalent Y is " + std::to_string(Y_eq_AC.rows()) + "x"
            + std::to_string(Y_eq_AC.cols()) + ", expected " + std::to_string(p_ac)
            + "x" + std::to_string(p_ac) + ".");
    }

    MatrixXcd Y_dc = Yc.block(0,     0,     p_dc, p_dc);
    MatrixXcd B    = Yc.block(0,     p_dc,  p_dc, p_ac);
    MatrixXcd A    = Yc.block(p_dc,  0,     p_ac, p_dc);
    MatrixXcd Y_dq = Yc.block(p_dc,  p_dc,  p_ac, p_ac);

    return Y_dc + B * solveRegularized(Y_eq_AC - Y_dq, A);
}

// ─────────────────────────────────────────────────────────────────────────────
// compute_closing_admittance
//
// Implements eqs. (13)-(14) of Lekic et al.
//
// Partitions the DC multi-port Y-parameter matrix around the input port
// (the main-converter bus) and closes the remaining ports with Y_closing.
// With i2 = −Y_closing·v2 the Schur complement is
//
//   Y_eq = Y_11 − Y_12 · (Y_closing + Y_22)^{-1} · Y_21      (eq. 14)
//
// The admittance is returned directly so later steps do not invert Y→Z→Y.
// ─────────────────────────────────────────────────────────────────────────────

MatrixXcd StabilityEstimate::compute_closing_admittance(
        SubNetwork* sub, string& bus_name,
        MatrixXcd& Y_parameters, MatrixXcd& Y_closing) {

    const std::map<std::string, Bus*> outputs(sub->getOutputs().begin(), sub->getOutputs().end());
    int total_ports = static_cast<int>(outputs.size());

    // DC ports are always 1-pin (scalar) in the current converter model.
    int pins = 1;

    // Locate input port index
    int input_idx = -1;
    {
        int i = 0;
        for (const auto& [n, b] : outputs) {
            if (n == bus_name) { input_idx = i; break; }
            ++i;
        }
    }
    if (input_idx == -1)
        throw std::runtime_error("compute_closing_admittance: bus '" + bus_name + "' not found.");

    int N = total_ports - 1;   // number of other ports

    if (N == 0) {
        // Single converter: no other DC ports to terminate. Closing admittance
        // is the passive DC Y at this port.
        if (Y_parameters.size() == 0)
            throw std::runtime_error("compute_closing_admittance: empty DC Y-parameters.");
        return Y_parameters;
    }

    // Partition Y_parameters (total_ports×total_ports) around input_idx
    // (each entry represents a pins×pins block)
    int sz_in = pins;
    int sz_out = N * pins;

    MatrixXcd Y11 = MatrixXcd::Zero(sz_in,  sz_in);
    MatrixXcd Y12 = MatrixXcd::Zero(sz_in,  sz_out);
    MatrixXcd Y21 = MatrixXcd::Zero(sz_out, sz_in);
    MatrixXcd Y22 = MatrixXcd::Zero(sz_out, sz_out);

    // Fill Y12 row (input row, non-input cols)
    {
        int co = 0;
        for (int c = 0; c < total_ports; ++c) {
            if (c == input_idx) continue;
            Y12.block(0, co * pins, pins, pins) =
                Y_parameters.block(input_idx * pins, c * pins, pins, pins);
            ++co;
        }
    }
    // Fill Y21 col (input col, non-input rows) and Y22 (non-input rows/cols)
    int row_o = 0;
    for (int r = 0; r < total_ports; ++r) {
        if (r == input_idx) continue;
        Y21.block(row_o * pins, 0, pins, pins) =
            Y_parameters.block(r * pins, input_idx * pins, pins, pins);
        int col_o = 0;
        for (int c = 0; c < total_ports; ++c) {
            if (c == input_idx) continue;
            Y22.block(row_o * pins, col_o * pins, pins, pins) =
                Y_parameters.block(r * pins, c * pins, pins, pins);
            ++col_o;
        }
        ++row_o;
    }
    Y11 = Y_parameters.block(input_idx * pins, input_idx * pins, pins, pins);

    // Terminate other ports with Y_closing: i2 = -Y_closing·v2
    // Schur complement: Y_eq = Y11 - Y12·(Y_closing + Y22)^{-1}·Y21
    return Y11 - Y12 * solveRegularized(Y_closing + Y22, Y21);
}

static double logFrequency(double start_frequency, double end_frequency,
        int number_of_points, int p)
{
    const int n = std::max(number_of_points, 2);
    if (start_frequency <= 0.0 || end_frequency <= 0.0) {
        return start_frequency + p * (end_frequency - start_frequency) / (n - 1);
    }
    const double ratio = std::pow(end_frequency / start_frequency,
            static_cast<double>(p) / static_cast<double>(n - 1));
    return start_frequency * ratio;
}

static void writeComplexMatrixCsv(const std::string& path,
        int number_of_points, double start_frequency, double end_frequency,
        const std::function<MatrixXcd(double)>& eval)
{
    std::ofstream myfile(path);
    if (!myfile)
        throw std::runtime_error("cannot open " + path);
    harmony_output::applyCsvPrecision(myfile);
    const int n = std::max(number_of_points, 2);
    for (int p = 0; p < n; ++p) {
        const double frequency = logFrequency(start_frequency, end_frequency, n, p);
        MatrixXcd M = eval(frequency);
        myfile << frequency << ",";
        for (int i = 0; i < M.rows(); ++i)
            for (int j = 0; j < M.cols(); ++j)
                myfile << M(i, j).real() << "+1i*(" << M(i, j).imag() << "),";
        myfile << "\n";
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// General multi-location cut
//
// Nodes: one node per device bus of every passive area (AC: 2 dims in dq, 3 in abc;
// DC: 1). The passive areas give block-diagonal multi-port admittances over these
// nodes; every device stamps its full admittance in load convention. Tearing a device
// port gives the device a private terminal node. The torn system splits into the
// device side (components with a torn terminal) and the network side (components
// with the torn-from buses); each is reduced to its cut nodes by a Schur complement.
// For one device and a radial system this reproduces eqs. (12)-(14); H = Yn Yeq^{-1}
// and det(I + H) = 0 at the closed-loop poles for every cut.
// ─────────────────────────────────────────────────────────────────────────────

namespace {

std::string upperCopy(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

struct CutNode { int off = 0; int dims = 0; int area = -1; std::string label; };

struct CutDevice {
    std::string name;
    Element* elem = nullptr;
    bool converter = false;
    int acNode = -1, dcNode = -1;   // indices into the node list
    MatrixXcd S;                    // load-convention admittance, order [dc, ac] for converters
};

/// Union-find over node indices.
struct Dsu {
    std::vector<int> p;
    explicit Dsu(int n) : p(static_cast<size_t>(n)) { for (int i = 0; i < n; ++i) p[static_cast<size_t>(i)] = i; }
    int find(int x) { while (p[static_cast<size_t>(x)] != x) x = p[static_cast<size_t>(x)] = p[static_cast<size_t>(p[static_cast<size_t>(x)])]; return x; }
    void unite(int a, int b) { a = find(a); b = find(b); if (a != b) p[static_cast<size_t>(a)] = b; }
};

/// Schur complement of Y (over index list idx) onto the first nKeep entries of idx.
/// Arg and log|.| of det(M) from an LU factorisation (no overflow for large nodal matrices).
void argLogDet(const MatrixXcd& M, double& arg, double& logAbs) {
    arg = 0.0; logAbs = 0.0;
    if (M.size() == 0) return;
    Eigen::PartialPivLU<MatrixXcd> lu(M);
    const MatrixXcd& U = lu.matrixLU();
    for (int i = 0; i < U.rows(); ++i) { arg += std::arg(U(i, i)); logAbs += std::log(std::max(std::abs(U(i, i)), 1e-300)); }
    if (lu.permutationP().determinant() < 0) arg += M_PI;
    arg = std::remainder(arg, 2.0 * M_PI);
}

thread_local double g_reduce_rest_arg = 0.0;   ///< arg det(Y_rr) of the last reduceTo call
thread_local double g_reduce_rest_log = 0.0;   ///< log |det(Y_rr)| of the last reduceTo call

MatrixXcd reduceTo(const MatrixXcd& Yfull, const std::vector<int>& keep, const std::vector<int>& rest) {
    const int k = static_cast<int>(keep.size()), r = static_cast<int>(rest.size());
    MatrixXcd Ykk(k, k), Ykr(k, r), Yrk(r, k), Yrr(r, r);
    for (int i = 0; i < k; ++i) {
        for (int j = 0; j < k; ++j) Ykk(i, j) = Yfull(keep[static_cast<size_t>(i)], keep[static_cast<size_t>(j)]);
        for (int j = 0; j < r; ++j) Ykr(i, j) = Yfull(keep[static_cast<size_t>(i)], rest[static_cast<size_t>(j)]);
    }
    for (int i = 0; i < r; ++i) {
        for (int j = 0; j < k; ++j) Yrk(i, j) = Yfull(rest[static_cast<size_t>(i)], keep[static_cast<size_t>(j)]);
        for (int j = 0; j < r; ++j) Yrr(i, j) = Yfull(rest[static_cast<size_t>(i)], rest[static_cast<size_t>(j)]);
    }
    g_reduce_rest_arg = 0.0;
    g_reduce_rest_log = 0.0;
    if (r == 0) return Ykk;
    argLogDet(Yrr, g_reduce_rest_arg, g_reduce_rest_log);
    return Ykk - Ykr * solveRegularized(Yrr, Yrk);
}

} // namespace

std::string StabilityEstimate::cutStem(const std::string& converter_name, const std::string& location) {
    const std::string l = upperCopy(location);
    if (l == "CUTS" || l == "SYSTEM") return converter_name;
    return converter_name + "_" + location;
}

bool StabilityEstimate::compute_general_cut(const std::vector<CutPort>& cuts, double frequency,
        MatrixXcd& Yn, MatrixXcd& Yeq) {
    CutCacheScope cache_scope;
    std::vector<std::string> workerLabels;
    std::vector<std::string>& labels = tl_count_worker ? workerLabels : cut_labels_;
    labels.clear();

    // ── nodes: device buses of every passive area ────────────────────────────
    std::vector<CutNode> nodes;
    std::map<Bus*, int> busNode;
    std::vector<std::pair<SubNetwork*, std::vector<int>>> areas;   // area -> its nodes (port order)
    int n = 0;
    auto addAreas = [&](const std::unordered_map<std::string, SubNetwork*>& grids, bool dc) {
        const std::map<std::string, SubNetwork*> sorted(grids.begin(), grids.end());
        for (const auto& [name, sub] : sorted) {
            if (!sub || sub->getOutputs().empty()) continue;
            const int dims = dc ? 1 : (sub->getTransformation() ? 2 : 3);
            const std::map<std::string, Bus*> outs(sub->getOutputs().begin(), sub->getOutputs().end());
            std::vector<int> ids;
            for (const auto& [bname, bus] : outs) {
                if (busNode.count(bus)) {
                    // a bus that is an output of two areas: one node, but it stays a port of this area too
                    // (the area's port admittance has a block for every output bus, in this order)
                    const int existing = busNode.at(bus);
                    if (nodes[static_cast<size_t>(existing)].dims != dims)
                        throw std::runtime_error("Bus '" + bname + "' is a device bus of two areas with different port sizes.");
                    ids.push_back(existing);
                    continue;
                }
                CutNode nd; nd.off = n; nd.dims = dims; nd.area = static_cast<int>(areas.size()); nd.label = bname;
                busNode[bus] = static_cast<int>(nodes.size());
                ids.push_back(static_cast<int>(nodes.size()));
                nodes.push_back(nd);
                n += dims;
            }
            areas.push_back({ sub, ids });
        }
    };
    addAreas(ac_grids, false);
    addAreas(dc_grids, true);

    // ── devices (load-convention stamps) ─────────────────────────────────────
    std::vector<CutDevice> devices;
    std::map<std::string, int> deviceIndex;
    double hssRestArg = 0.0, hssRestLog = 0.0;   // det of the eliminated sidebands (periodic linearisation)
    {
        const std::map<std::string, Element*> sorted(converters.begin(), converters.end());
        for (const auto& [name, elem] : sorted) {
            if (!elem) continue;
            CutDevice d; d.name = name; d.elem = elem;
            d.converter = dynamic_cast<Converter*>(elem) != nullptr;
            for (const auto& [bus, terminal] : elem->getConnections()) {
                (void)terminal;
                if (!bus || !busNode.count(bus)) continue;
                if (locStartsWith(bus, "AC") || locStartsWith(bus, "ac")) d.acNode = busNode.at(bus);
                else if (locStartsWith(bus, "DC") || locStartsWith(bus, "dc")) d.dcNode = busNode.at(bus);
            }
            if (d.acNode < 0 && d.dcNode < 0) continue;
            MatrixXcd Y = vectorToMatrix(cachedElementY(elem, frequency, false));
            if (!Y.allFinite()) {
                std::cerr << "Warning: '" << name << "' Y-parameters are non-finite at " << frequency << " Hz.\n";
                return false;
            }
            // periodic linearisation: the device with its sidebands closed by its areas
            const DynamicDevice* hss = periodic_linearisation_ ? dynamic_cast<const DynamicDevice*>(elem) : nullptr;
            if (hss && !hss->hasPeriodicLinearisation()) hss = nullptr;
            if (hss && yeff_)
                throw std::runtime_error("periodic_linearisation closes the sidebands with the device; set \"yeff\": false.");
            auto hssArea = [&](const std::string& who, int node) -> SubNetwork* {
                if (node < 0) return nullptr;
                const auto& a = areas[static_cast<size_t>(nodes[static_cast<size_t>(node)].area)];
                if (a.second.size() != 1)
                    throw std::runtime_error("periodic_linearisation: '" + who + "' must be the only device of area '"
                        + a.first->getName() + "' (" + std::to_string(a.second.size()) + " device buses).");
                return a.first;
            };
            if (d.converter) {
                const int pac = d.acNode >= 0 ? nodes[static_cast<size_t>(d.acNode)].dims : 0;
                const int pdc = d.dcNode >= 0 ? 1 : 0;
                if (Y.rows() < 1 + pac || Y.cols() < 1 + pac)
                    throw std::runtime_error("Converter '" + name + "' Y-matrix is smaller than p_dc+p_ac.");
                // converter Y is ordered [dc, ac]; keep only the connected ports
                std::vector<int> sel;
                if (pdc) sel.push_back(0);
                for (int k = 0; k < pac; ++k) sel.push_back(1 + k);
                d.S = MatrixXcd(static_cast<int>(sel.size()), static_cast<int>(sel.size()));
                for (size_t i = 0; i < sel.size(); ++i)
                    for (size_t j = 0; j < sel.size(); ++j)
                        d.S(static_cast<int>(i), static_cast<int>(j)) = Y(sel[i], sel[j]);
                // AC rows are in generator convention: current into the device = -(A v_dc + Y_dq v_ac)
                d.S.bottomRows(pac) *= -1.0;
                if (hss && pac == 2)
                    d.S = periodicDeviceStamp(hss, sel, true, hssArea(name, d.acNode), hssArea(name, d.dcNode), frequency,
                        hss_order_, yeff_zero_open_, hssRestArg, hssRestLog);
            }
            else {
                const int pac = d.acNode >= 0 ? nodes[static_cast<size_t>(d.acNode)].dims : 0;
                if (Y.rows() != pac || Y.cols() != pac) {
                    std::cerr << "Error: '" << name << "' Y is " << Y.rows() << "x" << Y.cols() << " but its AC port has "
                              << pac << " dims.\n";
                    return false;
                }
                d.S = -Y;   // RES / generator models give the injected current
                if (hss && pac == 2)
                    d.S = periodicDeviceStamp(hss, { 0, 1 }, false, hssArea(name, d.acNode), nullptr, frequency,
                        hss_order_, yeff_zero_open_, hssRestArg, hssRestLog);
            }
            deviceIndex[name] = static_cast<int>(devices.size());
            devices.push_back(std::move(d));
        }
    }

    // ── tear: device ports listed in the cut get private terminal nodes ──────
    // devPortNode[device][0] = dc node, [1] = ac node (after tearing)
    std::vector<std::array<int, 2>> devPortNode(devices.size());
    for (size_t i = 0; i < devices.size(); ++i) devPortNode[i] = { devices[i].dcNode, devices[i].acNode };
    struct Torn { int device; int which; int terminal; int bus; };   // which: 0 dc, 1 ac
    std::vector<Torn> torn;
    for (const CutPort& c : cuts) {
        if (!deviceIndex.count(c.device)) {
            std::cerr << "Error: device '" << c.device << "' not found (or not connected to an AC/DC area).\n";
            return false;
        }
        const int di = deviceIndex.at(c.device);
        const std::string p = upperCopy(c.port);
        std::vector<int> which;
        if (p == "ALL" || p == "DEVICE") { if (devices[static_cast<size_t>(di)].dcNode >= 0) which.push_back(0); if (devices[static_cast<size_t>(di)].acNode >= 0) which.push_back(1); }
        else if (p.rfind("DC", 0) == 0) which.push_back(0);
        else if (p.rfind("AC", 0) == 0) which.push_back(1);
        else { std::cerr << "Error: cut port '" << c.port << "' must be AC, DC or ALL.\n"; return false; }
        for (int w : which) {
            const int bus = w == 0 ? devices[static_cast<size_t>(di)].dcNode : devices[static_cast<size_t>(di)].acNode;
            if (bus < 0) { std::cerr << "Error: '" << c.device << "' has no " << (w == 0 ? "DC" : "AC") << " port.\n"; return false; }
            bool dup = false;
            for (const Torn& t : torn) dup = dup || (t.device == di && t.which == w);
            if (dup) continue;
            CutNode nd = nodes[static_cast<size_t>(bus)];
            nd.off = n; nd.area = -1;
            nd.label = c.device + (w == 0 ? ":DC" : ":AC");
            const int term = static_cast<int>(nodes.size());
            nodes.push_back(nd);
            n += nd.dims;
            devPortNode[static_cast<size_t>(di)][static_cast<size_t>(w)] = term;
            torn.push_back({ di, w, term, bus });
        }
    }
    if (torn.empty()) { std::cerr << "Error: empty cut.\n"; return false; }

    // ── connectivity of the torn system ─────────────────────────────────────
    Dsu dsu(static_cast<int>(nodes.size()));
    for (const auto& a : areas)
        for (size_t k = 1; k < a.second.size(); ++k) dsu.unite(a.second[0], a.second[k]);
    for (size_t i = 0; i < devices.size(); ++i)
        if (devPortNode[i][0] >= 0 && devPortNode[i][1] >= 0) dsu.unite(devPortNode[i][0], devPortNode[i][1]);
    std::set<int> devSide, netSide;
    for (const Torn& t : torn) { devSide.insert(dsu.find(t.terminal)); netSide.insert(dsu.find(t.bus)); }
    for (int c : devSide)
        if (netSide.count(c)) {
            std::string ports;
            for (const Torn& t : torn) if (dsu.find(t.terminal) == c) ports += (ports.empty() ? "" : ", ") + nodes[static_cast<size_t>(t.terminal)].label;
            throw std::runtime_error("The cut does not separate the system: the device side of " + ports
                + " is still connected to the network side (a loop through another port). Add the other ports "
                "of these devices to the cut (port \"ALL\") or cut the other devices on the loop as well.");
        }
    // devices whose stamps enter the determinant (the components of the cut): the exact count takes the
    // open-loop RHP poles of these only; a device in an electrically separate part does not enter det
    if (!tl_count_worker) {
        cut_devices_.clear();
        for (size_t i = 0; i < devices.size(); ++i) {
            const int nd = devPortNode[i][1] >= 0 ? devPortNode[i][1] : devPortNode[i][0];
            if (nd < 0) continue;
            const int c = dsu.find(nd);
            if (devSide.count(c) || netSide.count(c)) cut_devices_.push_back(devices[i].name);
        }
        std::sort(cut_devices_.begin(), cut_devices_.end());
        cut_devices_valid_ = true;
    }

    // ── assemble the stamps of one side and reduce to its cut nodes ─────────
    auto sideMatrix = [&](const std::set<int>& comps, const std::vector<int>& keepNodes) -> MatrixXcd {
        std::vector<int> nodeList;
        for (size_t i = 0; i < nodes.size(); ++i)
            if (comps.count(dsu.find(static_cast<int>(i)))) nodeList.push_back(static_cast<int>(i));
        std::map<int, int> loc;   // node -> local offset
        int m = 0;
        for (int nd : nodeList) { loc[nd] = m; m += nodes[static_cast<size_t>(nd)].dims; }
        MatrixXcd Y = MatrixXcd::Zero(m, m);
        for (const auto& a : areas) {
            if (a.second.empty() || !comps.count(dsu.find(a.second[0]))) continue;
            const MatrixXcd Ya = compute_equivalent_admittance_parameters_num(a.first, frequency);
            int ro = 0;
            for (int ni : a.second) {
                int co = 0;
                for (int nj : a.second) {
                    const int di = nodes[static_cast<size_t>(ni)].dims, dj = nodes[static_cast<size_t>(nj)].dims;
                    if (Ya.rows() >= ro + di && Ya.cols() >= co + dj)
                        Y.block(loc[ni], loc[nj], di, dj) += Ya.block(ro, co, di, dj);
                    co += dj;
                }
                ro += nodes[static_cast<size_t>(ni)].dims;
            }
        }
        for (size_t i = 0; i < devices.size(); ++i) {
            const CutDevice& d = devices[i];
            std::vector<std::pair<int, int>> ports;   // (node, dims) in the order of S
            if (d.converter) {
                if (d.dcNode >= 0) ports.push_back({ devPortNode[i][0], 1 });
                if (d.acNode >= 0) ports.push_back({ devPortNode[i][1], nodes[static_cast<size_t>(d.acNode)].dims });
            }
            else ports.push_back({ devPortNode[i][1], nodes[static_cast<size_t>(d.acNode)].dims });
            if (!comps.count(dsu.find(ports[0].first))) continue;
            int ro = 0;
            for (const auto& [ni, di] : ports) {
                int co = 0;
                for (const auto& [nj, dj] : ports) {
                    Y.block(loc[ni], loc[nj], di, dj) += d.S.block(ro, co, di, dj);
                    co += dj;
                }
                ro += di;
            }
        }
        std::vector<int> keep, rest;
        std::set<int> keepSet(keepNodes.begin(), keepNodes.end());
        for (int nd : keepNodes)
            for (int k = 0; k < nodes[static_cast<size_t>(nd)].dims; ++k) keep.push_back(loc[nd] + k);
        for (int nd : nodeList)
            if (!keepSet.count(nd))
                for (int k = 0; k < nodes[static_cast<size_t>(nd)].dims; ++k) rest.push_back(loc[nd] + k);
        return reduceTo(Y, keep, rest);
    };

    // cut ports on the same bus are merged (their device-side terminals are in parallel)
    std::vector<int> busList;
    for (const Torn& t : torn)
        if (std::find(busList.begin(), busList.end(), t.bus) == busList.end()) busList.push_back(t.bus);
    std::vector<int> termList;
    for (const Torn& t : torn) termList.push_back(t.terminal);

    const MatrixXcd YnTerm = sideMatrix(devSide, termList);
    const double restDev = g_reduce_rest_arg, restDevLog = g_reduce_rest_log;
    Yeq = sideMatrix(netSide, busList);
    // Det of the closed-loop nodal matrix = det(Y_rr,dev) det(Y_rr,net) det(Yn + Yeq), magnitude and
    // phase of the two eliminated blocks included: the count takes the powers of s at both ends from
    // the magnitude, so without it cuts with internal buses would close the contour with the wrong
    // asymptote and different cuts would give different counts.
    tl_last_rest_arg = restDev + g_reduce_rest_arg + hssRestArg;
    tl_last_rest_log = restDevLog + g_reduce_rest_log + hssRestLog;
    tl_last_rest_valid = true;
    // M: terminal dims -> bus dims (v_terminal = M v_bus); Yn in bus space = M^T Yn M
    int nt = 0, nb = 0;
    std::map<int, int> busOff;
    for (int b : busList) { busOff[b] = nb; nb += nodes[static_cast<size_t>(b)].dims; }
    for (int t : termList) nt += nodes[static_cast<size_t>(t)].dims;
    MatrixXcd M = MatrixXcd::Zero(nt, nb);
    {
        int r = 0;
        for (const Torn& t : torn) {
            const int d = nodes[static_cast<size_t>(t.terminal)].dims;
            for (int k = 0; k < d; ++k) M(r + k, busOff[t.bus] + k) = 1.0;
            r += d;
        }
    }
    Yn = (nb == nt && busList.size() == torn.size()) ? YnTerm : MatrixXcd(M.transpose() * YnTerm * M);

    for (size_t i = 0; i < busList.size(); ++i) {
        std::string who;
        for (const Torn& t : torn) if (t.bus == busList[i]) who += (who.empty() ? "" : "+") + nodes[static_cast<size_t>(t.terminal)].label;
        const int d = nodes[static_cast<size_t>(busList[i])].dims;
        static const char* dq[] = { "d", "q" };
        static const char* abc[] = { "a", "b", "c" };
        for (int k = 0; k < d; ++k)
            labels.push_back(d == 1 ? who : who + ":" + (d == 2 ? dq[k] : abc[k]));
    }
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// compute_cut_admittances  (MIMO, dimension-agnostic)
//
// Implements the full 5-step procedure of Lekic et al. (CIGRE 2026):
//
//   Step 1  Identify the main converter and the cut side.
//   Step 2  Compute passive AC and DC multi-port admittances.
//   Step 3  For each non-main converter, stamp its Y-matrix into the passive
//           AC-grid MNA to obtain Y_eq,conv (eq. 12 generalised).
//   Step 4  Close the DC grid around the main converter (eqs. 13-14).
//   Step 5  Return Yn (converter, other port closed) and Yeq (grid).
//           H = Yn · Yeq^{-1},  Zin = (Yn + Yeq)^{-1}.
// ─────────────────────────────────────────────────────────────────────────────

bool StabilityEstimate::compute_cut_admittances(
        string converter_name, string location, double frequency,
        MatrixXcd& Yn, MatrixXcd& Yeq) {
    // Every cut goes through the general multi-location formulation (exact for any
    // number of devices; for one device in a radial system it equals the original eqs. 12-14,
    // with the AC-side device admittance in load convention so that det(I + H) holds).
    {
        const std::string l = upperCopy(location);
        std::vector<CutPort> cuts;
        if (l == "CUTS") cuts = cuts_;
        else if (l == "SYSTEM") {
            const std::map<std::string, Element*> sorted(converters.begin(), converters.end());
            for (const auto& [name, e] : sorted) { (void)e; cuts.push_back({ name, "ALL" }); }
        }
        else if (l == "DEVICE" || l == "ALL") cuts.push_back({ converter_name, "ALL" });
        else if (l.rfind("AC", 0) == 0) cuts.push_back({ converter_name, "AC" });
        else if (l.rfind("DC", 0) == 0) cuts.push_back({ converter_name, "DC" });
        else {
            std::cerr << "Error: location '" << location << "' must be AC, DC, device, system or cuts.\n";
            return false;
        }
        if (std::getenv("HARMONY_LEGACY_CUT") == nullptr)
            return compute_general_cut(cuts, frequency, Yn, Yeq);
        // legacy formulation (comparison only): the count notes it and gives no verdict
        static std::once_flag legacyWarned;
        std::call_once(legacyWarned, [] {
            std::cerr << "[WARN] HARMONY_LEGACY_CUT is set: the cuts use the legacy formulation (eqs. 12-14, without the "
                         "internal network blocks); the exact count is then undetermined.\n";
        });
        if (!tl_count_worker) cut_devices_valid_ = false;
    }
    CutCacheScope cache_scope;

    // ── Step 1: identify main converter ──────────────────────────────────────
    if (converters.find(converter_name) == converters.end()) {
        std::cerr << "Error: converter '" << converter_name << "' not found.\n";
        return false;
    }
    Element* device = converters.at(converter_name);
    Converter* conv_main = dynamic_cast<Converter*>(device);
    if (!conv_main) {
        if (!dynamic_cast<RES_base*>(device)) {
            std::cerr << "Error: '" << converter_name << "' is not a Converter.\n";
            return false;
        }
        // AC plant. Yn is the 2×2 plant admittance. There is no DC port to close.
        const bool dc_cut = strStartsWith(location, "DC") || strStartsWith(location, "dc");
        if (dc_cut) {
            std::cerr << "Error: '" << converter_name << "' has no DC port.\n";
            return false;
        }
        const std::string ac_area = device->getElementLocation();
        Bus* ac_bus = nullptr;
        for (const auto& [bus, terminal] : device->getConnections()) {
            (void)terminal;
            if (bus && (locStartsWith(bus, "AC") || locStartsWith(bus, "ac")))
                ac_bus = bus;
        }
        if (!ac_bus) {
            std::cerr << "Error: '" << converter_name << "' has no AC bus.\n";
            return false;
        }
        if (!ac_grids.count(ac_area)) {
            std::cerr << "Error: AC subnetwork '" << ac_area << "' not found.\n";
            return false;
        }
        Yn = vectorToMatrix(cachedElementY(device, frequency, false));
        if (!Yn.allFinite() || Yn.rows() == 0 || Yn.rows() != Yn.cols()) {
            std::cerr << "Warning: '" << converter_name
                      << "' Y-parameters are non-finite at " << frequency << " Hz.\n";
            Yn = MatrixXcd::Zero(2, 2);
            Yeq = Yn;
            return false;
        }
        Yeq = compute_equivalent_admittance_parameters_num(ac_grids.at(ac_area), frequency);
        if (Yeq.rows() != Yn.rows() || Yeq.cols() != Yn.cols()) {
            throw std::runtime_error(
                "AC plant Yn is " + std::to_string(Yn.rows()) + "x" + std::to_string(Yn.cols())
                + " but grid Yeq is " + std::to_string(Yeq.rows()) + "x" + std::to_string(Yeq.cols()) + ".");
        }
        return true;
    }

    std::string ac_area = conv_main->getACarea();
    std::string dc_area = conv_main->getDCarea();

    // Identify main converter's AC and DC buses
    Bus* main_ac_bus = nullptr;
    Bus* main_dc_bus = nullptr;
    for (const auto& [bus, terminal] : conv_main->getConnections()) {
        if (!bus) continue;
        if (locStartsWith(bus, "AC") || locStartsWith(bus, "ac"))
            main_ac_bus = bus;
        else
            main_dc_bus = bus;
    }
    if (!main_ac_bus || !main_dc_bus) {
        std::cerr << "Error: main converter has no AC or DC bus.\n";
        return false;
    }

    SubNetwork* ac_sub_main_early = ac_grids.count(ac_area) ? ac_grids.at(ac_area) : nullptr;
    int p_ac = (ac_sub_main_early && ac_sub_main_early->getTransformation()) ? 2
                                                                              : main_ac_bus->getPinNumber();
    // DC ports are always scalar (1 pin) in the current converter model.
    // The DC bus may have 2 physical pins (bipole), but the admittance port
    // is represented as a single scalar in the MMC Y-parameter matrix.
    int p_dc = 1;

    // ── Step 2: passive AC/DC multi-port admittances ──────────────────────────
    std::unordered_map<std::string, MatrixXcd> Y_dc_matrices;
    for (auto& [name, sub] : dc_grids)
        Y_dc_matrices[name] = compute_equivalent_admittance_parameters_num(sub, frequency);

    // (AC admittances are computed on demand inside computeConverterDcAdmittance)

    // ── Step 3: DC-side equivalent admittance of every non-main converter ─────
    // Y_closing is block-diagonal: blkdiag(Y_eq,conv1, Y_eq,conv2, ...)
    // Each diagonal block is p_dc × p_dc (same pin count per current model).

    int n_other = static_cast<int>(converters.size()) - 1;
    MatrixXcd Y_closing = MatrixXcd::Zero(n_other * p_dc, n_other * p_dc);

    int idx = 0;
    for (auto& [name, elem] : converters) {
        if (name == converter_name) continue;
        Converter* conv_k = dynamic_cast<Converter*>(elem);
        if (!conv_k) { ++idx; continue; }

        std::string ac_area_k = conv_k->getACarea();
        SubNetwork* ac_sub_k  = ac_grids.count(ac_area_k) ? ac_grids.at(ac_area_k) : nullptr;
        if (!ac_sub_k) { ++idx; continue; }

        // Generalised eq. (12): Y_eq,conv_k
        MatrixXcd Y_eq_conv_k = computeConverterDcAdmittance(conv_k, ac_sub_k, frequency);

        int bk = idx * p_dc;
        Y_closing.block(bk, bk, p_dc, p_dc) = Y_eq_conv_k;
        ++idx;
    }

    // ── Step 4: DC closing impedance seen from main converter ─────────────────
    // eqs. (13)-(14)
    if (!dc_grids.count(dc_area)) {
        std::cerr << "Error: DC subnetwork '" << dc_area << "' not found.\n";
        return false;
    }
    if (!Y_dc_matrices.count(dc_area)) {
        std::cerr << "Error: DC admittance for '" << dc_area << "' not computed.\n";
        return false;
    }
    std::string dc_busname = main_dc_bus->getBusName();
    MatrixXcd Y_dc_ext = compute_closing_admittance(
        dc_grids.at(dc_area), dc_busname,
        Y_dc_matrices.at(dc_area), Y_closing);

    // ── Step 5: form transfer function ────────────────────────────────────────
    bool dc_cut = strStartsWith(location, "DC") || strStartsWith(location, "dc");

    MatrixXcd Yc = vectorToMatrix(cachedElementY(conv_main, frequency, false));
    if (!Yc.allFinite()) {
        std::cerr << "Warning: converter '" << converter_name
                  << "' Y-parameters are non-finite at " << frequency
                  << " Hz (equilibrium may not have converged).\n";
        Yn = dc_cut ? MatrixXcd::Zero(p_dc, p_dc) : MatrixXcd::Zero(p_ac, p_ac);
        Yeq = Yn;
        return false;
    }
    if (Yc.rows() < p_dc + p_ac || Yc.cols() < p_dc + p_ac) {
        throw std::runtime_error("Converter Y-matrix is smaller than p_dc+p_ac.");
    }
    MatrixXcd Y_dc_blk = Yc.block(0,    0,    p_dc, p_dc);
    MatrixXcd B        = Yc.block(0,    p_dc, p_dc, p_ac);
    MatrixXcd A        = Yc.block(p_dc, 0,    p_ac, p_dc);
    MatrixXcd Y_dq     = Yc.block(p_dc, p_dc, p_ac, p_ac);

    if (dc_cut) {
        // DC cut: H = Y_eq,conv_main · Z_dc    (eq. 15 of paper)
        // Y_eq,conv_main = Y_dc + B·(Y_eq,AC − Y_dq)^{-1}·A   (eq. 12)
        // Yeq is the DC closing admittance; H = Yn · Yeq^{-1} uses one LU solve.
        if (!ac_sub_main_early) {
            std::cerr << "Error: AC subnetwork '" << ac_area << "' not found.\n";
            return false;
        }
        MatrixXcd Y_eq_AC_main =
            compute_equivalent_admittance_parameters_num(ac_sub_main_early, frequency);
        Yn = Y_dc_blk + B * solveRegularized(Y_eq_AC_main - Y_dq, A);
        Yeq = Y_dc_ext;
        return true;

    } else {
        // AC cut: H = Y_eq,conv_AC · Z_eq,AC
        //
        // Schur complement: close DC port with the DC-grid admittance Y_dc_ext.
        // KCL at DC port: -Y_dc_ext · v_dc = Y_dc · v_dc + B · v_ac
        //   => v_dc = -(Y_dc + Y_dc_ext)^{-1} · B · v_ac
        // Substitute into AC current:
        //   Y_eq,conv_AC = Y_dq - A · (Y_dc + Y_dc_ext)^{-1} · B
        //
        // Transfer function H = Y_eq,conv_AC · Z_eq,AC = Y_eq,conv_AC · Y_eq,AC^{-1}

        if (!ac_sub_main_early) {
            std::cerr << "Error: AC subnetwork '" << ac_area << "' not found.\n";
            return false;
        }
        MatrixXcd Y_eq_AC_main =
            compute_equivalent_admittance_parameters_num(ac_sub_main_early, frequency);

        Yn = Y_dq - A * solveRegularized(Y_dc_blk + Y_dc_ext, B);
        Yeq = Y_eq_AC_main;
        return true;
    }
}

MatrixXcd StabilityEstimate::compute_transfer_function(
        string converter_name, string location, double frequency) {
    MatrixXcd Yn, Yeq;
    if (!compute_cut_admittances(converter_name, location, frequency, Yn, Yeq)) {
        if (Yn.size() == 0)
            return MatrixXcd::Zero(1, 1);
        return MatrixXcd::Zero(Yn.rows(), Yn.cols());
    }
    return mulRightInverse(Yn, Yeq);
}

MatrixXcd StabilityEstimate::compute_driving_point_impedance(
        string converter_name, string location, double frequency) {
    MatrixXcd Yn, Yeq;
    if (!compute_cut_admittances(converter_name, location, frequency, Yn, Yeq)) {
        if (Yn.size() == 0)
            return MatrixXcd::Zero(1, 1);
        return MatrixXcd::Zero(Yn.rows(), Yn.cols());
    }
    return invertRegularized(Yn + Yeq);
}

// ─────────────────────────────────────────────────────────────────────────────
// File export and plotting
// ─────────────────────────────────────────────────────────────────────────────

void StabilityEstimate::writeFileTF(string converter_name, string location,
        double start_frequency, double end_frequency, int number_of_points) {
    const std::string tag = yeff_ ? "_yeff" : "";
    const bool grid_impedance = quantity_ == "zeq";
    writeComplexMatrixCsv(
        harmony_output::file(cutStem(converter_name, location) + tag + ".csv"),
        number_of_points, start_frequency, end_frequency,
        [&](double frequency) -> MatrixXcd {
            if (!grid_impedance)
                return compute_transfer_function(converter_name, location, frequency);
            MatrixXcd Yn, Yeq;
            if (!compute_cut_admittances(converter_name, location, frequency, Yn, Yeq)
                || Yeq.size() == 0) {
                const int n = Yeq.rows() > 0 ? static_cast<int>(Yeq.rows()) : 2;
                return MatrixXcd::Zero(n, n);
            }
            return invertRegularized(Yeq);
        });
}

void StabilityEstimate::writeFilesTFandZin(string converter_name, string location,
        double start_frequency, double end_frequency, int number_of_points, bool write_zin) {
    // One network cut per frequency gives both H (or Zeq) and Zin.
    const std::string tag = yeff_ ? "_yeff" : "";
    const bool grid_impedance = quantity_ == "zeq";
    const std::string tf_path = harmony_output::file(cutStem(converter_name, location) + tag + ".csv");
    std::ofstream tf(tf_path);
    if (!tf)
        throw std::runtime_error("cannot open " + tf_path);
    harmony_output::applyCsvPrecision(tf);
    std::ofstream zin;
    if (write_zin) {
        const std::string zin_path = harmony_output::file(cutStem(converter_name, location) + tag + "_Zin.csv");
        zin.open(zin_path);
        if (!zin)
            throw std::runtime_error("cannot open " + zin_path);
        harmony_output::applyCsvPrecision(zin);
    }
    auto writeRow = [](std::ofstream& f, double frequency, const MatrixXcd& M) {
        f << frequency << ",";
        for (int i = 0; i < M.rows(); ++i)
            for (int j = 0; j < M.cols(); ++j)
                f << M(i, j).real() << "+1i*(" << M(i, j).imag() << "),";
        f << "\n";
    };
    const int n = std::max(number_of_points, 2);
    bool allOk = true;
    std::vector<double> lociF;
    std::vector<MatrixXcd> lociH;
    const long nonfiniteAtStart = g_nonfiniteSolves.load();
    cut_devices_valid_ = false;
    if (!grid_impedance && !op_source_.empty()) {
        std::cout << "[stability_assessment] " << cutStem(converter_name, location) << tag << ": operating point: " << op_source_;
        if (op_vsc_control_ >= 0) std::cout << " (OPF vsc_control " << (op_vsc_control_ ? "true" : "false") << ")";
        if (!op_note_.empty()) std::cout << "; " << op_note_;
        std::cout << "\n";
    }
    for (int p = 0; p < n; ++p) {
        const double frequency = logFrequency(start_frequency, end_frequency, n, p);
        CutCacheScope cache_scope;
        MatrixXcd Yn, Yeq;
        tl_last_rest_valid = false;
        const bool ok = compute_cut_admittances(converter_name, location, frequency, Yn, Yeq);
        if (!ok && !grid_impedance) allOk = false;
        const int nz = Yn.size() == 0 ? 1 : static_cast<int>(Yn.rows());
        MatrixXcd T;
        if (!grid_impedance) {
            T = ok ? mulRightInverse(Yn, Yeq) : MatrixXcd::Zero(nz, nz);
        }
        else {
            const int ne = Yeq.rows() > 0 ? static_cast<int>(Yeq.rows()) : 2;
            T = (ok && Yeq.size() != 0) ? invertRegularized(Yeq) : MatrixXcd::Zero(ne, ne);
        }
        writeRow(tf, frequency, T);
        if (!grid_impedance && ok) { lociF.push_back(frequency); lociH.push_back(T); }
        if (write_zin)
            writeRow(zin, frequency, ok ? invertRegularized(Yn + Yeq) : MatrixXcd::Zero(nz, nz));
        if (p == 0 && ok && !cut_labels_.empty()) {
            // Port order of H / Zin (rows and columns)
            std::ofstream ports(harmony_output::file(cutStem(converter_name, location) + tag + "_ports.txt"));
            for (const auto& l : cut_labels_) ports << l << "\n";
            std::cout << "[stability_assessment] " << cutStem(converter_name, location) << ": H is "
                      << cut_labels_.size() << "x" << cut_labels_.size() << " over";
            for (const auto& l : cut_labels_) std::cout << " " << l;
            std::cout << "\n";
        }
    }
    // a cut that failed at every frequency (e.g. a device in no area) wrote only zeros: fail the step
    if (!grid_impedance && lociF.empty())
        throw std::runtime_error("stability_assessment: the cut '" + cutStem(converter_name, location) + tag
            + "' failed at every frequency (see the errors above)");
    if (!grid_impedance && allOk && !lociH.empty()) {
        // Characteristic loci, margins and mode shape on the range of the study
        const std::string stem = cutStem(converter_name, location) + tag;
        LociData d = computeLoci(lociF, lociH, cut_labels_);
        // the closest approach must be a dip inside the range (not its end) for a mode estimate
        if (d.kMin > 0 && d.kMin + 1 < static_cast<int>(d.f.size()) && d.minDistance < 1.0) {
            // Damping of the critical closed-loop mode, from det(I + H) near the closest approach
            double logRef = std::numeric_limits<double>::quiet_NaN();
            auto g = [&](double fq, std::complex<double>& val) -> bool {
                CutCacheScope cs;
                MatrixXcd Yn, Yeq;
                if (!compute_cut_admittances(converter_name, location, fq, Yn, Yeq) || Yn.size() == 0) return false;
                const MatrixXcd T = mulRightInverse(Yn, Yeq);
                double a = 0.0, l = 0.0;
                argLogDet(MatrixXcd::Identity(T.rows(), T.cols()) + T, a, l);
                if (!std::isfinite(logRef)) logRef = l;
                val = std::polar(std::exp(std::clamp(l - logRef, -600.0, 600.0)), a);
                return std::isfinite(a) && std::isfinite(l);
            };
            try {
                const ModeEstimate me = estimateMode(g, d.f[static_cast<size_t>(d.kMin)]);
                if (me.ok && me.frequencyHz >= d.f.front() && me.frequencyHz <= d.f.back()) { d.modeFrequencyHz = me.frequencyHz; d.modeSigma = me.sigma; d.modeZeta = me.zeta; }
            }
            catch (const std::exception&) {}
        }
        if (!d.modeShape.empty()) d.criticalDevice = d.modeShape.front().first;
        // A mode at every significant dip of every locus (computeLoci: local minima of |1 + lambda_i| below 1
        // inside the range, the deepest first): the closest approach to -1 is not necessarily the least
        // damped mode (a 131 Hz mode below 1.5 % while the closest approach was a 38 Hz mode above it).
        // Same estimate as for the critical mode; the dips are independent and are estimated in parallel.
        if (!d.modes.empty()) {
            std::vector<LociData::Mode> cand = std::move(d.modes);
            d.modes.clear();
            std::vector<ModeEstimate> est(cand.size());
            int nThreads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
            nThreads = std::min(nThreads, 16);
            if (const char* t = std::getenv("HARMONY_THREADS")) nThreads = std::max(1, std::atoi(t));
            std::atomic<size_t> next{ 0 };
            auto work = [&](bool main) {
                tl_count_worker = !main;   // workers leave cut_labels_ and cut_devices_ alone
                for (size_t c; (c = next.fetch_add(1)) < cand.size();) {
                    const LociData::Mode& m = cand[c];
                    if (m.k == d.kMin && m.locus == d.iMin && std::isfinite(d.modeZeta)) {
                        est[c].ok = true; est[c].frequencyHz = d.modeFrequencyHz; est[c].sigma = d.modeSigma; est[c].zeta = d.modeZeta;
                        continue;
                    }
                    double ref = std::numeric_limits<double>::quiet_NaN();
                    auto gm = [&](double fq, std::complex<double>& val) -> bool {
                        CutCacheScope cs;
                        MatrixXcd Yn, Yeq;
                        if (!compute_cut_admittances(converter_name, location, fq, Yn, Yeq) || Yn.size() == 0) return false;
                        const MatrixXcd T = mulRightInverse(Yn, Yeq);
                        double a = 0.0, l = 0.0;
                        argLogDet(MatrixXcd::Identity(T.rows(), T.cols()) + T, a, l);
                        if (!std::isfinite(ref)) ref = l;
                        val = std::polar(std::exp(std::clamp(l - ref, -600.0, 600.0)), a);
                        return std::isfinite(a) && std::isfinite(l);
                    };
                    try { est[c] = estimateMode(gm, d.f[static_cast<size_t>(m.k)]); }
                    catch (...) { est[c] = ModeEstimate{}; }
                }
                tl_count_worker = false;
            };
            const int workers = std::min<int>(nThreads, static_cast<int>(cand.size())) - 1;
            std::vector<std::thread> pool;
            for (int t = 0; t < workers; ++t) pool.emplace_back(work, false);
            work(true);
            for (auto& th : pool) th.join();
            for (size_t c = 0; c < cand.size(); ++c) {
                LociData::Mode m = cand[c];
                const ModeEstimate& e = est[c];
                if ((e.ok || e.rough) && e.frequencyHz >= d.f.front() && e.frequencyHz <= d.f.back()) {
                    m.frequencyHz = e.frequencyHz; m.sigma = e.sigma; m.zeta = e.zeta;
                    m.rough = !e.ok;
                    if (m.rough) m.fitResidual = e.fitResidual;
                }
                // two dips of the same zero of det(I + H) (crossing loci, or two dips of one locus): the estimates
                // from different starting windows differ by a few per cent (DCS2 x16: 55.7 / 55.9 Hz; stability_check:
                // 57.1 / 57.9 Hz), which the Pade fit cannot resolve anyway; keep one: an estimate within the 1 %
                // fit limit before a rough one, else the less damped of the two
                bool dup = false;
                for (auto& q : d.modes) {
                    if (std::isfinite(m.frequencyHz) && std::isfinite(q.frequencyHz)) {
                        const std::complex<double> a(m.sigma, 2.0 * M_PI * m.frequencyHz), b(q.sigma, 2.0 * M_PI * q.frequencyHz);
                        if (std::abs(a - b) <= 0.05 * std::abs(a)) {
                            dup = true;
                            if ((q.rough && !m.rough) || (q.rough == m.rough && m.zeta < q.zeta)) {
                                q.frequencyHz = m.frequencyHz; q.sigma = m.sigma; q.zeta = m.zeta;
                                q.rough = m.rough; q.fitResidual = m.fitResidual;
                            }
                        }
                    }
                    else if (q.k == m.k) dup = true;
                }
                if (!dup) d.modes.push_back(std::move(m));
            }
            std::stable_sort(d.modes.begin(), d.modes.end(), [](const LociData::Mode& a, const LociData::Mode& b) { return a.k < b.k; });
            // least damped: estimates within the 1 % fit limit only (rough ones name an unstable mode at most)
            for (size_t i = 0; i < d.modes.size(); ++i)
                if (!d.modes[i].rough && std::isfinite(d.modes[i].zeta)
                    && (d.leastDamped < 0 || d.modes[i].zeta < d.modes[static_cast<size_t>(d.leastDamped)].zeta))
                    d.leastDamped = static_cast<int>(i);
        }
        writeLoci(stem, d);
        if (d.kMin >= 0) {
            std::ostringstream head;
            head << std::setprecision(4) << d.minDistance << " at " << d.f[static_cast<size_t>(d.kMin)] << " Hz";
            std::cout << "[stability_assessment] " << stem << ": characteristic loci: closest approach to -1 |1+lambda| = "
                      << head.str();
            if (d.lambda.front().size() > 1 && !d.modeShape.empty()) {
                std::cout << "; mode shape:";
                for (size_t i = 0; i < std::min<size_t>(5, d.modeShape.size()); ++i)
                {
                    std::ostringstream pct;
                    pct << std::fixed << std::setprecision(1) << 100.0 * d.modeShape[i].second;
                    std::cout << " " << d.modeShape[i].first << " " << pct.str() << "%";
                }
            }
            if (std::isfinite(d.modeZeta)) {
                std::ostringstream mode;
                mode << std::setprecision(4) << d.modeFrequencyHz << " Hz, damping ratio "
                     << std::setprecision(3) << 100.0 * d.modeZeta << "%";
                std::cout << "; critical mode " << mode.str();
            }
            if (d.leastDamped >= 0) {
                const LociData::Mode& m = d.modes[static_cast<size_t>(d.leastDamped)];
                if (!(std::isfinite(d.modeZeta) && std::abs(m.frequencyHz - d.modeFrequencyHz) <= 1e-6 * m.frequencyHz)) {
                    std::ostringstream mode;
                    mode << std::setprecision(4) << m.frequencyHz << " Hz, damping ratio "
                         << std::setprecision(3) << 100.0 * m.zeta << "%";
                    std::cout << "; least damped mode " << mode.str();
                    if (!m.shape.empty()) std::cout << " (" << m.shape.front().first << ")";
                }
                std::cout << " (of " << d.modes.size() << " dip" << (d.modes.size() == 1 ? "" : "s") << " of the loci)";
            }
            std::cout << " -> " << stem << "_loci.csv, " << stem << "_margins.json\n";
        }
        loci_[stem] = std::move(d);
    }
    if (!grid_impedance && allOk) {
        // Exact generalized Nyquist count on its own grid: 1 mHz .. max(1 MHz, f_end),
        // 40 points per decade, refined where the phase moves by more than 30 deg between points.
        std::vector<double> nf, aCl, lCl, aIH, lIH;
        bool exactNodal = true, good = true, openCut = true;
        const long nonfiniteBeforeCount = g_nonfiniteSolves.load();
        struct Sample { double f, aCl, lCl, aIH, lIH; };
        // Distributed lines enter the count with their lumped port model (ladder / wideband): the
        // transcendental model has no power-law asymptote, so the contour could not be closed.
        struct RationalLines {
            RationalLines() { Element::setRationalLineAdmittance(true); }
            ~RationalLines() { Element::setRationalLineAdmittance(false); }
        } rationalLines;
        // The frequency points of the count are independent, so the initial grid,
        // its extensions and every refinement pass are evaluated in parallel (HARMONY_THREADS, default:
        // all cores, at most 16). The per-cut caches are per thread; element models that prepare
        // themselves lazily are prepared by the first point, which runs alone.
        struct Eval { Sample s{}; bool ok = false, closed = false, exact = true; };
        auto evalPoint = [&](double frequency, Eval& e) {
            CutCacheScope cache_scope;
            MatrixXcd Yn, Yeq;
            tl_last_rest_valid = false;
            e.ok = false;
            if (!compute_cut_admittances(converter_name, location, frequency, Yn, Yeq)) return;
            if (Yn.rows() != Yeq.rows() || Yn.cols() != Yeq.cols() || Yn.size() == 0) return;
            Sample& s = e.s;
            s.f = frequency;
            e.closed = Yeq.norm() > 1e-12 * std::max(Yn.norm(), 1e-300);
            argLogDet(Yn + Yeq, s.aCl, s.lCl);
            // det(I + Yn Yeq^-1) = det(Yn + Yeq) / det(Yeq), so the second
            // determinant needs one LU of Yeq instead of a full-pivoting inverse (a third of the time
            // per point on large networks). The inverse remains the fallback for an ill-conditioned or open Yeq.
            bool ratioDone = false;
            if (Yeq.allFinite()) {
                const Eigen::PartialPivLU<MatrixXcd> luEq(Yeq);
                if (luEq.rcond() > 1e-10) {
                    double aEq = 0.0, lEq = 0.0;
                    const MatrixXcd& U = luEq.matrixLU();
                    for (int i = 0; i < U.rows(); ++i) { aEq += std::arg(U(i, i)); lEq += std::log(std::max(std::abs(U(i, i)), 1e-300)); }
                    if (luEq.permutationP().determinant() < 0) aEq += M_PI;
                    s.aIH = std::remainder(s.aCl - aEq, 2.0 * M_PI);
                    s.lIH = s.lCl - lEq;
                    ratioDone = std::isfinite(s.aIH) && std::isfinite(s.lIH);
                }
            }
            if (!ratioDone)
                argLogDet(MatrixXcd::Identity(Yn.rows(), Yn.cols()) + mulRightInverse(Yn, Yeq), s.aIH, s.lIH);
            if (tl_last_rest_valid) { s.aCl += tl_last_rest_arg; s.lCl += tl_last_rest_log; }
            else e.exact = false;
            e.ok = std::isfinite(s.aCl) && std::isfinite(s.aIH);
        };
        int nThreads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
        nThreads = std::min(nThreads, 16);
        if (const char* t = std::getenv("HARMONY_THREADS")) nThreads = std::max(1, std::atoi(t));
        // progress of long counts (large networks): one line every 20 s
        std::atomic<long> evaluations{ 0 };
        int countPass = -1;
        size_t countGrid = 0;
        auto lastReport = std::chrono::steady_clock::now();
        auto report = [&]() {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration<double>(now - lastReport).count() <= 20.0) return;
            lastReport = now;
            std::cout << "[stability_assessment] Nyquist count running: " << evaluations.load() << " frequency points evaluated";
            if (countPass >= 0) std::cout << ", refinement pass " << countPass + 1 << " on " << countGrid << " points";
            std::cout << std::endl;
        };
        // evaluates all frequencies; false if any point failed (as the sequential loop, which stopped there)
        auto evalMany = [&](const std::vector<double>& freqs, std::vector<Sample>& out) -> bool {
            std::vector<Eval> res(freqs.size());
            std::atomic<size_t> next{ 0 };
            std::exception_ptr error;
            std::mutex errorMutex;
            auto work = [&](bool main) {
                tl_count_worker = !main;
                for (size_t k; (k = next.fetch_add(1)) < freqs.size();) {
                    try { evalPoint(freqs[k], res[k]); }
                    catch (...) { std::lock_guard<std::mutex> lk(errorMutex); if (!error) error = std::current_exception(); next = freqs.size(); }
                    ++evaluations;
                    if (main) report();
                }
                tl_count_worker = false;
            };
            const int workers = std::min<int>(nThreads, static_cast<int>(freqs.size())) - 1;
            std::vector<std::thread> pool;
            for (int t = 0; t < workers; ++t) pool.emplace_back(work, false);
            work(true);
            for (auto& th : pool) th.join();
            if (error) std::rethrow_exception(error);
            out.clear();
            bool all = true;
            for (const auto& e : res) {
                if (!e.ok) { all = false; break; }
                out.push_back(e.s);
                if (e.closed) openCut = false;
                if (!e.exact) exactNodal = false;
            }
            return all;
        };
        auto eval = [&](double frequency, Sample& s) -> bool {
            std::vector<Sample> one;
            const bool ok = evalMany({ frequency }, one);
            if (ok) s = one.front();
            return ok;
        };
        const double f0 = std::min(1e-3, start_frequency), f1 = std::max(1e6, end_frequency);
        const int nGrid = static_cast<int>(std::ceil(40.0 * std::log10(f1 / f0))) + 1;
        std::vector<Sample> grid;
        {
            // first point alone: lazy preparation of the element models
            Sample s0{};
            good = eval(logFrequency(f0, f1, nGrid, 0), s0);
            grid.push_back(s0);
            std::vector<double> rest;
            for (int p = 1; p < nGrid; ++p) rest.push_back(logFrequency(f0, f1, nGrid, p));
            std::vector<Sample> got;
            if (good) { good = evalMany(rest, got); grid.insert(grid.end(), got.begin(), got.end()); }
        }
        // extend the grid by decades until |D| follows an integer power of f at both ends
        auto endSlope = [&](bool high, const std::function<double(const Sample&)>& la) {
            const size_t n = grid.size();
            const Sample& a = high ? grid[n - 3] : grid[0];
            const Sample& c = high ? grid[n - 1] : grid[2];
            return (la(c) - la(a)) / (std::log(c.f) - std::log(a.f));
        };
        auto settled = [&](bool high) {
            const double s1 = endSlope(high, [](const Sample& s) { return s.lCl; });
            const double s2 = endSlope(high, [](const Sample& s) { return s.lIH; });
            // phase of c s^m: m * 90 deg plus a multiple of 180 deg
            const Sample& e = high ? grid.back() : grid.front();
            const double off = std::remainder(e.aCl - std::round(s1) * M_PI / 2.0, M_PI);
            return std::abs(s1 - std::round(s1)) < 0.05 && std::abs(s2 - std::round(s2)) < 0.05
                && std::abs(off) < M_PI / 36.0;
        };
        // Up to 12 decades at the high end: the last corner of a rational D can lie far above the
        // physics of the models, e.g. where a very small inductance (1 uH of a damping branch, "complex"
        // [335, 3.14e-4], on the CIGRE DCS2 grid) meets a very large resistance.
        for (int ext = 0; ext < 12 && good && grid.size() >= 3 && !settled(true); ++ext) {
            const double fa = grid.back().f;
            std::vector<double> fs;
            for (int p = 1; p <= 40; ++p) fs.push_back(fa * std::pow(10.0, p / 40.0));
            std::vector<Sample> got;
            good = evalMany(fs, got);
            if (good) grid.insert(grid.end(), got.begin(), got.end());
        }
        for (int ext = 0; ext < 6 && good && grid.size() >= 3 && !settled(false); ++ext) {
            const double fa = grid.front().f;
            std::vector<double> fs;
            for (int p = 40; p >= 1; --p) fs.push_back(fa * std::pow(10.0, -p / 40.0));
            std::vector<Sample> lowPart;
            good = evalMany(fs, lowPart);
            if (good) grid.insert(grid.begin(), lowPart.begin(), lowPart.end());
        }
        auto step = [](double a, double c) { return std::abs(std::remainder(c - a, 2.0 * M_PI)); };
        // Lightly damped resonances (cables, line ladders) turn the phase by 180 deg within a very narrow
        // band: bisect until the turn is resolved (or the interval is at the resolution of the model).
        // Budget of the magnitude-slope refinement. On large networks (IEEE 118: 108 ports, 200
        // branches) hundreds of damped resonances of the lines cluster around the network frequency; the
        // slope of log|D| then changes smoothly but fast, and the slope test would keep halving the intervals
        // there without end (50 000 points and more than 30 minutes). Above the budget only the phase test
        // refines; the verdict stands, with a note.
        const size_t slopeBudget = 30000;   // the bundled examples need at most about 17 000
        size_t slopeBudgetHit = 0;
        for (int pass = 0; pass < 30 && good; ++pass) {
            std::vector<Sample> refined;
            bool any = false;
            countPass = pass;
            countGrid = grid.size();
            // Two resonances inside one interval turn the phase by 360 deg, which the phase step
            // (taken modulo 360 deg) cannot see; the count would miss a full turn (e.g. opf_slo with line
            // charging). The magnitude does see it: every zero or pole raises
            // or lowers the slope of log|D| over log f by one. An interval is therefore also bisected when
            // the slope after it differs from the slope before it by more than a threshold (below; smooth
            // parts change by far less between neighbouring points).
            auto slopeJump = [&](size_t k, const std::function<double(const Sample&)>& la) {
                if (k == 0 || k + 2 >= grid.size()) return 0.0;
                const double before = (la(grid[k]) - la(grid[k - 1])) / (std::log(grid[k].f) - std::log(grid[k - 1].f));
                const double after = (la(grid[k + 2]) - la(grid[k + 1])) / (std::log(grid[k + 2].f) - std::log(grid[k + 1].f));
                return std::abs(after - before);
            };
            // The threshold grows as the interval shrinks. A pair of resonances hidden in an
            // interval of relative width r = df/f changes the slope by about 4/r (from -2/r to +2/r), while a
            // resolved, lightly damped resonance (width sigma) changes it by r (f/sigma)^2 between neighbours.
            // A fixed threshold 0.5 would keep halving every resolved lightly damped cluster down to
            // r ~ (sigma/f)^2: the dq-shifted R-L branch and loop modes at -sigma +- j omega_0 around 50 Hz and the
            // coincident modes of identical generators (IEEE 118: 28 000 points within 40-60 Hz, 5 800 at 0.42 Hz,
            // 37 600 in all, budget reached). The threshold 0.5 (r0/r), r0 the step of the initial grid, is 0.5
            // on that grid; it stops a resolved resonance at df ~ 0.2 sigma and still catches a hidden pair
            // by a factor of about 100.
            const double r0 = std::pow(10.0, 1.0 / 40.0) - 1.0;
            auto slopeThreshold = [&](size_t k) {
                const double r = (grid[k + 1].f - grid[k].f) / grid[k].f;
                return 0.5 * std::max(1.0, r0 / std::max(r, 1e-300));
            };
            std::vector<size_t> splitAt;            // intervals to bisect, decided on the grid of this pass
            size_t refinedSize = 0;                 // size the refined grid has reached (as the sequential pass)
            for (size_t k = 0; k + 1 < grid.size(); ++k) {
                ++refinedSize;
                const bool overBudget = grid.size() + refinedSize > 2 * slopeBudget || grid.size() > slopeBudget;
                const bool hidden = pass < 22 && !overBudget
                    && (slopeJump(k, [](const Sample& q) { return q.lCl; }) > slopeThreshold(k)
                        || slopeJump(k, [](const Sample& q) { return q.lIH; }) > slopeThreshold(k))
                    && grid[k + 1].f - grid[k].f > 1e-6 * grid[k].f;
                const bool phaseStep = step(grid[k].aCl, grid[k + 1].aCl) > M_PI / 6 || step(grid[k].aIH, grid[k + 1].aIH) > M_PI / 6;
                if ((hidden || phaseStep)
                    && grid[k + 1].f - grid[k].f > 1e-11 * grid[k].f) {
                    splitAt.push_back(k);
                    ++refinedSize;
                }
            }
            std::vector<double> mids;
            for (size_t k : splitAt) mids.push_back(std::sqrt(grid[k].f * grid[k + 1].f));
            std::vector<Sample> got;
            if (!mids.empty()) good = evalMany(mids, got);
            any = !mids.empty();
            if (!good) break;
            size_t m = 0;
            for (size_t k = 0; k + 1 < grid.size(); ++k) {
                refined.push_back(grid[k]);
                if (m < splitAt.size() && splitAt[m] == k) refined.push_back(got[m++]);
            }
            refined.push_back(grid.back());
            if (grid.size() > slopeBudget && !slopeBudgetHit) slopeBudgetHit = grid.size();
            grid.swap(refined);
            if (!any) break;
        }
        if (good && grid.size() >= 3) {
            for (const auto& s : grid) { nf.push_back(s.f); aCl.push_back(s.aCl); lCl.push_back(s.lCl); aIH.push_back(s.aIH); lIH.push_back(s.lIH); }
            count_open_cut_ = openCut;
            count_slope_budget_ = slopeBudgetHit;
            count_nonfinite_ = g_nonfiniteSolves.load() - nonfiniteBeforeCount;
            writeNyquistCount(cutStem(converter_name, location) + tag, nf, aCl, lCl, aIH, lIH, exactNodal);
            count_open_cut_ = false;
            count_slope_budget_ = 0;
            count_nonfinite_ = 0;
        }
    }
    // one warning per study: a non-finite matrix was replaced by 1e-12 I (an ideal source or a failed model)
    if (const long bad = g_nonfiniteSolves.load() - nonfiniteAtStart; bad > 0)
        std::cerr << "[WARN] stability_assessment " << cutStem(converter_name, location) << tag << ": " << bad
                  << " linear solve(s) had a non-finite matrix, replaced by 1e-12 I; the results at those frequencies are "
                     "not results of the model (a count affected by it is undetermined)\n";
}

namespace {
/// Continuous phase of samples given modulo 2*pi.
std::vector<double> unwrapPhase(const std::vector<double>& a, double& maxStep) {
    std::vector<double> u(a.size());
    maxStep = 0.0;
    if (a.empty()) return u;
    u[0] = a[0];
    for (size_t k = 1; k < a.size(); ++k) {
        const double d = std::remainder(a[k] - a[k - 1], 2.0 * M_PI);
        maxStep = std::max(maxStep, std::abs(d));
        u[k] = u[k - 1] + d;
    }
    return u;
}

/**
 * Encirclement count of the origin by D(jw) over the full Nyquist contour (D real-rational,
 * D(-jw) = conj D(jw)). Near w = 0 and w = inf, D ~ c s^m; the slopes m, k come from |D| at the
 * grid ends, the end phases are snapped to arg c (a multiple of pi). Counter-clockwise count
 * N = (a_inf - a_0) / pi. @p residual returns the worst snapping error (rad).
 */
struct EndInfo { double phaseLoDeg = 0, phaseHiDeg = 0, slopeLo = 0, slopeHi = 0; };

int encirclements(const std::vector<double>& f, const std::vector<double>& arg, const std::vector<double>& logAbs,
    double& maxStep, double& residual, int& m0, int& kInf, EndInfo* info = nullptr) {
    const std::vector<double> ph = unwrapPhase(arg, maxStep);
    const size_t n = f.size();
    auto slope = [&](size_t a, size_t b) {
        return (logAbs[b] - logAbs[a]) / (std::log(f[b]) - std::log(f[a]));
    };
    const double s0 = slope(0, std::min<size_t>(2, n - 1)), si = slope(n >= 3 ? n - 3 : 0, n - 1);
    m0 = static_cast<int>(std::lround(s0));
    kInf = static_cast<int>(std::lround(si));
    const double lo = ph.front() - m0 * M_PI / 2.0, hi = ph.back() - kInf * M_PI / 2.0;
    const double a0 = std::round(lo / M_PI) * M_PI, aInf = std::round(hi / M_PI) * M_PI;
    // not asymptotic yet: |D| slope not an integer or phase away from arg c (either end)
    residual = std::max({ std::abs(lo - a0), std::abs(hi - aInf), std::abs(s0 - m0) * M_PI, std::abs(si - kInf) * M_PI });
    if (info) *info = { ph.front() * 180.0 / M_PI, ph.back() * 180.0 / M_PI, s0, si };
    return static_cast<int>(std::lround((aInf - a0) / M_PI));
}

/// Largest distance from the origin (1/s) at which a single real zero of the determinant is taken as the mode at
/// s = 0. The operating point is accurate to about 1e-8 (relative); the common-angle mode of an islanded machine
/// area, which lies exactly at s = 0, is then found at +-(1e-8 x synchronising coefficient) / (frequency damping
/// of the area), 1e-6 ... 1e-5 1/s for machines without governor, with either sign.
constexpr double kOriginRootTolerance = 1e-4;

/**
 * A single real zero a of D close to the origin, read from the low end of the grid: there D = G(s) (s - a) with
 * G ~ c s^p, so the phase leaves its low-end value by -atan(w / a) and |D| / w^p grows by sqrt(1 + (w / a)^2).
 * Returns true (and a, 1/s, with its sign) if the lowest part of the grid follows that law within 10 % and
 * |a| < kOriginRootTolerance. A pole there (an open-loop mode) is not looked for.
 */
bool nearOriginZero(const std::vector<double>& f, const std::vector<double>& arg, const std::vector<double>& logAbs, double& a) {
    const size_t n = f.size();
    if (n < 8) return false;
    double maxStep = 0.0;
    const std::vector<double> ph = unwrapPhase(arg, maxStep);
    const double s0 = (logAbs[2] - logAbs[0]) / (std::log(f[2]) - std::log(f[0]));
    const double p = std::round(s0);
    if (std::abs(s0 - p) > 0.05) return false;
    const double phi0 = p * M_PI / 2.0 + std::round((ph[0] - p * M_PI / 2.0) / M_PI) * M_PI;
    std::vector<double> q;
    size_t last = 0;
    for (size_t k = 0; k < n && std::abs(ph[k] - phi0) < M_PI / 3.0; ++k) {
        q.push_back(std::tan(ph[k] - phi0) / (2.0 * M_PI * f[k]));
        last = k;
    }
    if (q.size() < 5 || std::abs(ph[last] - phi0) < M_PI / 9.0) return false;   // no corner in reach
    std::vector<double> sorted = q;
    std::sort(sorted.begin(), sorted.end());
    const double qm = sorted[sorted.size() / 2];
    if (qm == 0.0 || !std::isfinite(qm) || 1.0 / std::abs(qm) >= kOriginRootTolerance) return false;
    for (double v : q) if (std::abs(v / qm - 1.0) > 0.1) return false;
    // zero or pole: |D| / w^p rises (zero) or falls (pole) by 0.5 log(1 + (w / a)^2)
    auto level = [&](size_t k) { return logAbs[k] - p * std::log(2.0 * M_PI * f[k]); };
    auto law = [&](size_t k) { const double x = 2.0 * M_PI * f[k] * qm; return 0.5 * std::log1p(x * x); };
    const double rise = level(last) - level(0), expected = law(last) - law(0);
    if (!(expected > 0.0) || std::abs(rise / expected - 1.0) > 0.1) return false;   // a pole, or another law
    a = -1.0 / qm;
    return true;
}

std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
    return o;
}

/// Participation of the devices in the eigenvalue @p lam of @p Hk: p_j = |w_j v_j| / |w^T v| per port,
/// summed per device (label before ':'), normalised to 1, largest first.
std::vector<std::pair<std::string, double>> modeShapeAt(const MatrixXcd& Hk, std::complex<double> lam,
        const std::vector<std::string>& portLabels) {
    std::vector<std::pair<std::string, double>> shape;
    const int n = static_cast<int>(Hk.rows());
    if (n == 0 || !Hk.allFinite()) return shape;
    Eigen::ComplexEigenSolver<MatrixXcd> right(Hk, true), left(MatrixXcd(Hk.transpose()), true);
    Eigen::Index jr = 0, jl = 0;
    (right.eigenvalues().array() - lam).abs().minCoeff(&jr);
    (left.eigenvalues().array() - lam).abs().minCoeff(&jl);
    const Eigen::VectorXcd v = right.eigenvectors().col(jr), w = left.eigenvectors().col(jl);
    const std::complex<double> wv = (w.transpose() * v)(0);
    if (std::abs(wv) > 0) {
        std::map<std::string, double> perDevice;
        std::vector<std::string> order;
        for (int j = 0; j < n; ++j) {
            std::string dev = j < static_cast<int>(portLabels.size()) ? portLabels[static_cast<size_t>(j)] : "port " + std::to_string(j + 1);
            const auto colon = dev.find(':');
            if (colon != std::string::npos) dev = dev.substr(0, colon);
            if (!perDevice.count(dev)) order.push_back(dev);
            perDevice[dev] += std::abs(w(j) * v(j)) / std::abs(wv);
        }
        double total = 0.0;
        for (const auto& [k, p] : perDevice) total += p;
        for (const auto& dev : order) shape.emplace_back(dev, total > 0 ? perDevice[dev] / total : 0.0);
        std::stable_sort(shape.begin(), shape.end(),
            [](const auto& a, const auto& b) { return a.second > b.second; });
    }
    return shape;
}
} // namespace

int StabilityEstimate::openLoopRhpOfDevices(const std::vector<std::string>& details, int total,
        const std::vector<std::string>& devices) {
    if (total < 0) return -1;
    // per device: "ID: n" (state matrix), "ID (bands -K..K): n" (periodic linearisation, replaces it)
    std::map<std::string, int> plain, lifted;
    for (const std::string& e : details) {
        const auto colon = e.rfind(": ");
        if (colon == std::string::npos) return -1;
        int count = 0;
        try { count = std::stoi(e.substr(colon + 2)); }
        catch (...) { return -1; }
        std::string id = e.substr(0, colon);
        const auto bands = id.find(" (bands ");
        if (bands != std::string::npos) lifted[id.substr(0, bands)] += count;
        else plain[id] += count;
    }
    // the sum must reproduce the total of the caller (the periodic part adds lifted - lti per device; a device
    // whose lifted count is 0 has no "(bands" entry, which cannot be told apart here: then the total decides)
    std::map<std::string, int> per = plain;
    for (const auto& [id, c] : lifted) per[id] = c;
    int sum = 0;
    for (const auto& [id, c] : per) sum += c;
    if (sum != total) return -1;
    int in = 0;
    for (const auto& [id, c] : per)
        if (std::find(devices.begin(), devices.end(), id) != devices.end()) in += c;
    return in;
}

// ─────────────────────────────────────────────────────────────────────────────
// Characteristic loci
//
// lambda_i(jw), the eigenvalues of H(jw) = Yn Yeq^-1, joined across frequency. det(I + H) is the
// product of (1 + lambda_i), so the loci encircle -1 as often as det(I + H) encircles the origin
// (generalized Nyquist criterion). Each locus is the loop gain of one interaction pattern of the
// cut ports; |1 + lambda| is its margin, and the eigenvectors at the closest approach give the
// mode shape: the participation p_j = |w_j v_j| / |w^T v| of each port (w, v: left and right
// eigenvectors), summed per device.
// ─────────────────────────────────────────────────────────────────────────────
StabilityEstimate::LociData StabilityEstimate::computeLoci(const std::vector<double>& f,
        const std::vector<MatrixXcd>& H, const std::vector<std::string>& portLabels) {
    LociData d;
    if (f.empty() || H.size() != f.size() || H.front().rows() == 0) return d;
    const int n = static_cast<int>(H.front().rows());
    d.f = f;
    d.lambda.assign(f.size(), std::vector<std::complex<double>>(static_cast<size_t>(n)));
    d.minDist.assign(f.size(), std::numeric_limits<double>::infinity());
    Eigen::ComplexEigenSolver<MatrixXcd> es;
    for (size_t k = 0; k < f.size(); ++k) {
        if (H[k].rows() != n || !H[k].allFinite()) {
            for (auto& v : d.lambda[k]) v = std::complex<double>(std::nan(""), std::nan(""));
            continue;
        }
        es.compute(H[k], false);
        const Eigen::VectorXcd ev = es.eigenvalues();
        if (k == 0 || !std::isfinite(std::abs(d.lambda[k - 1][0]))) {
            for (int i = 0; i < n; ++i) d.lambda[k][static_cast<size_t>(i)] = ev(i);
        }
        else {
            // continuity: each locus takes the nearest free eigenvalue (closest pairs first)
            std::vector<std::tuple<double, int, int>> pairs;
            pairs.reserve(static_cast<size_t>(n) * static_cast<size_t>(n));
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < n; ++j)
                    pairs.emplace_back(std::abs(ev(j) - d.lambda[k - 1][static_cast<size_t>(i)]), i, j);
            std::sort(pairs.begin(), pairs.end());
            std::vector<char> usedI(static_cast<size_t>(n), 0), usedJ(static_cast<size_t>(n), 0);
            for (const auto& [dist, i, j] : pairs) {
                if (usedI[static_cast<size_t>(i)] || usedJ[static_cast<size_t>(j)]) continue;
                d.lambda[k][static_cast<size_t>(i)] = ev(j);
                usedI[static_cast<size_t>(i)] = usedJ[static_cast<size_t>(j)] = 1;
            }
        }
        for (int i = 0; i < n; ++i) {
            const double dist = std::abs(1.0 + d.lambda[k][static_cast<size_t>(i)]);
            if (dist < d.minDist[k]) d.minDist[k] = dist;
            if (dist < d.minDistance) { d.minDistance = dist; d.kMin = static_cast<int>(k); d.iMin = i; }
        }
    }
    // The closest approach is taken among the dips inside the range: a minimum at an end of the range
    // is usually the tail of a mode outside it (e.g. the mode at s = 0 of an island: the common angle),
    // which hid an unstable pair at 2 Hz in an island with a synchronous generator and a PV plant.
    {
        int kBest = -1;
        for (size_t k = 1; k + 1 < f.size(); ++k)
            if (std::isfinite(d.minDist[k]) && d.minDist[k] <= d.minDist[k - 1] && d.minDist[k] <= d.minDist[k + 1]
                && (kBest < 0 || d.minDist[k] < d.minDist[static_cast<size_t>(kBest)]))
                kBest = static_cast<int>(k);
        if (kBest >= 0 && kBest != d.kMin) {
            d.kMin = kBest;
            d.minDistance = d.minDist[static_cast<size_t>(kBest)];
            for (int i = 0; i < n; ++i)
                if (std::abs(1.0 + d.lambda[static_cast<size_t>(kBest)][static_cast<size_t>(i)]) == d.minDistance) { d.iMin = i; break; }
        }
    }
    // margins (as harmony.stability.stability_margins): phase crossovers left of 0, gain crossovers |lambda| = 1
    for (int i = 0; i < n; ++i) {
        for (size_t k = 0; k + 1 < f.size(); ++k) {
            const std::complex<double> a = d.lambda[k][static_cast<size_t>(i)], b = d.lambda[k + 1][static_cast<size_t>(i)];
            if (!std::isfinite(std::abs(a)) || !std::isfinite(std::abs(b))) continue;
            if (!(a.imag() == 0 && b.imag() == 0) && (a.imag() == 0 || (a.imag() > 0) != (b.imag() > 0))) {
                const double t = a.imag() != b.imag() ? a.imag() / (a.imag() - b.imag()) : 0.0;
                const double re = a.real() + t * (b.real() - a.real());
                if (re < -1e-9) {
                    if (re < -1.0) ++d.crossingsLeft;
                    const double gm = 1.0 / std::abs(re);
                    if (!(gm >= d.gainMargin)) d.gainMargin = gm;   // also replaces NaN
                }
            }
            const double ma = std::abs(a), mb = std::abs(b);
            if ((ma - 1.0) * (mb - 1.0) <= 0 && ma != mb) {
                const double t = (1.0 - ma) / (mb - ma);
                const std::complex<double> z = a + t * (b - a);
                const double pm = 180.0 - std::abs(std::arg(z) * 180.0 / M_PI);
                if (!(pm >= d.phaseMarginDeg)) d.phaseMarginDeg = pm;
            }
        }
    }
    // mode shape at the closest approach
    if (d.kMin >= 0)
        d.modeShape = modeShapeAt(H[static_cast<size_t>(d.kMin)],
            d.lambda[static_cast<size_t>(d.kMin)][static_cast<size_t>(d.iMin)], portLabels);
    // candidate modes: every dip of every locus inside the range with |1 + lambda_i| < 1 (as for the critical
    // mode), the deepest first, at most kMaxModes; one per frequency point (the estimate is of det(I + H))
    {
        std::vector<LociData::Mode> cand;
        for (int i = 0; i < n; ++i)
            for (size_t k = 1; k + 1 < f.size(); ++k) {
                const double a = std::abs(1.0 + d.lambda[k - 1][static_cast<size_t>(i)]);
                const double b = std::abs(1.0 + d.lambda[k][static_cast<size_t>(i)]);
                const double c = std::abs(1.0 + d.lambda[k + 1][static_cast<size_t>(i)]);
                if (std::isfinite(a) && std::isfinite(b) && std::isfinite(c) && b <= a && b <= c && b < 1.0) {
                    LociData::Mode m;
                    m.k = static_cast<int>(k); m.locus = i; m.distance = b;
                    cand.push_back(m);
                }
            }
        std::stable_sort(cand.begin(), cand.end(), [](const LociData::Mode& a, const LociData::Mode& b) { return a.distance < b.distance; });
        for (auto& m : cand) {
            if (static_cast<int>(d.modes.size()) >= LociData::kMaxModes) break;
            bool sameK = false;
            for (const auto& q : d.modes) sameK = sameK || q.k == m.k;
            if (sameK) continue;
            m.shape = modeShapeAt(H[static_cast<size_t>(m.k)], d.lambda[static_cast<size_t>(m.k)][static_cast<size_t>(m.locus)], portLabels);
            d.modes.push_back(std::move(m));
        }
    }
    return d;
}

StabilityEstimate::ModeEstimate StabilityEstimate::estimateMode(
        const std::function<bool(double, std::complex<double>&)>& g, double fStarHz) {
    ModeEstimate r;
    if (!(fStarHz > 0.0) || !std::isfinite(fStarHz)) return r;
    using cd = std::complex<double>;
    const double w0 = 2.0 * M_PI * fStarHz;
    double wc = w0, h = 0.05 * w0;
    cd sp(std::nan(""), std::nan(""));
    const int m = 11;
    for (int iter = 0; iter < 8; ++iter) {
        // samples g(j w) for w in [wc - h, wc + h]; delta = (s - j wc) / h
        Eigen::MatrixXcd A(m, 4);
        Eigen::VectorXcd rhs(m);
        int used = 0;
        double scale = 0.0;
        std::vector<cd> gs(m);
        std::vector<double> ds(m);
        for (int k = 0; k < m; ++k) {
            const double dl = -1.0 + 2.0 * k / (m - 1);
            const double w = wc + h * dl;
            if (w <= 0.0) continue;
            cd gv;
            if (!g(w / (2.0 * M_PI), gv) || !std::isfinite(std::abs(gv))) continue;
            gs[used] = gv; ds[used] = dl; ++used;
            scale = std::max(scale, std::abs(gv));
        }
        if (used < 6 || !(scale > 0.0)) return r;
        A.conservativeResize(used, 4); rhs.conservativeResize(used);
        for (int k = 0; k < used; ++k) {
            const cd dl(0.0, ds[k]);   // delta of a point on the axis is purely imaginary
            const cd gv = gs[k] / scale;
            // a0 + a1 d + a2 d^2 - b1 d g = g
            A(k, 0) = 1.0; A(k, 1) = dl; A(k, 2) = dl * dl; A(k, 3) = -dl * gv;
            rhs(k) = gv;
        }
        const Eigen::VectorXcd c = A.colPivHouseholderQr().solve(rhs);
        r.fitResidual = (A * c - rhs).norm() / std::max(rhs.norm(), 1e-300);
        // zeros of a2 d^2 + a1 d + a0
        std::vector<cd> roots;
        if (std::abs(c(2)) > 1e-14 * (std::abs(c(1)) + std::abs(c(0)))) {
            const cd disc = std::sqrt(c(1) * c(1) - 4.0 * c(2) * c(0));
            roots = { (-c(1) + disc) / (2.0 * c(2)), (-c(1) - disc) / (2.0 * c(2)) };
        }
        else if (std::abs(c(1)) > 0.0) roots = { -c(0) / c(1) };
        if (roots.empty()) return r;
        cd best = roots[0];
        for (const cd& z : roots) if (std::abs(z) < std::abs(best)) best = z;
        const cd spNew = cd(0.0, wc) + h * best;
        const bool converged = std::isfinite(std::abs(sp)) && std::abs(spNew - sp) < 1e-4 * std::abs(spNew);
        sp = spNew;
        if (!std::isfinite(std::abs(sp)) || sp.imag() <= 0.0 || std::abs(best) > 4.0) {
            // far outside the window: move towards it, or give up
            if (!std::isfinite(std::abs(sp)) || sp.imag() <= 0.0 || iter > 5) return r;
        }
        if (converged && std::abs(best) <= 4.0) break;
        wc = std::clamp(sp.imag(), 0.5 * w0, 2.0 * w0);
        h = std::clamp(std::abs(sp.real()), 1e-3 * wc, 0.3 * wc);
    }
    // residual up to 1 %: the estimate; 1 - 5 %: a rough estimate (flagged, e.g. a strongly unstable mode next to
    // the dq network poles at w0, which a [2/1] fit cannot follow); above: none
    if (!std::isfinite(std::abs(sp)) || sp.imag() <= 0.0 || !(r.fitResidual <= 5e-2)) return r;
    r.ok = r.fitResidual <= 1e-2;
    r.rough = !r.ok;
    r.frequencyHz = sp.imag() / (2.0 * M_PI);
    r.sigma = sp.real();
    r.zeta = -sp.real() / std::abs(sp);
    return r;
}

void StabilityEstimate::writeLoci(const std::string& stem, const LociData& d) const {
    if (d.f.empty()) return;
    const size_t n = d.lambda.front().size();
    {
        std::ofstream c(harmony_output::file(stem + "_loci.csv"));
        c << "frequency_hz,min_abs_1_plus_lambda";
        for (size_t i = 0; i < n; ++i) c << ",lambda" << i + 1 << "_re,lambda" << i + 1 << "_im";
        c << "\n" << std::setprecision(10);
        for (size_t k = 0; k < d.f.size(); ++k) {
            c << d.f[k] << ',' << d.minDist[k];
            for (size_t i = 0; i < n; ++i) c << ',' << d.lambda[k][i].real() << ',' << d.lambda[k][i].imag();
            c << '\n';
        }
    }
    std::ofstream js(harmony_output::file(stem + "_margins.json"));
    auto num = [](double v) { return std::isfinite(v) ? std::to_string(v) : std::string("null"); };
    js << "{\n  \"method\": \"characteristic loci: eigenvalues of H(jw) on the frequency range of the study; "
          "mode shape: participation |w_j v_j| / |w^T v| at the closest approach to -1, summed per device\",\n"
       << "  \"number_of_loci\": " << n << ",\n"
       << "  \"min_distance\": " << num(d.minDistance) << ",\n"
       << "  \"min_distance_frequency_hz\": " << num(d.kMin >= 0 ? d.f[static_cast<size_t>(d.kMin)] : NAN) << ",\n"
       << "  \"critical_locus\": " << d.iMin + 1 << ",\n"
       << "  \"gain_margin\": " << num(d.gainMargin) << ",\n"
       << "  \"phase_margin_deg\": " << num(d.phaseMarginDeg) << ",\n"
       << "  \"crossings_left_of_minus_one\": " << d.crossingsLeft << ",\n"
       << "  \"critical_mode_frequency_hz\": " << num(d.modeFrequencyHz) << ",\n"
       << "  \"critical_mode_real_part\": " << num(d.modeSigma) << ",\n"
       << "  \"critical_mode_damping_ratio\": " << num(d.modeZeta) << ",\n"
       << "  \"critical_mode_basis\": \"" << jsonEscape(d.criticalBasis) << "\",\n"
       << "  \"critical_mode_device\": \"" << jsonEscape(d.criticalDevice) << "\",\n"
       << "  \"critical_mode_note\": \"" << jsonEscape(d.criticalNote) << "\",\n";
    {
        const LociData::Mode* ld = d.leastDamped >= 0 ? &d.modes[static_cast<size_t>(d.leastDamped)] : nullptr;
        js << "  \"least_damped_mode_frequency_hz\": " << num(ld ? ld->frequencyHz : NAN) << ",\n"
           << "  \"least_damped_mode_real_part\": " << num(ld ? ld->sigma : NAN) << ",\n"
           << "  \"least_damped_mode_damping_ratio\": " << num(ld ? ld->zeta : NAN) << ",\n"
           << "  \"least_damped_mode_device\": \"" << jsonEscape(ld && !ld->shape.empty() ? ld->shape.front().first : std::string()) << "\",\n"
           << "  \"modes\": [";
        for (size_t i = 0; i < d.modes.size(); ++i) {
            const LociData::Mode& m = d.modes[i];
            js << (i ? "," : "") << "\n    {\"frequency_hz\": " << num(m.frequencyHz) << ", \"real_part\": " << num(m.sigma)
               << ", \"damping_ratio\": " << num(m.zeta) << ", \"rough\": " << (m.rough ? "true" : "false")
               << ", \"fit_residual\": " << num(m.fitResidual) << ", \"distance\": " << num(m.distance)
               << ", \"distance_frequency_hz\": " << num(m.k >= 0 ? d.f[static_cast<size_t>(m.k)] : NAN)
               << ", \"locus\": " << m.locus + 1
               << ", \"device\": \"" << jsonEscape(m.shape.empty() ? std::string() : m.shape.front().first) << "\""
               << ", \"participation\": " << num(m.shape.empty() ? NAN : m.shape.front().second) << "}";
        }
        js << (d.modes.empty() ? "" : "\n  ") << "],\n";
    }
    js << "  \"mode_shape\": [";
    for (size_t i = 0; i < d.modeShape.size(); ++i)
        js << (i ? ", " : "") << "{\"device\": \"" << jsonEscape(d.modeShape[i].first) << "\", \"participation\": " << num(d.modeShape[i].second) << "}";
    js << "]\n}\n";
}

void StabilityEstimate::writeNyquistCount(const std::string& stem, const std::vector<double>& f,
    const std::vector<double>& argClosed, const std::vector<double>& logAbsClosed,
    const std::vector<double>& argIH, const std::vector<double>& logAbsIH, bool exactNodal) const
{
    double stepCl = 0, resCl = 0, stepIH = 0, resIH = 0;
    int m0 = 0, kInf = 0, m0h = 0, kh = 0;
    EndInfo ends;
    // A single real zero of the determinant within kOriginRootTolerance of the origin is the closed-loop mode at
    // s = 0 at the accuracy of the operating point: it is moved to the origin (D s / (s - a)) before the count, in
    // both determinants (they share their zeros), and reported with its value. The grid file keeps the determinant
    // of the model.
    double originRoot = 0.0;
    const bool originZero = nearOriginZero(f, argClosed, logAbsClosed, originRoot);
    std::vector<double> argCount = argClosed, logCount = logAbsClosed, argIHCount = argIH, logIHCount = logAbsIH;
    if (originZero)
        for (size_t k = 0; k < f.size(); ++k) {
            const double w = 2.0 * M_PI * f[k];
            const double dArg = std::atan2(w, -originRoot) - M_PI / 2.0;
            const double dLog = 0.5 * std::log(w * w + originRoot * originRoot) - std::log(w);
            argCount[k] -= dArg; logCount[k] -= dLog;
            if (k < argIHCount.size() && k < logIHCount.size()) { argIHCount[k] -= dArg; logIHCount[k] -= dLog; }
        }
    const int Ncl = encirclements(f, argCount, logCount, stepCl, resCl, m0, kInf, &ends);
    const int Nih = encirclements(f, argIHCount, logIHCount, stepIH, resIH, m0h, kh);
    const double tol = M_PI / 12.0;
    std::vector<std::string> notes;
    // A half-turn that stays between two points however close they are is a zero or a pole of the
    // determinant on the imaginary axis. A zero (|D| -> 0 at the turn) is an undamped closed-loop mode; a pole
    // (|D| -> infinity) is an undamped open-loop branch, e.g. a lossless inductor in the dq frame at +-j w0,
    // not a closed-loop mode. The direction of a sampled turn is arbitrary; the contour passes both on the
    // right (outside the right half-plane), which turns the phase by +180 deg at a zero, -180 deg at a pole.
    std::vector<double> axisModes, axisPoles;
    int axisDrops = 0, axisPoleRises = 0;
    bool unresolved = false;
    for (size_t k = 0; k + 1 < f.size(); ++k) {
        const double d = std::remainder(argClosed[k + 1] - argClosed[k], 2.0 * M_PI);
        if (std::abs(d) <= M_PI / 2.0) continue;
        if (f[k + 1] - f[k] <= 1e-9 * f[k] && std::abs(d) > 0.9 * M_PI) {
            // |D| at the two points of the turn against the points next to them (farther from the turn)
            double outer = 0.0;
            int nOuter = 0;
            if (k > 0) { outer += logAbsClosed[k - 1]; ++nOuter; }
            if (k + 2 < f.size()) { outer += logAbsClosed[k + 2]; ++nOuter; }
            const double inner = 0.5 * (logAbsClosed[k] + logAbsClosed[k + 1]);
            if (nOuter > 0 && inner > outer / nOuter) {
                axisPoles.push_back(f[k]);
                if (d > 0) ++axisPoleRises;
            }
            else {
                axisModes.push_back(f[k]);
                if (d < 0) ++axisDrops;
            }
        }
        else unresolved = true;
    }
    if (unresolved || (axisModes.empty() && stepIH > M_PI / 2.0))
        notes.push_back("phase changes by more than 90 deg between grid points; use more frequency points");
    if (!axisModes.empty()) {
        std::ostringstream os;
        os << "undamped mode on the imaginary axis at";
        for (size_t i = 0; i < axisModes.size() && i < 6; ++i) os << (i ? "," : "") << " " << axisModes[i] << " Hz";
        if (axisModes.size() > 6) os << " ... (" << axisModes.size() << " in total)";
        notes.push_back(os.str());
    }
    if (!axisPoles.empty()) {
        std::ostringstream os;
        os << "pole of the determinant on the imaginary axis at";
        for (size_t i = 0; i < axisPoles.size() && i < 6; ++i) os << (i ? "," : "") << " " << axisPoles[i] << " Hz";
        if (axisPoles.size() > 6) os << " ... (" << axisPoles.size() << " in total)";
        os << ": an undamped open-loop branch (e.g. a lossless inductor in the dq frame at the network frequency), "
              "not a closed-loop mode; the contour passes it on the right";
        notes.push_back(os.str());
    }
    if (resCl > tol) {
        std::ostringstream os;
        os << "the phase has not settled at the ends of the frequency range (count grid " << f.front() << " - " << f.back()
           << " Hz; slope of log|D| " << ends.slopeLo << " at the low end, " << ends.slopeHi << " at the high end: a corner "
              "of the models beyond the grid, e.g. a very small inductance against a very large resistance, or a "
              "model that is not real-rational)";
        notes.push_back(os.str());
    }
    if (count_nonfinite_ > 0)
        notes.push_back(std::to_string(count_nonfinite_) + " linear solve(s) of the count had a non-finite matrix "
            "(replaced by 1e-12 I): the determinant at those frequencies is not that of the model");
    if (!exactNodal)
        notes.push_back("legacy cut: internal network blocks not included in the count");
    if (count_slope_budget_ > 0)
        notes.push_back("large network: the magnitude-slope refinement stopped at " + std::to_string(count_slope_budget_)
            + " frequency points (only the phase test refined further); two resonances between two points could hide a full turn");
    if (count_open_cut_)
        notes.push_back("nothing is connected at the device terminals (no network, source or load): the count "
            "describes the open-circuited device, not a system; connect the device to a grid for a verdict");
    if (m0 > 0)
        notes.push_back("closed-loop mode at s = 0 (marginal)");
    if (originZero) {
        std::ostringstream os;
        os << "closed-loop mode at s = 0 (marginal): a real root of the determinant at " << std::showpos << originRoot
           << std::noshowpos << " 1/s, within " << kOriginRootTolerance << " 1/s of the origin, which the operating point does not resolve";
        notes.push_back(os.str());
    }
    const bool knownP = open_loop_rhp_ >= 0;
    // P of the devices whose stamps are in the determinant: a device in an electrically separate part of
    // the network (not connected to the cut) does not enter det, so its RHP poles do not belong in P either
    int P = open_loop_rhp_;
    if (knownP && cut_devices_valid_) {
        const int in = openLoopRhpOfDevices(open_loop_details_, open_loop_rhp_, cut_devices_);
        if (in >= 0) P = in;
    }
    const int Z = knownP ? P - Ncl : -1;   // closed-loop RHP poles (Z = P - N_ccw)
    // A clockwise half-turn at a zero on the axis counted its pole pair in the right half-plane, a
    // counter-clockwise half-turn at a pole on the axis left one of P out; without these the count of poles
    // in the open right half-plane must still be >= 0.
    const int Zopen = Z - 2 * axisDrops + 2 * axisPoleRises;
    if (knownP && Zopen < 0)
        notes.push_back("inconsistent count (more encirclements than open-loop RHP poles): a device has RHP "
            "poles that its state matrix does not show, or the response is not resolved");
    const bool marginal = m0 > 0 || originZero || !axisModes.empty();
    const size_t expected = (m0 > 0 ? 1 : 0) + (originZero ? 1 : 0) + (axisModes.empty() ? 0 : 1) + (axisPoles.empty() ? 0 : 1)
        + (count_slope_budget_ > 0 ? 1 : 0);   // budget and axis-pole notes: caveats, not failures
    const bool reliable = notes.size() == expected;
    std::string verdict = "undetermined";
    if (knownP && reliable) verdict = Zopen > 0 ? "unstable" : (marginal ? "marginal" : "stable");
    // the summary gives the poles in the open right half-plane; modes on the axis are named apart
    std::string zText = knownP ? std::to_string(Zopen) : std::string("?");
    if (!axisModes.empty() || m0 > 0 || originZero) zText += " (+ mode on the imaginary axis)";
    loci_[stem].countSummary = "exact count: Z = " + zText + ", " + verdict;

    // Unstable count: the critical mode of the margins is the unstable mode of the loci (most negative damping
    // ratio among the estimated modes), not the closest approach to -1, which can be a stable mode (CIGRE DCS2
    // grid, droop gain x16: Z = 2 at 52 Hz while the closest approach was the stable 213 Hz mode). Without an
    // unstable estimate no mode is named as critical.
    if (knownP && Zopen > 0) {
        LociData& d = loci_[stem];
        if (!d.f.empty()) {
            // an estimate within the 1 % fit limit first; else the least damped rough one (fit residual 1 - 5 %)
            const LociData::Mode* worst = nullptr;
            for (int pass = 0; pass < 2 && !worst; ++pass)
                for (const auto& m : d.modes)
                    if (m.rough == (pass == 1) && std::isfinite(m.zeta) && m.sigma > 0.0 && (!worst || m.zeta < worst->zeta)) worst = &m;
            std::ostringstream os;
            if (worst) {
                if (!(std::isfinite(d.modeZeta) && std::abs(worst->frequencyHz - d.modeFrequencyHz) <= 1e-6 * worst->frequencyHz)) {
                    d.modeFrequencyHz = worst->frequencyHz; d.modeSigma = worst->sigma; d.modeZeta = worst->zeta;
                    d.criticalDevice = worst->shape.empty() ? std::string() : worst->shape.front().first;
                }
                os << std::setprecision(4) << d.modeFrequencyHz << " Hz, damping ratio " << std::setprecision(3)
                   << 100.0 * d.modeZeta << "%" << (d.criticalDevice.empty() ? "" : " (" + d.criticalDevice + ")");
                if (worst->rough) {
                    std::ostringstream res;
                    res << std::setprecision(2) << 100.0 * worst->fitResidual;
                    d.criticalBasis = "unstable mode, rough estimate (fit residual " + res.str() + " %)";
                    d.criticalNote = "Z = " + std::to_string(Zopen) + ": no estimate of an unstable mode passes the 1 % fit limit; "
                        "the critical mode is the least damped rough estimate (fit residual " + res.str() + " %, limit 5 %): "
                        "frequency and damping are indicative only (a strongly unstable mode, or one next to other poles "
                        "and zeros of det(I + H), e.g. the dq network poles at the network frequency)";
                    std::cout << "[stability_assessment] " << stem << ": Z = " << Zopen << " > 0: critical mode (rough estimate, fit residual "
                              << res.str() << " %) " << os.str() << "\n";
                }
                else {
                    d.criticalBasis = "least damped unstable mode of the loci (Z > 0)";
                    std::cout << "[stability_assessment] " << stem << ": Z = " << Zopen << " > 0: critical mode " << os.str() << "\n";
                }
            }
            else {
                if (std::isfinite(d.modeZeta))
                    os << "the closest approach to -1 (" << std::setprecision(4) << d.modeFrequencyHz << " Hz, damping ratio "
                       << std::setprecision(3) << 100.0 * d.modeZeta << "%) is a stable mode; ";
                os << "Z = " << Zopen << " but no unstable mode was estimated from the dips of the loci on the range of "
                      "the study (no estimate with a fit residual below 5 %; the mode may lie outside the range or away "
                      "from a dip): no critical mode is named";
                d.criticalNote = os.str();
                d.criticalBasis = "none (Z > 0, no unstable mode estimated)";
                d.modeFrequencyHz = d.modeSigma = d.modeZeta = std::numeric_limits<double>::quiet_NaN();
                d.criticalDevice.clear();
                std::cout << "[stability_assessment] " << stem << ": " << d.criticalNote << "\n";
            }
            writeLoci(stem, d);
        }
    }

    {
        // the curve the count was taken on: frequency, unwrapped phase and magnitude of the determinant
        double unused = 0;
        const std::vector<double> ph = unwrapPhase(argClosed, unused);
        std::ofstream g(harmony_output::file(stem + "_nyquist_grid.csv"));
        {
            LociData& d = loci_[stem];
            d.gridF = f;
            d.gridPhaseDeg.resize(ph.size());
            d.gridLog10Det.resize(ph.size());
            for (size_t k = 0; k < f.size(); ++k) { d.gridPhaseDeg[k] = ph[k] * 180.0 / M_PI; d.gridLog10Det[k] = logAbsClosed[k] / std::log(10.0); }
        }
        g << "frequency_hz,phase_deg,log10_abs_det\n" << std::setprecision(12);
        for (size_t k = 0; k < f.size(); ++k)
            g << f[k] << ',' << ph[k] * 180.0 / M_PI << ',' << logAbsClosed[k] / std::log(10.0) << '\n';
    }
    std::ofstream js(harmony_output::file(stem + "_nyquist.json"));
    js << "{\n  \"method\": \"generalized Nyquist: Z = P - N, N = counter-clockwise encirclements of the origin by "
          "det of the closed-loop nodal matrix over the full Nyquist contour\",\n"
       << "  \"frequency_range_hz\": [" << f.front() << ", " << f.back() << "],\n"
       << "  \"open_loop_rhp_poles\": " << (knownP ? std::to_string(P) : std::string("null")) << ",\n"
       << "  \"open_loop_rhp_poles_all_devices\": " << (knownP ? std::to_string(open_loop_rhp_) : std::string("null")) << ",\n"
       << "  \"open_loop_details\": [";
    for (size_t i = 0; i < open_loop_details_.size(); ++i) js << (i ? ", " : "") << "\"" << jsonEscape(open_loop_details_[i]) << "\"";
    js << "],\n  \"devices_in_count\": ";
    if (cut_devices_valid_) {
        js << "[";
        for (size_t i = 0; i < cut_devices_.size(); ++i) js << (i ? ", " : "") << "\"" << jsonEscape(cut_devices_[i]) << "\"";
        js << "]";
    }
    else js << "null";
    js << ",\n  \"operating_point\": ";
    if (op_source_.empty()) js << "null";
    else
        js << "{\"source\": \"" << jsonEscape(op_source_) << "\", \"vsc_control\": "
           << (op_vsc_control_ < 0 ? "null" : (op_vsc_control_ ? "true" : "false"))
           << ", \"failed\": " << (op_failed_ ? "true" : "false") << ", \"note\": \"" << jsonEscape(op_note_) << "\"}";
    js << ",\n  \"encirclements_closed_loop_det\": " << Ncl << ",\n"
       << "  \"encirclements_det_I_plus_H\": " << Nih << ",\n"
       << "  \"closed_loop_rhp_poles\": " << (knownP ? std::to_string(Z) : std::string("null")) << ",\n"
       << "  \"closed_loop_open_rhp_poles\": " << (knownP ? std::to_string(Zopen) : std::string("null")) << ",\n"
       << "  \"max_phase_step_deg\": " << std::max(stepCl, stepIH) * 180.0 / M_PI << ",\n"
       << "  \"end_residual_deg\": " << resCl * 180.0 / M_PI << ",\n"
       << "  \"root_moved_to_origin\": " << (originZero ? [&] { std::ostringstream o; o << originRoot; return o.str(); }() : std::string("null")) << ",\n"
       << "  \"low_end\": {\"phase_deg\": " << ends.phaseLoDeg << ", \"slope\": " << ends.slopeLo << "},\n"
       << "  \"high_end\": {\"phase_deg\": " << ends.phaseHiDeg << ", \"slope\": " << ends.slopeHi << "},\n"
       << "  \"reliable\": " << (reliable ? "true" : "false") << ",\n"
       << "  \"verdict\": \"" << verdict << "\",\n  \"notes\": [";
    for (size_t i = 0; i < notes.size(); ++i) js << (i ? ", " : "") << "\"" << jsonEscape(notes[i]) << "\"";
    js << "]\n}\n";
    std::cout << "[stability_assessment] " << stem << ": generalized Nyquist count N = " << Ncl
              << " (det(I+H): " << Nih << "), open-loop RHP poles P = " << (knownP ? std::to_string(P) : "?")
              << (knownP && P != open_loop_rhp_ ? " (of " + std::to_string(open_loop_rhp_) + " over all devices; the others are not connected to the cut)" : std::string())
              << " -> closed-loop RHP poles Z = " << (knownP ? std::to_string(Z) : "?") << ": " << verdict;
    for (const auto& s : notes) std::cout << "; " << s;
    std::cout << " -> " << stem << "_nyquist.json\n";
}

void StabilityEstimate::writeFileZin(string converter_name, string location,
        double start_frequency, double end_frequency, int number_of_points) {
    const std::string tag = yeff_ ? "_yeff" : "";
    writeComplexMatrixCsv(
        harmony_output::file(cutStem(converter_name, location) + tag + "_Zin.csv"),
        number_of_points, start_frequency, end_frequency,
        [&](double frequency) {
            return compute_driving_point_impedance(converter_name, location, frequency);
        });
}

void StabilityEstimate::bodeplotTF(string converter_name, string location,
        double start_frequency, double end_frequency, int number_of_points) {

    // Determine expected TF size from one evaluation at start_frequency
    MatrixXcd TF0 = compute_transfer_function(converter_name, location, start_frequency);
    if (TF0.rows() > kNetworkViewPorts) {   // many ports: the network view instead of n^2 entries
        networkView(converter_name, location, start_frequency, end_frequency, number_of_points);
        return;
    }
    int num_values = static_cast<int>(TF0.rows() * TF0.cols());

    std::vector<std::string> labels;
    for (int i = 0; i < TF0.rows(); ++i)
        for (int j = 0; j < TF0.cols(); ++j)
            labels.push_back("TF_{" + std::to_string(i + 1) + "," + std::to_string(j + 1) + "}");

    std::vector<double> frequencies;
    std::vector<std::vector<double>> magnitudes(number_of_points,
                                                std::vector<double>(num_values, 0.0));
    std::vector<std::vector<double>> phases(number_of_points,
                                            std::vector<double>(num_values, 0.0));

    double gap = std::pow(10.0, (std::log10(end_frequency) - std::log10(start_frequency))
                                / (number_of_points - 1));
    double frequency = start_frequency;
    for (int p = 0; p < number_of_points; p++) {
        frequencies.push_back(frequency);
		MatrixXcd TF = compute_transfer_function(converter_name, location, frequency);
        for (int i = 0; i < TF.rows(); ++i)
            for (int j = 0; j < TF.cols(); ++j) {
                int k = TF.cols() * i + j;
                magnitudes[p][k] = 20.0 * std::log10(std::abs(TF(i,j)));
                phases[p][k]     = std::arg(TF(i,j)) * 180.0 / M_PI;
            }
        frequency *= gap;
    }
    bode_plot_implot(frequencies, magnitudes, phases, labels,
                     "TF of power system cut on " + location +
                     " side of " + converter_name);
}

// Network view: characteristic loci, mode shape, distance to -1 and the exact count of
// a cut with more than kNetworkViewPorts ports. Reuses the loci of the study when the range is the
// same (the usual case: writeFilesTFandZin runs before the plot).
void StabilityEstimate::networkView(const std::string& converter_name, const std::string& location,
        double start_frequency, double end_frequency, int number_of_points) {
    const std::string stem = cutStem(converter_name, location) + (yeff_ ? "_yeff" : "");
    const int n = std::max(number_of_points, 2);
    LociData d;
    const LociData* have = lociOf(stem);
    const bool reuse = have && static_cast<int>(have->f.size()) == n && !have->lambda.empty()
        && std::abs(have->f.front() - start_frequency) <= 1e-9 * start_frequency
        && std::abs(have->f.back() - end_frequency) <= 1e-9 * end_frequency;
    if (reuse) d = *have;
    else {
        std::vector<double> f;
        std::vector<MatrixXcd> H;
        for (int p = 0; p < n; ++p) {
            const double frequency = logFrequency(start_frequency, end_frequency, n, p);
            f.push_back(frequency);
            H.push_back(compute_transfer_function(converter_name, location, frequency));
        }
        d = computeLoci(f, H, cut_labels_);
        if (have) {
            d.gridF = have->gridF; d.gridPhaseDeg = have->gridPhaseDeg; d.countSummary = have->countSummary;
            if (std::abs(have->modeFrequencyHz - (d.kMin >= 0 ? d.f[static_cast<size_t>(d.kMin)] : 0.0)) < 0.5 * have->modeFrequencyHz) {
                d.modeFrequencyHz = have->modeFrequencyHz; d.modeZeta = have->modeZeta;
            }
        }
    }
    NetworkLociPlotData pd;
    pd.f = d.f; pd.lambda = d.lambda; pd.minDist = d.minDist;
    pd.kMin = d.kMin; pd.iMin = d.iMin; pd.minDistance = d.minDistance;
    pd.gridF = d.gridF; pd.gridPhaseDeg = d.gridPhaseDeg; pd.modeShape = d.modeShape;
    std::ostringstream sum;
    sum << stem << ": " << (d.lambda.empty() ? 0 : d.lambda.front().size()) << " ports";
    if (d.kMin >= 0)
        sum << ", closest approach of the loci to -1: |1+lambda| = " << std::setprecision(3) << d.minDistance
            << " at " << std::setprecision(4) << d.f[static_cast<size_t>(d.kMin)] << " Hz";
    if (std::isfinite(d.modeZeta))
        sum << "; critical mode " << std::setprecision(4) << d.modeFrequencyHz << " Hz, damping " << std::setprecision(3)
            << 100.0 * d.modeZeta << "%";
    if (!d.countSummary.empty()) sum << "; " << d.countSummary;
    sum << ".\nLoci: blue, the one closest to -1 in red (dot: closest approach), x: -1, grey: unit circle. Mode shape: participation of the devices in the red locus.";
    pd.summary = sum.str();
    network_loci_plot_implot(pd, "Network view: " + stem);
}

void StabilityEstimate::nyquistplotTF(string converter_name, string location,
        double start_frequency, double end_frequency, int number_of_points) {

    MatrixXcd TF0 = compute_transfer_function(converter_name, location, start_frequency);
    if (TF0.rows() > kNetworkViewPorts) {   // many ports: the network view instead of n^2 entries
        networkView(converter_name, location, start_frequency, end_frequency, number_of_points);
        return;
    }
    int num_values = static_cast<int>(TF0.rows() * TF0.cols());

    std::vector<std::string> labels;
    for (int i = 0; i < TF0.rows(); ++i)
        for (int j = 0; j < TF0.cols(); ++j)
            labels.push_back("TF_{" + std::to_string(i + 1) + "," + std::to_string(j + 1) + "}");

    std::vector<std::vector<std::complex<double>>> TF(
        number_of_points, std::vector<std::complex<double>>(num_values, 0.0));

    double gap = std::pow(10.0, (std::log10(end_frequency) - std::log10(start_frequency))
                                / (number_of_points - 1));
    double frequency = start_frequency;
    for (int p = 0; p < number_of_points; p++) {
        MatrixXcd TF_freq = compute_transfer_function(converter_name, location, frequency);
        for (int i = 0; i < TF_freq.rows(); ++i)
            for (int j = 0; j < TF_freq.cols(); ++j)
				TF[p][TF_freq.cols() * i + j] = TF_freq(i, j);
        frequency *= gap;
    }
    nyquist_plot_implot(TF, labels,
                        "Nyquist Plot of TF on " + location +
                        " side of " + converter_name);
}
