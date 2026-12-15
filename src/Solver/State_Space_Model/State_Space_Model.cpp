/**
 * @file State_Space_Model.cpp
 * @brief Implementation of State-space model assembly from network MNA formulation.
 */
#include "State_Space_Model.h"
#include "network/network.h"      
#include "Elements/Element.h"
#include "Elements/Impedance/Capacitor.h"
#include "Elements/Impedance/Inductor.h"
#include "Elements/Load/Load_PQ.h"
#include "Elements/Source/Source_base.h"
#include "Elements/Switch/Switch.h"
#include "Elements/Converter/Converter.h"
#include "Elements/RES/RES_base.h"
#include "Elements/Transmission_Line/Pi_line.h"
#include <functional>
#include <set>
#include <sstream>
#include <fstream>
#include "core/Output_paths.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

static int getStateCount(Element* e) {
    int n = e->getNumberOfPlantStates();
    return (n > 0) ? n : e->getInputPins();
}

// One capacitor state per node. Plant terminal capacitors (PV, WT), the end capacitors of pi lines and a
// capacitor element to ground at one bus are stamped as one capacitor carrying the sum: the capacitor element
// if there is one, else the first pi line end (by name), else the first plant; each alone at its bus keeps its
// own. Two capacitor states for one node voltage would make the state-space model singular (NaN in the run).
static void mergeBusCapacitors(Network* net) {
    std::map<Bus*, std::vector<RES_base*>> plants;
    std::map<Bus*, std::vector<std::pair<PiLine*, int>>> piEnds;
    std::map<Bus*, Capacitor*> caps;
    std::map<std::string, Element*> ordered(net->getElements().begin(), net->getElements().end());
    for (const auto& [name, e] : ordered) {
        if (!e) continue;
        if (auto* r = dynamic_cast<RES_base*>(e)) {
            r->setStampCapacitance(-1.0);
            if (r->ownBusCapacitance() <= 0.0) continue;
            for (const auto& [b, t] : static_cast<const Element*>(e)->getConnections()) if (t == 1 && b && !b->isGround()) plants[b].push_back(r);
        }
        else if (auto* pl = dynamic_cast<PiLine*>(e)) {
            pl->setEndStampCapacitance(1, -1.0);
            pl->setEndStampCapacitance(2, -1.0);
            if (!(pl->endCapacitance() > 0.0)) continue;
            for (const auto& [b, t] : static_cast<const Element*>(e)->getConnections())
                if ((t == 1 || t == 2) && b && !b->isGround()) piEnds[b].push_back({ pl, t });
        }
        else if (auto* c = dynamic_cast<Capacitor*>(e)) {
            c->setParallelCapacitance(0.0);
            c->setLineEndCapacitance(0.0);
            if (e->getInputPins() != 3) continue;
            Bus* a = nullptr; Bus* g = nullptr;
            for (const auto& [b, t] : static_cast<const Element*>(e)->getConnections()) { if (t == 1) a = b; else if (t == 2) g = b; }
            if (a && g && a->isGround()) std::swap(a, g);
            if (a && !a->isGround() && (!g || g->isGround()) && !caps.count(a)) caps[a] = c;
        }
    }
    std::set<Bus*> buses;
    for (const auto& [b, l] : plants) buses.insert(b);
    for (const auto& [b, l] : piEnds) buses.insert(b);
    for (Bus* bus : buses) {
        const auto& list = plants[bus];
        const auto& ends = piEnds[bus];
        double resTotal = 0.0, lineTotal = 0.0;
        for (RES_base* r : list) resTotal += r->ownBusCapacitance();
        for (const auto& [pl, t] : ends) lineTotal += pl->endCapacitance();
        const auto it = caps.find(bus);
        const bool capOwns = it != caps.end() && (ends.empty() || ends.front().first->getInputPins() == 3);
        if (capOwns) {
            it->second->setParallelCapacitance(resTotal);
            it->second->setLineEndCapacitance(lineTotal);
            for (RES_base* r : list) r->setStampCapacitance(0.0);
            for (const auto& [pl, t] : ends) pl->setEndStampCapacitance(t, 0.0);
        }
        else if (!ends.empty()) {
            if (ends.size() == 1 && list.empty()) continue;   // alone at its bus: its own end capacitance
            for (const auto& [pl, t] : ends) pl->setEndStampCapacitance(t, 0.0);
            ends.front().first->setEndStampCapacitance(ends.front().second, resTotal + lineTotal);
            for (RES_base* r : list) r->setStampCapacitance(0.0);
        }
        else if (list.size() > 1) {
            list.front()->setStampCapacitance(resTotal);
            for (size_t i = 1; i < list.size(); ++i) list[i]->setStampCapacitance(0.0);
        }
    }
}

