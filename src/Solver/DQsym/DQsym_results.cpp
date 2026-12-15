/**
 * @file DQsym_results.cpp
 * @brief DQsym results: snapshot linearisation, continuation of a run, CSV export and plots.
 */
#include "DQsym_detail.h"
#include "ui/Visualization.h"
#include "Solver/Stability_Estimate/Stability_estimate.h"
#include "core/Output_paths.h"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

using namespace dqsym_detail;

namespace dqsym_detail {

int nearestTimeIndex(const std::vector<double>& time, double t_sel)
{
    if (time.empty())
        return 0;
    auto it = std::lower_bound(time.begin(), time.end(), t_sel);
    if (it == time.end())
        return static_cast<int>(time.size()) - 1;
    if (it == time.begin())
        return 0;
    const int i1 = static_cast<int>(std::distance(time.begin(), it));
    const int i0 = i1 - 1;
    return (std::abs(time[i1] - t_sel) < std::abs(time[i0] - t_sel)) ? i1 : i0;
}

std::vector<int> abcGroupsForOutputs(const StateSpaceModel& ssm, Network* net,
    const std::vector<Bus*>& outputBuses, int ny, int nGroups)
{
    auto complete = [ny, nGroups](int g) {
        return g >= 0 && g < nGroups && (3 * g + 2) < ny;
    };

    std::vector<int> groups;
    auto fillAll = [&]() {
        groups.clear();
        groups.reserve(static_cast<size_t>(nGroups));
        for (int g = 0; g < nGroups; ++g) {
            if (complete(g))
                groups.push_back(g);
        }
    };

    if (nGroups <= 0 || ny < 3)
        return groups;

    if (outputBuses.empty() || !net) {
        fillAll();
        return groups;
    }

    std::unordered_set<Bus*> outSet(outputBuses.begin(), outputBuses.end());
    std::unordered_set<std::string> names;
    for (const auto& [name, elem] : net->getElements()) {
        if (!elem)
            continue;
        const auto& conns = static_cast<const Element*>(elem)->getConnections();
        for (const auto& [bus, terminal] : conns) {
            (void)terminal;
            if (outSet.count(bus)) {
                names.insert(elem->getElementSymbol());
                break;
            }
        }
    }

    std::set<int> uniq;
    if (!names.empty()) {
        for (const auto& m : ssm.getStateMap()) {
            if (!names.count(m.elementName))
                continue;
            if (m.aRowIndex % 3 != 0)
                continue;
            const int g = m.aRowIndex / 3;
            if (complete(g))
                uniq.insert(g);
        }
    }

    if (uniq.empty()) {
        fillAll();
        return groups;
    }

    groups.assign(uniq.begin(), uniq.end());
    return groups;
}

void restoreMmcControllers(Network* net, const DQsymResult& result, int k)
{
    if (!net)
        return;
    for (auto& [name, elem] : net->get_converters()) {
        MMC* mmc = dynamic_cast<MMC*>(elem);
        if (!mmc || !result.stateHist.count(name))
            continue;
        const Eigen::MatrixXd& X = result.stateHist.at(name);
        if (k < 0 || k >= X.cols())
            continue;
        const int n_ctrl = mmc->getNumberOfInternalStates() - 12;
        if (n_ctrl > 0 && X.rows() >= n_ctrl) {
            mmc->x_ctrl_dqsym_ = X.col(k).head(n_ctrl);
            mmc->dqsym_initialized_ = true;
        }
    }
}

void analyzeSnapshot(Network* net, const DQsymResult& result, double t, bool plotResults,
    double fStart, double fEnd, int fPoints)
{
    if (!net)
        throw std::runtime_error("analyzeSnapshot: null network.");
    if (result.time.empty())
        throw std::runtime_error("analyzeSnapshot: empty time history.");
    if (result.stateHist.empty())
        throw std::runtime_error("analyzeSnapshot: no converter or RES plant snapshots (need an MMC or a PV/WT plant in the DQsym run).");

    const int k = nearestTimeIndex(result.time, t);
    std::cout << "[DQsym] Snapshot linearization at t = "
        << result.time[k] << " s (step " << k << ")\n";

    int nConv = 0;
    for (auto& [name, elem] : net->get_converters()) {
        MMC* mmc = dynamic_cast<MMC*>(elem);
        if (!mmc || !result.stateHist.count(name))
            continue;
        const Eigen::MatrixXd& X = result.stateHist.at(name);
        const Eigen::MatrixXd& U = result.inputHist.at(name);
        if (k >= X.cols() || k >= U.cols())
            continue;
        try {
            mmc->setEquilibriumState(X.col(k), U.col(k));
            mmc->computeABCD();
            mmc->checkStability();
            mmc->printEigenvalues();
            try {
                mmc->writeFile(fStart, fEnd, fPoints);
            }
            catch (const std::exception& ex) {
                std::cout << "[DQsym] Y-parameter CSV for '" << name
                    << "' failed: " << ex.what() << "\n";
            }
            ++nConv;
            if (plotResults) {
                mmc->plotEigenvalues();
                mmc->plotParticipationFactors();
            }
        }
        catch (const std::exception& ex) {
            std::cout << "[DQsym] Linearization of '" << name << "' failed: " << ex.what() << "\n";
        }
    }
    // RES plants (PV, WT3, WT4) linearized at their DQsym state and terminal voltage at t*.
    for (const auto& [name, elem] : net->getElements()) {
        if (!elem || !elem->hasDqInjection() || !result.stateHist.count(name) || !result.inputHist.count(name))
            continue;
        const Eigen::MatrixXd& X = result.stateHist.at(name);
        const Eigen::MatrixXd& U = result.inputHist.at(name);
        if (k >= X.cols() || k >= U.cols())
            continue;
        try {
            if (!elem->dqLinearizeAt(X.col(k), U.col(k)))
                continue;
            std::cout << "[DQsym] " << name << " linearized at t = " << result.time[k] << " s\n";
            try {
                elem->writeFile(fStart, fEnd, fPoints);
            }
            catch (const std::exception& ex) {
                std::cout << "[DQsym] Y-parameter CSV for '" << name << "' failed: " << ex.what() << "\n";
            }
            ++nConv;
        }
        catch (const std::exception& ex) {
            std::cout << "[DQsym] Linearization of '" << name << "' failed: " << ex.what() << "\n";
        }
    }
    if (nConv == 0)
        throw std::runtime_error("analyzeSnapshot: no MMC or RES plant snapshot columns at this time.");

    try {
        net->is_area_empty() ? net->add_areas() : void();
        StabilityEstimate stability;
        stability.add_areas(net);
        stability.print_summary();
        for (auto& [name, elem] : net->get_converters()) {
            if (!result.stateHist.count(name))
                continue;
            auto trySide = [&](const char* loc) {
                try {
                    stability.writeFileTF(name, loc, fStart, fEnd, fPoints);
                    std::cout << "[DQsym] Wrote TF CSV for '" << name << "' at " << loc << "\n";
                }
                catch (const std::exception& ex) {
                    std::cout << "[DQsym] Transfer-function CSV at " << loc << " for '"
                        << name << "' failed: " << ex.what() << "\n";
                }
                if (plotResults) {
                    try {
                        stability.bodeplotTF(name, loc, fStart, fEnd, fPoints);
                        stability.nyquistplotTF(name, loc, fStart, std::min(fEnd, 2000.0),
                            std::min(fPoints, 400));
                    }
                    catch (const std::exception& ex) {
                        std::cout << "[DQsym] Impedance plots at " << loc << " for '"
                            << name << "' failed: " << ex.what() << "\n";
                    }
                }
            };
            trySide("AC");
            if (dynamic_cast<MMC*>(elem))   // RES plants have no DC port
                trySide("DC");
        }
    }
    catch (const std::exception& ex) {
        std::cout << "[DQsym] StabilityEstimate failed: " << ex.what() << "\n";
    }
}

DQsymResult mergeDQsymResults(const DQsymResult& prefix, int kKeep, const DQsymResult& extra)
{
    DQsymResult out = prefix;
    const int n0 = std::max(0, kKeep + 1);
    const int n1 = static_cast<int>(extra.time.size());
    const int n = n0 + n1;

    out.time.resize(n);
    for (int i = 0; i < n0 && i < static_cast<int>(prefix.time.size()); ++i)
        out.time[i] = prefix.time[i];
    for (int i = 0; i < n1; ++i)
        out.time[n0 + i] = extra.time[i];

    const int nbrk = std::max(prefix.brkHistory.cols(), extra.brkHistory.cols());
    out.brkHistory = Eigen::MatrixXi::Zero(n, nbrk);
    if (prefix.brkHistory.size() > 0)
        out.brkHistory.block(0, 0, std::min(n0, static_cast<int>(prefix.brkHistory.rows())),
            std::min(nbrk, static_cast<int>(prefix.brkHistory.cols()))) =
            prefix.brkHistory.topLeftCorner(
                std::min(n0, static_cast<int>(prefix.brkHistory.rows())),
                std::min(nbrk, static_cast<int>(prefix.brkHistory.cols())));
    if (extra.brkHistory.size() > 0)
        out.brkHistory.block(n0, 0, std::min(n1, static_cast<int>(extra.brkHistory.rows())),
            std::min(nbrk, static_cast<int>(extra.brkHistory.cols()))) =
            extra.brkHistory.topLeftCorner(
                std::min(n1, static_cast<int>(extra.brkHistory.rows())),
                std::min(nbrk, static_cast<int>(extra.brkHistory.cols())));

    out.DSSabcHist.resize(prefix.DSSabcHist.size());
    for (size_t g = 0; g < prefix.DSSabcHist.size(); ++g) {
        out.DSSabcHist[g] = Eigen::MatrixXd::Zero(n, 3);
        const int r0 = std::min(n0, static_cast<int>(prefix.DSSabcHist[g].rows()));
        if (r0 > 0)
            out.DSSabcHist[g].topRows(r0) = prefix.DSSabcHist[g].topRows(r0);
        if (g < extra.DSSabcHist.size()) {
            const int r1 = std::min(n1, static_cast<int>(extra.DSSabcHist[g].rows()));
            if (r1 > 0)
                out.DSSabcHist[g].block(n0, 0, r1, 3) = extra.DSSabcHist[g].topRows(r1);
        }
    }

    for (auto& [name, X] : prefix.stateHist) {
        Eigen::MatrixXd M = Eigen::MatrixXd::Zero(X.rows(), n);
        const int c0 = std::min(n0, static_cast<int>(X.cols()));
        if (c0 > 0)
            M.leftCols(c0) = X.leftCols(c0);
        if (extra.stateHist.count(name)) {
            const auto& Xe = extra.stateHist.at(name);
            const int c1 = std::min(n1, static_cast<int>(Xe.cols()));
            if (c1 > 0 && Xe.rows() == M.rows())
                M.block(0, n0, Xe.rows(), c1) = Xe.leftCols(c1);
        }
        out.stateHist[name] = std::move(M);
    }
    for (auto& [name, U] : prefix.inputHist) {
        Eigen::MatrixXd M = Eigen::MatrixXd::Zero(U.rows(), n);
        const int c0 = std::min(n0, static_cast<int>(U.cols()));
        if (c0 > 0)
            M.leftCols(c0) = U.leftCols(c0);
        if (extra.inputHist.count(name)) {
            const auto& Ue = extra.inputHist.at(name);
            const int c1 = std::min(n1, static_cast<int>(Ue.cols()));
            if (c1 > 0 && Ue.rows() == M.rows())
                M.block(0, n0, Ue.rows(), c1) = Ue.leftCols(c1);
        }
        out.inputHist[name] = std::move(M);
    }

    out.xHist.resize(n);
    for (int i = 0; i < n0 && i < static_cast<int>(prefix.xHist.size()); ++i)
        out.xHist[i] = prefix.xHist[i];
    for (int i = 0; i < n1 && i < static_cast<int>(extra.xHist.size()); ++i)
        out.xHist[n0 + i] = extra.xHist[i];

    out.cfg = extra.cfg;
    out.cfg.resumeX = MatrixXcd();
    return out;
}

} // namespace dqsym_detail

