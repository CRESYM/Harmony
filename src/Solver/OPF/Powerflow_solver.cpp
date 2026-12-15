/**
 * @file Powerflow_solver.cpp
 * @brief Implementation of the PowerFlow OPF solver algorithms.
 */
#include "Powerflow.h"
#include "Solver/Helper_Functions/Helper_Functions.h"
#include "network/Bus.h"
#include "ui/Visualization.h"
#include "core/Output_paths.h"

#include "Opf_model.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

using namespace std;

namespace {
    // Terminal flows of one AC branch (MATPOWER pi model: series Ys, charging b, tap t e^{j shift} at the from end),
    // in pu, from the products of the model c_ft = Vf Vt cos(th_f - th_t), s_ft = Vf Vt sin(th_t - th_f) (ss of the
    // relaxation) and c_ff = Vf^2, c_tt = Vt^2. S_f = conj(Yff) c_ff + conj(Yft) Vf conj(Vt), Vf conj(Vt) = c_ft - j s_ft.
    struct BranchFlow { double pf = 0.0, qf = 0.0, pt = 0.0, qt = 0.0; };
    BranchFlow branchFlowPu(const Eigen::MatrixXd& branch, int k, double cff, double ctt, double cft, double sft) {
        using cd = std::complex<double>;
        BranchFlow out;
        const double status = branch(k, 10);
        if (status == 0.0) return out;
        const cd Ys = status / cd(branch(k, 2), branch(k, 3));
        const double Bc = status * branch(k, 4);
        const double ratio = branch(k, 8) != 0.0 ? branch(k, 8) : 1.0;
        const cd t = ratio * std::exp(cd(0.0, branch(k, 9) * kPi / 180.0));
        const cd Ytt = Ys + cd(0.0, 0.5 * Bc);
        const cd Yff = Ytt / (t * std::conj(t));
        const cd Yft = -Ys / std::conj(t);
        const cd Ytf = -Ys / t;
        const cd Sf = std::conj(Yff) * cff + std::conj(Yft) * cd(cft, -sft);
        const cd St = std::conj(Ytt) * ctt + std::conj(Ytf) * cd(cft, sft);
        out.pf = Sf.real(); out.qf = Sf.imag(); out.pt = St.real(); out.qt = St.imag();
        return out;
    }

    // The same flows as linear functions of the model products: pf = pf[0] c_ff + pf[1] c_ft + pf[2] s_ft,
    // qf likewise; pt = pt[0] c_tt + pt[1] c_ft + pt[2] s_ft, qt likewise (coefficients of branchFlowPu).
    struct BranchFlowCoef { double pf[3] = {}, qf[3] = {}, pt[3] = {}, qt[3] = {}; };
    BranchFlowCoef branchFlowCoef(const Eigen::MatrixXd& branch, int k) {
        using cd = std::complex<double>;
        BranchFlowCoef c;
        const double status = branch(k, 10);
        if (status == 0.0) return c;
        const cd Ys = status / cd(branch(k, 2), branch(k, 3));
        const double Bc = status * branch(k, 4);
        const double ratio = branch(k, 8) != 0.0 ? branch(k, 8) : 1.0;
        const cd t = ratio * std::exp(cd(0.0, branch(k, 9) * kPi / 180.0));
        const cd Ytt = Ys + cd(0.0, 0.5 * Bc);
        const cd A = std::conj(Ytt / (t * std::conj(t)));   // conj(Yff)
        const cd B = std::conj(-Ys / std::conj(t));          // conj(Yft): B (c_ft - j s_ft)
        const cd C = std::conj(Ytt);
        const cd D = std::conj(-Ys / t);                     // conj(Ytf): D (c_ft + j s_ft)
        c.pf[0] = A.real(); c.pf[1] = B.real(); c.pf[2] = B.imag();
        c.qf[0] = A.imag(); c.qf[1] = B.imag(); c.qf[2] = -B.real();
        c.pt[0] = C.real(); c.pt[1] = D.real(); c.pt[2] = -D.imag();
        c.qt[0] = C.imag(); c.qt[1] = D.imag(); c.qt[2] = D.real();
        return c;
    }

    // Newton-Raphson AC power flow in polar form (as MATPOWER newtonpf): type 3 slack (V, theta held), 2 PV (V, P held),
    // 1 PQ. Vm, Va in/out; Sspec = P + jQ specified net injections in pu. Returns true when the largest mismatch
    // (maxMis, pu) is below tol. Sparse Jacobian (the pattern of the bus admittance matrix) and sparse LU, so the
    // work grows with the number of branches.
    bool newtonPowerFlow(const Eigen::SparseMatrix<std::complex<double>>& Ysp, const std::vector<int>& type,
        const Eigen::VectorXcd& Sspec, Eigen::VectorXd& Vm, Eigen::VectorXd& Va, double tol, int maxIter, double& maxMis) {
        using cd = std::complex<double>;
        const int n = static_cast<int>(Vm.size());
        const Eigen::SparseMatrix<cd>& Y = Ysp;
        std::vector<int> pvpq, pq;
        std::vector<int> colA(static_cast<size_t>(n), -1), colM(static_cast<size_t>(n), -1);   // bus -> angle / magnitude unknown
        for (int i = 0; i < n; ++i) {
            if (type[static_cast<size_t>(i)] == 1 || type[static_cast<size_t>(i)] == 2) { colA[static_cast<size_t>(i)] = static_cast<int>(pvpq.size()); pvpq.push_back(i); }
            if (type[static_cast<size_t>(i)] == 1) { colM[static_cast<size_t>(i)] = static_cast<int>(pq.size()); pq.push_back(i); }
        }
        const int na = static_cast<int>(pvpq.size()), nm = static_cast<int>(pq.size());
        Eigen::VectorXcd V(n);
        auto update = [&]() {
            for (int i = 0; i < n; ++i) V(i) = std::polar(Vm(i), Va(i));
            const Eigen::VectorXcd mis = V.cwiseProduct((Y * V).conjugate()) - Sspec;
            Eigen::VectorXd F(na + nm);
            for (int r = 0; r < na; ++r) F(r) = mis(pvpq[static_cast<size_t>(r)]).real();
            for (int r = 0; r < nm; ++r) F(na + r) = mis(pq[static_cast<size_t>(r)]).imag();
            maxMis = F.size() > 0 ? F.cwiseAbs().maxCoeff() : 0.0;
            return F;
        };
        Eigen::VectorXd F = update();
        for (int it = 0; it < maxIter && maxMis > tol; ++it) {
            const Eigen::VectorXcd I = Y * V;
            // dS_i/dVa_j = j V_i conj(delta_ij I_i - Y_ij V_j); dS_i/dVm_j = V_i conj(Y_ij V_j/|V_j|) + delta_ij conj(I_i) V_i/|V_i|
            std::vector<Eigen::Triplet<double>> trip;
            trip.reserve(static_cast<size_t>(4 * (Y.nonZeros() + n)));
            // row of bus i: the P equation (when its angle is unknown) and the Q equation (when its magnitude is)
            auto put = [&](int i, int j, const cd& dA, const cd& dM) {
                const int rP = colA[static_cast<size_t>(i)], rQ = colM[static_cast<size_t>(i)];
                const int cA = colA[static_cast<size_t>(j)], cM = colM[static_cast<size_t>(j)];
                if (rP >= 0 && cA >= 0) trip.emplace_back(rP, cA, dA.real());
                if (rP >= 0 && cM >= 0) trip.emplace_back(rP, na + cM, dM.real());
                if (rQ >= 0 && cA >= 0) trip.emplace_back(na + rQ, cA, dA.imag());
                if (rQ >= 0 && cM >= 0) trip.emplace_back(na + rQ, na + cM, dM.imag());
            };
            for (int j = 0; j < Y.outerSize(); ++j) {
                const cd vn = V(j) / std::abs(V(j));
                for (Eigen::SparseMatrix<cd>::InnerIterator it(Y, j); it; ++it) {
                    const int i = static_cast<int>(it.row());
                    put(i, j, cd(0.0, 1.0) * V(i) * std::conj(-it.value() * V(j)), V(i) * std::conj(it.value() * vn));
                }
            }
            for (int i = 0; i < n; ++i)   // the terms with the bus current (diagonal)
                put(i, i, cd(0.0, 1.0) * V(i) * std::conj(I(i)), std::conj(I(i)) * V(i) / std::abs(V(i)));
            Eigen::SparseMatrix<double> J(na + nm, na + nm);
            J.setFromTriplets(trip.begin(), trip.end());   // entries of the same position are summed
            J.makeCompressed();
            Eigen::SparseLU<Eigen::SparseMatrix<double>> lu;
            lu.compute(J);
            if (lu.info() != Eigen::Success) return false;
            const Eigen::VectorXd dx = lu.solve(-F);
            if (lu.info() != Eigen::Success || !dx.allFinite()) return false;
            for (int r = 0; r < na; ++r) Va(pvpq[static_cast<size_t>(r)]) += dx(r);
            for (int r = 0; r < nm; ++r) Vm(pq[static_cast<size_t>(r)]) += dx(na + r);
            F = update();
            if (!std::isfinite(maxMis)) return false;
        }
        return maxMis <= tol;
    }
} // namespace


Eigen::SparseMatrix<std::complex<double>> PowerFlow::makeYbus(double baseMVA, const Eigen::MatrixXd& bus, const Eigen::MatrixXd& branch) {
    int nb = bus.rows();
    int nl = branch.rows();

    Eigen::VectorXd stat = branch.col(10);
    Eigen::VectorXcd Ys = stat.array() / (branch.col(2).array() + std::complex<double>(0, 1) * branch.col(3).array());
    Eigen::VectorXd Bc = stat.array() * branch.col(4).array();

    Eigen::VectorXd tap = Eigen::VectorXd::Ones(nl);
    for (int i = 0; i < nl; ++i) {
        if (branch(i, 8) != 0) {
            tap(i) = branch(i, 8);
        }
    }

    Eigen::VectorXd shifts = branch.col(9).cast<double>();
    Eigen::VectorXcd tap_shifted = tap.array() * (std::complex<double>(0, kPi / 180.0) * shifts.array()).exp();

    Eigen::VectorXcd Ytt = Ys + std::complex<double>(0, 0.5) * Bc;
    Eigen::VectorXcd Yff = Ytt.array() / (tap_shifted.array() * tap_shifted.array().conjugate());
    Eigen::VectorXcd Yft = -Ys.array() / tap_shifted.array().conjugate();
    Eigen::VectorXcd Ytf = -Ys.array() / tap_shifted.array();

    Eigen::VectorXcd Ysh = (bus.col(4).array() + std::complex<double>(0, 1) * bus.col(5).array()) / baseMVA;

    // Bus indices
    Eigen::VectorXi f = branch.col(0).cast<int>().array() - 1;
    Eigen::VectorXi t = branch.col(1).cast<int>().array() - 1;

    // Build Ybus
    Eigen::SparseMatrix<std::complex<double>> Ybus(nb, nb);
    for (int i = 0; i < nl; ++i) {
        Ybus.coeffRef(f(i), f(i)) += Yff(i);
        Ybus.coeffRef(t(i), t(i)) += Ytt(i);
        Ybus.coeffRef(f(i), t(i)) += Yft(i);
        Ybus.coeffRef(t(i), f(i)) += Ytf(i);
    }
    for (int i = 0; i < nb; ++i) {
        Ybus.coeffRef(i, i) += Ysh(i);
    }

    return Ybus;
}

void PowerFlow::setSolver(const std::string& name) { opf_solver_ = opf::checkedSolverName(name); }