void StateSpaceModel::finalizeCounts(Network* net) {
    mergeBusCapacitors(net);
    std::unordered_map<std::string, Element*> elements = net->getElements();
    std::unordered_map<std::string, Bus*> buses = net->getBuses();

    bus_indices.clear(); element_indices.clear();
    list_independent_sources.clear(); list_state_variables.clear();
    list_switches.clear(); list_virtual_input_providers.clear();
    virtual_input_bank.clear(); input_groups.clear();
    number_switches = 0; number_independent_sources = 0;
    number_state_variables = 0; number_virtual_inputs = 0; number_nodes = 0;

    for (const auto& [name, element] : elements) {
        if (dynamic_cast<Inductor*>(element) || dynamic_cast<Capacitor*>(element)) {
            number_state_variables += element->getInputPins();
            list_state_variables.push_back(element);
        }
        else if (dynamic_cast<Converter*>(element) && !element->hasDqInjection()) {   // MMC (a 2LC injects like a RES plant)
            number_state_variables += element->getNumberOfPlantStates();
            list_state_variables.push_back(element);
            auto vi = element->getVirtualInputSymbols();
            if (!vi.empty()) {
                number_virtual_inputs += static_cast<int>(vi.size());
                list_virtual_input_providers.push_back(element);
                virtual_input_bank[element] = vi;
            }
        }
        else if (element->hasDqInjection()) {
            // Nonlinear dq plants (RES): current injection through virtual inputs, plus
            // optional network-side states (terminal capacitor).
            const int n = element->getNumberOfPlantStates();
            if (n > 0) {
                number_state_variables += n;
                list_state_variables.push_back(element);
            }
            auto vi = element->getVirtualInputSymbols();
            if (!vi.empty()) {
                number_virtual_inputs += static_cast<int>(vi.size());
                list_virtual_input_providers.push_back(element);
                virtual_input_bank[element] = vi;
            }
        }
        else if (auto* cpl = dynamic_cast<LoadPQ*>(element); cpl && cpl->dcNortonCurrent() != 0.0) {
            // DC constant-power load: conductance stamp and its Norton current as a constant virtual input.
            auto vi = element->getVirtualInputSymbols();
            number_virtual_inputs += static_cast<int>(vi.size());
            list_virtual_input_providers.push_back(element);
            virtual_input_bank[element] = vi;
        }
        else if (element->usesPortStateSpace()) {
            // Linear port models (loads, transformers, ...): states only when the model has any;
            // a purely algebraic model (e.g. resistive load) is stamped as conductances only.
            const int n = element->getNumberOfPlantStates();
            if (n > 0) {
                number_state_variables += n;
                list_state_variables.push_back(element);
            }
        }
        else if (dynamic_cast<Switch*>(element)) {
            number_switches += element->getInputPins();
            list_switches.push_back(element);
        }
        else if (dynamic_cast<Source_base*>(element)) {
            number_independent_sources += element->getInputPins();
            list_independent_sources.push_back(element);
        }
    }

    // Deterministic ordering
    auto byName = [](Element* a, Element* b) {
        return a->getElementSymbol() < b->getElementSymbol();
        };
    std::sort(list_switches.begin(), list_switches.end(), byName);
    std::sort(list_state_variables.begin(), list_state_variables.end(), byName);
    std::sort(list_virtual_input_providers.begin(), list_virtual_input_providers.end(), byName);

    std::sort(list_independent_sources.begin(), list_independent_sources.end(),
        [](Element* a, Element* b) {
            // 2-pin → DC, 3-pin → AC; ties broken by name for determinism
            if (a->getInputPins() != b->getInputPins())
                return a->getInputPins() < b->getInputPins();
            return a->getElementSymbol() < b->getElementSymbol();
        });

    for (const auto& [name, busPtr] : buses) {
        if (busPtr->isGround()) continue;
        bus_indices[busPtr] = number_nodes;
        number_nodes += busPtr->getPinNumber();
    }

    number_outputs = 0;
    for (const auto& bus : output) {
        if (bus->isGround()) continue;
        number_outputs += bus->getPinNumber();
    }

    int location = number_nodes;
    for (const auto& element : list_independent_sources) {
        element_indices[element] = location;
        location += element->getInputPins();
    }
    for (const auto& element : list_switches) {
        element_indices[element] = location;
        location += element->getInputPins();
    }
    for (const auto& element : list_state_variables) {
        element_indices[element] = location;
        int n = element->getNumberOfPlantStates();
        location += (n > 0) ? n : element->getInputPins();
    }

    total_number_equations = number_nodes + number_independent_sources
        + number_switches + number_state_variables;

    std::cout << "[SSM] Nodes:" << number_nodes
        << " Sources:" << number_independent_sources
        << " VirtInputs:" << number_virtual_inputs
        << " States:" << number_state_variables
        << " Total:" << total_number_equations << std::endl;
}

void StateSpaceModel::substituteParameters(SymEngine::DenseMatrix& matrix) {
    using namespace SymEngine;
    for (const auto& element : list_state_variables) {
        map_basic_basic subs_map = element->getParameterSubstitutions();
        if (subs_map.empty()) continue;
        for (int i = 0; i < total_number_equations; ++i) {
            RCP<const Basic> val = matrix.get(i, total_number_equations);
            val = subs(val, subs_map);
            matrix.set(i, total_number_equations, val);
        }
    }
}

// ===================================================================
//  Optimized extraction helper — batch substitution
// ===================================================================
//
//  Instead of substituting symbols one-at-a-time (N_syms calls per entry),
//  build a full substitution map and do ONE subs() call per (i,j).
//
// ===================================================================
//  extractCoefficient — handles both symbol banks
// ===================================================================