void DQsym::exportInjectionCSV() const
{
    for (const auto& [name, h] : result_.injectionHist) {
        const std::string path = harmony_output::file(name + "_injection.csv");
        std::ofstream f(path);
        f << "t,v_re,v_im,i_re,i_im,P,Q\n";
        for (int k = 0; k < h.cols(); ++k) {
            const std::complex<double> V(h(0, k), h(1, k)), I(h(2, k), h(3, k));
            const std::complex<double> S = 1.5 * V * std::conj(I);
            f << result_.time[static_cast<size_t>(k)] << ',' << h(0, k) << ',' << h(1, k) << ','
              << h(2, k) << ',' << h(3, k) << ',' << S.real() << ',' << S.imag() << '\n';
        }
        std::cout << "[DQsym] Wrote " << path << "\n";
    }
}

void DQsym::exportConverterCSV() const
{
    for (const auto& [name, xh] : result_.stateHist) {
        const auto it = result_.inputHist.find(name);
        // the column layout below is the MMC's; other plants go to <id>_states.csv (exportPlantStatesCSV)
        if (it == result_.inputHist.end() || xh.rows() < 12 || !result_.mmcNames.count(name)) continue;
        const Eigen::MatrixXd& uh = it->second;
        const int n = static_cast<int>(xh.rows());
        const int cols = static_cast<int>(std::min<Eigen::Index>({ xh.cols(), uh.cols(), static_cast<Eigen::Index>(result_.time.size()) }));
        const std::string path = harmony_output::file(name + "_converter.csv");
        std::ofstream f(path);
        // vC_sum = v_CSigma,z, the mean arm capacitor-voltage sum (PSCAD Vcs over a cycle)
        f << std::setprecision(10) << "t,Vdc,vd,vq,id,iq,idc,P,Q,vC_sum\n";
        for (int k = 0; k < cols; ++k) {
            const double vd = uh(1, k), vq = uh(2, k), id = xh(n - 12, k), iq = xh(n - 11, k);
            f << result_.time[static_cast<size_t>(k)] << ',' << uh(0, k) << ',' << vd << ',' << vq << ',' << id << ',' << iq << ','
              << 3.0 * xh(n - 10, k) << ',' << 1.5 * (vd * id + vq * iq) << ',' << 1.5 * (vd * iq - vq * id) << ','
              << xh(n - 1, k) << '\n';
        }
        std::cout << "[DQsym] Wrote " << path << "\n";
    }
}

