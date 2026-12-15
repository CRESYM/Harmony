/**
 * @file DQsym_power_flow.cpp
 * @brief DQsym start: power flow on the network model for the operating points of the plants, 2LCs and MMCs.
 */
#include "DQsym_detail.h"

#include <cmath>
#include <complex>
#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace dqsym_detail {

/// Terminal-2 (DC) bus of an element, or nullptr.
Bus* dcTerminalBus(const Element* e)
{
    for (const auto& [b, terminal] : e->getConnections())
        if (terminal == 2 && b && !b->isGround()) return b;
    return nullptr;
}

/**
 * Power flow on the DQsym network for the RES operating points.
 *
 * The network is linear: at the fundamental, the positive-sequence terminal voltages are
 * V = V0 + Z w, where V0 comes from the sources (and other inputs) at t_start and w are the
 * plants' virtual inputs. Each plant injects w = I + G_N V with I = (2/3) conj(S / V)
 * (S = 1.5 V conj(I), peak phasors). Newton on [Re V; Im V] gives V; the plants then move
 * their operating point there. Outer passes replace the set-point S by the terminal power
 * of the solved equilibrium (filter losses, reactive power of the filter).
 */
/// Power an MMC takes from its DC grid at its operating point: P to the AC bus + AC-side loss
/// 1.5 Re(z) |I|^2 + DC-side loss 6 R_arm i_Sigma,z^2 (i_Sigma,z = P_dc / (3 V_dc,terminal)).
double mmcDcPowerIn(const MMC* m, double omega, double vterm)
{
    const double I = (2.0 / 3.0) * std::hypot(m->getP(), m->getQ()) / std::max(1.0, m->operatingGridVoltageDq().norm());
    const double lossAc = 1.5 * m->acSeriesImpedance(omega).real() * I * I;
    double Pdc = m->getP() + lossAc;
    for (int it = 0; it < 4; ++it) {
        const double iz = Pdc / (3.0 * std::max(1.0, std::abs(vterm)));
        Pdc = m->getP() + lossAc + 6.0 * m->armResistance() * iz * iz;
    }
    return Pdc;
}