void StateSpaceModel::formState(Network* net, const vector<Bus*>& out, SSMMode mode) {
    output = out;
    finalizeCounts(net);
    std::unordered_map<std::string, Element*> elements = net->getElements();

    SymEngine::DenseMatrix matrix = createZeroMatrix(
        total_number_equations, total_number_equations + 1);

    for (const auto& [name, element] : elements) {
        int location = (element_indices.count(element) != 0)
            ? element_indices[element] : 0;
        element->writeMNAmatrix(matrix, bus_indices, location, symbols_bank);
    }

    // ---- Numeric solve of the MNA system ----
    // Unknowns z (node voltages, source/switch currents, state derivatives) satisfy
    //   M z = Rx x + Ru u,
    // where M is numeric and the right-hand side is linear in the states x and inputs u.
    // Solving with one LU replaces the former symbolic RREF, which could pick spurious
    // pivots when floating-point expressions did not cancel exactly (larger networks).
    const int N = total_number_equations;
    if (N == 0)
        throw std::runtime_error("[StateSpaceModel] the network has no equations (no bus other than ground).");
    map_basic_basic params;
    for (const auto& element : list_state_variables)
        for (const auto& [k, v] : element->getParameterSubstitutions()) params[k] = v;

    std::unordered_map<std::string, int> stateCol, inputCol;
    int nxs = 0;
    for (Element* e : list_state_variables) {
        const int n = getStateCount(e);
        const auto it = symbols_bank.find(e);
        for (int k = 0; k < n; ++k) {
            if (it != symbols_bank.end() && k < static_cast<int>(it->second.size()))
                stateCol[SymEngine::rcp_static_cast<const SymEngine::Symbol>(it->second[k])->get_name()] = nxs + k;
        }
        nxs += n;
    }
    int nus = 0;
    for (Element* e : list_independent_sources) {
        const int n = e->getInputPins();
        const auto it = symbols_bank.find(e);
        for (int k = 0; k < n; ++k)
            if (it != symbols_bank.end() && k < static_cast<int>(it->second.size()))
                inputCol[SymEngine::rcp_static_cast<const SymEngine::Symbol>(it->second[k])->get_name()] = nus + k;
        nus += n;
    }
    for (Element* e : list_virtual_input_providers) {
        const auto& syms = virtual_input_bank[e];
        for (size_t k = 0; k < syms.size(); ++k)
            inputCol[SymEngine::rcp_static_cast<const SymEngine::Symbol>(syms[k])->get_name()] = nus + static_cast<int>(k);
        nus += static_cast<int>(syms.size());
    }

    auto numeric = [&](RCP<const Basic> v, int r, int c) -> double {
        if (!params.empty()) v = SymEngine::subs(v, params);
        try { return SymEngine::eval_double(*v); }
        catch (const std::exception&) {
            throw std::runtime_error("[StateSpaceModel] non-numeric MNA entry at (" + std::to_string(r) + "," +
                std::to_string(c) + "): " + v->__str__());
        }
    };

    Eigen::MatrixXd M = Eigen::MatrixXd::Zero(N, N);
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j) {
            const RCP<const Basic> v = matrix.get(i, j);
            if (!SymEngine::eq(*v, *SymEngine::zero)) M(i, j) = numeric(v, i, j);
        }

    Eigen::MatrixXd Rx = Eigen::MatrixXd::Zero(N, nxs);
    Eigen::MatrixXd Ru = Eigen::MatrixXd::Zero(N, nus);
    for (int i = 0; i < N; ++i) {
        RCP<const Basic> e = matrix.get(i, N);
        if (SymEngine::eq(*e, *SymEngine::zero)) continue;
        if (!params.empty()) e = SymEngine::subs(e, params);
        e = SymEngine::expand(e);
        std::vector<RCP<const Basic>> terms;
        if (SymEngine::is_a<SymEngine::Add>(*e)) terms = e->get_args();
        else terms.push_back(e);
        for (const auto& t : terms) {
            double coeff = 1.0;
            RCP<const Basic> sym;
            if (SymEngine::is_a<SymEngine::Symbol>(*t)) {
                sym = t;
            }
            else if (SymEngine::is_a<SymEngine::Mul>(*t)) {
                const auto& m = SymEngine::down_cast<const SymEngine::Mul&>(*t);
                coeff = SymEngine::eval_double(*m.get_coef());
                const auto& dict = m.get_dict();
                if (dict.size() != 1 || !SymEngine::eq(*dict.begin()->second, *SymEngine::one))
                    throw std::runtime_error("[StateSpaceModel] non-linear right-hand side: " + t->__str__());
                sym = dict.begin()->first;
            }
            else if (SymEngine::is_a_Number(*t)) {
                if (std::abs(SymEngine::eval_double(*t)) > 0.0)
                    throw std::runtime_error("[StateSpaceModel] constant term in MNA right-hand side: " + t->__str__());
                continue;
            }
            else
                throw std::runtime_error("[StateSpaceModel] unsupported right-hand side term: " + t->__str__());
            if (!SymEngine::is_a<SymEngine::Symbol>(*sym))
                throw std::runtime_error("[StateSpaceModel] unsupported right-hand side term: " + t->__str__());
            const std::string& name = SymEngine::down_cast<const SymEngine::Symbol&>(*sym).get_name();
            if (auto it = stateCol.find(name); it != stateCol.end()) Rx(i, it->second) += coeff;
            else if (auto iu = inputCol.find(name); iu != inputCol.end()) Ru(i, iu->second) += coeff;
            else throw std::runtime_error("[StateSpaceModel] unknown symbol in MNA right-hand side: " + name);
        }
    }
    // Sub-networks that reach ground (or a source) only through inductive branches have a
    // singular algebraic part (e.g. line -> transformer -> R-L load, a cable end at the arm inductors of an
    // MMC): a combination w of their KCL rows has w M = 0, and the common voltage of the group is not in the
    // equations. No element is added to the network for this. Per group, with W the left null space of its rows:
    //  - W^T Rx x = 0 is a constraint on the inductor currents. It is imposed on the state derivatives in place
    //    of one KCL row, W^T Rx xdot = -alpha W^T Rx x: the node voltages then follow exactly from the inductor
    //    equations. W^T Rx x is zero for a consistent start and decoupled from every other state and output;
    //    alpha only makes it decay instead of drift (1 ms, resolved by any practical step).
    //  - W^T Rx = 0: the KCL rows are dependent (0 = 0), the group floats and its common voltage is free. One row
    //    is replaced by the reference W^T v = 0 (the mean voltage of the group). No current flows through a
    //    reference: the KCL of the group holds without it.
    //  - an input in the combination (a current injected into nodes that have only inductors): the node voltage
    //    would need the derivative of the input. There is no model for it: error.
    // Each group is first a set of nodes connected through the unknowns of M. If the equations stay singular with
    // that (nodes joined only by an inductor between them: the same constraint twice, e.g. a network that floats as
    // a whole), the groups are joined through shared inductor currents and the treatment is repeated.
    const Eigen::MatrixXd M0 = M, Rx0 = Rx, Ru0 = Ru;
    Eigen::PartialPivLU<Eigen::MatrixXd> lu;
    for (int attempt = 0;; ++attempt) {
    if (attempt > 0) { M = M0; Rx = Rx0; Ru = Ru0; }
    {
        const double kConstraintDecay = constraint_decay_;   // 1/s
        // column of the derivative of raw state j in the unknowns z
        std::vector<int> derivCol;
        for (Element* e : list_state_variables) {
            const int loc = element_indices[e];
            for (int k = 0; k < getStateCount(e); ++k) derivCol.push_back(loc + k);
        }
        const int nn = number_nodes;
        std::vector<int> parent(static_cast<size_t>(N));
        for (int i = 0; i < N; ++i) parent[static_cast<size_t>(i)] = i;
        std::function<int(int)> find = [&](int x) {
            while (parent[static_cast<size_t>(x)] != x) x = parent[static_cast<size_t>(x)] = parent[static_cast<size_t>(parent[static_cast<size_t>(x)])];
            return x;
        };
        std::vector<int> refs(static_cast<size_t>(N), 0);
        std::vector<char> toGround(static_cast<size_t>(N), 0);
        for (int r = 0; r < nn; ++r) {
            double rowSum = 0.0;
            for (int c = 0; c < N; ++c) {
                if (c == r || M(r, c) == 0.0) continue;
                parent[static_cast<size_t>(find(r))] = find(c);
                if (c >= nn) ++refs[static_cast<size_t>(c)];
            }
            for (int c = 0; c < nn; ++c) rowSum += M(r, c);
            if (std::abs(rowSum) > 1e-12 * std::max(1.0, M.row(r).head(nn).cwiseAbs().maxCoeff()))
                toGround[static_cast<size_t>(r)] = 1;
        }
        for (int c = nn; c < N; ++c)
            if (refs[static_cast<size_t>(c)] == 1) toGround[static_cast<size_t>(c)] = 1;   // branch to ground
        std::vector<char> grounded(static_cast<size_t>(N), 0);
        for (int i = 0; i < N; ++i)
            if (toGround[static_cast<size_t>(i)]) grounded[static_cast<size_t>(find(i))] = 1;
        // Second attempt: ungrounded node rows that share a state belong together (the current of an inductor between
        // two such nodes is in the KCL of both, while their voltages are in neither).
        std::vector<char> floating(static_cast<size_t>(nn), 0);
        for (int r = 0; r < nn; ++r) floating[static_cast<size_t>(r)] = !grounded[static_cast<size_t>(find(r))];
        if (attempt > 0) for (const Eigen::MatrixXd* R : { &Rx })
            for (int j = 0; j < R->cols(); ++j) {
                int first = -1;
                for (int r = 0; r < nn; ++r) {
                    if (!floating[static_cast<size_t>(r)] || (*R)(r, j) == 0.0) continue;
                    if (first < 0) first = r;
                    else parent[static_cast<size_t>(find(r))] = find(first);
                }
            }
        // node rows of every group without a path to ground, in row order (deterministic)
        std::map<int, std::vector<int>> groups;
        for (int r = 0; r < nn; ++r)
            if (floating[static_cast<size_t>(r)]) groups[find(r)].push_back(r);
        std::vector<std::string> rowName(static_cast<size_t>(nn));
        for (const auto& [busPtr, base] : bus_indices)
            for (int p = 0; p < busPtr->getPinNumber(); ++p)
                if (base + p >= 0 && base + p < nn)
                    rowName[static_cast<size_t>(base + p)] = busPtr->getBusName() + "[" + std::to_string(p) + "]";
        const bool haveDeriv = static_cast<int>(derivCol.size()) == Rx.cols() && Rx.cols() > 0;
        std::vector<std::string> constrained, referenced, unresolved;
        for (const auto& [root, rows] : groups) {
            (void)root;
            const int nr = static_cast<int>(rows.size());
            Eigen::MatrixXd Mg(nr, N), Rxg(nr, Rx.cols()), Rug(nr, Ru.cols());
            for (int i = 0; i < nr; ++i) {
                Mg.row(i) = M.row(rows[static_cast<size_t>(i)]);
                Rxg.row(i) = Rx.row(rows[static_cast<size_t>(i)]);
                Rug.row(i) = Ru.row(rows[static_cast<size_t>(i)]);
            }
            const double scale = Mg.cwiseAbs().maxCoeff();            const Eigen::JacobiSVD<Eigen::MatrixXd> svd(Mg.transpose(), Eigen::ComputeFullV);
            const Eigen::VectorXd sv = svd.singularValues();
            std::vector<int> nullIdx;
            for (int i = 0; i < nr; ++i)
                if (i >= sv.size() || sv(i) <= 1e-9 * std::max(scale, 1e-300)) nullIdx.push_back(i);
            if (nullIdx.empty()) continue;   // the rows are independent: nothing is missing
            const int k = static_cast<int>(nullIdx.size());
            Eigen::MatrixXd W(nr, k);
            for (int c = 0; c < k; ++c) W.col(c) = svd.matrixV().col(nullIdx[static_cast<size_t>(c)]);
            Eigen::MatrixXd X = W.transpose() * Rxg;
            const Eigen::MatrixXd U = W.transpose() * Rug;
            const double xScale = Rxg.size() > 0 ? Rxg.cwiseAbs().maxCoeff() : 0.0;
            const double xMax = X.size() > 0 ? X.cwiseAbs().maxCoeff() : 0.0;
            const double uMax = U.size() > 0 ? U.cwiseAbs().maxCoeff() : 0.0;
            if (uMax > 1e-12 * std::max(1.0, xMax)) {
                for (int r : rows) unresolved.push_back(rowName[static_cast<size_t>(r)]);
                continue;
            }
            // current constraints first (rank of W^T Rx), references for the rest
            int rank = 0;
           if (xMax > 1e-12 * std::max(xScale, 1e-300)) {
                const Eigen::JacobiSVD<Eigen::MatrixXd, Eigen::FullPivHouseholderQRPreconditioner> sx(X, Eigen::ComputeFullU);
                for (int i = 0; i < sx.singularValues().size(); ++i)
                    if (sx.singularValues()(i) > 1e-9 * std::max(xScale, 1e-300)) ++rank;
                W = W * sx.matrixU();
                X = sx.matrixU().transpose() * X;
            }
            if (rank > 0 && !haveDeriv) {
                for (int r : rows) unresolved.push_back(rowName[static_cast<size_t>(r)]);
                continue;
            }
            std::vector<char> used(static_cast<size_t>(nr), 0);
            for (int c = 0; c < k; ++c) {
                int best = -1;
                for (int i = 0; i < nr; ++i)
                    if (!used[static_cast<size_t>(i)] && (best < 0 || std::abs(W(i, c)) > std::abs(W(best, c)))) best = i;
                used[static_cast<size_t>(best)] = 1;
                const int r0 = rows[static_cast<size_t>(best)];
                M.row(r0).setZero();
                Rx.row(r0).setZero();
                Ru.row(r0).setZero();
                if (c < rank) {
                    for (int j = 0; j < X.cols(); ++j)
                        if (X(c, j) != 0.0) M(r0, derivCol[static_cast<size_t>(j)]) = X(c, j);
                    Rx.row(r0) = -kConstraintDecay * X.row(c);
                }
                else {
                    for (int i = 0; i < nr; ++i) M(r0, rows[static_cast<size_t>(i)]) = W(i, c);
                }
            }
            for (int r : rows) (rank > 0 ? constrained : referenced).push_back(rowName[static_cast<size_t>(r)]);
        }
        auto list = [](std::vector<std::string>& v) { std::sort(v.begin(), v.end()); std::string s; for (const auto& x : v) s += " " + x; return s; };
        if (!unresolved.empty())
            throw std::runtime_error("[StateSpaceModel] node pin(s)" + list(unresolved) + " reach ground only through inductive "
                "branches and a current is injected there: the node voltage is not defined by the network (it would need the "
                "derivative of the injected current). Give the node a capacitance or a resistive path.");
        if (!constrained.empty())
            std::cout << "[SSM] " << constrained.size() << " node pin(s) reach ground only through inductive branches; "
                << "their inductor currents are constrained exactly:" << list(constrained) << std::endl;
        if (!referenced.empty())
            std::cout << "[SSM] " << referenced.size() << " node pin(s) have no path to ground and carry no current constraint; "
                << "their mean voltage is the reference (zero):" << list(referenced) << std::endl;
    }
    // Unknowns with an empty equation (e.g. an open switch branch) are set to zero.
    for (int i = 0; i < N; ++i)
        if (M.row(i).isZero(0.0) && Rx.row(i).isZero(0.0) && Ru.row(i).isZero(0.0))
            M(i, i) = 1.0;

    // Row equilibration (KCL rows in siemens, inductor rows in 1/H, ...) before the LU.
    for (int i = 0; i < N; ++i) {
        const double s = M.row(i).cwiseAbs().maxCoeff();
        if (s > 0.0 && s != 1.0) { M.row(i) /= s; Rx.row(i) /= s; Ru.row(i) /= s; }
    }
    lu.compute(M);
    const double rc = lu.rcond();
    if (rc > 1e-14) break;
    if (attempt == 0) continue;
    throw std::runtime_error("[StateSpaceModel] the network equations are singular (rcond=" + [rc] {
            std::ostringstream o; o << rc; return o.str(); }() +
        "); check for floating sub-networks, loops of voltage sources or cut-sets of current sources.");
    }
    Zx_ = lu.solve(Rx);
    Zu_ = lu.solve(Ru);
    const Eigen::MatrixXd& Zx = Zx_;
    const Eigen::MatrixXd& Zu = Zu_;

    A = Eigen::MatrixXd::Zero(number_state_variables, number_state_variables);
    int nu_raw = number_independent_sources + number_virtual_inputs;
    B = Eigen::MatrixXd::Zero(number_state_variables, nu_raw);
    C = Eigen::MatrixXd::Zero(number_outputs, number_state_variables);
    D = Eigen::MatrixXd::Zero(number_outputs, nu_raw);

    // State derivative k of element e is the unknown at column element_indices[e] + k.
    int row_off = 0;
    for (Element* e : list_state_variables) {
        const int loc = element_indices[e];
        const int n = getStateCount(e);
        for (int k = 0; k < n; ++k) {
            A.row(row_off + k) = Zx.row(loc + k);
            B.row(row_off + k) = Zu.row(loc + k);
        }
        row_off += n;
    }
    // Outputs: node voltages of the selected buses.
    int out_off = 0;
    for (Bus* bus : output) {
        if (bus->isGround()) continue;
        const int bus_idx = bus_indices[bus];
        const int n_pins = bus->getPinNumber();
        for (int k = 0; k < n_pins; ++k) {
            C.row(out_off + k) = Zx.row(bus_idx + k);
            D.row(out_off + k) = Zu.row(bus_idx + k);
        }
        out_off += n_pins;
    }

    //std::cout << "[StateSpaceModel] A(" << A.rows() << "x" << A.cols()
    //    << ") B(" << B.rows() << "x" << B.cols()
    //    << ") C(" << C.rows() << "x" << C.cols()
    //    << ") D(" << D.rows() << "x" << D.cols() << ")" << std::endl;

    mode_ = mode;
    if (mode_ == SSMMode::DQsym) expandScalarStatesForDQsym();
    buildMappings();
    if (mode_ == SSMMode::DQsym) expandBForDQsym();
}