void DQsym::exportPlantStatesCSV() const
{
    for (const auto& [name, xh] : result_.stateHist) {
        if (result_.mmcNames.count(name)) continue;
        const auto it = result_.inputHist.find(name);
        const Eigen::MatrixXd* uh = it != result_.inputHist.end() ? &it->second : nullptr;
        const Eigen::Index cols = std::min<Eigen::Index>(xh.cols(), static_cast<Eigen::Index>(result_.time.size()));
        const std::string path = harmony_output::file(name + "_states.csv");
        std::ofstream f(path);
        f << std::setprecision(12) << "t";
        for (Eigen::Index r = 0; r < xh.rows(); ++r) f << ",x" << r;
        if (uh) for (Eigen::Index r = 0; r < uh->rows(); ++r) f << ",u" << r;
        f << "\n";
        for (Eigen::Index k = 0; k < cols; ++k) {
            f << result_.time[static_cast<size_t>(k)];
            for (Eigen::Index r = 0; r < xh.rows(); ++r) f << ',' << xh(r, k);
            if (uh) for (Eigen::Index r = 0; r < uh->rows(); ++r) f << ',' << (k < uh->cols() ? (*uh)(r, k) : 0.0);
            f << '\n';
        }
        std::cout << "[DQsym] Wrote " << path << "\n";
    }
}