void resPowerFlow(const StateSpaceModel& ssm, std::vector<Injector>& inj,
    const std::map<std::string, std::vector<MatrixXcd>>& elementStates, const Config& cfg,
    const std::vector<MmcStepInfo*>& mmcs)
{
    using cd = std::complex<double>;
    // MMCs take part as PQ buses. Their virtual input is the internal voltage E behind the
    // AC series impedance z: E = V + z I with I = (2/3) conj(S / V); the solved V, P, Q become the
    // MMC operating point. The MMC that controls the DC voltage balances its DC grid (with the converter losses).
    const int nRes = static_cast<int>(inj.size());
    const int n = nRes + static_cast<int>(mmcs.size());
    std::vector<cd> zeq(static_cast<size_t>(n), cd(0.0, 0.0));
    auto probeC = [&](int j) -> const MatrixXcd& { return j < nRes ? inj[j].Cs : mmcs[static_cast<size_t>(j - nRes)]->Cs; };
    auto probeD = [&](int j) -> const MatrixXcd& { return j < nRes ? inj[j].Ds : mmcs[static_cast<size_t>(j - nRes)]->Ds; };
    auto elemOf = [&](int j) -> Element* { return j < nRes ? inj[j].elem : static_cast<Element*>(mmcs[static_cast<size_t>(j - nRes)]->mmc); };
    auto nameOf = [&](int j) -> const std::string& { return j < nRes ? inj[j].name : mmcs[static_cast<size_t>(j - nRes)]->name; };
    MatrixXcd u;
    ssm.buildInputVector(std::max(cfg.nKeep, 2), elementStates, u);
    if (u.cols() < 2) return;
    Eigen::VectorXcd u1 = u.col(1);

    std::vector<int> col(n, -1);
    std::vector<cd> G(n, 0.0);
    std::vector<cd> S(n);
    for (int j = 0; j < n; ++j) {
        for (const auto& g : ssm.getInputGroups())
            if (g.isVirtual && g.element == elemOf(j)) col[j] = g.dqsymStartCol;
        if (col[j] < 0) return;
        for (int r = 0; r < 3; ++r) u1(col[j] + r) = 0.0;
        if (j < nRes) {
            G[j] = inj[j].elem->dqInjectionConductance() + inj[j].elem->dqInjectionExtraAdmittance();
            double P = 0.0, Q = 0.0;
            inj[j].elem->dqInjectionSetpoint(P, Q);
            S[j] = cd(P, Q);
        }
        else {
            const MMC* m = mmcs[static_cast<size_t>(j - nRes)]->mmc;
            zeq[static_cast<size_t>(j)] = m->acSeriesImpedance(2.0 * M_PI * cfg.f);
            S[j] = cd(m->getP(), m->getQ());
        }
    }
    {   // DC balance: converters that hold the DC voltage share what the others of their DC grid exchange
        std::map<std::string, std::vector<int>> holders;
        std::map<std::string, double> others;
        std::map<std::string, bool> stiff;
        for (int j = nRes; j < n; ++j) {
            const MmcStepInfo* info = mmcs[static_cast<size_t>(j - nRes)];
            if (info->mmc->controlsDcVoltage()) holders[info->dcGrid].push_back(j);
            else others[info->dcGrid] += S[j].real();
            stiff[info->dcGrid] = stiff[info->dcGrid] || info->dcSourceAtBus;
        }
        // a 2LC that draws its DC current from the grid exchanges its power there as well
        for (int j = 0; j < nRes; ++j)
            if (inj[j].elem->dqInjectionDcCoupled() && !inj[j].dcGrid.empty()) others[inj[j].dcGrid] += S[j].real();
        for (const auto& [grid, list] : holders) {
            if (stiff[grid]) continue;
            for (int j : list) S[j] = cd(-others[grid] / static_cast<double>(list.size()), S[j].imag());
        }
    }

    MatrixXcd As, Bs, t1, t2;
    convertToPhasor(ssm.getA().cast<cd>(), ssm.getB().cast<cd>(), ssm.getA().cast<cd>(), ssm.getB().cast<cd>(),
        As, Bs, t1, t2);
    MatrixXcd M = -As;
    M.diagonal().array() += cd(0.0, 2.0 * M_PI * cfg.f);
    const Eigen::PartialPivLU<MatrixXcd> lu(M);
    auto volt = [&](const Eigen::VectorXcd& uu) {
        const Eigen::VectorXcd x = lu.solve(Bs * uu);
        Eigen::VectorXcd V(n);
        for (int j = 0; j < n; ++j) V(j) = (probeC(j) * x + probeD(j) * uu)(0);
        return V;
    };
    const Eigen::VectorXcd V0 = volt(u1);
    MatrixXcd Z(n, n);
    for (int j = 0; j < n; ++j) {
        Eigen::VectorXcd e = Eigen::VectorXcd::Zero(u1.size());
        e(col[j]) = 1.0;
        Z.col(j) = volt(e);
    }

    Eigen::VectorXcd V = V0;
    {   // Start from the no-load voltages (no current in any device: E = V for the MMCs,
        // only the Norton conductance for the plants). V0 alone is the voltage with the MMC internal
        // voltage at zero, which is small behind a weak grid and can lead Newton to the low-voltage solution.
        MatrixXcd K = MatrixXcd::Identity(n, n);
        for (int j = 0; j < n; ++j) K.col(j) -= Z.col(j) * (j < nRes ? G[j] : cd(1.0, 0.0));
        const Eigen::FullPivLU<MatrixXcd> klu(K);
        if (klu.isInvertible()) {
            const Eigen::VectorXcd Vnl = klu.solve(V0);
            if (Vnl.allFinite()) V = Vnl;
        }
    }
    for (int j = 0; j < n; ++j)
        if (std::abs(V(j)) < 1e-9) {
            if (j < nRes) V(j) = inj[j].elem->dqInjectionVoltage();
            else { const Eigen::Vector2d v = mmcs[static_cast<size_t>(j - nRes)]->mmc->operatingGridVoltageDq(); V(j) = cd(v(0), v(1)); }
        }

    // Bus types. Voltage-controlled injectors (synchronous machines) are PV buses
    // (|V| fixed, Q free); without any source voltage in the network the first of them is the
    // slack (|V| fixed at angle 0, P and Q free). Everything else is PQ.
    // Unknowns per injector: PQ (Re V, Im V); PV (angle, Q); slack (P, Q).
    std::vector<int> kind(n, 0);
    std::vector<double> Vset(n, 0.0);
    // One reference per AC island. Islands = devices coupled through Z in both directions (the passive network is
    // reciprocal; a one-sided entry is round-off of the solve, 1e-8 of the largest in opf_double_area); an island whose
    // open-circuit voltage V0 is zero has no AC source, so its first voltage-controlled device is the slack.
    std::vector<int> island(n);
    for (int j = 0; j < n; ++j) island[j] = j;
    std::function<int(int)> root = [&](int x) { return island[x] == x ? x : island[x] = root(island[x]); };
    const double zmaxAll = std::max(1e-300, Z.cwiseAbs().maxCoeff());
    for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j)
        if (std::min(std::abs(Z(i, j)), std::abs(Z(j, i))) > 1e-9 * zmaxAll) island[root(i)] = root(j);
    double vmaxAll = 0.0;
    for (int j = 0; j < n; ++j) {
        double vm = 0.0;
        if (j < nRes && inj[j].elem->dqInjectionVoltageControl(vm)) { kind[j] = 1; Vset[j] = vm; vmaxAll = std::max(vmaxAll, vm); }
    }
    std::map<int, bool> sourced;
    std::map<int, int> slackOf;
    for (int j = 0; j < n; ++j) sourced[root(j)] = sourced[root(j)] || std::abs(V0(j)) > 1e-6 * std::max(1.0, vmaxAll);
    // The slack of an island is its reference machine ("Ref" in opf_info), else the first one
    // by name (not the first in the element map, whose order changes with unrelated elements).
    auto slackRank = [&](int j) {
        const auto info = inj[j].elem->getOPFInfo();
        const auto it = info.find("Ref");
        return std::make_pair(it != info.end() && it->second > 0.0 ? 0 : 1, inj[j].name);
    };
    for (int j = 0; j < n; ++j)
        if (kind[j] == 1 && !sourced[root(j)]
            && (!slackOf.count(root(j)) || slackRank(j) < slackRank(slackOf[root(j)]))) slackOf[root(j)] = j;
    for (const auto& [r, j] : slackOf) kind[j] = 2;
    auto unpack = [&](const Eigen::VectorXd& z, Eigen::VectorXcd& Vz, std::vector<cd>& Sz) {
        for (int j = 0; j < n; ++j) {
            const double a = z(j), c = z(n + j);
            if (kind[j] == 0) { Vz(j) = cd(a, c); Sz[static_cast<size_t>(j)] = S[j]; }
            else if (kind[j] == 1) { Vz(j) = std::polar(Vset[j], a); Sz[static_cast<size_t>(j)] = cd(S[j].real(), c); }
            else { Vz(j) = cd(Vset[j], 0.0); Sz[static_cast<size_t>(j)] = cd(a, c); }
        }
    };
    for (int j = 0; j < n; ++j)
        if (kind[j] == 1 && std::abs(V(j)) < 1e-6 * Vset[j]) V(j) = std::polar(Vset[j], 0.0);

    if (std::getenv("HARMONY_DQ_PF_DEBUG")) {
        for (int j = 0; j < n; ++j)
            std::cout << "[DQsym PF] " << nameOf(j) << " kind " << kind[j] << " V0 = " << V0(j) << " S = " << S[j]
                << " z = " << zeq[static_cast<size_t>(j)] << " G = " << G[j] << "\n";
        std::cout << "[DQsym PF] Z =\n" << Z << "\n";
    }
    for (int pass = 0; pass < 5; ++pass) {
        auto residual = [&](const Eigen::VectorXd& z) {
            Eigen::VectorXcd Vz(n), w(n);
            std::vector<cd> Sz(static_cast<size_t>(n));
            unpack(z, Vz, Sz);
            for (int j = 0; j < n; ++j)
                w(j) = j < nRes ? (2.0 / 3.0) * std::conj(Sz[static_cast<size_t>(j)] / Vz(j)) + G[j] * Vz(j)
                    : Vz(j) + zeq[static_cast<size_t>(j)] * (2.0 / 3.0) * std::conj(Sz[static_cast<size_t>(j)] / Vz(j));
            const Eigen::VectorXcd r = V0 + Z * w - Vz;
            Eigen::VectorXd out(2 * n);
            out << r.real(), r.imag();
            return out;
        };
        Eigen::VectorXd z(2 * n);
        for (int j = 0; j < n; ++j) {
            if (kind[j] == 0) { z(j) = V(j).real(); z(n + j) = V(j).imag(); }
            else if (kind[j] == 1) { z(j) = std::arg(V(j)); z(n + j) = S[j].imag(); }
            else { z(j) = S[j].real(); z(n + j) = S[j].imag(); }
        }
        double scale = 0.0;
        for (int j = 0; j < n; ++j) scale = std::max({ scale, std::abs(V(j)), Vset[j] });
        double sscale = 1.0;
        for (int j = 0; j < n; ++j) sscale = std::max(sscale, std::abs(S[j]));
        {   // power scale of the network (|V|^2 / |Z|), so the finite-difference steps in P, Q are not lost in rounding
            const double zmax = std::max(1e-12, Z.cwiseAbs().maxCoeff());
            sscale = std::max(sscale, 1.5 * scale * scale / zmax);
        }
        bool ok = false;
        for (int it = 0; it < 60; ++it) {
            const Eigen::VectorXd r = residual(z);
            if (std::getenv("HARMONY_DQ_PF_DEBUG")) std::cout << "[DQsym PF] pass " << pass << " it " << it << " |r| = " << r.norm() << "\n";
            if (r.norm() <= 1e-10 * std::max(1.0, scale)) { ok = true; break; }
            Eigen::MatrixXd J(2 * n, 2 * n);
            for (int k = 0; k < 2 * n; ++k) {
                Eigen::VectorXd zp = z;
                const int j = k % n;
                const bool isAngle = kind[j] == 1 && k < n;
                const bool isPower = (kind[j] == 1 && k >= n) || kind[j] == 2;
                const double h = isAngle ? 1e-7 : isPower ? 1e-7 * sscale : 1e-7 * std::max(1.0, scale);
                zp(k) += h;
                J.col(k) = (residual(zp) - r) / h;
            }
            const Eigen::VectorXd dz = J.fullPivLu().solve(-r);
            double step = 1.0;
            while (step > 1e-4 && residual(z + step * dz).norm() >= r.norm()) step *= 0.5;
            z += step * dz;
        }
        if (!ok) {
            if (std::getenv("HARMONY_DQ_PF_DEBUG")) {
                const Eigen::VectorXd r = residual(z);
                for (int j = 0; j < n; ++j) std::cout << "  " << nameOf(j) << " kind " << kind[j] << " r = " << r(j) << ", " << r(n + j) << " |V0| = " << std::abs(V0(j)) << "\n";
                std::cout << "  |Z| =\n" << Z.cwiseAbs() << "\n";
            }
            // "[DQsym] power flow did not converge" is matched by the JSON runner and the stability scan;
            // "DQsym start fallback" marks every start that falls back to the device parameters (on stderr as well)
            std::cout << "[DQsym] power flow did not converge; keeping the device parameters as operating point"
                " (DQsym start fallback).\n";
            std::cerr << "[WARN] DQsym start fallback: the power flow did not converge; the devices start from their "
                "parameters, not from an operating point of this network.\n";
            return;
        }
        {
            std::vector<cd> Sz(static_cast<size_t>(n));
            unpack(z, V, Sz);
            for (int j = 0; j < n; ++j) if (kind[j] != 0) S[j] = Sz[static_cast<size_t>(j)];
        }

        double change = 0.0;
        for (int j = nRes; j < n; ++j) {
            MMC* m = mmcs[static_cast<size_t>(j - nRes)]->mmc;
            try {
                // A power-controlled station works at the voltage of its DC bus (solved in the first step of the
                // previous pass), not at the nominal DC voltage: its internal DC voltage then fits the bus, and the
                // currents of the start sum to zero at a DC bus without capacitance.
                const auto vt = cfg.dcTerminalVoltage.find(nameOf(j));
                const bool setsDcVoltage = m->controlsDcVoltage() || m->hasDcDroop();
                const double vdc = (!setsDcVoltage && vt != cfg.dcTerminalVoltage.end() && vt->second > 0.0) ? vt->second : m->getVdc();
                m->update_operating_point(std::abs(V(j)), std::arg(V(j)), S[j].real(), S[j].imag(),
                    vdc, S[j].real());
                m->solveEquilibrium();
            }
            catch (const std::exception& ex) {
                std::cout << "[DQsym] " << nameOf(j) << ": operating point from the power flow failed (" << ex.what()
                    << ") (DQsym start fallback).\n";
                std::cerr << "[WARN] DQsym start fallback: " << nameOf(j) << ": operating point from the power flow failed ("
                    << ex.what() << "); the converter keeps its previous operating point.\n";
            }
        }
        {
            // Converter losses in the DC balance. Power into a converter from its DC grid =
            // P (to the AC bus) + AC-side loss 1.5 Re(z) |I|^2 + DC-side loss 6 R_arm i_Sigma,z^2
            // (i_Sigma,z = P_dc / (3 V_dc)). The DC-voltage holders supply what the others draw.
            // DC line losses are not included (small against the converter losses).
            auto dcPower = [&](int j, double P) {
                const MMC* m = mmcs[static_cast<size_t>(j - nRes)]->mmc;
                const double I = (2.0 / 3.0) * std::abs(cd(P, S[j].imag())) / std::max(1.0, std::abs(V(j)));
                const double lossAc = 1.5 * zeq[static_cast<size_t>(j)].real() * I * I;
                double Pdc = P + lossAc;
                for (int it = 0; it < 4; ++it) {
                    const double iz = Pdc / (3.0 * std::max(1.0, m->getVdc()));
                    Pdc = P + lossAc + 6.0 * m->armResistance() * iz * iz;
                }
                return Pdc;
            };
            std::map<std::string, std::vector<int>> holders;
            std::map<std::string, double> others;
            std::map<std::string, bool> stiff;
            for (int j = nRes; j < n; ++j) {
                const MmcStepInfo* info = mmcs[static_cast<size_t>(j - nRes)];
                if (info->mmc->controlsDcVoltage()) holders[info->dcGrid].push_back(j);
                else others[info->dcGrid] += dcPower(j, S[j].real());
                stiff[info->dcGrid] = stiff[info->dcGrid] || info->dcSourceAtBus;
            }
            for (const auto& [grid, list] : holders) {
                if (stiff[grid]) continue;
                const double target = -others[grid] / static_cast<double>(list.size());   // DC power into each holder
                for (int j : list) {
                    double P = S[j].real();
                    const auto known = cfg.dcHolderPower.find(nameOf(j));
                    if (known != cfg.dcHolderPower.end()) P = known->second;   // from the solved DC side (second pass)
                    else for (int it = 0; it < 6; ++it) P += target - dcPower(j, P);
                    change = std::max(change, std::abs(P - S[j].real()) / std::max(1.0, std::abs(S[j])));
                    S[j] = cd(P, S[j].imag());
                }
            }
        }
        for (int j = 0; j < nRes; ++j) {
            try {
                if (kind[j] != 0) inj[j].elem->dqInjectionSetOperatingPointPQ(V(j), S[j]);
                else inj[j].elem->dqInjectionSetOperatingPoint(V(j));
                inj[j].elem->dqInjectionStart(cfg.dt);
            }
            catch (const std::exception& ex) {
                std::cout << "[DQsym] " << inj[j].name << ": operating point from the power flow failed ("
                    << ex.what() << "); keeping the plant parameters (DQsym start fallback).\n";
                std::cerr << "[WARN] DQsym start fallback: " << inj[j].name << ": operating point from the power flow failed ("
                    << ex.what() << "); the plant starts from its parameters.\n";
                return;
            }
            // terminal power of the solved equilibrium replaces the set-point in the next pass
            const cd Vop = inj[j].elem->dqInjectionVoltage();
            const cd Sport = 1.5 * Vop * std::conj(inj[j].elem->dqTerminalCurrent());
            change = std::max(change, std::abs(Sport - S[j]) / std::max(1.0, std::abs(S[j])));
            S[j] = Sport;
        }
        if (change < 1e-9) break;
    }
    for (int j = 0; j < n; ++j)
        std::cout << "[DQsym] power flow: " << nameOf(j) << (kind[j] == 2 ? " (slack)" : kind[j] == 1 ? " (PV)" : "") << " |V| = " << std::abs(V(j)) << " V (peak, phase), angle "
            << std::arg(V(j)) * 180.0 / M_PI << " deg, P = " << S[j].real() << " W, Q = " << S[j].imag() << " var\n";
}

} // namespace dqsym_detail