// ===================================================================
//  expandBForDQsym — post-process B so all columns are in groups of 3
// ===================================================================
//
//  For a DC source with 2 pins:
//    Raw B has 2 columns. Each column has identical entries across
//    all 3 phase rows (iΔ_a,b,c all see the same V_dc+).
//    Expansion: replicate each column to 3 identical columns.
//    Result: 6 columns (2 groups of 3).
//    After convertToPhasor: DC value appears in zero-sequence only.
//
//  For an AC source with 3 pins: already a group of 3, no change.
//  For virtual inputs (12 = 4 groups of 3): no change.
//

void StateSpaceModel::expandBForDQsym()
{
    // Build input groups
    input_groups.clear();
    int raw_col = 0;

    for (const auto& elem : list_independent_sources) {
        int n = elem->getInputPins();
        int expanded = (n % 3 == 0) ? n : n * 3;  // ceil to multiple of 3
        input_groups.push_back({ elem, n, expanded, raw_col, 0, false, elem->getElementSymbol() });
        raw_col += n;
    }
	// Virtual input providers are skipped. They are nonlinear and contribute via simulateTimeStep, not directly through B. If needed, they can be handled with a custom approach.
    for (const auto& elem : list_virtual_input_providers) {
        int n = static_cast<int>(virtual_input_bank[elem].size());
        int expanded = (n % 3 == 0) ? n : n * 3;
        input_groups.push_back({ elem, n, expanded, raw_col, 0, true, elem->getElementSymbol() });
        raw_col += n;
    }

    // Compute DQsym column offsets
    int dqsym_col = 0;
    for (auto& g : input_groups) {
        g.dqsymStartCol = dqsym_col;
        dqsym_col += g.dqsymCols;
    }

    int nu_dqsym = dqsym_col;
    int nx = B.rows();
    B_dqsym = Eigen::MatrixXd::Zero(nx, nu_dqsym);

    // It might need to be rewritten to become only zero component.
    // B_dqsym
    for (const auto& g : input_groups) {
        if (g.rawCols == g.dqsymCols) {
            // AC or MMC virtual — already multiple of 3, copy directly
            B_dqsym.block(0, g.dqsymStartCol, nx, g.rawCols) =
                B.block(0, g.rawStartCol, nx, g.rawCols);
        }
        else if (g.rawCols % 3 != 0) {   // DC (2 pins) or single-phase/monopole (1 pin) source
            for (int p = 0; p < g.rawCols; ++p) {
                int group_base = g.dqsymStartCol + p * 3;
                Eigen::VectorXd raw_col = B.col(g.rawStartCol + p);
                Eigen::Index nx = B.rows();
                for (int ph = 0; ph < 3; ++ph) {
                    if (group_base + ph < nu_dqsym) {
                        Eigen::VectorXd diag_col = Eigen::VectorXd::Zero(nx);
                        // Fill diagonal entries across all row-groups of 3
                        for (int row_group = 0; row_group * 3 + ph < nx; ++row_group)
                            diag_col(row_group * 3 + ph) = raw_col(row_group * 3 + ph);
                        B_dqsym.col(group_base + ph) = diag_col;
                    }
                }
            }
        }
    }

    // D_dqsym: same expansion pattern applied to D
    if (D.cols() > 0) {
        Eigen::Index ny = D.rows();
        D_dqsym = Eigen::MatrixXd::Zero(ny, nu_dqsym);
        for (const auto& g : input_groups) {
            if (g.rawCols == g.dqsymCols) {
                // AC or MMC virtual — already multiple of 3, copy directly
                D_dqsym.block(0, g.dqsymStartCol, ny, g.rawCols) =
                    D.block(0, g.rawStartCol, ny, g.rawCols);
            }
            else if (g.rawCols % 3 != 0) {
                // DC source — diagonal expansion per pin, extended across all row-groups of 3
                for (int p = 0; p < g.rawCols; ++p) {
                    int group_base = g.dqsymStartCol + p * 3;
                    Eigen::VectorXd raw_col = D.col(g.rawStartCol + p);
                    for (int ph = 0; ph < 3; ++ph) {
                        if (group_base + ph < nu_dqsym) {
                            Eigen::VectorXd diag_col = Eigen::VectorXd::Zero(ny);
                            for (int row_group = 0; row_group * 3 + ph < ny; ++row_group)
                                diag_col(row_group * 3 + ph) = raw_col(row_group * 3 + ph);
                            D_dqsym.col(group_base + ph) = diag_col;
                        }
                    }
                }
            }
        }
    }

    std::cout << "[StateSpaceModel] DQsym B expanded: " << nx << "x" << nu_dqsym
        << " (raw was " << nx << "x" << B.cols() << ")\n";
}