void DQsym::exportCSV(const std::string& filename) const
{
    if (!hasRun_)
        throw std::runtime_error("exportCSV() before run().");

    if (!result_.cfg.storeHistory)
        throw std::runtime_error("exportCSV(): the run kept no network history (\"store_history\": false); use \"signals_file\" for named signals.");
    std::vector<Eigen::MatrixXd> values = {};
    for (const auto& m : result_.DSSabcHist)
        values.push_back(m);

    std::vector<std::string> headers;
    for (int g = 0; g < static_cast<int>(result_.DSSabcHist.size()); ++g)
        headers.push_back("state_abc" + std::to_string(g + 1));

    // A bare file name goes to the output folder (files/), like every other Harmony result.
    const std::string path = std::filesystem::path(filename).has_parent_path()
        ? filename : harmony_output::file(filename);
    write_file(result_.time, values, headers, path);
    cout << "CSV file saved: " << path << "\n";
}

void DQsym::plot() const
{
    if (!hasRun_)
        throw std::runtime_error("plot() before run().");

    auto result = std::make_shared<DQsymResult>(result_);
    Network* net = net_;
    auto live = (net && net->liveFlag()) ? net->liveFlag()
        : std::make_shared<std::atomic<bool>>(false);
    const std::string abcTitle = "State-space outputs (abc)";

    auto analyze = [result, net, live](double t_sel)
    {
        if (!live || !*live || !net)
            throw std::runtime_error("network is no longer live; re-run the study to analyze a snapshot.");
        if (!result || result->time.empty())
            return;
        analyzeSnapshot(net, *result, t_sel, true);
    };

    auto cont = std::make_shared<std::function<void(double, double)>>();
    *cont = [result, net, live, abcTitle, analyze, cont](double t_sel, double extra_t)
    {
        if (!live || !*live || !net)
            throw std::runtime_error("network is no longer live; re-run the study to continue.");
        if (!result || result->time.empty() || extra_t <= 0.0)
            return;
        if (static_cast<int>(result->xHist.size()) != static_cast<int>(result->time.size()))
            throw std::runtime_error("no stored phasor history to resume from (re-run DQsym).");

        const int k = nearestTimeIndex(result->time, t_sel);
        if (k >= static_cast<int>(result->xHist.size()) || result->xHist[k].size() == 0)
            throw std::runtime_error("snapshot at t* has no phasor state.");

        Config cfg = result->cfg;
        cfg.dt = (cfg.dt > 0.0) ? cfg.dt : 2e-5;
        cfg.t_start = result->time[k] + cfg.dt;
        cfg.t_end = result->time[k] + extra_t;
        if (cfg.t_end <= cfg.t_start)
            cfg.t_end = cfg.t_start + cfg.dt;
        cfg.resumeX = result->xHist[k];

        restoreMmcControllers(net, *result, k);

        DQsym dq;
        dq.initialize(net);
        DQsymResult more = dq.run(cfg);
        *result = mergeDQsymResults(*result, k, more);

        plot_abc_groups_implot(result->time, result->DSSabcHist, abcTitle, analyze, *cont);
        std::cout << "[DQsym] Continued from t = " << result->time[k]
            << " s; now ends at t = " << result->time.back() << " s\n";
    };

    plot_abc_groups_implot(result_.time, result_.DSSabcHist, abcTitle, analyze, *cont);
}

void DQsym::analyzeAtTime(double t, bool plotResults, double fStart, double fEnd, int fPoints) const
{
    if (!hasRun_)
        throw std::runtime_error("analyzeAtTime() before run().");
    if (!net_)
        throw std::runtime_error("analyzeAtTime: network not initialized.");
    analyzeSnapshot(net_, result_, t, plotResults, fStart, fEnd, fPoints);
}

void DQsym::setResult(DQsymResult result)
{
    result_ = std::move(result);
    hasRun_ = true;
}

const DQsymResult& DQsym::getResult() const
{
    if (!hasRun_)
        throw std::runtime_error("getResult() before run().");
    return result_;
}