void PowerFlow::solve_opf(
    const std::string& dc_name,
    const std::string& ac_name,
    std::unordered_map<std::string, Eigen::MatrixXd>* dataOPF,
    bool vscControl,
    bool writeTxt,
    bool plotResult,
    bool plot_info,
    bool MISOCP) {

    opf_solved_ = false;
    total_gen_cost_ = 0.0;   // no cost of an earlier solve is reported after a failed one
    exactness_ = OpfExactness{};
    auto start = std::chrono::high_resolution_clock::now();
    try {
        PowerFlow sys_dc;
        PowerFlow sys_ac;

        // Load parameters based on input type
        if (dataOPF) {
            // Load from data structure
            sys_dc.opf_user_base_mva_ = opf_user_base_mva_;
            sys_ac.opf_user_base_mva_ = opf_user_base_mva_;
            sys_dc.load_params_dc("", *dataOPF);
            sys_ac.load_params_ac("", *dataOPF);
        }
        else {
            // Load from files
            sys_dc.load_params_dc(dc_name, {});
            sys_ac.load_params_ac(ac_name, {});
        }

        // Get references to all the member variables
        auto& baseMW_dc = sys_dc.baseMW_dc;
        auto& pol_dc = sys_dc.pol_dc;
        auto& bus_dc = sys_dc.bus_dc;
        auto& branch_dc = sys_dc.branch_dc;
        auto& conv_dc = sys_dc.conv_dc;
        auto& basekV_dc = sys_dc.basekV_dc;
        auto& nbuses_dc = sys_dc.nbuses_dc;
        auto& nbranches_dc = sys_dc.nbranches_dc;
        auto& nconvs_dc = sys_dc.nconvs_dc;
        auto& Y_dc = sys_dc.Y_dc;
        auto& y_dc = sys_dc.y_dc;
        auto& rtf_dc = sys_dc.rtf_dc;
        auto& xtf_dc = sys_dc.xtf_dc;
        auto& bf_dc = sys_dc.bf_dc;
        auto& rc_dc = sys_dc.rc_dc;
        auto& xc_dc = sys_dc.xc_dc;
        auto& ztfc_dc = sys_dc.ztfc_dc;
        auto& gtfc_dc = sys_dc.gtfc_dc;
        auto& btfc_dc = sys_dc.btfc_dc;
        auto& aloss_dc = sys_dc.aloss_dc;
        auto& bloss_dc = sys_dc.bloss_dc;
        auto& closs_dc = sys_dc.closs_dc;
        auto& convState_dc = sys_dc.convState_dc;
        auto& fbus_dc = sys_dc.fbus_dc;
        auto& tbus_dc = sys_dc.tbus_dc;

        auto& network_ac = sys_ac.network_ac;
        auto& baseMVA_ac = sys_ac.baseMVA_ac;
        auto& bus_entire_ac = sys_ac.bus_entire_ac;
        auto& branch_entire_ac = sys_ac.branch_entire_ac;
        auto& gen_entire_ac = sys_ac.gen_entire_ac;
        auto& gencost_entire_ac = sys_ac.gencost_entire_ac;
        auto& res_entire_ac = sys_ac.res_entire_ac;
        auto& ngrids = sys_ac.ngrids;
        auto& bus_ac = sys_ac.bus_ac;
        auto& branch_ac = sys_ac.branch_ac;
        auto& generator_ac = sys_ac.generator_ac;
        auto& gencost_ac = sys_ac.gencost_ac;
        auto& res_ac = sys_ac.res_ac;
        auto& recRef = sys_ac.recRef;
        auto& pd_ac = sys_ac.pd_ac;
        auto& qd_ac = sys_ac.qd_ac;
        auto& sres_ac = sys_ac.sres_ac;
        auto& nbuses_ac = sys_ac.nbuses_ac;
        auto& nbranches_ac = sys_ac.nbranches_ac;
        auto& ngens_ac = sys_ac.ngens_ac;
        auto& nress_ac = sys_ac.nress_ac;
        auto& GG_ac = sys_ac.GG_ac;
        auto& BB_ac = sys_ac.BB_ac;
        auto& GG_ft_ac = sys_ac.GG_ft_ac;
        auto& BB_ft_ac = sys_ac.BB_ft_ac;
        auto& GG_tf_ac = sys_ac.GG_tf_ac;
        auto& BB_tf_ac = sys_ac.BB_tf_ac;
        auto& fbus_ac = sys_ac.fbus_ac;
        auto& tbus_ac = sys_ac.tbus_ac;
        auto& anglelim_rad = sys_ac.anglelim_rad;
        auto& IDtoCountmap = sys_ac.IDtoCountmap;
        auto& refbuscount_ac = sys_ac.refbuscount_ac;

 
        // Solver-neutral model (Opf_model.h); the solver is chosen in optimize() below.
        opf::Model model;


        // 1. vn2_dc: the square of DC nodal voltage
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> vn2_dc(nbuses_dc);
        for (int i = 0; i < nbuses_dc; ++i) {
            vn2_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            model.addConstr(vn2_dc(i) >= pow(bus_dc(i, 12), 2));
            model.addConstr(vn2_dc(i) <= pow(bus_dc(i, 11), 2));
        }
        // 2. pn_dc: dc nodal active power injection
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> pn_dc(nbuses_dc);
        for (int i = 0; i < nbuses_dc; ++i) {
            pn_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        }
        // 2b. pcv_dc: dc power injection of each converter at its own DC bus (conv_dc column 0).
        // pn_dc(bus) is the sum over the converters at that bus, so DC buses without a converter
        // (cable junctions, DC loads, DC sources) and buses with several converters are allowed.
        std::vector<int> convBus_dc(nconvs_dc);
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> pcv_dc(nconvs_dc);
        for (int k = 0; k < nconvs_dc; ++k) {
            convBus_dc[k] = static_cast<int>(conv_dc(k, 0)) - 1;
            if (convBus_dc[k] < 0 || convBus_dc[k] >= nbuses_dc)
                throw std::runtime_error("[OPF] converter " + std::to_string(k + 1) + " has no valid DC bus");
            pcv_dc(k) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        }
        // 3. ps_dc: active power injection at node s of vsc ac side
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> ps_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            ps_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        }
        // 4. qs_dc: reactive power injection at node s of vsc ac side
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> qs_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            qs_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        }
        // 5. pc_dc: active power injection at node c of vsc ac side
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> pc_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            pc_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        }
        // 6. qc_dc: reactive power injection at node c of vsc ac side
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> qc_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            qc_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        }
        // 7. v2s_dc: the squared nodal voltage amplitude at node s of vsc ac side
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> v2s_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            v2s_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            model.addConstr(v2s_dc(i) >= pow(conv_dc(i, 15), 2));
            model.addConstr(v2s_dc(i) <= pow(conv_dc(i, 14), 2));
        }
        // 8. v2c_dc: the squared nodal voltage amplitude at node c of vsc ac side
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> v2c_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            v2c_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            model.addConstr(v2c_dc(i) >= pow(conv_dc(i, 15), 2));
            model.addConstr(v2c_dc(i) <= pow(conv_dc(i, 14), 2));
        }
        // 9. Ic_dc: current amplitude of vsc
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> Ic_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            Ic_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            model.addConstr(Ic_dc(i) >= 0);
            model.addConstr(Ic_dc(i) <= conv_dc(i, 16));
        }
        // 10. Ic_dc: squared current amplitude of vsc
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> lc_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            lc_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            model.addConstr(lc_dc(i) >= 0);
            model.addConstr(lc_dc(i) <= pow(conv_dc(i, 16), 2));
        }
        // Bus pairs joined by a DC branch: the entries of the DC admittance matrix. Flow and loss variables, cones
        // and voltage-drop equations exist for these pairs only (a pair without a branch was a branch of 1e4 pu,
        // which tied separate DC grids to each other and made the model grow with the square of the bus count).
        // The bus-pair tables hold these pairs only (opf::PairTable): z_ij = 1 / |y_ij| of a pair with a branch.
        opf::PairTable<double> zij_dc(nbuses_dc);
        for (int c = 0; c < y_dc.outerSize(); ++c)
            for (Eigen::SparseMatrix<double>::InnerIterator it(y_dc, c); it; ++it)
                if (it.row() != it.col() && std::abs(it.value()) > 0.0)
                    zij_dc.ref(static_cast<int>(it.row()), static_cast<int>(it.col())) = 1.0 / std::abs(it.value());
        // Value of a variable of a bus-pair table; 0 for a pair without a branch (no variable).
        auto pairValue = [](const opf::Var& v) { return v.index() >= 0 ? v.value() : 0.0; };
        // 11. pij_dc: dc branch power flow
        opf::PairTable<opf::Var> pij_dc(nbuses_dc);
        for (int i = 0; i < nbuses_dc; ++i)
            for (const auto& pairZ : zij_dc.row(i))
                pij_dc.ref(i, pairZ.first) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        // 12. wij_dc = zij * lij: the loss of a dc branch (lij = squared branch current). The model works with
        //     the loss instead of lij (the balance then has no product of a small lij with zij). The optimum is
        //     the same; lij is recovered as wij / zij for the results.
        opf::PairTable<opf::Var> lij_dc(nbuses_dc);
        for (int i = 0; i < nbuses_dc; ++i)
            for (const auto& pairZ : zij_dc.row(i))
                lij_dc.ref(i, pairZ.first) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        // 13. Ctt_dc, Ctc_dc, Cct_dc, Ccc_dc, Stc_dc, Sct_dc: related to second-order cone relaxed AC power flow
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> Ctt_dc(nconvs_dc);
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> Ccc_dc(nconvs_dc);
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> Ctc_dc(nconvs_dc);
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> Stc_dc(nconvs_dc);
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> Cct_dc(nconvs_dc);
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> Sct_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            Ctt_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            Ccc_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            Ctc_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            Stc_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            Cct_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            Sct_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            // flat start for Ipopt, as for the AC grid
            for (const opf::Var* v : { &Ctt_dc(i), &Ccc_dc(i), &Ctc_dc(i), &Cct_dc(i), &v2s_dc(i), &v2c_dc(i) }) model.setStart(*v, 1.0);
        }
        for (int i = 0; i < nbuses_dc; ++i) model.setStart(vn2_dc(i), 1.0);

        // 14. converterPloss_dc: converter power loss
        Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> convPloss_dc(nconvs_dc);
        for (int i = 0; i < nconvs_dc; ++i) {
            convPloss_dc(i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
        }


        /**************************************************
        * ADD OPERATIONAL CONSTRAINTS FOR VSC-MTDC GRID
        **************************************************/

        // 1. Constrains for dc power flow - second-order cone relaxation
        for (int i = 0; i < nbuses_dc; ++i) {
            opf::LinExpr power_flow_sum = 0.0;
            for (const auto& pairZ : zij_dc.row(i)) power_flow_sum += pij_dc(i, pairZ.first);
            opf::LinExpr injection = 0.0;
            for (int k = 0; k < nconvs_dc; ++k)
                if (convBus_dc[k] == i) injection += pcv_dc(k);
            model.addConstr(pn_dc(i) == injection);
            if (bus_dc(i, 1) == -1) {
                // DC voltage source at this bus (column Vm): fixed voltage, it takes any power.
                model.addConstr(vn2_dc(i) == bus_dc(i, 7) * bus_dc(i, 7));
                continue;
            }
            // Converter injection = flow out + DC load Pd + shunt conductance Gs V^2 (MW at 1 pu).
            model.addConstr(pn_dc(i) == power_flow_sum * pol_dc
                + (bus_dc(i, 2) / baseMW_dc) + (bus_dc(i, 4) / baseMW_dc) * vn2_dc(i));
        }

        for (int i = 0; i < nbuses_dc; ++i) {
            for (const auto& pairZ : zij_dc.row(i)) {
                const int j = pairZ.first;
                // lij_dc(i, j) holds wij = zij * lij (see the variable above)
                model.addConstr(pij_dc(i, j) + pij_dc(j, i) == lij_dc(i, j));
                // both rows follow from the exact DC flow equation p_ij = V_i (V_i - V_j) / z_ij (exact AC stage below)
                model.addQConstr(zij_dc(i, j) * (pij_dc(i, j) * pij_dc(i, j)) <= lij_dc(i, j) * vn2_dc(i), true);
                model.addConstr(vn2_dc(i) - vn2_dc(j) == zij_dc(i, j) * (pij_dc(i, j) - pij_dc(j, i)), true);
            }
        }

        for (int i = 0; i < nbuses_dc; ++i) {
            model.addConstr(vn2_dc(i) >= 0.0);
            for (const auto& pairZ : zij_dc.row(i)) model.addConstr(lij_dc(i, pairZ.first) >= 0.0);
        }

        // 2. Constraints for vsc ac side power flow -second-order cone relaxation
        for (int i = 0; i < nconvs_dc; ++i) {
            model.addConstr(ps_dc(i) == Ctt_dc(i) * gtfc_dc(i) - Ctc_dc(i) * gtfc_dc(i) + Stc_dc(i) * btfc_dc(i));
            model.addConstr(qs_dc(i) == -Ctt_dc(i) * btfc_dc(i) + Ctc_dc(i) * btfc_dc(i) + Stc_dc(i) * gtfc_dc(i));
            model.addConstr(pc_dc(i) == Ccc_dc(i) * gtfc_dc(i) - Cct_dc(i) * gtfc_dc(i) + Sct_dc(i) * btfc_dc(i));
            model.addConstr(qc_dc(i) == -Ccc_dc(i) * btfc_dc(i) + Cct_dc(i) * btfc_dc(i) + Sct_dc(i) * gtfc_dc(i));
            model.addConstr(Ctc_dc(i) == Cct_dc(i));
            model.addConstr(Stc_dc(i) + Sct_dc(i) == 0.0);
            model.addQConstr(Cct_dc(i) * Cct_dc(i) + Sct_dc(i) * Sct_dc(i) <= Ccc_dc(i) * Ctt_dc(i), true);
            model.addQConstr(Ctc_dc(i) * Ctc_dc(i) + Stc_dc(i) * Stc_dc(i) <= Ccc_dc(i) * Ctt_dc(i), true);
            model.addConstr(Ccc_dc(i) >= 0.0);
            model.addConstr(Ctt_dc(i) >= 0.0);
            model.addConstr(v2s_dc(i) == Ctt_dc(i));
            model.addConstr(v2c_dc(i) == Ccc_dc(i));
        }

        // 3. Constraint for power loss inside converter
        for (int i = 0; i < nconvs_dc; ++i) {
            model.addConstr(pc_dc(i) + pcv_dc(i) + convPloss_dc(i) == 0.0);
            model.addConstr(convPloss_dc(i) >= 0.0);
            // No cap on the loss in per unit of the system base (it was 1.0: 1 MW at a 1 MVA base, which made
            // every converter with a larger loss infeasible); a + b I + c I^2 is bounded through Imax.
            model.addConstr(convPloss_dc(i) == aloss_dc(i) + bloss_dc(i) * Ic_dc(i) + closs_dc(i) * lc_dc(i));
            model.addQConstr(pc_dc(i) * pc_dc(i) + qc_dc(i) * qc_dc(i) <= lc_dc(i) * v2c_dc(i), true);
            model.addConstr(lc_dc(i) >= 0.0);
            model.addConstr(Ic_dc(i) >= 0.0);
            model.addConstr(v2c_dc(i) >= 0.0);
            // Original constraint retained below; enabled by MISOCP = 0.
            // model.addQConstr(Ic_dc(i) * Ic_dc(i) + 0 * 0 <= lc_dc(i) * 1);

            if (!MISOCP) {
                model.addQConstr(Ic_dc(i) * Ic_dc(i) + 0 * 0 <= lc_dc(i) * 1, true);
                // Ic^2 <= lc alone lets Ic go to 0, and the linear loss term b Ic vanished (the loss was too small
                // by b I). Two valid lower bounds on the current I = sqrt(lc) = |S_c| / V_c keep the cone program:
                // the secant of sqrt on [0, Imax^2], Ic >= lc / Imax, and Ic >= |S_c| / Vmax (the converter voltage
                // is at most Vmmax), written as the rotated cone pc^2 + qc^2 <= Ic (Vmax^2 Ic). Both hold at every
                // AC operating point, so the model stays a relaxation; the loss is now under-estimated by at most
                // b I (1 - Vc / Vmax). The residual is reported after the solve.
                const double currentMax = conv_dc(i, 16);
                if (currentMax > 0.0)
                    model.addConstr(Ic_dc(i) >= lc_dc(i) / currentMax, true);
                const double vcMax = conv_dc(i, 14);
                if (bloss_dc(i) != 0.0 && vcMax > 0.0) {
                    opf::Var IcScaled = model.addVar(0.0, opf::kInf, 0.0, opf::Continuous);
                    model.addConstr(IcScaled == vcMax * vcMax * Ic_dc(i));
                    model.addQConstr(pc_dc(i) * pc_dc(i) + qc_dc(i) * qc_dc(i) <= Ic_dc(i) * IcScaled, true);
                }
            } else {
                // BEGIN four-segment relaxation (MISOCP = 1).
                // Four equal segments tighten lc = Ic^2 on [0, Imax].
                constexpr int currentSegments = 4;
                const double currentMax = conv_dc(i, 16);
                opf::LinExpr selectedSegments = 0.0;
                opf::LinExpr currentSum = 0.0;
                opf::QuadExpr squareLower = 0.0;
                opf::LinExpr squareUpper = 0.0;
                for (int segment = 0; segment < currentSegments; ++segment) {
                    const double lower = currentMax * segment / currentSegments;
                    const double upper = currentMax * (segment + 1) / currentSegments;
                    opf::Var selected = model.addVar(0.0, 1.0, 0.0, opf::Binary);
                    opf::Var currentPart = model.addVar(0.0, upper, 0.0, opf::Continuous);
                    model.addConstr(currentPart >= lower * selected);
                    model.addConstr(currentPart <= upper * selected);
                    selectedSegments += selected;
                    currentSum += currentPart;
                    squareLower += currentPart * currentPart;
                    squareUpper += (lower + upper) * currentPart - lower * upper * selected;
                }
                model.addConstr(selectedSegments == 1.0);
                model.addConstr(Ic_dc(i) == currentSum);
                // Quadratic lower bound and the selected segment's secant upper bound.
                model.addQConstr(squareLower <= lc_dc(i));
                model.addConstr(lc_dc(i) <= squareUpper);
                // END four-segment relaxation.
            }
        }

        // 3b. Limits of the data. Converter: P and Q that the converter takes from the AC side at its AC terminal
        //     (behind transformer and reactor: -pc, -qc) within [Pacmin, Pacmax] and [Qacmin, Qacmax] (MW / Mvar;
        //     columns 26 to 29, a pair with max > min), the convention of PowerModelsACDC. DC branch: |P| at both
        //     ends within rateA (MW, column 5); parallel branches of a bus pair share its flow by conductance, so
        //     the pair is limited by the branch that reaches its rating first.
        int nConvLimits_dc = 0, nBranchLimits_dc = 0;
        if (conv_dc.cols() >= 30) {
            for (int i = 0; i < nconvs_dc; ++i) {
                if (conv_dc(i, 26) > conv_dc(i, 27)) {
                    model.addConstr(pc_dc(i) >= -conv_dc(i, 26) / baseMW_dc);
                    model.addConstr(pc_dc(i) <= -conv_dc(i, 27) / baseMW_dc);
                    ++nConvLimits_dc;
                }
                if (conv_dc(i, 28) > conv_dc(i, 29)) {
                    model.addConstr(qc_dc(i) >= -conv_dc(i, 28) / baseMW_dc);
                    model.addConstr(qc_dc(i) <= -conv_dc(i, 29) / baseMW_dc);
                    ++nConvLimits_dc;
                }
            }
        }
        // Modulation limit of a station that gives one (opf_info m_max, column 30): the AC modulation index
        // m = 2 |v_M| / V_dc, with |v_M| the peak phase voltage at the converter node (behind transformer and reactor)
        // and V_dc the pole-to-pole voltage, is at most m_max. In the squared voltages of the model this is linear:
        // v_c^2 <= (m_max kV_dc / (2 sqrt(2/3) kV_ac))^2 u_dc, with the base voltages of the converter and of its DC bus.
        int nModulationLimits_dc = 0;
        if (conv_dc.cols() >= 31 && bus_dc.cols() > 9) {
            for (int i = 0; i < nconvs_dc; ++i) {
                const double mMax = conv_dc(i, 30), kvAc = conv_dc(i, 13), kvDc = bus_dc(convBus_dc[i], 9);
                if (!(mMax > 0.0) || !(kvAc > 0.0) || !(kvDc > 0.0)) continue;
                const double ratio = mMax * kvDc / (2.0 * std::sqrt(2.0 / 3.0) * kvAc);
                model.addConstr(v2c_dc(i) <= ratio * ratio * vn2_dc(convBus_dc[i]));
                ++nModulationLimits_dc;
            }
        }
        if (nModulationLimits_dc > 0)
            std::cout << "[OPF] converter modulation limits in the model: " << nModulationLimits_dc << " (opf_info m_max).\n";
        if (branch_dc.rows() > 0 && branch_dc.cols() > 10) {
            opf::PairTable<double> gPair(nbuses_dc), ratePair(nbuses_dc);
            auto inService = [&](int k) { return branch_dc(k, 10) != 0.0 && branch_dc(k, 2) > 0.0; };
            auto ends = [&](int k) { return std::pair<int, int>(static_cast<int>(branch_dc(k, 0)) - 1, static_cast<int>(branch_dc(k, 1)) - 1); };
            auto inRange = [&](int b) { return b >= 0 && b < nbuses_dc; };
            for (int k = 0; k < branch_dc.rows(); ++k) {
                const auto [f, t] = ends(k);
                if (!inService(k) || !inRange(f) || !inRange(t) || f == t) continue;
                gPair.ref(f, t) += 1.0 / branch_dc(k, 2);
                gPair.ref(t, f) += 1.0 / branch_dc(k, 2);
            }
            for (int k = 0; k < branch_dc.rows(); ++k) {
                const auto [f, t] = ends(k);
                if (!inService(k) || !inRange(f) || !inRange(t) || f == t || !(branch_dc(k, 5) > 0.0)) continue;
                const double lim = branch_dc(k, 5) * gPair(f, t) * branch_dc(k, 2);   // rating over the share of this branch
                if (ratePair(f, t) == 0.0 || lim < ratePair(f, t)) ratePair.ref(f, t) = ratePair.ref(t, f) = lim;
            }
            for (int i = 0; i < nbuses_dc; ++i) {
                for (const auto& pairRate : ratePair.row(i)) {
                    const int j = pairRate.first;
                    if (!(pairRate.second > 0.0)) continue;
                    const double lim = pairRate.second / (pol_dc * baseMW_dc);
                    model.addConstr(pij_dc(i, j) <= lim);
                    model.addConstr(pij_dc(i, j) >= -lim);
                    if (i < j) ++nBranchLimits_dc;
                }
            }
        }
        if (nConvLimits_dc + nBranchLimits_dc > 0)
            std::cout << "[OPF] DC limits in the model: " << nConvLimits_dc << " converter P or Q range(s), "
                << nBranchLimits_dc << " DC branch rating(s) (rateA > 0).\n";

        // 4. Constraint for vsc control model
        if (vscControl) {
            for (int i = 0; i < nconvs_dc; ++i) {
                /*********** dc side control model ***********/
                if (conv_dc(i, 3) == 1) { // p control
                    model.addConstr(pcv_dc(i) == -conv_dc(i, 5) / baseMW_dc);
                }
                else if (conv_dc(i, 3) == 2) { //dc v control
                    // DC target: Vdcset (column 24), else the voltage of the DC bus (MatACDC busdc Vdc). Column 7
                    // (Vtar) is the AC voltage target; it was used for both.
                    double vdcTarget = conv_dc(i, 24) > 0.0 ? conv_dc(i, 24) : bus_dc(convBus_dc[i], 7);
                    if (!(vdcTarget > 0.0)) {
                        std::cerr << "[WARN] OPF: converter " << i + 1 << " (DC voltage control) has no DC voltage target "
                            "(Vdcset, DC bus Vm); 1.0 pu used.\n";
                        vdcTarget = 1.0;
                    }
                    model.addConstr(vn2_dc(convBus_dc[i]) == vdcTarget * vdcTarget);
                }
                else { // droop control
                    // -pcv [MW] = Pdcset - (V~ - Vdcset) / droop (droop in pu/MW; pcv is the injection into the DC bus).
                    // The model has only vn2 = V^2: V~ = (V^2 + Vt^2) / (2 Vt) is the tangent of V at Vt = Vdcset
                    // (1 pu if Vdcset <= 0), exact at V = Vt and above V by (V - Vt)^2 / (2 Vt) elsewhere. With Vt = 1
                    // it is the row used before, operation for operation (0.5 * 1 and 0.5 / 1 are exact).
                    const double vt = conv_dc(i, 24) > 0.0 ? conv_dc(i, 24) : 1.0;
                    model.addConstr(pcv_dc(i) == (conv_dc(i, 23) - (1.0 / conv_dc(i, 22)) * (0.5 * vt + (0.5 / vt) * vn2_dc(convBus_dc[i]) - conv_dc(i, 24))) / baseMW_dc * -1);
                }
                /*********** ac side control model ***********/
                if (conv_dc(i, 4) == 1) { // q control
                    model.addConstr(qs_dc(i) == -conv_dc(i, 6) / baseMW_dc);
                }
                else { // ac v control: Vtar (column 7) is the AC voltage target
                    model.addConstr(v2s_dc(i) == conv_dc(i, 7) * conv_dc(i, 7));
                }
                /*********** inverter or rectifier model ***********/
                // Only a P-controlled converter has a known direction (sign of P_g). A DC-voltage or droop
                // converter balances the DC grid and takes the direction the optimum needs; fixing it by the
                // sign of P_g made the OPF infeasible whenever it had to run the other way.
                if (conv_dc(i, 3) != 1) {
                    // no direction constraint
                }
                else if (convState_dc(i) == 0) { // rectifier
                    model.addConstr(ps_dc(i) >= 0);
                    model.addConstr(pcv_dc(i) >= 0);
                    model.addConstr(pc_dc(i) <= 0);
                }
                else { // inverter
                    model.addConstr(ps_dc(i) <= 0);
                    model.addConstr(pcv_dc(i) <= 0);
                    model.addConstr(pc_dc(i) >= 0);
                }
            }
        }


        /**************************************************
        DEFINE THE MAIN DECISION VARIABLES AND THEIR BOUNDS IN AC SIDE
        **************************************************/

        std::vector<std::vector<double>> lb_ac(ngrids), ub_ac(ngrids);
        std::vector<std::vector<opf::Var>> var_ac(ngrids);
        std::vector<Eigen::Matrix<opf::Var, Eigen::Dynamic, 1>> vn2_ac(ngrids), pn_ac(ngrids), qn_ac(ngrids);
        std::vector<Eigen::Matrix<opf::Var, Eigen::Dynamic, 1>> pgen_ac(ngrids), qgen_ac(ngrids);
        std::vector<Eigen::Matrix<opf::Var, Eigen::Dynamic, 1>> pres_ac(ngrids), qres_ac(ngrids);
        std::vector<Eigen::Matrix<opf::Var, Eigen::Dynamic, 1>> slfwd_ac(ngrids), slbwd_ac(ngrids);
        std::vector<Eigen::Matrix<opf::Var, Eigen::Dynamic, 1>> plfwd_ac(ngrids), qlfwd_ac(ngrids);
        std::vector<Eigen::Matrix<opf::Var, Eigen::Dynamic, 1>> plbwd_ac(ngrids), qlbwd_ac(ngrids);
        std::vector<opf::PairTable<opf::Var>> pij_ac(ngrids), qij_ac(ngrids);
        std::vector<opf::PairTable<opf::Var>> ss_ac(ngrids), cc_ac(ngrids);
        std::vector<std::vector<int>> genindex(ngrids);
        std::vector<std::vector<int>> convindex(ngrids);
        std::vector<Eigen::VectorXd> actgen_ac(ngrids), actres_ac(ngrids);
        // Bus pairs joined by a branch: the entries of the bus admittance matrix and the ends of every branch row.
        // Flow variables, relaxation variables and cones exist for these pairs only (and c_ii, s_ii per bus): for a
        // pair without a branch the flows are zero and c_ij, s_ij enter no balance, so the optimum is the same and
        // the model grows with the number of branches, not with the square of the number of buses.
        // nbr_ac[ng][i]: the buses paired with bus i, in rising order; nbrSelf_ac[ng][i]: the same with i itself
        // (the order in which the variables and rows of a bus were always created). The tables of the pairs are
        // opf::PairTable, which holds these entries only, so the memory grows with the number of branches as well.
        std::vector<std::vector<std::vector<int>>> nbr_ac(ngrids), nbrSelf_ac(ngrids);

        for (int ng = 0; ng < ngrids; ++ng) {
            nbr_ac[ng].assign(static_cast<size_t>(nbuses_ac[ng]), std::vector<int>());
            const auto addPair = [&](int i, int j) {
                nbr_ac[ng][static_cast<size_t>(i)].push_back(j);
                nbr_ac[ng][static_cast<size_t>(j)].push_back(i);
            };
            for (const Eigen::SparseMatrix<double>* m : { &GG_ac[ng], &BB_ac[ng] })
                for (int c = 0; c < m->outerSize(); ++c)
                    for (Eigen::SparseMatrix<double>::InnerIterator it(*m, c); it; ++it)
                        if (it.row() != it.col() && std::abs(it.value()) > 0.0
                            && it.row() < nbuses_ac[ng] && it.col() < nbuses_ac[ng])
                            addPair(static_cast<int>(it.row()), static_cast<int>(it.col()));
            for (int k = 0; k < nbranches_ac[ng]; ++k) {
                const int f = fbus_ac[ng](k) - 1, t = tbus_ac[ng](k) - 1;
                if (f != t && f >= 0 && t >= 0 && f < nbuses_ac[ng] && t < nbuses_ac[ng]) addPair(f, t);
            }
            nbrSelf_ac[ng] = nbr_ac[ng];
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                std::vector<int>& others = nbr_ac[ng][static_cast<size_t>(i)];
                std::sort(others.begin(), others.end());
                others.erase(std::unique(others.begin(), others.end()), others.end());
                std::vector<int>& all = nbrSelf_ac[ng][static_cast<size_t>(i)];
                all = others;
                all.insert(std::lower_bound(all.begin(), all.end(), i), i);
            }

            // 1. vn2_ac: squared nodal voltage amplitude
            vn2_ac[ng].resize(nbuses_ac[ng]);
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                vn2_ac[ng](i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
                model.addConstr(vn2_ac[ng](i) >= pow(bus_ac[ng](i, 12), 2));
                model.addConstr(vn2_ac[ng](i) <= pow(bus_ac[ng](i, 11), 2));
            }

            // 2. pn_ac: nodal active power injection
            pn_ac[ng].resize(nbuses_ac[ng]);
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                pn_ac[ng](i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            }

            // 3. qn_ac: nodal reactive power injection
            qn_ac[ng].resize(nbuses_ac[ng]);
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                qn_ac[ng](i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            }

            // 4. pgen_ac: generator active power output
            pgen_ac[ng].resize(ngens_ac[ng]);
            for (int i = 0; i < ngens_ac[ng]; ++i) {
                pgen_ac[ng](i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
                model.addConstr(pgen_ac[ng](i) >= generator_ac[ng](i, 9) * generator_ac[ng](i, 7) / baseMVA_ac);
                model.addConstr(pgen_ac[ng](i) <= generator_ac[ng](i, 8) * generator_ac[ng](i, 7) / baseMVA_ac);
            }

            // 5. qgen_ac: generator reactive power output
            qgen_ac[ng].resize(ngens_ac[ng]);
            for (int i = 0; i < ngens_ac[ng]; ++i) {
                qgen_ac[ng](i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
                model.addConstr(qgen_ac[ng](i) >= generator_ac[ng](i, 4) * generator_ac[ng](i, 7) / baseMVA_ac);
                model.addConstr(qgen_ac[ng](i) <= generator_ac[ng](i, 3) * generator_ac[ng](i, 7) / baseMVA_ac);
            }

            // 6. pij_ac, qij_ac - branch active and reactive power
            pij_ac[ng].setZero(nbuses_ac[ng]);
            qij_ac[ng].setZero(nbuses_ac[ng]);
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                for (int j : nbr_ac[ng][static_cast<size_t>(i)]) {
                    pij_ac[ng].ref(i, j) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
                    qij_ac[ng].ref(i, j) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
                }
            }

            // 7. ss_ac, cc_ac - second-order cone relaxation terms for AC power flow
            ss_ac[ng].setZero(nbuses_ac[ng]);
            cc_ac[ng].setZero(nbuses_ac[ng]);
            // |c_ij|, |s_ij| <= Vmax_i Vmax_j follows from the cones and the voltage limits; as explicit bounds it
            // keeps the barrier of Gurobi away from numerical trouble (case9 + HVDC with the branch thermal cones).
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                    const double vv = bus_ac[ng](i, 11) * bus_ac[ng](j, 11);
                    const double lim = (std::isfinite(vv) && vv > 0.0) ? vv : opf::kInf;
                    ss_ac[ng].ref(i, j) = model.addVar(-lim, lim, 0.0, opf::Continuous);
                    cc_ac[ng].ref(i, j) = model.addVar(-lim, lim, 0.0, opf::Continuous);
                    // Flat start for Ipopt (1 pu, no angle difference): c_ij = 1, s_ij = 0. The middle of the bounds
                    // is c_ij = 0, a point with every branch flow of the size of its admittance.
                    model.setStart(cc_ac[ng](i, j), 1.0);
                    if (i == j) model.setStart(vn2_ac[ng](i), 1.0);
                }
            }

            // 8. pres_ac - RES active power output
            pres_ac[ng].resize(nress_ac[ng]);
            for (int i = 0; i < nress_ac[ng]; ++i) {
                pres_ac[ng](i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
                model.addConstr(pres_ac[ng](i) >= 0);
                model.addConstr(pres_ac[ng](i) <= res_ac[ng](i, 1) / baseMVA_ac);
            }

            // 9. qres_ac - RES reactive power output
            qres_ac[ng].resize(nress_ac[ng]);
            for (int i = 0; i < nress_ac[ng]; ++i) {
                qres_ac[ng](i) = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);
            }
        }


        /**************************************************
         * ADD OPERATIONAL CONSTRAINTS FOR INTERCONNECTED AC GRID
         **************************************************/
        int nThermalLimits_ac = 0, nAngleLimits_ac = 0, nAngleLimitsSkipped_ac = 0;

        for (int ng = 0; ng < ngrids; ++ng) {

            // 1. Constraint for ac power flow -second-order cone relaxation.
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                // calculate pn_ac[ng]
                opf::LinExpr pn_constraint = 0.0;
                pn_constraint += BB_ac[ng].coeff(i, i) * ss_ac[ng](i, i);
                for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                    pn_constraint += cc_ac[ng](i, j) * GG_ac[ng].coeff(i, j);
                    pn_constraint -= ss_ac[ng](i, j) * BB_ac[ng].coeff(i, j);
                }
                model.addConstr(pn_ac[ng](i) == pn_constraint);
                // calculate qn_ac[ng]
                opf::LinExpr qn_constraint = 0.0;
                qn_constraint += GG_ac[ng].coeff(i, i) * ss_ac[ng](i, i);
                for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                    qn_constraint -= cc_ac[ng](i, j) * BB_ac[ng].coeff(i, j);
                    qn_constraint -= ss_ac[ng](i, j) * GG_ac[ng].coeff(i, j);
                }
                model.addConstr(qn_ac[ng](i) == qn_constraint);
            }

            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                for (int j : nbr_ac[ng][static_cast<size_t>(i)]) {
                    // calculate pij_ac[ng]
                    opf::LinExpr pij_constraint = (cc_ac[ng](i, i) - cc_ac[ng](i, j)) * (-GG_ac[ng].coeff(i, j))
                        + ss_ac[ng](i, j) * (-BB_ac[ng].coeff(i, j));
                    model.addConstr(pij_ac[ng](i, j) == pij_constraint);
                    // calculate qij_ac[ng]
                    opf::LinExpr qij_constraint = -(cc_ac[ng](i, i) - cc_ac[ng](i, j)) * (-BB_ac[ng].coeff(i, j))
                        + ss_ac[ng](i, j) * (-GG_ac[ng].coeff(i, j));
                    model.addConstr(qij_ac[ng](i, j) == qij_constraint);
                }
            }

            // sysmmetry constraints
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                    if (j < i) continue;
                    model.addConstr(cc_ac[ng](i, j) == cc_ac[ng](j, i));
                    model.addConstr(ss_ac[ng](i, j) + ss_ac[ng](j, i) == 0.0);
                }
            }

            // relaxation constraints. For i = j the row is s_ii^2 <= 0 (s_ii = 0 is already a bound, from the symmetry
            // row above); it is kept for the cone solvers, which were tested with it (without it Clarabel failed
            // on the 415-bus peak case), and left out by the Ipopt back end (a row of fixed variables).
            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                    if (j < i) continue;
                    model.addQConstr(cc_ac[ng](i, j) * cc_ac[ng](i, j) + ss_ac[ng](i, j) * ss_ac[ng](i, j) <= cc_ac[ng](i, i) * cc_ac[ng](j, j), true);
                }
            }

            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                model.addConstr(cc_ac[ng](i, i) == vn2_ac[ng](i));
                model.addConstr(cc_ac[ng](i, i) >= 0);
            }

            // Branch limits of the data (MATPOWER rules). Thermal: rateA > 0 (MVA) bounds |S| at both ends of an
            // in-service branch, on the flows of its own pi model (tap, shift, charging: branchFlowCoef, the flows
            // that are reported), as cones p^2 + q^2 <= rateA^2 with p, q auxiliary variables (the form every back
            // end accepts). Angle difference: angmin <= theta_f - theta_t <= angmax where a bound is non-zero and
            // inside +-360 deg; with s_ft = Vf Vt sin(theta_t - theta_f), c_ft = Vf Vt cos(theta_f - theta_t):
            // tan(angmin) c_ft <= -s_ft <= tan(angmax) c_ft (a bound at or beyond +-90 deg is left out, noted).
            for (int k = 0; k < nbranches_ac[ng]; ++k) {
                if (branch_ac[ng](k, 10) == 0.0) continue;
                const int f = fbus_ac[ng](k) - 1, t = tbus_ac[ng](k) - 1;
                if (f == t || f < 0 || t < 0 || f >= nbuses_ac[ng] || t >= nbuses_ac[ng]) continue;
                const double rate = branch_ac[ng](k, 5);
                if (rate > 0.0) {
                    const BranchFlowCoef bc = branchFlowCoef(branch_ac[ng], k);
                    const opf::Var& cff = cc_ac[ng](f, f);
                    const opf::Var& ctt = cc_ac[ng](t, t);
                    const opf::Var& cft = cc_ac[ng](f, t);
                    const opf::Var& sft = ss_ac[ng](f, t);
                    const double s2 = (rate / baseMVA_ac) * (rate / baseMVA_ac);
                    const double s = rate / baseMVA_ac;   // |p|, |q| <= s follows from the cone; explicit for the barrier
                    opf::Var pf = model.addVar(-s, s, 0.0, opf::Continuous);
                    opf::Var qf = model.addVar(-s, s, 0.0, opf::Continuous);
                    opf::Var pt = model.addVar(-s, s, 0.0, opf::Continuous);
                    opf::Var qt = model.addVar(-s, s, 0.0, opf::Continuous);
                    model.addConstr(pf == bc.pf[0] * cff + bc.pf[1] * cft + bc.pf[2] * sft);
                    model.addConstr(qf == bc.qf[0] * cff + bc.qf[1] * cft + bc.qf[2] * sft);
                    model.addConstr(pt == bc.pt[0] * ctt + bc.pt[1] * cft + bc.pt[2] * sft);
                    model.addConstr(qt == bc.qt[0] * ctt + bc.qt[1] * cft + bc.qt[2] * sft);
                    model.addQConstr(pf * pf + qf * qf <= s2, false, true);   // lazy: most limits do not bind
                    model.addQConstr(pt * pt + qt * qt <= s2, false, true);
                    ++nThermalLimits_ac;
                }
                const double amin = branch_ac[ng](k, 11), amax = branch_ac[ng](k, 12);
                if (amin != 0.0 && amin > -360.0) {
                    if (amin > -90.0) { model.addConstr(-1.0 * ss_ac[ng](f, t) >= std::tan(amin * kPi / 180.0) * cc_ac[ng](f, t)); ++nAngleLimits_ac; }
                    else ++nAngleLimitsSkipped_ac;
                }
                if (amax != 0.0 && amax < 360.0) {
                    if (amax < 90.0) { model.addConstr(-1.0 * ss_ac[ng](f, t) <= std::tan(amax * kPi / 180.0) * cc_ac[ng](f, t)); ++nAngleLimits_ac; }
                    else ++nAngleLimitsSkipped_ac;
                }
            }

            Eigen::Matrix<opf::LinExpr, Eigen::Dynamic, 1> pm_ac(nbuses_ac[ng]);
            Eigen::Matrix<opf::LinExpr, Eigen::Dynamic, 1> qm_ac(nbuses_ac[ng]);

            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                pm_ac(i) = 0.0;
                qm_ac(i) = 0.0;
            }

            for (int i = 0; i < ngens_ac[ng]; ++i) {
                int index = static_cast<int>(generator_ac[ng](i, 0)) - 1;
                pm_ac(index) += pgen_ac[ng](i);
                qm_ac(index) += qgen_ac[ng](i);
            }

            for (int i = 0; i < nconvs_dc; ++i) {
                if (static_cast<int>(conv_dc(i, 2)) == ng + 1) {
                    int index = static_cast<int>(conv_dc(i, 1)) - 1;
                    pm_ac(index) -= ps_dc(i);
                    qm_ac(index) -= qs_dc(i);
                }
            }

            for (int i = 0; i < nress_ac[ng]; ++i) {
                int index = static_cast<int>(res_ac[ng](i, 0)) - 1;
                pm_ac(index) += pres_ac[ng](i);
                qm_ac(index) += qres_ac[ng](i);
            }

            for (int i = 0; i < nbuses_ac[ng]; ++i) {
                model.addConstr(pn_ac[ng](i) == pm_ac(i) - pd_ac[ng](i));
                model.addConstr(qn_ac[ng](i) == qm_ac(i) - qd_ac[ng](i));
            }

            // 2. Constraint for acgrid and vsc voltage coupling
            for (int i = 0; i < nconvs_dc; ++i) {
                int j = static_cast<int>(conv_dc(i, 1)) - 1;
                int k = static_cast<int>(conv_dc(i, 2)) - 1;
                model.addConstr(vn2_ac[k](j) == v2s_dc(i));
            }

            // 3. RES Capacity Constraints (Polygon approximation)
            for (int k = 0; k < 8; ++k) {
                double ck = std::cos(k * kPi / 8.0);
                double sk = std::sin(k * kPi / 8.0);

                for (int i = 0; i < nress_ac[ng]; ++i) {
                    model.addConstr(ck * pres_ac[ng][i] + sk * qres_ac[ng][i] <= sres_ac[ng][i]);
                    model.addConstr(ck * pres_ac[ng][i] + sk * qres_ac[ng][i] >= -sres_ac[ng][i]);
                }
            }

        }
        if (nThermalLimits_ac > 0 || nAngleLimits_ac > 0)
            std::cout << "[OPF] AC branch limits in the model: " << nThermalLimits_ac << " thermal (rateA > 0), "
                      << nAngleLimits_ac << " angle-difference bound(s).\n";
        if (nAngleLimitsSkipped_ac > 0)
            std::cerr << "[WARN] OPF: " << nAngleLimitsSkipped_ac << " angle-difference bound(s) at or beyond +-90 deg "
                         "are not in the model (the relaxation bounds tan of the angle).\n";

        /**************************************************
        * SET OPTIMIZATION OBJECTIVE
        **************************************************/

        // Shared generation-cost expression for both objective modes.
        opf::QuadExpr obj = 0.0;
        for (int ng = 0; ng < ngrids; ++ng) {

            // Generator cost function
            if (generator_ac[ng].rows() > 0) {
                actgen_ac[ng] = generator_ac[ng].col(7);
                // One cost row per generator, in generator order; the cost type is read per row (it was taken
                // from row 0 for all rows). Columns: model, startup, shutdown, n, c2, c1, c0.
                if (gencost_ac[ng].rows() < ngens_ac[ng])
                    throw std::runtime_error("[OPF] AC grid " + std::to_string(ng + 1) + ": "
                        + std::to_string(ngens_ac[ng]) + " generators but " + std::to_string(gencost_ac[ng].rows())
                        + " cost rows");
                for (int i = 0; i < ngens_ac[ng]; ++i) {
                    if (gencost_ac[ng](i, 0) == 1)
                        throw std::runtime_error("[OPF] AC grid " + std::to_string(ng + 1) + ", generator "
                            + std::to_string(i + 1) + ": piecewise-linear cost (model 1) is not supported");
                    const int nCost = static_cast<int>(gencost_ac[ng](i, 3));
                    if (nCost == 3) {  // Quadratic cost
                        obj += actgen_ac[ng](i) * (
                            baseMVA_ac * baseMVA_ac * gencost_ac[ng](i, 4) * (pgen_ac[ng](i) * pgen_ac[ng](i)) +
                            baseMVA_ac * gencost_ac[ng](i, 5) * pgen_ac[ng](i) +
                            gencost_ac[ng](i, 6)
                            );
                    }
                    else if (nCost == 2) {  // Linear cost
                        obj += actgen_ac[ng](i) * (
                            baseMVA_ac * gencost_ac[ng](i, 5) * pgen_ac[ng](i) +
                            gencost_ac[ng](i, 6)
                            );
                    }
                    else if (nCost != 0 && nCost != 1) {
                        throw std::runtime_error("[OPF] AC grid " + std::to_string(ng + 1) + ", generator "
                            + std::to_string(i + 1) + ": cost with n = " + std::to_string(nCost)
                            + " (Harmony stores c2, c1, c0: n = 2 or 3)");
                    }
                    else if (nCost == 1) {  // constant
                        obj += actgen_ac[ng](i) * gencost_ac[ng](i, 6);
                    }
                }
            }

            // RES cost function
            if (res_ac[ng].rows() > 0) { 
                actres_ac[ng] = res_ac[ng].col(10);

                for (int i = 0; i < nress_ac[ng]; ++i) {   // cost type per row (n, column 6)
                    if (res_ac[ng](i, 6) == 3) {
                        obj += actres_ac[ng](i) * (
                            baseMVA_ac * baseMVA_ac * res_ac[ng](i, 7) * (pres_ac[ng](i) * pres_ac[ng](i)) +
                            baseMVA_ac * res_ac[ng](i, 8) * pres_ac[ng](i) +
                            res_ac[ng](i, 9)
                            );
                    }
                    else if (res_ac[ng](i, 6) == 2) {
                        obj += actres_ac[ng](i) * (
                            baseMVA_ac * res_ac[ng](i, 8) * pres_ac[ng](i) +
                            res_ac[ng](i, 9)
                            );
                    }
                }
            }

        }
        opf::Var genCost = model.addVar(-opf::kInf, opf::kInf, 0.0, opf::Continuous);

        // Original objective retained below; enabled by MISOCP = 0.
        // model.setObjective(obj);

        if (!MISOCP) {
            model.setObjective(obj);
        } else {
            // BEGIN weighted objective (MISOCP = 1).
            // Station losses include converter internals and the AC interface, in MW.
            opf::LinExpr stationLossMW = 0.0;
            for (int i = 0; i < nconvs_dc; ++i) {
                stationLossMW += baseMW_dc * (convPloss_dc(i) + ps_dc(i) + pc_dc(i));
            }
            constexpr double generationCostWeight = 1.0;
            constexpr double stationLossWeight = 10.0;
            if (nconvs_dc > 0) {
                opf::QuadExpr weightedObjective = generationCostWeight * obj
                    + stationLossWeight * stationLossMW;
                model.setObjective(weightedObjective);
            } else {
                // Preserve the original AC-only objective assembly.
                model.setObjective(obj);
            }
            // END weighted objective.
        }
        opf::SolveOptions solveOptions;
        solveOptions.solver = opf_solver_;
        solveOptions.timeLimit = opf_time_limit_;   // "time_limit" of the opf computation, s
        solveOptions.threads = 8;
        solveOptions.verbose = true;
        // iteration log of the solver: with print_info, or alone with the environment variable HARMONY_OPF_SOLVER_LOG
        // (print_info also prints the tables of the case, which is too much on a large network)
        solveOptions.solverLog = plot_info || std::getenv("HARMONY_OPF_SOLVER_LOG") != nullptr;
        solveOptions.powerBaseMVA = std::max(baseMVA_ac, baseMW_dc);   // a point must meet the power equations to 0.1 MW
        const opf::Status solveStatus = model.optimize(solveOptions);
        opf_solver_used_ = model.solverUsed();

        auto end = std::chrono::high_resolution_clock::now();

        if (solveStatus == opf::Status::Optimal || solveStatus == opf::Status::Suboptimal)
        {
            std::cout << "Optimization succeeded. Solution found!" << std::endl;

            /**************************************************
            * EXTRACT THE OPTIMIZED RESULTS
            **************************************************/

            // 1. dc variable results
            Eigen::VectorXd pcv_dc_k(nconvs_dc);
            Eigen::VectorXd vn2_dc_k(nbuses_dc), pn_dc_k(nbuses_dc), ps_dc_k(nconvs_dc),
                qs_dc_k(nconvs_dc), pc_dc_k(nconvs_dc), qc_dc_k(nconvs_dc),
                v2s_dc_k(nconvs_dc), v2c_dc_k(nconvs_dc),
                Ic_dc_k(nconvs_dc), lc_dc_k(nconvs_dc),
                convPloss_dc_k(nconvs_dc);

            opf::PairTable<double> pij_dc_k(nbuses_dc), lij_dc_k(nbuses_dc);
            Eigen::MatrixXd Ctt_dc_k(nconvs_dc, 1), Ccc_dc_k(nconvs_dc, 1), Ctc_dc_k(nconvs_dc, 1),
                Stc_dc_k(nconvs_dc, 1), Cct_dc_k(nconvs_dc, 1), Sct_dc_k(nconvs_dc, 1);
            std::vector<Eigen::VectorXd> vn2_ac_k(ngrids), pn_ac_k(ngrids), qn_ac_k(ngrids),
                pgen_ac_k(ngrids), qgen_ac_k(ngrids), pres_ac_k(ngrids), qres_ac_k(ngrids);
            std::vector<opf::PairTable<double>> pij_ac_k(ngrids), qij_ac_k(ngrids),
                ss_ac_k(ngrids), cc_ac_k(ngrids);

            // values of the model variables at the solution (called again when the exact AC OPF replaces the point)
            auto extractValues = [&]() {
            for (int k = 0; k < nconvs_dc; ++k) pcv_dc_k(k) = pcv_dc(k).value();
            for (int i = 0; i < nbuses_dc; ++i) {
                vn2_dc_k(i) = vn2_dc(i).value();
                pn_dc_k(i) = pn_dc(i).value();
            }
            for (int i = 0; i < nconvs_dc; ++i) {
                ps_dc_k(i) = ps_dc(i).value();
                qs_dc_k(i) = qs_dc(i).value();
                pc_dc_k(i) = pc_dc(i).value();
                qc_dc_k(i) = qc_dc(i).value();
                v2s_dc_k(i) = v2s_dc(i).value();
                v2c_dc_k(i) = v2c_dc(i).value();
                Ic_dc_k(i) = Ic_dc(i).value();
                lc_dc_k(i) = lc_dc(i).value();
                convPloss_dc_k(i) = convPloss_dc(i).value();

                Ctt_dc_k(i, 0) = Ctt_dc(i).value();
                Ccc_dc_k(i, 0) = Ccc_dc(i).value();
                Ctc_dc_k(i, 0) = Ctc_dc(i).value();
                Stc_dc_k(i, 0) = Stc_dc(i).value();
                Cct_dc_k(i, 0) = Cct_dc(i).value();
                Sct_dc_k(i, 0) = Sct_dc(i).value();
            }
            for (int i = 0; i < nbuses_dc; ++i)
                for (const auto& pairZ : zij_dc.row(i)) {
                    const int j = pairZ.first;
                    pij_dc_k.ref(i, j) = pairValue(pij_dc(i, j));
                    lij_dc_k.ref(i, j) = pairZ.second > 0.0 ? pairValue(lij_dc(i, j)) / pairZ.second : 0.0;
                }

            // 2. ac variable results
            for (int ng = 0; ng < ngrids; ++ng) {
                vn2_ac_k[ng].resize(nbuses_ac[ng]);
                pn_ac_k[ng].resize(nbuses_ac[ng]);
                qn_ac_k[ng].resize(nbuses_ac[ng]);
                pgen_ac_k[ng].resize(ngens_ac[ng]);
                qgen_ac_k[ng].resize(ngens_ac[ng]);
                pres_ac_k[ng].resize(nress_ac[ng]);
                qres_ac_k[ng].resize(nress_ac[ng]);
                pij_ac_k[ng].setZero(nbuses_ac[ng]);
                qij_ac_k[ng].setZero(nbuses_ac[ng]);
                ss_ac_k[ng].setZero(nbuses_ac[ng]);
                cc_ac_k[ng].setZero(nbuses_ac[ng]);

                for (int i = 0; i < nbuses_ac[ng]; ++i) {
                    vn2_ac_k[ng](i) = vn2_ac[ng](i).value();
                    pn_ac_k[ng](i) = pn_ac[ng](i).value();
                    qn_ac_k[ng](i) = qn_ac[ng](i).value();
                }

                for (int i = 0; i < ngens_ac[ng]; ++i) {
                    pgen_ac_k[ng](i) = pgen_ac[ng](i).value();
                    qgen_ac_k[ng](i) = qgen_ac[ng](i).value();
                }

                for (int i = 0; i < nress_ac[ng]; ++i) {
                    pres_ac_k[ng](i) = pres_ac[ng](i).value();
                    qres_ac_k[ng](i) = qres_ac[ng](i).value();
                }

                for (int i = 0; i < nbuses_ac[ng]; ++i)
                    for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                        if (j != i) {
                            pij_ac_k[ng].ref(i, j) = pairValue(pij_ac[ng](i, j));
                            qij_ac_k[ng].ref(i, j) = pairValue(qij_ac[ng](i, j));
                        }
                        ss_ac_k[ng].ref(i, j) = pairValue(ss_ac[ng](i, j));
                        cc_ac_k[ng].ref(i, j) = pairValue(cc_ac[ng](i, j));
                    }
            }
            };
            extractValues();


            /**************************************************
             * RECONFIGURE BUS ANGLE
             **************************************************/
            std::vector<Eigen::VectorXd> theta_ac_k(ngrids);
            Eigen::VectorXd theta_s_k = Eigen::VectorXd::Zero(nconvs_dc);
            Eigen::VectorXd theta_c_k = Eigen::VectorXd::Zero(nconvs_dc);
            std::vector<int> refBus_ac(ngrids, -1);   // angle reference of each grid (slack of the AC power-flow check)
            std::vector<std::vector<int>> islandRefs_ac(ngrids);   // angle references of the further AC islands of a grid

            for (int ng = 0; ng < ngrids; ++ng) {
                int ref_bus = -1;

                // ---- ��_ac ----
                if (ng >= recRef.size()) continue;

                if (!recRef[ng].empty() && recRef[ng][0] > 0) {
                    ref_bus = recRef[ng][0] - 1;  
                }
                else {
                    int vsc_idx = -1;
                    for (int k = 0; k < nconvs_dc; ++k) {
                        if (static_cast<int>(conv_dc(k, 2)) == ng + 1) {
                            vsc_idx = k;
                            break;
                        }
                    }
                    if (vsc_idx >= 0) ref_bus = static_cast<int>(conv_dc(vsc_idx, 1)) - 1;
                    // no reference bus (type 3) and no converter in this grid (an imported network without a
                    // marked slack): the angles are taken relative to the bus of the largest generator, else
                    // bus 1. Without this the angle vector stayed empty and the result print read past it.
                    else if (generator_ac[ng].rows() > 0) {
                        Eigen::Index best = 0;
                        generator_ac[ng].col(8).maxCoeff(&best);
                        ref_bus = static_cast<int>(generator_ac[ng](best, 0)) - 1;
                    }
                    else ref_bus = 0;
                }

                const opf::PairTable<double>& cc = cc_ac_k[ng];
                const opf::PairTable<double>& ss = ss_ac_k[ng];
                int nb = cc.rows();

                if (ref_bus < 0 || ref_bus >= nb) {
                    theta_ac_k[ng] = Eigen::VectorXd();
                    continue;
                }

                Eigen::VectorXd theta = Eigen::VectorXd::Constant(nb, std::numeric_limits<double>::quiet_NaN());
                std::vector<char> visited(nb, 0);
                theta[ref_bus] = 0.0;
                visited[ref_bus] = 1;

                // Graph of the branches: entries of the bus admittance matrix, not |c_ij| > 1e-6: the
                // relaxation also has c_ij, s_ij for bus pairs without a branch, which are free inside
                // their cone, and a vertex solution (SCIP) can put them away from zero, so the angles would
                // be walked along pairs without a branch.
                std::vector<std::vector<int>> G(static_cast<size_t>(nb));   // per bus: its neighbors, in rising order
                for (int i = 0; i < nb; ++i)
                    for (int j : nbr_ac[ng][static_cast<size_t>(i)])
                        if (std::abs(GG_ac[ng].coeff(i, j)) + std::abs(BB_ac[ng].coeff(i, j)) > 0.0
                            && std::abs(cc(i, j)) > 1e-9)
                            G[static_cast<size_t>(i)].push_back(j);

                std::vector<int> stack;
                const auto walk = [&](int start) {
                    stack.push_back(start);
                    while (!stack.empty()) {
                        int i = stack.back();
                        stack.pop_back();
                        for (int j : G[static_cast<size_t>(i)]) {
                            if (!visited[j]) {
                                // ss(i, j) = Vi Vj sin(theta_j - theta_i) in this formulation
                                // (p_ij = (c_ii - c_ij) g_ij + ss_ij b_ij with the series b_ij < 0), so the
                                // angle of bus j is theta_i + atan2(ss, cc). It was subtracted before: every
                                // bus angle came out with the opposite sign (loads leading the generators).
                                double dtheta = std::atan2(ss(i, j), cc(i, j));
                                theta[j] = theta[i] + dtheta;
                                visited[j] = 1;
                                stack.push_back(j);
                            }
                        }
                    }
                };
                walk(ref_bus);

                // A grid can hold several AC islands that only the DC grid joins (the far end of an HVDC link given
                // in the same grid). The angle of an island is free against the others, so each island gets its own
                // reference at 0: a bus of type 3, else the bus of its largest generator in service (it takes the
                // balance of the island in the AC power flow at the dispatch), else the AC bus of a converter, else
                // its first bus. Before, only the island of the grid reference had angles, and the devices of the
                // others were given NaN voltages.
                std::vector<int> islandRefs;
                for (int first = 0; first < nb; ++first) {
                    if (visited[first]) continue;
                    std::vector<char> in(nb, 0);
                    std::vector<int> comp, todo(1, first);
                    in[first] = 1;
                    while (!todo.empty()) {
                        const int i = todo.back();
                        todo.pop_back();
                        comp.push_back(i);
                        for (int j : G[static_cast<size_t>(i)])
                            if (!in[j] && !visited[j]) { in[j] = 1; todo.push_back(j); }
                    }
                    int r = -1;
                    for (int i : comp)
                        if (static_cast<int>(bus_ac[ng](i, 1)) == 3) { r = i; break; }
                    if (r < 0) {
                        double best = -std::numeric_limits<double>::infinity();
                        for (int k = 0; k < generator_ac[ng].rows(); ++k) {
                            const int b = static_cast<int>(generator_ac[ng](k, 0)) - 1;
                            if (b >= 0 && b < nb && in[b] && generator_ac[ng](k, 7) > 0.0 && generator_ac[ng](k, 8) > best) {
                                best = generator_ac[ng](k, 8);
                                r = b;
                            }
                        }
                    }
                    for (int k = 0; r < 0 && k < nconvs_dc; ++k) {
                        const int b = static_cast<int>(conv_dc(k, 1)) - 1;
                        if (static_cast<int>(conv_dc(k, 2)) == ng + 1 && b >= 0 && b < nb && in[b]) r = b;
                    }
                    if (r < 0) r = first;
                    theta[r] = 0.0;
                    visited[r] = 1;
                    walk(r);
                    islandRefs.push_back(r);
                }
                islandRefs_ac[ng] = islandRefs;
                if (!islandRefs.empty()) {
                    std::cout << "[NOTE] OPF: AC grid " << ng + 1 << " has " << islandRefs.size() + 1
                        << " islands that no AC branch joins; each has its own angle reference at 0 deg (bus "
                        << ref_bus + 1;
                    for (size_t k = 0; k < islandRefs.size() && k < 10; ++k) std::cout << ", " << islandRefs[k] + 1;
                    if (islandRefs.size() > 10) std::cout << ", ...";
                    std::cout << ").\n";
                }

                refBus_ac[ng] = ref_bus;
                theta_ac_k[ng] = theta;
            }

            /**************************************************
             * EXACTNESS OF THE RELAXATION
             * The cone relaxation need not be exact on meshed grids and on lossless branches: the relaxed products
             * c_ij, s_ij then belong to no single set of voltages, the angles recovered over a spanning tree do not
             * close around the loops, and the reported (V, theta) is not a power-flow solution (the cost is a lower
             * bound). Measured here at the reported point: loop-closure error of the angles over every branch,
             * cone gap of the branches, AC power-flow mismatch at (V, theta), converter loss residual. Optional
             * (setAcPolish): AC power flow at the OPF dispatch, which replaces the relaxed AC point when it converges.
             **************************************************/
            OpfExactness ex;
            ex.relaxationCost = obj.value(model);
            const double tolPu = 1e-3;           // mismatch tolerance, pu (0.1 MW at 100 MVA)
            const double tolAngleDeg = 0.1;
            std::vector<Eigen::VectorXcd> sInj_ac(ngrids);     // specified net injection of each bus, pu
            std::vector<Eigen::SparseMatrix<std::complex<double>>> Ybus_ac(ngrids);
            auto specifiedInjection = [&](int ng) {
                const int nb = nbuses_ac[ng];
                Eigen::VectorXcd s(nb);
                for (int i = 0; i < nb; ++i) s(i) = std::complex<double>(-pd_ac[ng](i), -qd_ac[ng](i));
                for (int k = 0; k < ngens_ac[ng]; ++k)
                    s(static_cast<int>(generator_ac[ng](k, 0)) - 1) += std::complex<double>(pgen_ac_k[ng](k), qgen_ac_k[ng](k));
                for (int k = 0; k < nress_ac[ng]; ++k)
                    s(static_cast<int>(res_ac[ng](k, 0)) - 1) += std::complex<double>(pres_ac_k[ng](k), qres_ac_k[ng](k));
                for (int k = 0; k < nconvs_dc; ++k)
                    if (static_cast<int>(conv_dc(k, 2)) == ng + 1)
                        s(static_cast<int>(conv_dc(k, 1)) - 1) -= std::complex<double>(ps_dc_k(k), qs_dc_k(k));
                return s;
            };
            for (int ng = 0; ng < ngrids; ++ng) {
                Ybus_ac[ng] = makeYbus(baseMVA_ac, bus_ac[ng], branch_ac[ng]);
                sInj_ac[ng] = specifiedInjection(ng);
            }
            for (int ng = 0; ng < ngrids; ++ng) {
                const int nb = nbuses_ac[ng];
                const Eigen::VectorXd& th = theta_ac_k[ng];
                if (th.size() != nb) { ex.unreachedBuses += nb; continue; }
                for (int k = 0; k < nbranches_ac[ng]; ++k) {
                    if (branch_ac[ng](k, 10) == 0.0) continue;
                    const int f = fbus_ac[ng](k) - 1, t = tbus_ac[ng](k) - 1;
                    if (f == t) continue;
                    const double c = cc_ac_k[ng](f, t), sv = ss_ac_k[ng](f, t);
                    const double vv = std::sqrt(std::max(0.0, cc_ac_k[ng](f, f) * cc_ac_k[ng](t, t)));
                    if (vv > 0.0) ex.maxConeGap = std::max(ex.maxConeGap, (vv - std::hypot(c, sv)) / vv);
                    if (!std::isfinite(th(f)) || !std::isfinite(th(t)) || std::hypot(c, sv) <= 1e-9) continue;
                    const double d = th(t) - th(f) - std::atan2(sv, c);
                    ex.angleClosureDeg = std::max(ex.angleClosureDeg,
                        std::abs(std::atan2(std::sin(d), std::cos(d))) * 180.0 / kPi);
                }
                bool complete = true;
                Eigen::VectorXcd V(nb);
                for (int i = 0; i < nb; ++i) {
                    if (!std::isfinite(th(i))) { complete = false; ++ex.unreachedBuses; V(i) = 0.0; continue; }
                    V(i) = std::polar(std::sqrt(std::max(0.0, vn2_ac_k[ng](i))), th(i));
                }
                if (!complete) continue;   // an island without angles: no mismatch (reported as unreached buses)
                const Eigen::VectorXcd I = Ybus_ac[ng] * V;
                const Eigen::VectorXcd mis = V.cwiseProduct(I.conjugate()) - sInj_ac[ng];
                for (int i = 0; i < nb; ++i) {
                    if (std::abs(mis(i).real()) * baseMVA_ac > ex.maxPMismatchMW) {
                        ex.maxPMismatchMW = std::abs(mis(i).real()) * baseMVA_ac;
                        ex.worstPGrid = ng + 1; ex.worstPBus = i + 1;
                    }
                    if (std::abs(mis(i).imag()) * baseMVA_ac > ex.maxQMismatchMvar) {
                        ex.maxQMismatchMvar = std::abs(mis(i).imag()) * baseMVA_ac;
                        ex.worstQGrid = ng + 1; ex.worstQBus = i + 1;
                    }
                }
            }
            ex.exact = ex.angleClosureDeg <= tolAngleDeg && ex.maxPMismatchMW <= tolPu * baseMVA_ac
                && ex.maxQMismatchMvar <= tolPu * baseMVA_ac && ex.unreachedBuses == 0;

            // Converter loss with the full formula a + b I + c I^2 at the converter current I = |S_c| / V_c, minus
            // the loss of the model (the SOCP bounds the current from below only).
            for (int k = 0; k < nconvs_dc; ++k) {
                const double v2c = v2c_dc_k(k);
                const double I = v2c > 0.0 ? std::hypot(pc_dc_k(k), qc_dc_k(k)) / std::sqrt(v2c) : 0.0;
                const double full = aloss_dc(k) + bloss_dc(k) * I + closs_dc(k) * I * I;
                ex.maxDcLossResidualMW = std::max(ex.maxDcLossResidualMW, std::abs(full - convPloss_dc_k(k)) * baseMW_dc);
            }
            // The loss coefficient c is chosen by the sign of P_g (LossCinv for P_g >= 0, else LossCrec); a DC-voltage
            // or droop converter may run the other way.
            for (int k = 0; k < nconvs_dc; ++k) {
                if (conv_dc(k, 20) == conv_dc(k, 21)) continue;
                const int solved = ps_dc_k(k) > 0.0 ? 0 : 1;   // 0 rectifier (takes power from the AC grid), 1 inverter
                if (std::abs(ps_dc_k(k)) * baseMW_dc > 1e-3 && solved != convState_dc(k))
                    std::cerr << "[WARN] OPF: converter " << k + 1 << " runs as " << (solved == 0 ? "rectifier" : "inverter")
                        << ", but its loss uses " << (convState_dc(k) == 0 ? "LossCrec" : "LossCinv")
                        << " (chosen by the sign of P_g); give P_g the sign of the direction it runs in.\n";
            }

            /**************************************************
             * EXACT AC OPF (setExactAc)
             * The model above with the equations that the cones relax, solved by Ipopt from the relaxed point. Voltages
             * in rectangular form (V = e + j f), so every added row is quadratic: c_ii = e_i^2 + f_i^2,
             * c_ij = e_i e_j + f_i f_j, s_ij = e_i f_j - f_i e_j for the AC buses and for the converter node behind
             * transformer and reactor; l_c v_c^2 = p_c^2 + q_c^2 and l_c = I_c^2 for the converter current;
             * u_i = V_i^2 and z_ij p_ij = u_i - V_i V_j for the DC grid. The rows marked as relaxation (cones and the
             * bounds that only strengthen them) are left out; every other row, limit and the objective are the same.
             * The solution is an AC-feasible point (a local optimum); its cost is an upper bound, the relaxation cost a
             * lower bound on the global optimum of this model, so their difference bounds the distance to it.
             **************************************************/
            if (exact_ac_) {
                ex.exactRun = true;
                if (MISOCP)
                    std::cerr << "[WARN] OPF: no exact AC OPF with the mixed-integer model (misocp); the reported point is the relaxed one.\n";
                else if (!opf::solverAvailable("ipopt"))
                    std::cerr << "[WARN] OPF: the exact AC OPF needs Ipopt, which is not in this build; the reported point is the relaxed one.\n";
                else {
                    opf::Model exact = model.withoutRelaxationRows();
                    const int nRelaxedVars = model.numVars();
                    exact.starts.clear();
                    for (int i = 0; i < nRelaxedVars; ++i) exact.starts.emplace_back(i, model.x[static_cast<size_t>(i)]);
                    auto addStarted = [&](double lo, double hi, double startValue) {
                        opf::Var v = exact.addVar(lo, hi, 0.0, opf::Continuous);
                        exact.setStart(v, startValue);
                        return v;
                    };
                    auto limitOf = [](double vmax) { return (std::isfinite(vmax) && vmax > 0.0) ? vmax : opf::kInf; };
                    auto angleOf = [&](int ng, int i) {
                        return (theta_ac_k[ng].size() == nbuses_ac[ng] && std::isfinite(theta_ac_k[ng](i))) ? theta_ac_k[ng](i) : 0.0;
                    };
                    std::vector<Eigen::Matrix<opf::Var, Eigen::Dynamic, 1>> eV(ngrids), fV(ngrids);
                    for (int ng = 0; ng < ngrids; ++ng) {
                        const int nb = nbuses_ac[ng];
                        eV[ng].resize(nb);
                        fV[ng].resize(nb);
                        for (int i = 0; i < nb; ++i) {
                            const double lim = limitOf(bus_ac[ng](i, 11));
                            const double vm = std::sqrt(std::max(0.0, vn2_ac_k[ng](i))), th = angleOf(ng, i);
                            eV[ng](i) = addStarted(-lim, lim, vm * std::cos(th));
                            fV[ng](i) = addStarted(-lim, lim, vm * std::sin(th));
                            exact.addQConstr(cc_ac[ng](i, i) == eV[ng](i) * eV[ng](i) + fV[ng](i) * fV[ng](i));
                        }
                        // angle reference of every AC island: f = 0, e >= 0
                        std::vector<int> refs;
                        if (refBus_ac[ng] >= 0) refs.push_back(refBus_ac[ng]);
                        refs.insert(refs.end(), islandRefs_ac[ng].begin(), islandRefs_ac[ng].end());
                        if (refs.empty() && nb > 0) refs.push_back(0);
                        for (int r : refs) {
                            exact.addConstr(fV[ng](r) == 0.0);
                            exact.addConstr(eV[ng](r) >= 0.0);
                        }
                        for (int i = 0; i < nb; ++i)
                            for (int j : nbr_ac[ng][static_cast<size_t>(i)]) {
                                if (j < i) continue;
                                exact.addQConstr(cc_ac[ng](i, j) == eV[ng](i) * eV[ng](j) + fV[ng](i) * fV[ng](j));
                                exact.addQConstr(ss_ac[ng](i, j) == eV[ng](i) * fV[ng](j) - fV[ng](i) * eV[ng](j));
                            }
                        // Start of the products: those of the started voltages, not the relaxed values. The relaxed c_ij
                        // and s_ij do not belong to one set of angles when the relaxation is not exact (the angles of
                        // the start come from a walk over a tree), so the rows above started with an error of the size
                        // of the loop-closure error and Ipopt spent most of its iterations on closing it (9241 buses:
                        // 700 iterations with steps of 1e-3). Now they hold at the start, and what is left is the
                        // power balance at these voltages.
                            for (int i = 0; i < nb; ++i) {
                                const double vi = std::sqrt(std::max(0.0, vn2_ac_k[ng](i))), ti = angleOf(ng, i);
                                for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                                    const double vj = std::sqrt(std::max(0.0, vn2_ac_k[ng](j))), tj = angleOf(ng, j);
                                    exact.setStart(cc_ac[ng](i, j), vi * vj * std::cos(ti - tj));
                                    exact.setStart(ss_ac[ng](i, j), vi * vj * std::sin(tj - ti));
                                }
                            }
                    }
                    for (int k = 0; k < nconvs_dc; ++k) {
                        const int g = static_cast<int>(conv_dc(k, 2)) - 1, b = static_cast<int>(conv_dc(k, 1)) - 1;
                        if (g < 0 || g >= ngrids || b < 0 || b >= nbuses_ac[g]) continue;
                        const double lim = limitOf(conv_dc(k, 14));
                        const double vc = std::sqrt(std::max(0.0, v2c_dc_k(k)));
                        const double thc = angleOf(g, b) + std::atan2(Stc_dc_k(k, 0), Ctc_dc_k(k, 0));
                        const opf::Var ec = addStarted(-lim, lim, vc * std::cos(thc));
                        const opf::Var fc = addStarted(-lim, lim, vc * std::sin(thc));
                        exact.addQConstr(Ccc_dc(k) == ec * ec + fc * fc);
                        exact.addQConstr(Ctc_dc(k) == eV[g](b) * ec + fV[g](b) * fc);
                        exact.addQConstr(Stc_dc(k) == eV[g](b) * fc - fV[g](b) * ec);
                        exact.addQConstr(lc_dc(k) * v2c_dc(k) == pc_dc(k) * pc_dc(k) + qc_dc(k) * qc_dc(k));
                        exact.addQConstr(lc_dc(k) == Ic_dc(k) * Ic_dc(k));
                    }
                    Eigen::Matrix<opf::Var, Eigen::Dynamic, 1> vDc(nbuses_dc);
                    for (int i = 0; i < nbuses_dc; ++i) {
                        vDc(i) = addStarted(0.0, limitOf(bus_dc(i, 11)), std::sqrt(std::max(0.0, vn2_dc_k(i))));
                        exact.addQConstr(vn2_dc(i) == vDc(i) * vDc(i));
                    }
                    for (int i = 0; i < nbuses_dc; ++i)
                        for (const auto& pairZ : zij_dc.row(i)) {
                            const int j = pairZ.first;
                                exact.addQConstr(zij_dc(i, j) * pij_dc(i, j) == vn2_dc(i) - vDc(i) * vDc(j));
                                // The loss variable w_ij = p_ij + p_ji is (V_i - V_j)^2 / z_ij here, so its bound w_ij >= 0
                                // holds by itself. Kept, it is a wall for an interior-point method at V_i = V_j (the
                                // barrier term is -2 mu log|V_i - V_j|): the flow of a DC branch could not change its
                                // direction from the relaxed point, and the solve ended with zero flow on that branch.
                                exact.lb[static_cast<size_t>(lij_dc(i, j).index())] = -opf::kInf;
                            }

                    std::cout << "[OPF] exact AC OPF from the relaxed point (" << exact.numVars() - nRelaxedVars
                        << " voltage variables added, cones replaced by the AC and DC equations)\n";
                    opf::SolveOptions exactOptions = solveOptions;
                    exactOptions.solver = "ipopt";
                    exactOptions.warmStart = true;
                    opf::Status exactStatus = opf::Status::Error;
                    try {
                        exactStatus = exact.optimize(exactOptions);
                    }
                    catch (const std::exception& e) {
                        std::cerr << "[WARN] OPF: exact AC OPF: " << e.what() << "\n";
                    }
                    end = std::chrono::high_resolution_clock::now();
                    if (exactStatus == opf::Status::Optimal) {
                        for (int i = 0; i < nRelaxedVars; ++i) model.x[static_cast<size_t>(i)] = exact.x[static_cast<size_t>(i)];
                        extractValues();
                        for (int ng = 0; ng < ngrids; ++ng) {
                            const int nb = nbuses_ac[ng];
                            theta_ac_k[ng].resize(nb);
                            Eigen::VectorXcd V(nb);
                            for (int i = 0; i < nb; ++i) {
                                V(i) = std::complex<double>(exact.x[static_cast<size_t>(eV[ng](i).index())], exact.x[static_cast<size_t>(fV[ng](i).index())]);
                                theta_ac_k[ng](i) = std::arg(V(i));
                            }
                            // the point checked outside the optimisation model: S = V conj(Ybus V) against the injections
                            const Eigen::VectorXcd mis = V.cwiseProduct((Ybus_ac[ng] * V).conjugate()) - specifiedInjection(ng);
                            for (int i = 0; i < nb; ++i) {
                                ex.exactMaxPMismatchMW = std::max(ex.exactMaxPMismatchMW, std::abs(mis(i).real()) * baseMVA_ac);
                                ex.exactMaxQMismatchMvar = std::max(ex.exactMaxQMismatchMvar, std::abs(mis(i).imag()) * baseMVA_ac);
                            }
                        }
                        ex.exactApplied = true;
                        ex.exactCost = obj.value(model);
                        ex.exactGapPercent = ex.exactCost != 0.0 ? 100.0 * (ex.exactCost - ex.relaxationCost) / std::abs(ex.exactCost) : 0.0;
                        std::cout << std::fixed << std::setprecision(2) << "[OPF] exact AC OPF: cost " << ex.exactCost
                            << " $/h (AC-feasible point, upper bound); relaxation " << ex.relaxationCost << " $/h (lower bound); gap "
                            << std::setprecision(4) << ex.exactGapPercent << " %; AC power-flow mismatch at the point "
                            << std::scientific << std::setprecision(1) << ex.exactMaxPMismatchMW << " MW, " << ex.exactMaxQMismatchMvar
                            << " Mvar\n" << std::defaultfloat << std::setprecision(6);
                    }
                    else {
                        std::cerr << "[WARN] OPF: the exact AC OPF did not solve (" << opf::statusName(exactStatus)
                            << (exactStatus == opf::Status::Infeasible ? ": Ipopt found no AC-feasible point near the relaxed one; "
                                "with a fixed dispatch or fixed converter set-points the AC equations may have none" : "")
                            << "); the reported point is the relaxed one.\n";
                    }
                }
            }

            if (ac_polish_ && ex.exactApplied)
                std::cout << "[OPF] note: ac_polish is not run; the reported point is the solution of the exact AC OPF.\n";
            if (ac_polish_ && !ex.exactApplied) {
                // AC power flow at the OPF dispatch: generator buses hold the OPF voltage and P, the angle reference
                // takes the balance, all other injections (loads, converters, RES) are those of the OPF. A generator
                // bus that would leave the reactive range of its units becomes a PQ bus at that limit (as MATPOWER
                // enforce_q_lims), so the units stay inside their Q limits; the voltage of such a bus is then free.
                // A bus whose units have no range (Qmin = Qmax, a fixed Q) ends as a PQ bus with that Q.
                ex.polishRun = true;
                bool converged = true, applicable = true;
                std::vector<Eigen::VectorXd> VmP(ngrids), VaP(ngrids);
                std::vector<Eigen::VectorXcd> sCalc(ngrids);
                // per bus: Q range and OPF Q of the in-service generators (pu)
                std::vector<Eigen::VectorXd> qMinBus(ngrids), qMaxBus(ngrids), qOpfBus(ngrids);
                const double qTol = 1e-6;
                for (int ng = 0; ng < ngrids; ++ng) {
                    const int nb = nbuses_ac[ng];
                    const int slack = refBus_ac[ng];
                    if (theta_ac_k[ng].size() != nb || slack < 0 || !theta_ac_k[ng].allFinite()) {
                        std::cerr << "[WARN] OPF: AC grid " << ng + 1 << ": no AC power flow at the OPF dispatch (buses without angle).\n";
                        converged = false;
                        continue;
                    }
                    std::vector<int> type(static_cast<size_t>(nb), 1);
                    std::vector<char> hasGen(static_cast<size_t>(nb), 0);
                    qMinBus[ng] = Eigen::VectorXd::Zero(nb);
                    qMaxBus[ng] = Eigen::VectorXd::Zero(nb);
                    qOpfBus[ng] = Eigen::VectorXd::Zero(nb);
                    for (int k = 0; k < ngens_ac[ng]; ++k) {
                        const double st = generator_ac[ng](k, 7);
                        if (st <= 0.0) continue;
                        const int b = static_cast<int>(generator_ac[ng](k, 0)) - 1;
                        hasGen[static_cast<size_t>(b)] = 1;
                        qMinBus[ng](b) += generator_ac[ng](k, 4) * st / baseMVA_ac;
                        qMaxBus[ng](b) += generator_ac[ng](k, 3) * st / baseMVA_ac;
                        qOpfBus[ng](b) += model.x[static_cast<size_t>(qgen_ac[ng](k).index())];
                    }
                    // First every generator bus holds its voltage (the start is the relaxed point, far from a power
                    // flow: with the fixed-Q buses as PQ from the start Newton diverged on the 415-bus peak case);
                    // the buses beyond their range, the fixed-Q ones among them, become PQ from that solution on.
                    for (int i = 0; i < nb; ++i)
                        if (hasGen[static_cast<size_t>(i)]) type[static_cast<size_t>(i)] = 2;
                    // one slack per AC island: the grid reference and the references of the further islands
                    std::vector<int> slacks(1, slack);
                    slacks.insert(slacks.end(), islandRefs_ac[ng].begin(), islandRefs_ac[ng].end());
                    for (int sb : slacks)
                        if (!hasGen[static_cast<size_t>(sb)]) {
                            std::cerr << "[WARN] OPF: AC grid " << ng + 1 << ": the angle reference (bus " << sb + 1
                                << ") has no generator to take the balance; the AC power flow is not applied.\n";
                            applicable = false;
                        }
                    for (int sb : slacks) type[static_cast<size_t>(sb)] = 3;
                    VmP[ng] = vn2_ac_k[ng].cwiseMax(0.0).cwiseSqrt();
                    VaP[ng] = theta_ac_k[ng];
                    Eigen::VectorXcd sSet = sInj_ac[ng];   // Q of a bus at its limit is set here
                    Eigen::VectorXcd V(nb);
                    bool solved = false;
                    for (int round = 0; round < 20; ++round) {
                        Eigen::VectorXd Vm = VmP[ng], Va = VaP[ng];
                        double mis = 0.0;
                        if (!newtonPowerFlow(Ybus_ac[ng], type, sSet, Vm, Va, 1e-9, 30, mis)) {
                            if (!solved)
                                std::cerr << "[WARN] OPF: AC grid " << ng + 1 << ": the AC power flow at the OPF dispatch did not "
                                    "converge (mismatch " << mis * baseMVA_ac << " MW/Mvar).\n";
                            else   // the last converged point is kept; its limit violations are counted below
                                std::cerr << "[WARN] OPF: AC grid " << ng + 1 << ": the AC power flow at the OPF dispatch did not "
                                    "converge with " << ex.polishQLimitBuses << " generator bus(es) at their reactive limit; the "
                                    "point before the last limits is kept.\n";
                            break;
                        }
                        solved = true;
                        VmP[ng] = Vm;
                        VaP[ng] = Va;
                        for (int i = 0; i < nb; ++i) V(i) = std::polar(Vm(i), Va(i));
                        const Eigen::VectorXcd I = Ybus_ac[ng] * V;
                        sCalc[ng] = V.cwiseProduct(I.conjugate());
                        // generator buses beyond the reactive range of their units: PQ at the limit, solve again
                        int switched = 0;
                        for (int i = 0; i < nb; ++i) {
                            if (type[static_cast<size_t>(i)] != 2) continue;
                            const double q = qOpfBus[ng](i) + sCalc[ng](i).imag() - sInj_ac[ng](i).imag();
                            const double lim = q > qMaxBus[ng](i) + qTol ? qMaxBus[ng](i) : q < qMinBus[ng](i) - qTol ? qMinBus[ng](i) : q;
                            if (lim == q) continue;
                            sSet(i) = std::complex<double>(sSet(i).real(), sInj_ac[ng](i).imag() + lim - qOpfBus[ng](i));
                            type[static_cast<size_t>(i)] = 1;
                            ++switched;
                        }
                        if (switched == 0) break;
                        ex.polishQLimitBuses += switched;
                    }
                    if (!solved) {
                        converged = false;
                        continue;
                    }
                    for (int i = 0; i < nb; ++i) {
                        ex.polishMaxDvPu = std::max(ex.polishMaxDvPu, std::abs(VmP[ng](i) - std::sqrt(std::max(0.0, vn2_ac_k[ng](i)))));
                        const double d = VaP[ng](i) - theta_ac_k[ng](i);
                        ex.polishMaxDthetaDeg = std::max(ex.polishMaxDthetaDeg, std::abs(std::atan2(std::sin(d), std::cos(d))) * 180.0 / kPi);
                    }
                }
                ex.polishConverged = converged;
                if (converged && applicable) {
                    for (int ng = 0; ng < ngrids; ++ng) {
                        const int nb = nbuses_ac[ng];
                        const Eigen::VectorXcd dS = sCalc[ng] - sInj_ac[ng];   // P at the reference, Q at generator buses
                        std::vector<int> nGenAt(static_cast<size_t>(nb), 0);
                        for (int k = 0; k < ngens_ac[ng]; ++k)
                            if (generator_ac[ng](k, 7) > 0.0) ++nGenAt[static_cast<size_t>(generator_ac[ng](k, 0)) - 1];
                        std::vector<char> isSlack(static_cast<size_t>(nb), 0), slackDone(static_cast<size_t>(nb), 0);
                        isSlack[static_cast<size_t>(refBus_ac[ng])] = 1;
                        for (int sb : islandRefs_ac[ng]) isSlack[static_cast<size_t>(sb)] = 1;
                        for (int k = 0; k < ngens_ac[ng]; ++k) {
                            if (generator_ac[ng](k, 7) <= 0.0) continue;
                            const int b = static_cast<int>(generator_ac[ng](k, 0)) - 1;
                            double& pg = model.x[static_cast<size_t>(pgen_ac[ng](k).index())];
                            double& qg = model.x[static_cast<size_t>(qgen_ac[ng](k).index())];
                            // balance P to the first generator of the reference bus (as MATPOWER)
                            if (isSlack[static_cast<size_t>(b)] && !slackDone[static_cast<size_t>(b)]) {
                                pg += dS(b).real();
                                slackDone[static_cast<size_t>(b)] = 1;
                            }
                            // Q of a bus whose Q changed: over its units in proportion to their reactive range (each
                            // unit at the same fraction of its range, so inside its limits when the bus is); a bus
                            // without a range (reference with fixed-Q units) shares the change equally
                            const double st = generator_ac[ng](k, 7);
                            const double range = qMaxBus[ng](b) - qMinBus[ng](b);
                            if (std::abs(dS(b).imag()) > 1e-12) {
                                if (range > qTol) {
                                    const double qmin = generator_ac[ng](k, 4) * st / baseMVA_ac, qmax = generator_ac[ng](k, 3) * st / baseMVA_ac;
                                    qg = qmin + (qOpfBus[ng](b) + dS(b).imag() - qMinBus[ng](b)) * (qmax - qmin) / range;
                                }
                                else qg += dS(b).imag() / nGenAt[static_cast<size_t>(b)];
                            }
                            pgen_ac_k[ng](k) = pg;
                            qgen_ac_k[ng](k) = qg;
                            if (qg > generator_ac[ng](k, 3) * st / baseMVA_ac + 1e-6 || qg < generator_ac[ng](k, 4) * st / baseMVA_ac - 1e-6
                                || pg > generator_ac[ng](k, 8) * st / baseMVA_ac + 1e-6 || pg < generator_ac[ng](k, 9) * st / baseMVA_ac - 1e-6)
                                ++ex.polishLimitViolations;
                        }
                        for (int i = 0; i < nb; ++i)   // load buses are free in the power flow: their voltage can leave [Vmin, Vmax]
                            if (VmP[ng](i) > bus_ac[ng](i, 11) + 1e-6 || VmP[ng](i) < bus_ac[ng](i, 12) - 1e-6)
                                ++ex.polishVoltageViolations;
                        vn2_ac_k[ng] = VmP[ng].array().square().matrix();
                        theta_ac_k[ng] = VaP[ng];
                        pn_ac_k[ng] = sCalc[ng].real();
                        qn_ac_k[ng] = sCalc[ng].imag();
                        for (int i = 0; i < nb; ++i)
                            for (int j : nbrSelf_ac[ng][static_cast<size_t>(i)]) {
                                cc_ac_k[ng].ref(i, j) = VmP[ng](i) * VmP[ng](j) * std::cos(VaP[ng](i) - VaP[ng](j));
                                ss_ac_k[ng].ref(i, j) = VmP[ng](i) * VmP[ng](j) * std::sin(VaP[ng](j) - VaP[ng](i));
                            }
                    }
                    for (int k = 0; k < nconvs_dc; ++k) {
                        const int g = static_cast<int>(conv_dc(k, 2)) - 1, b = static_cast<int>(conv_dc(k, 1)) - 1;
                        if (g >= 0 && g < ngrids && b >= 0 && b < vn2_ac_k[g].size()) v2s_dc_k(k) = vn2_ac_k[g](b);
                    }
                    ex.polishApplied = true;
                    ex.polishCost = obj.value(model);
                    if (ex.polishLimitViolations > 0 || ex.polishVoltageViolations > 0)
                        std::cerr << "[WARN] OPF: at the AC power flow of the OPF dispatch " << ex.polishLimitViolations
                            << " generator(s) are outside their P or Q limits and " << ex.polishVoltageViolations
                            << " bus(es) outside [Vmin, Vmax]: the point is not OPF-feasible (its cost is no upper bound).\n";
                }
                else {
                    std::cerr << "[WARN] OPF: AC power flow at the OPF dispatch not applied; the reported AC point is the "
                        "relaxed one.\n";
                }
            }

            if (!ex.exact) {
                std::cerr << std::fixed << std::setprecision(3)
                    << "[WARN] OPF: the cone relaxation is not exact at this optimum: angle loop-closure error "
                    << ex.angleClosureDeg << " deg, AC power-flow mismatch at the reported (V, theta) " << ex.maxPMismatchMW
                    << " MW (grid " << ex.worstPGrid << " bus " << ex.worstPBus << "), " << ex.maxQMismatchMvar << " Mvar (grid "
                    << ex.worstQGrid << " bus " << ex.worstQBus << ")";
                if (ex.unreachedBuses > 0) std::cerr << ", " << ex.unreachedBuses << " bus(es) without angle";
                std::cerr << ". The cost " << ex.relaxationCost << " $/h is a lower bound"
                    << (ex.exactApplied ? "; the reported point is the solution of the exact AC OPF.\n"
                        : ex.polishApplied ? "; the AC point was replaced by the AC power flow at the OPF dispatch.\n"
                                         : "; the AC point is not a power-flow solution (option: AC power flow at the dispatch).\n");
            }
            if (ex.maxDcLossResidualMW > tolPu * baseMW_dc && !ex.exactApplied)
                std::cerr << std::fixed << std::setprecision(3) << "[WARN] OPF: converter loss differs from a + b I + c I^2 at the "
                    "converter current by up to " << ex.maxDcLossResidualMW << " MW (cone relaxation of the current).\n";

            // AC branch flows of every branch with its tap, phase shift and line charging (the bus-pair expression
            // of the model has neither: from-end Q was off by the charging, tapped branches by the 1/t^2 term).
            // The bus-pair tables pij_ac_k, qij_ac_k are the sums over the branches of a pair.
            std::vector<std::vector<BranchFlow>> flows_ac(ngrids);
            for (int ng = 0; ng < ngrids; ++ng) {
                const int nb = nbuses_ac[ng];
                pij_ac_k[ng].setZero(nb);
                qij_ac_k[ng].setZero(nb);
                flows_ac[ng].resize(static_cast<size_t>(nbranches_ac[ng]));
                for (int k = 0; k < nbranches_ac[ng]; ++k) {
                    const int f = fbus_ac[ng](k) - 1, t = tbus_ac[ng](k) - 1;
                    const BranchFlow fl = branchFlowPu(branch_ac[ng], k, cc_ac_k[ng](f, f), cc_ac_k[ng](t, t),
                        cc_ac_k[ng](f, t), ss_ac_k[ng](f, t));
                    flows_ac[ng][static_cast<size_t>(k)] = fl;
                    pij_ac_k[ng].ref(f, t) += fl.pf; qij_ac_k[ng].ref(f, t) += fl.qf;
                    pij_ac_k[ng].ref(t, f) += fl.pt; qij_ac_k[ng].ref(t, f) += fl.qt;
                }
            }

            // Branch limits at the reported point: thermal limits that bind (|S| within 0.1 % of rateA at either
            // end) or are exceeded (possible at the AC power flow of the dispatch, which does not hold them), and
            // angle-difference bounds that bind (within 0.01 deg).
            struct LimitRow { int grid, branch, from, to; double sf, st, rate; bool violated; };
            std::vector<LimitRow> limitRows;
            ex.thermalLimits = nThermalLimits_ac;
            for (int ng = 0; ng < ngrids; ++ng) {
                for (int k = 0; k < nbranches_ac[ng]; ++k) {
                    if (branch_ac[ng](k, 10) == 0.0) continue;
                    const int f = fbus_ac[ng](k) - 1, t = tbus_ac[ng](k) - 1;
                    if (f == t) continue;
                    const double rate = branch_ac[ng](k, 5);
                    if (rate > 0.0) {
                        const BranchFlow& fl = flows_ac[ng][static_cast<size_t>(k)];
                        const double sf = std::hypot(fl.pf, fl.qf) * baseMVA_ac, st = std::hypot(fl.pt, fl.qt) * baseMVA_ac;
                        const double smax = std::max(sf, st);
                        if (smax >= rate * (1.0 - 1e-3)) {
                            const bool violated = smax > rate * (1.0 + 1e-3);
                            limitRows.push_back({ ng + 1, k + 1, fbus_ac[ng](k), tbus_ac[ng](k), sf, st, rate, violated });
                            ++(violated ? ex.violatedThermalLimits : ex.bindingThermalLimits);
                        }
                    }
                    const double amin = branch_ac[ng](k, 11), amax = branch_ac[ng](k, 12);
                    const double d = std::atan2(-ss_ac_k[ng](f, t), cc_ac_k[ng](f, t)) * 180.0 / kPi;   // theta_f - theta_t
                    if ((amin != 0.0 && amin > -90.0 && d <= amin + 1e-2) || (amax != 0.0 && amax < 90.0 && d >= amax - 1e-2))
                        ++ex.bindingAngleLimits;
                }
            }
            if (ex.bindingThermalLimits > 0 || ex.bindingAngleLimits > 0)
                std::cout << "[NOTE] OPF: " << ex.bindingThermalLimits << " branch thermal limit(s) (rateA) and "
                          << ex.bindingAngleLimits << " angle-difference limit(s) bind at the optimum (opf_binding_limits.csv).\n";
            if (ex.violatedThermalLimits > 0)
                std::cerr << "[WARN] OPF: " << ex.violatedThermalLimits << " branch(es) above rateA at the reported AC point "
                          << "(the AC power flow at the dispatch does not hold the thermal limits).\n";

            // ---- ��_s ----
            for (int i = 0; i < nconvs_dc; ++i) {
                int k = static_cast<int>(conv_dc(i, 2)) - 1;  // AC grid index
                int j = static_cast<int>(conv_dc(i, 1)) - 1;  // PCC bus number

                if (k >= 0 && k < theta_ac_k.size() && j >= 0 && j < theta_ac_k[k].size()) {
                    theta_s_k(i) = theta_ac_k[k][j];
                }
                else {
                    theta_s_k(i) = 0.0;
                }
            }



            // ---- ��_c ----
            for (int i = 0; i < nconvs_dc; ++i) {
                double dtheta_sc = std::atan2(Stc_dc_k(i, 0), Ctc_dc_k(i, 0));
                theta_c_k(i) = theta_s_k(i) + dtheta_sc;   // Stc = Vs Vc sin(theta_c - theta_s), as ss above
            }


            /**************************************************
            * PRINT OPTIMIZATION RESULTS
            **************************************************/
            std::ofstream fout;
            std::ostream* pio = &std::cout;
            std::string   outfile;
            if (writeTxt) {
                outfile = harmony_output::file("opf_results.txt");
                fout.open(outfile, std::ofstream::out | std::ofstream::trunc);
                pio = &fout;
            }

            #define OPF_OUT (*pio)

            //  " ac bus print " 
            OPF_OUT << "\n=================================================================================================";
            OPF_OUT << "\n|   AC  Grid Bus Data                                                                           |";
            OPF_OUT << "\n=================================================================================================";
            OPF_OUT << "\n Area    Bus        Voltage             Generation            Load                 RES";
            OPF_OUT << "\n #       #     Mag [pu]/Ang [deg]  Pg [MW]   Qg [MVAr]  P [MW]   Q [MVAr]  Pres [MW]  Qres[MVAr] ";
            OPF_OUT << "\n-----   -----  ------------------  --------  ---------  -------  -------   ---------  -----------";

            for (int ng = 0; ng < ngrids; ++ng) {
                bool has_gen = generator_ac[ng].rows() > 0 && generator_ac[ng].cols() > 0;
                bool has_res = res_ac[ng].rows() > 0 && res_ac[ng].cols() > 0;

                Eigen::VectorXd genidx;
                Eigen::VectorXd residx;

                if (has_gen) {
                    genidx = generator_ac[ng].col(0);
                }

                if (has_res) {
                    residx = res_ac[ng].col(0);
                }

                for (int i = 0; i < nbuses_ac[ng]; ++i) {
                    double vmag = std::sqrt(vn2_ac_k[ng](i));
                    double vangle = i < theta_ac_k[ng].size() ? theta_ac_k[ng][i] * 180.0 / kPi : 0.0;
                    OPF_OUT << "\n"
                        << std::setw(3) << ng + 1
                        << std::setw(8) << i + 1
                        << std::setw(9) << std::fixed << std::setprecision(3) << vmag
                        << "  / " << std::setw(6) << std::setprecision(2) << vangle;

                    if (std::find(recRef[ng].begin(), recRef[ng].end(), i + 1) != recRef[ng].end()) {
                        OPF_OUT << "*";
                    }
                    else {
                        OPF_OUT << " ";
                    }

                    bool is_generator = has_gen && (genidx.array() == i + 1).any();
                    if (is_generator) {
                        int gen_idx = -1;
                        for (int j = 0; j < genidx.size(); ++j) {
                            if (genidx(j) == i + 1) {
                                gen_idx = j;
                                break;
                            }
                        }

                        double pgen = pgen_ac[ng](gen_idx).value() * baseMVA_ac;
                        double qgen = qgen_ac[ng](gen_idx).value() * baseMVA_ac;

                        if (std::find(recRef[ng].begin(), recRef[ng].end(), i) != recRef[ng].end()) {
                            OPF_OUT << std::setw(11) << pgen << std::setw(11) << qgen;
                        }
                        else {
                            OPF_OUT << std::setw(11) << pgen << std::setw(11) << qgen;
                        }
                        double pd = pd_ac[ng](i) * baseMVA_ac;
                        double qd = qd_ac[ng](i) * baseMVA_ac;
                        OPF_OUT << std::setw(9) << pd << std::setw(9) << qd;
                    }
                    else {
                        OPF_OUT << "         -          -";
                        double pd = pd_ac[ng](i) * baseMVA_ac;
                        double qd = qd_ac[ng](i) * baseMVA_ac;
                        OPF_OUT << std::setw(10) << pd << std::setw(9) << qd;
                    }


                    bool is_res = has_res && (residx.array() == i + 1).any();
                    if (is_res) {
                        int res_idx = -1;
                        for (int j = 0; j < residx.size(); ++j) {
                            if (residx(j) == i + 1) {
                                res_idx = j;
                                break;
                            }
                        }

                        double pres = pres_ac[ng](res_idx).value() * baseMVA_ac;
                        double qres = qres_ac[ng](res_idx).value() * baseMVA_ac;
                        OPF_OUT << std::setw(12) << pres << std::setw(11) << qres;
                    }
                    else {
                        OPF_OUT << "         -          -";
                    }

                }
            }
            OPF_OUT << "\n-----   -----  ------------------  --------  ---------  -------  -------   ---------  -----------";

            // gencost is in the currency of the case data per hour (MATPOWER: $/h); no exchange rate is applied
            double GenCostResUSA = obj.value(model);
            OPF_OUT << "\n The total generation cost is " << std::fixed << std::setprecision(2)
                << GenCostResUSA << " $/h";
            if (ex.polishApplied)
                OPF_OUT << " (at the AC power flow of the OPF dispatch; relaxation " << ex.relaxationCost << " $/h)";
            if (ex.exactApplied)
                OPF_OUT << " (exact AC OPF; relaxation " << ex.relaxationCost << " $/h, gap " << std::setprecision(4)
                    << ex.exactGapPercent << " %)" << std::setprecision(2);
            OPF_OUT << "\n\n";

            OPF_OUT << "\n===========================================================================================";
            OPF_OUT << "\n|     AC Grids Branch Data                                                                |";
            OPF_OUT << "\n===========================================================================================";
            OPF_OUT << "\n Area   Branch  From   To        From Branch Flow         To Branch Flow        Branch Loss";
            OPF_OUT << "\n #      #       Bus#   Bus#    Pij [MW]   Qij [MVAr]    Pij [MW]   Qij [MVAr]  Pij_loss [MW]";
            OPF_OUT << "\n ----   ------  -----  -----  ---------  ----------   ----------  ----------  -------------";

            for (size_t ng = 0; ng < ngrids; ++ng) {
                for (int i = 0; i < nbranches_ac[ng]; ++i) {
                    int from = fbus_ac[ng](i) - 1;
                    int to = tbus_ac[ng](i) - 1;
                    (void)from; (void)to;
                    const BranchFlow& fl = flows_ac[ng][static_cast<size_t>(i)];
                    double pij_from_to = fl.pf * baseMVA_ac;
                    double qij_from_to = fl.qf * baseMVA_ac;
                    double pij_to_from = fl.pt * baseMVA_ac;
                    double qij_to_from = fl.qt * baseMVA_ac;

                    double pij_loss = std::abs(pij_from_to + pij_to_from);

                    OPF_OUT << "\n "
                        << std::setw(2) << ng + 1
                        << " " << std::setw(6) << i + 1
                        << " " << std::setw(7) << fbus_ac[ng](i)
                        << " " << std::setw(6) << tbus_ac[ng](i)
                        << " " << std::setw(12) << std::fixed << std::setprecision(3) << pij_from_to
                        << " " << std::setw(11) << qij_from_to
                        << " " << std::setw(12) << pij_to_from
                        << " " << std::setw(11) << qij_to_from
                        << " " << std::setw(11) << pij_loss;
                }
            }

            OPF_OUT << "\n ----   ------  -----  -----  ---------  -----------    --------  ----------  -------------";

            double NetPloss_ac = 0.0;

            for (size_t ng = 0; ng < ngrids; ++ng) {
                for (int i = 0; i < nbranches_ac[ng]; ++i) {
                    int from = fbus_ac[ng](i) - 1;
                    int to = tbus_ac[ng](i) - 1;

                    (void)from; (void)to;
                    double pij_from_to = flows_ac[ng][static_cast<size_t>(i)].pf * baseMVA_ac;
                    double pij_to_from = flows_ac[ng][static_cast<size_t>(i)].pt * baseMVA_ac;

                    NetPloss_ac += std::abs(pij_from_to + pij_to_from);
                }
            }

            OPF_OUT << "\n The total AC network losses is " << std::fixed << std::setprecision(3) << NetPloss_ac << " MW.";
            OPF_OUT << "\n";

            OPF_OUT << "\n Branch thermal limits in the model: " << nThermalLimits_ac << " (rateA > 0); binding: "
                << ex.bindingThermalLimits << ", exceeded: " << ex.violatedThermalLimits
                << "; binding angle-difference limits: " << ex.bindingAngleLimits;
            if (!limitRows.empty()) {
                OPF_OUT << "\n Area   Branch  From   To     |S_from| [MVA]  |S_to| [MVA]  rateA [MVA]";
                for (const LimitRow& r : limitRows)
                    OPF_OUT << "\n " << std::setw(2) << r.grid << " " << std::setw(6) << r.branch << " " << std::setw(7) << r.from
                        << " " << std::setw(6) << r.to << " " << std::setw(14) << std::fixed << std::setprecision(3) << r.sf
                        << " " << std::setw(13) << r.st << " " << std::setw(12) << r.rate << (r.violated ? "  exceeded" : "");
            }
            OPF_OUT << "\n";
            try {
                std::ofstream fl(harmony_output::file("opf_binding_limits.csv"));
                fl << std::setprecision(10) << "grid,branch,from_bus,to_bus,s_from_mva,s_to_mva,rate_a_mva,state\n";
                for (const LimitRow& r : limitRows)
                    fl << r.grid << ',' << r.branch << ',' << r.from << ',' << r.to << ',' << r.sf << ',' << r.st << ','
                       << r.rate << ',' << (r.violated ? "exceeded" : "binding") << '\n';
            }
            catch (const std::exception& e) {
                std::cerr << "[OPF] Could not write opf_binding_limits.csv: " << e.what() << "\n";
            }

            // " dc bus print " 
            OPF_OUT << "\n================================================================================\n";
            OPF_OUT << "|   MTDC Bus Data                                                                |\n";
            OPF_OUT << "==================================================================================\n";
            OPF_OUT << " Bus   Bus    AC   DC Voltage   DC Power   PCC Bus Injection   Converter loss\n";
            OPF_OUT << " DC #  AC #  Area   Vdc [pu]    Pdc [MW]   Ps [MW]  Qs [MVAr]  Conv_Ploss [MW]\n";
            OPF_OUT << " -----  ----  ----  ---------    --------   -------  --------   ------------";

            double totalConverterLoss = 0.0;
            for (int i = 0; i < nconvs_dc; ++i) {
                int acBus = static_cast<int>(conv_dc(i, 1));
                int acArea = static_cast<int>(conv_dc(i, 2));
                double vdc = std::sqrt(vn2_dc(convBus_dc[i]).value());
                double pdc = pcv_dc(i).value() * baseMW_dc;
                double ps = ps_dc(i).value() * baseMW_dc;
                double qs = qs_dc(i).value() * baseMW_dc;
                double ploss = convPloss_dc(i).value() * baseMW_dc;
                totalConverterLoss += ploss;
                OPF_OUT << std::fixed << std::setprecision(3);
                OPF_OUT << "\n" << std::setw(4) << convBus_dc[i] + 1
                    << std::setw(6) << acBus
                    << std::setw(6) << acArea
                    << std::setw(10) << vdc
                    << std::setw(14) << pdc
                    << std::setw(10) << ps
                    << std::setw(9) << qs
                    << std::setw(11) << ploss;
            }

            OPF_OUT << "\n-----  ----  ----  ---------    --------   -------  --------    --------";
            OPF_OUT << "\n The total converter losses is " << std::fixed << std::setprecision(3)
                << totalConverterLoss << " MW";
            OPF_OUT << "\n";

            // " dc branch print " 
            OPF_OUT << "\n ===================================================================\n";
            OPF_OUT << " |     MTDC Branch Data                                              |\n";
            OPF_OUT << " =====================================================================\n";
            OPF_OUT << " Branch  From   To     From Branch    To Branch      Branch Loss\n";
            OPF_OUT << " #       Bus#   Bus#   Flow Pij [MW]  Flow Pij [MW]  Pij_loss [MW]\n";
            OPF_OUT << " ------  -----  -----   ---------      ---------      ---------\n";

            double NetPloss_dc = 0.0;
            for (int i = 0; i < nbranches_dc; ++i) {
                int from = fbus_dc(i) - 1;
                int to = tbus_dc(i) - 1;

                double pij_from_to = pij_dc(from, to).value() * baseMW_dc * pol_dc;
                double pij_to_from = pij_dc(to, from).value() * baseMW_dc * pol_dc;
                double pij_loss = std::abs(pij_from_to + pij_to_from);

                OPF_OUT << std::setw(5) << (i + 1) << " "
                    << std::setw(6) << fbus_dc(i) << " "
                    << std::setw(6) << tbus_dc(i) << " "
                    << std::setw(11) << std::fixed << std::setprecision(3) << pij_from_to << " "
                    << std::setw(14) << pij_to_from << " "
                    << std::setw(13) << pij_loss << "\n";

                NetPloss_dc += pij_loss;
            }

            OPF_OUT << " ------  -----  -----   ---------      ---------      ---------\n";
            OPF_OUT << " The total DC network losses is " << std::fixed << std::setprecision(3) << NetPloss_dc << " MW.\n";

            // " exactness of the relaxation "
            auto printExactness = [&](std::ostream& os) {
                os << std::fixed << std::setprecision(4)
                    << "\n Exactness of the relaxation (at the " << (ex.exactApplied ? "relaxed point, before the exact AC OPF"
                        : ex.polishApplied ? "reported AC point before the AC power flow" : "reported AC point") << "):"
                    << "\n   angle loop-closure error           " << ex.angleClosureDeg << " deg"
                    << "\n   AC power-flow mismatch             " << ex.maxPMismatchMW << " MW (grid " << ex.worstPGrid << " bus "
                    << ex.worstPBus << "), " << ex.maxQMismatchMvar << " Mvar (grid " << ex.worstQGrid << " bus " << ex.worstQBus << ")"
                    << "\n   largest relative cone gap          " << ex.maxConeGap
                    << "\n   converter loss residual            " << ex.maxDcLossResidualMW << " MW"
                    << "\n   relaxation exact (within tolerance) " << (ex.exact ? "yes" : "NO: the cost is a lower bound");
                if (ex.polishRun)
                    os << "\n   AC power flow at the OPF dispatch  " << (ex.polishApplied ? "applied" : ex.polishConverged ? "converged, not applied" : "did not converge")
                        << ", max |dV| " << ex.polishMaxDvPu << " pu, max |dtheta| " << ex.polishMaxDthetaDeg << " deg"
                        << (ex.polishApplied ? ", cost " : "") ;
                if (ex.polishApplied) os << std::setprecision(2) << ex.polishCost << " $/h, " << ex.polishQLimitBuses
                    << " generator bus(es) at their reactive limit (PQ)";
                if (ex.exactRun) {
                    os << "\n   exact AC OPF                       ";
                    if (ex.exactApplied)
                        os << "applied, cost " << std::fixed << std::setprecision(2) << ex.exactCost << " $/h, gap to the relaxation "
                            << std::setprecision(4) << ex.exactGapPercent << " %, AC power-flow mismatch " << std::scientific
                            << std::setprecision(1) << ex.exactMaxPMismatchMW << " MW, " << ex.exactMaxQMismatchMvar << " Mvar" << std::fixed;
                    else os << "not solved (the reported point is the relaxed one)";
                }
                os << "\n";
            };
            printExactness(OPF_OUT);

            auto duration = std::chrono::duration_cast<std::chrono::duration<double>>(end - start).count();

            OPF_OUT << "\n Execution time is " << duration << " s" << std::endl;

            if (fout.is_open()) fout.close();

            if (writeTxt) {
                printExactness(std::cout);
                std::cout << "[info] OPF results saved to " << outfile << '\n';
            }

            try {
                std::ofstream fx(harmony_output::file("opf_exactness.csv"));
                fx << std::setprecision(10)
                    << "quantity,value\n"
                    << "angle_closure_deg," << ex.angleClosureDeg << "\n"
                    << "max_p_mismatch_mw," << ex.maxPMismatchMW << "\n"
                    << "max_p_mismatch_grid," << ex.worstPGrid << "\n"
                    << "max_p_mismatch_bus," << ex.worstPBus << "\n"
                    << "max_q_mismatch_mvar," << ex.maxQMismatchMvar << "\n"
                    << "max_q_mismatch_grid," << ex.worstQGrid << "\n"
                    << "max_q_mismatch_bus," << ex.worstQBus << "\n"
                    << "max_cone_gap," << ex.maxConeGap << "\n"
                    << "buses_without_angle," << ex.unreachedBuses << "\n"
                    << "converter_loss_residual_mw," << ex.maxDcLossResidualMW << "\n"
                    << "exact," << (ex.exact ? 1 : 0) << "\n"
                    << "relaxation_cost," << ex.relaxationCost << "\n"
                    << "ac_power_flow_run," << (ex.polishRun ? 1 : 0) << "\n"
                    << "ac_power_flow_converged," << (ex.polishConverged ? 1 : 0) << "\n"
                    << "ac_power_flow_applied," << (ex.polishApplied ? 1 : 0) << "\n"
                    << "ac_power_flow_cost," << ex.polishCost << "\n"
                    << "ac_power_flow_max_dv_pu," << ex.polishMaxDvPu << "\n"
                    << "ac_power_flow_max_dtheta_deg," << ex.polishMaxDthetaDeg << "\n"
                    << "ac_power_flow_limit_violations," << ex.polishLimitViolations << "\n"
                    << "ac_power_flow_voltage_violations," << ex.polishVoltageViolations << "\n"
                    << "ac_power_flow_q_limit_buses," << ex.polishQLimitBuses << "\n"
                    << "exact_ac_run," << (ex.exactRun ? 1 : 0) << "\n"
                    << "exact_ac_applied," << (ex.exactApplied ? 1 : 0) << "\n"
                    << "exact_ac_cost," << ex.exactCost << "\n"
                    << "exact_ac_gap_percent," << ex.exactGapPercent << "\n"
                    << "exact_ac_max_p_mismatch_mw," << ex.exactMaxPMismatchMW << "\n"
                    << "exact_ac_max_q_mismatch_mvar," << ex.exactMaxQMismatchMvar << "\n"
                    << "thermal_limits," << ex.thermalLimits << "\n"
                    << "thermal_limits_binding," << ex.bindingThermalLimits << "\n"
                    << "thermal_limits_exceeded," << ex.violatedThermalLimits << "\n"
                    << "angle_limits_binding," << ex.bindingAngleLimits << "\n";
            }
            catch (const std::exception& e) {
                std::cerr << "[OPF] Could not write opf_exactness.csv: " << e.what() << "\n";
            }

            OPFVisualData vis_data;

            vis_data.bus_entire_ac = bus_entire_ac;
            vis_data.branch_entire_ac = branch_entire_ac;
            vis_data.gen_entire_ac = gen_entire_ac;
            vis_data.res_ac = res_ac;
            vis_data.bus_dc = bus_dc;
            vis_data.branch_dc = branch_dc;
            vis_data.conv_dc = conv_dc;

            vis_data.vn2_dc_k = vn2_dc_k;
            vis_data.ps_dc_k = ps_dc_k;
            vis_data.qs_dc_k = qs_dc_k;
            vis_data.v2c_dc_k = v2c_dc_k;
            vis_data.pij_dc_k = pij_dc_k;

            vis_data.nbuses_ac = nbuses_ac;
            vis_data.ngens_ac = ngens_ac;

            vis_data.vn2_ac_k = vn2_ac_k;
            vis_data.theta_ac_k = theta_ac_k;
            vis_data.pgen_ac_k = pgen_ac_k;
            vis_data.qgen_ac_k = qgen_ac_k;
            vis_data.pres_ac_k = pres_ac_k;
            vis_data.qres_ac_k = qres_ac_k;

            vis_data.pij_ac_k = pij_ac_k;
            vis_data.qij_ac_k = qij_ac_k;

            vis_data.nconvs_dc = nconvs_dc;
            vis_data.nbuses_dc = nbuses_dc;
            vis_data.ngrids = ngrids;

            vis_data.baseMVA_ac = baseMVA_ac;
            vis_data.baseMW_dc = baseMW_dc;
            vis_data.pol_dc = pol_dc;

            try {
                write_opf_results_csv(vis_data);   // tables for the web GUI and scripts
            }
            catch (const std::exception& e) {
                std::cerr << "[OPF] Could not write the result tables: " << e.what() << "\n";
            }
            if (plotResult) {
                viz_opf(vis_data);
            }

            this->vn2_dc_k = vn2_dc_k;
            this->pn_dc_k = pn_dc_k;
            this->pcv_dc_k = pcv_dc_k;
            this->ps_dc_k = ps_dc_k;
            this->qs_dc_k = qs_dc_k;
            this->v2s_dc_k = v2s_dc_k;
            this->theta_s_k = theta_s_k;
            this->pc_dc_k = pc_dc_k;
            this->qc_dc_k = qc_dc_k;
            this->v2c_dc_k = v2c_dc_k;
            this->theta_c_k = theta_c_k;
            this->pij_dc_k = pij_dc_k;
            this->lij_dc_k = lij_dc_k;
            this->convPloss_dc_k = convPloss_dc_k;

            this->vn2_ac_k = vn2_ac_k;
            this->pn_ac_k = pn_ac_k;
            this->qn_ac_k = qn_ac_k;
            this->pgen_ac_k = pgen_ac_k;
            this->qgen_ac_k = qgen_ac_k;
            this->pres_ac_k = pres_ac_k;
            this->qres_ac_k = qres_ac_k;
            this->pij_ac_k = pij_ac_k;
            this->qij_ac_k = qij_ac_k;
            this->ss_ac_k = ss_ac_k;
            this->cc_ac_k = cc_ac_k;
            this->theta_ac_k = theta_ac_k;
            this->refBus_ac_ = refBus_ac;
            // RES write-back runs on this object. The bus table and row index
            // are built on sys_ac, so copy them across with the schedule.
            this->baseMVA_ac = baseMVA_ac;
            this->res_ac = res_ac;
            this->IDtoCountmap = IDtoCountmap;
            this->res_source_row_ = sys_ac.res_source_row_;
            this->gen_source_row_ = sys_ac.gen_source_row_;
            this->generator_ac = sys_ac.generator_ac;
            
            this->baseMW_dc = baseMW_dc;
            this->pol_dc = pol_dc;
            this->bus_dc = bus_dc;
            this->branch_dc = branch_dc;
            this->conv_dc = conv_dc;
            this->basekV_dc = basekV_dc;
            this->nbuses_dc = nbuses_dc;
            this->nbranches_dc = nbranches_dc;
            this->nconvs_dc = nconvs_dc;
            this->Y_dc = Y_dc;
            this->y_dc = y_dc;
            this->rtf_dc = rtf_dc;
            this->xtf_dc = xtf_dc;
            this->bf_dc = bf_dc;
            this->rc_dc = rc_dc;
            this->xc_dc = xc_dc;
            this->ztfc_dc = ztfc_dc;
            this->gtfc_dc = gtfc_dc;
            this->btfc_dc = btfc_dc;
            this->aloss_dc = aloss_dc;
            this->bloss_dc = bloss_dc;
            this->closs_dc = closs_dc;
            this->convState_dc = convState_dc;
            this->fbus_dc = fbus_dc;
            this->tbus_dc = tbus_dc;
            this->total_gen_cost_ = obj.value(model);
            this->exactness_ = ex;
            this->opf_solved_ = true;
        }


        else {
            std::cerr << "Optimization did not succeed (" << model.solverUsed() << "): "
                << opf::statusName(solveStatus) << std::endl;
            if (model.outcomes().size() > 1 || solveStatus == opf::Status::Error) {
                std::cerr << "[OPF] solvers tried:\n";
                for (const auto& o : model.outcomes()) std::cerr << "  " << o << "\n";
            }
            if (nThermalLimits_ac > 0 || nAngleLimits_ac > 0)
                std::cerr << "[OPF] The model has " << nThermalLimits_ac << " branch thermal limit(s) (rateA > 0) and "
                    << nAngleLimits_ac << " angle-difference bound(s); with a fixed dispatch or fixed converter set-points"
                    " they can make the model infeasible (check rateA in the branch data; 0 = no limit).\n";
            // The usual cause of an infeasible model with converter controls: fixed set-points that the grid cannot
            // meet. Not printed for a numerical failure (a rejected point, a solver error or limit).
            if (vscControl && nconvs_dc > 0 && solveStatus == opf::Status::Infeasible) {
                std::cerr << "[OPF] With vsc_control the converters hold these set-points (a P-controlled converter also"
                    " its direction, from the sign of P_g); check them, or run with vsc_control false:\n";
                for (int i = 0; i < nconvs_dc; ++i) {
                    std::cerr << "  converter " << i + 1 << " (DC bus " << convBus_dc[i] + 1 << ", AC bus "
                        << static_cast<int>(conv_dc(i, 1)) << "): ";
                    if (conv_dc(i, 3) == 1)
                        std::cerr << "P_g = " << conv_dc(i, 5) << " MW (" << (convState_dc(i) == 0 ? "rectifier" : "inverter") << ")";
                    else if (conv_dc(i, 3) == 2)
                        std::cerr << "DC voltage " << (conv_dc(i, 24) > 0.0 ? conv_dc(i, 24) : bus_dc(convBus_dc[i], 7)) << " pu";
                    else
                        std::cerr << "droop (Pdcset " << conv_dc(i, 23) << " MW, Vdcset " << conv_dc(i, 24) << " pu, droop "
                            << conv_dc(i, 22) << " pu/MW)";
                    if (conv_dc(i, 4) == 1) std::cerr << ", Q_g = " << conv_dc(i, 6) << " Mvar";
                    else std::cerr << ", AC voltage " << conv_dc(i, 7) << " pu";
                    std::cerr << ", Imax " << conv_dc(i, 16) << " pu\n";
                }
            }
        }

    }

    catch (const std::exception& e) {
        std::cout << "OPF: " << e.what() << endl;
    }
    catch (...) {
        std::cout << "Exception during optimization" << endl;
    }
}