// ===================================================================
//  expandScalarStatesForDQsym
// ===================================================================
//
//  DQsym transforms states in groups of three (abc -> +, -, 0 sequence). States of
//  elements whose terminals are not three-phase (DC lines, DC reactors and capacitors,
//  single-phase elements) are expanded: raw state s becomes three identical copies.
//  With E (copy) and P (average), A <- E A P, B <- E B, C <- C P. Equal copies stay
//  equal, so the expanded model is exact; in the sequence domain the state is in the
//  zero sequence and its DC value in harmonic 0. Converters keep their own layout.
//
void StateSpaceModel::expandScalarStatesForDQsym()
{
    state_P_.resize(0, 0);
    state_row_.clear();
    n_scalar_states_ = 0;

    auto isScalarElement = [](Element* e) {
        if (dynamic_cast<Converter*>(e)) return false;
        bool any = false;
        for (const auto& [bus, terminal] : static_cast<const Element*>(e)->getConnections()) {
            (void)terminal;
            if (!bus || bus->isGround()) continue;
            any = true;
            if (bus->getPinNumber() % 3 == 0) return false;
        }
        return any;
    };

    std::vector<char> scalar;
    for (Element* e : list_state_variables) {
        const int n = getStateCount(e);
        const bool s = isScalarElement(e);
        for (int k = 0; k < n; ++k) scalar.push_back(s ? 1 : 0);
        if (s) n_scalar_states_ += n;
    }
    if (n_scalar_states_ == 0) return;

    const int nx_raw = static_cast<int>(scalar.size());
    const int nx_new = nx_raw + 2 * n_scalar_states_;
    Eigen::MatrixXd E = Eigen::MatrixXd::Zero(nx_new, nx_raw);
    Eigen::MatrixXd P = Eigen::MatrixXd::Zero(nx_raw, nx_new);
    state_row_.resize(static_cast<size_t>(nx_raw));
    int r = 0;
    for (int k = 0; k < nx_raw; ++k) {
        state_row_[static_cast<size_t>(k)] = r;
        if (scalar[static_cast<size_t>(k)]) {
            for (int c = 0; c < 3; ++c) {
                E(r + c, k) = 1.0;
                P(k, r + c) = 1.0 / 3.0;
            }
            r += 3;
        }
        else {
            E(r, k) = 1.0;
            P(k, r) = 1.0;
            r += 1;
        }
    }
    A = E * A * P;
    B = E * B;
    C = C * P;
    state_P_ = P;
    number_state_variables = nx_new;
    std::cout << "[StateSpaceModel] DQsym: " << n_scalar_states_
        << " DC/single-phase states represented as groups of 3 (" << nx_raw << " -> " << nx_new << " states)\n";
}

// ===================================================================
//  buildMappings — accounts for DQsym expansion
// ===================================================================

void StateSpaceModel::buildMappings()
{
    input_map.clear(); state_map.clear(); output_map.clear();

    if (mode_ == SSMMode::DQsym && !input_groups.empty()) {
        // DQsym mode: use expanded column indices
        for (const auto& g : input_groups) {
            for (int p = 0; p < g.rawCols; ++p) {
                int group_base = g.dqsymStartCol + p * 3;
                for (int ph = 0; ph < 3; ++ph) {
                    input_map.push_back({
                        g.element->getElementSymbol(),
                        p * 3 + ph,          // linearized pin index in DQsym space
                        group_base + ph,     // B_dqsym column
                        g.isVirtual,
                        (group_base + ph) / 3,   // group index
                        ph                        // phase in group
                        });
                }
            }
        }
    }
    else {
        // Standard mode: raw column indices
        int col = 0;
        for (const auto& elem : list_independent_sources) {
            for (int p = 0; p < elem->getInputPins(); ++p)
                input_map.push_back({ elem->getElementSymbol(), p, col++, false, 0, 0 });
        }
        for (const auto& elem : list_virtual_input_providers) {
            int n = static_cast<int>(virtual_input_bank[elem].size());
            for (int s = 0; s < n; ++s)
                input_map.push_back({ elem->getElementSymbol(), s, col++, true, 0, 0 });
        }
    }

    // State map (same for both modes)
    int row = 0;
    int raw = 0;
    for (const auto& elem : list_state_variables) {
        int n = getStateCount(elem);
        for (int s = 0; s < n; ++s) {
            // With DQsym scalar-state expansion, a DC/single-phase state is a group of 3 copies.
            const int r = state_row_.empty() ? row++ : state_row_[static_cast<size_t>(raw)];
            state_map.push_back({ elem->getElementSymbol(), s, r });
            ++raw;
        }
    }

    // Output map
    int orow = 0;
    for (const auto& bus : output) {
        if (bus->isGround()) continue;
        for (int p = 0; p < bus->getPinNumber(); ++p)
            output_map.push_back({ bus->getBusName(), p, orow++ });
    }
}

MatrixXcd StateSpaceModel::buildInputVector(
    int nKeep,
    const std::map<std::string, std::vector<MatrixXcd>>& elementStates) const
{
    MatrixXcd u;
    buildInputVector(nKeep, elementStates, u);
    return u;
}

void StateSpaceModel::buildInputVector(
    int nKeep,
    const std::map<std::string, std::vector<MatrixXcd>>& elementStates,
    MatrixXcd& u) const
{
    int nu = (mode_ == SSMMode::DQsym) ? static_cast<int>(B_dqsym.cols()) : static_cast<int>(B.cols());
    if (u.rows() != nu || u.cols() != nKeep)
        u = MatrixXcd::Zero(nu, nKeep);
    else
        u.setZero();

    static const std::vector<MatrixXcd> kNoStates;

    for (const auto& g : input_groups) {

        if (!g.isVirtual) {
            g.element->simulateInputStep(kNoStates, nKeep, input_step_scratch_);
            if (input_step_scratch_.empty()) continue;
            const MatrixXcd& V = input_step_scratch_[0];

            if (mode_ == SSMMode::DQsym) {
                for (int p = 0; p < g.rawCols; ++p) {
                    int base = g.dqsymStartCol + p * 3;
                    for (int ph = 0; ph < 3; ++ph) {
                        int v_row = 3 * p + ph;
                        if (v_row >= V.rows()) continue;
                        if (base + ph < nu)
                            u.row(base + ph) = V.row(v_row);
                    }
                }
            }
            else {
                for (int p = 0; p < g.rawCols && p < V.rows(); ++p) {
                    int col = g.rawStartCol + p;
                    if (col < nu)
                        u.row(col) = V.row(p);
                }
            }
        }
        else {
            const std::vector<MatrixXcd>* states = &kNoStates;
            auto it = elementStates.find(g.name);
            if (it != elementStates.end())
                states = &it->second;

            g.element->simulateInputStep(*states, nKeep, input_step_scratch_);

            int col = (mode_ == SSMMode::DQsym) ? g.dqsymStartCol : g.rawStartCol;
            for (const auto& fb : input_step_scratch_) {
                for (int ph = 0; ph < fb.rows() && ph < 3; ++ph) {
                    if (col < nu)
                        u.row(col) = fb.row(ph);
                    ++col;
                }
            }
        }
    }
}

void StateSpaceModel::writeCSV(const std::string& prefix) const
{
    const Eigen::IOFormat fmt(Eigen::FullPrecision, Eigen::DontAlignCols, ",", "\n");
    const std::pair<const char*, const Eigen::MatrixXd*> mats[] = {
        { "A", &A }, { "B", &B }, { "C", &C }, { "D", &D } };
    for (const auto& [name, m] : mats) {
        const std::string path = harmony_output::file(prefix + "_" + name + ".csv");
        std::ofstream f(path);
        f << m->format(fmt) << "\n";
        std::cout << "[StateSpaceModel] Wrote " << path << " (" << m->rows() << "x" << m->cols() << ")\n";
    }
}

Eigen::MatrixXd StateSpaceModel::expandInputColumns(const Eigen::MatrixXd& raw) const
{
    if (mode_ != SSMMode::DQsym) return raw;
    const int ny = static_cast<int>(raw.rows());
    const int nu = static_cast<int>(B_dqsym.cols());
    Eigen::MatrixXd out = Eigen::MatrixXd::Zero(ny, nu);
    for (const auto& g : input_groups) {
        if (g.rawCols == g.dqsymCols) {
            out.block(0, g.dqsymStartCol, ny, g.rawCols) = raw.block(0, g.rawStartCol, ny, g.rawCols);
        }
        else if (g.rawCols % 3 != 0) {
            for (int p = 0; p < g.rawCols; ++p) {
                const int base = g.dqsymStartCol + p * 3;
                for (int ph = 0; ph < 3; ++ph) {
                    if (base + ph >= nu) continue;
                    for (int rg = 0; rg * 3 + ph < ny; ++rg)
                        out(rg * 3 + ph, base + ph) = raw(rg * 3 + ph, g.rawStartCol + p);
                }
            }
        }
    }
    return out;
}

bool StateSpaceModel::busVoltageRows(Bus* bus, Eigen::MatrixXd& Cb, Eigen::MatrixXd& Db) const
{
    if (!bus || bus->isGround()) return false;
    const auto it = bus_indices.find(bus);
    if (it == bus_indices.end() || Zx_.rows() == 0) return false;
    const int n = bus->getPinNumber();
    Cb = Zx_.block(it->second, 0, n, Zx_.cols());
    if (state_P_.size() > 0) Cb = Cb * state_P_;   // expanded DQsym states
    Db = expandInputColumns(Zu_.block(it->second, 0, n, Zu_.cols()));
    return true;
}

Eigen::VectorXd StateSpaceModel::busVoltageStateScale() const
{
    if (Zx_.rows() == 0) return Eigen::VectorXd();
    const Eigen::MatrixXd Z = state_P_.size() > 0 ? Eigen::MatrixXd(Zx_ * state_P_) : Zx_;
    return Z.cwiseAbs().colwise().maxCoeff().transpose();
}

// ===================================================================
//  printMapping
// ===================================================================

void StateSpaceModel::printMapping() const
{
    std::cout << "\n[SSM] Mode: " << (mode_ == SSMMode::DQsym ? "DQsym" : "Standard") << "\n";

    std::cout << "[SSM] Input groups:\n";
    for (const auto& g : input_groups)
        std::cout << "  " << g.element->getElementSymbol()
        << ": raw=" << g.rawCols << " cols"
        << (mode_ == SSMMode::DQsym ?
            " -> dqsym=" + std::to_string(g.dqsymCols) + " cols (start=" +
            std::to_string(g.dqsymStartCol) + ")" :
            " (start=" + std::to_string(g.rawStartCol) + ")")
        << (g.isVirtual ? " [virtual]" : " [source]") << "\n";

    std::cout << "[SSM] State mapping:\n";
    for (const auto& m : state_map)
        std::cout << "  A[" << m.aRowIndex << "] = " << m.elementName
        << " state " << m.stateIndex << "\n";

    std::cout << std::endl;
}



// LOOPS AND CUTSETS
std::vector<std::vector<Bus*>> StateSpaceModel::form_cutset_nodes(
    const std::vector<Bus*>& buses,
    const std::vector<std::pair<Bus*, Bus*>>& connections)
{
    std::vector<std::vector<Bus*>> result;

    for (size_t i = 0; i < buses.size(); ++i) {
        // Start with the current node
        std::vector<Bus*> single_node = { buses[i] };
        result.push_back(single_node);

        std::vector<std::vector<Bus*>> temp;

        // Build new combinations by adding the next node to existing ones
        for (const auto& sublist : result) {
            if (i < buses.size() - 1) {
                std::vector<Bus*> newlist = sublist;
                newlist.push_back(buses[i + 1]);

                // Sort by bus index
                std::sort(newlist.begin(), newlist.end(), [](Bus* a, Bus* b) {
                    return a->getBusName() < b->getBusName();
                    });

                temp.push_back(newlist);
            }
        }

        // Add the new combinations to the result
        for (const auto& sublist : temp) {
            result.push_back(sublist);
        }

        // Debug print 
        std::cout << "All cutset node combinations:" << std::endl;
        for (const auto& cutset : result) {
            std::cout << "[";
            for (size_t j = 0; j < cutset.size(); ++j) {
                std::cout << cutset[j]->getBusName();
                if (j != cutset.size() - 1) std::cout << ", ";
            }
            std::cout << "]" << std::endl;
        }
    }

    return result;
}

std::vector<std::vector<Element*>> StateSpaceModel::form_cutsets(
    const std::vector<std::vector<Bus*>>& cutset_nodes,
    const std::map<Bus*, std::vector<Element*>>& busToElementsMap)
{
    std::vector<std::vector<Element*>> cutset_collection;

    auto bus_in_cutset = [](Bus* bus, const std::vector<Bus*>& cutset) -> bool {
        return std::find(cutset.begin(), cutset.end(), bus) != cutset.end();
        };

    for (const auto& cutset : cutset_nodes) {
        std::set<Element*> all_elements;

        for (Bus* bus : cutset) {
            auto it = busToElementsMap.find(bus);
            if (it != busToElementsMap.end()) {
                all_elements.insert(it->second.begin(), it->second.end());
            }
        }
        std::set<Element*> unique_elements;
        // Filter elements that connect cutset to outside
        for (Element* element : all_elements) {
            std::vector<Bus*> connected_buses = element->getBuses();

            bool in = false;
            bool out = false;
            for (Bus* b : connected_buses) {
                if (bus_in_cutset(b, cutset)) in = true;
                else out = true;
            }

            if (in && out) {
                unique_elements.insert(element);
            }
        }

        cutset_collection.emplace_back(unique_elements.begin(), unique_elements.end());
    }
    return cutset_collection;
}

std::map<Bus*, std::vector<Element*>> StateSpaceModel::generateBusToElementsMap(
    const std::vector<Element*>& elements) {

    std::map<Bus*, std::vector<Element*>> map;
    for (Element* e : elements) {
        for (Bus* b : e->getBuses()) {
            map[b].push_back(e);
        }
    }
    return map;
}
// Finds all loops in the given set of buses and their connected elements
std::vector<std::vector<Element*>> StateSpaceModel::findLoops(
    const std::vector<Bus*>& nodes,
    const std::map<Bus*, std::vector<Element*>>& node_collection)
{
    std::vector<std::vector<Element*>> loop_collection;

    // Create bus index mapping
    std::map<Bus*, int> busIndices;
    for (size_t i = 0; i < nodes.size(); ++i) {
        busIndices[nodes[i]] = static_cast<int>(i);
    }

    for (Bus* node : nodes) {
        traverseForLoops(node, node, nodes, loop_collection, node_collection, nullptr, busIndices);
    }

    return loop_collection;
}

//builds the path (vector of elements) from the root to this node
std::vector<Element*> StateSpaceModel::Tree::getPath() const {
    std::vector<Element*> path;
    if (parent) path = parent->getPath();
    if (element) path.push_back(element);
    return path;
}

// Checks if the given Bus* is already in the current branch
bool StateSpaceModel::Tree::containsNode(Bus* node) const {
    if (current_node == node) return true;
    if (parent) return parent->containsNode(node);
    return false;
}

std::string StateSpaceModel::Tree::toString() const {
    std::string str = "Root: " + (root ? root->getBusName() : "null") +
        ", Current: " + (current_node ? current_node->getBusName() : "null") +
        ", Element: " + (element ? element->getElementSymbol() : "None") +
        ", Subelements: [";

    for (size_t i = 0; i < subelements.size(); ++i) {
        str += subelements[i]->getElementSymbol();
        if (i != subelements.size() - 1) str += ", ";
    }
    str += "]";
    return str;
}

//Compares two loops (vectors of Element*) for strict order-based equality
bool equalLoops(const std::vector<Element*>& a, const std::vector<Element*>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) return false;
    }
    return true;
}

void StateSpaceModel::traverseForLoops(
    Bus* current_node,
    Bus* start_node,
    const std::vector<Bus*>& nodes,
    std::vector<std::vector<Element*>>& loop_collection,
    const std::map<Bus*, std::vector<Element*>>& node_collection,
    std::shared_ptr<Tree> current_branch,
    const std::map<Bus*, int>& busIndices)
{
    auto it = node_collection.find(current_node);
    if (it == node_collection.end()) return;  // No elements connected to this bus

    const std::vector<Element*>& connected_elements = it->second;

    for (Element* element : connected_elements) {
        Bus* other_node = element->getOtherBus(current_node); // The bus on the other side of the element
        if (!other_node) continue;

        auto new_branch = std::make_shared<Tree>(element, current_node, start_node, current_branch);

        if (busIndices.at(other_node) > busIndices.at(current_node)) {
            if (current_branch) current_branch->addPathElement(element);
            traverseForLoops(other_node, start_node, nodes, loop_collection, node_collection, new_branch, busIndices);
        }
        else if (other_node == start_node) {
            if (!current_branch || !current_branch->getElement() || element != current_branch->getElement()) {

                std::shared_ptr<Tree> iter = new_branch;
                std::vector<Element*> loop;
                std::vector<Bus*> loop_nodes;
                loop_nodes.push_back(start_node);

                while (iter) {
                    Element* e = iter->getElement();
                    if (e) loop.push_back(e);
                    Bus* n = iter->getCurrentNode();
                    if (n) loop_nodes.push_back(n);
                    iter = iter->getParent();
                }

                std::reverse(loop.begin(), loop.end());
                std::reverse(loop_nodes.begin(), loop_nodes.end());

                // compare by ordered vector equality instead of set
                bool duplicate = false;
                for (const auto& existing_loop : loop_collection) {
                    if (equalLoops(existing_loop, loop)) {
                        duplicate = true;
                        break;
                    }
                }

                if (!duplicate) {
                    loop_collection.push_back(loop);
                }
                continue;
            }
        }

    }
}

void StateSpaceModel::requireTimeDomainModels(Network* net, const std::string& who)
{
    std::string names;
    for (const auto& [id, e] : net->getElements()) {
        if (!e || e->hasTimeDomainModel() || e->getConnections().empty()) continue;
        names += (names.empty() ? "" : ", ") + id;
    }
    if (!names.empty())
        throw std::runtime_error(who + ": no time-domain model for " + names + " (an admittance given as a Y-matrix, "
            "or a load_pq on an AC bus, which is OPF demand only). Use impedances / loads with R, L, C instead.");
}
