#ifndef DQSYM_DETAIL_H
#define DQSYM_DETAIL_H

/**
 * @file DQsym_detail.h
 * @brief Internal types and helpers of the DQsym solver, shared by its source files (not part of the API).
 */

#include "DQsym.h"
#include "Elements/Element.h"
#include "Elements/Converter/MMC.h"
#include "Solver/State_Space_Model/State_Space_Model.h"
#include "network/network.h"
#include "Solver/State_Space_Model/State_Space_Model.h"

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace dqsym_detail {

struct MmcStepInfo {
    std::string name;
    MMC* mmc = nullptr;
    int vgCol = -1;
    Eigen::MatrixXcd Cs, Ds;   ///< AC terminal voltage probe (used when no source sits at the MMC bus)
    bool dcSourceAtBus = false;
    int emfCol = -1;      ///< input row of the internal AC voltage v_M,Delta (positive sequence)
    std::string dcGrid;   ///< location of the DC bus (groups the converters of one DC grid)
    Eigen::MatrixXcd CsDc, DsDc; ///< DC terminal voltage probe (pole to pole, zero sequence, harmonic 0)
    int stateStartRow = -1;
    int nPlantStates = 0;
    int nStateGroups = 0;
    Bus* acBus = nullptr;   ///< buses of the probes (rebuilt after a timed breaker)
    Bus* dcBus = nullptr;
};

struct PlantExtract {
    std::string name;
    Element* elem = nullptr;
    int startRow = -1;
    int nStateGroups = 0;
};

struct Injector {
    std::string name;
    Element* elem = nullptr;
    Eigen::MatrixXcd Cs, Ds;   ///< terminal voltage probe (sequence domain): v = Cs y + Ds u
    Eigen::MatrixXcd CsDc, DsDc;   ///< DC terminal voltage probe of a DC-coupled injector (2LC), zero sequence
    std::string dcGrid;     ///< location of its DC bus (DC balance of the start power flow)
    Bus* bus = nullptr;     ///< buses of the probes (rebuilt after a timed breaker)
    Bus* dcBus = nullptr;
};

/// Index of the stored time point nearest to t_sel.
int nearestTimeIndex(const std::vector<double>& time, double t_sel);
/// Sparse copy of a dense matrix when it is sparse enough to be worth it. An entry of row i is left out when its
/// size times rowWeight(i) (1 without weights) is at most 1e-13; exact zeros always.
bool fillSparseIfWorthwhile(const Eigen::MatrixXcd& dense, Eigen::SparseMatrix<std::complex<double>>& sparse,
    const Eigen::VectorXd* rowWeight = nullptr);
/// Rebuild the sparse copies of the discrete matrices of a DSSS state.
void refreshSparse(DSSState& st);
/// Output of the network state with the input u, before the advance: y = Cd w + Dd u.
void dsssOutputAt(const DSSState& st, const Eigen::MatrixXcd& u, Eigen::MatrixXcd& y);
/// Terminal-2 (DC) bus of an element, or nullptr.
Bus* dcTerminalBus(const Element* e);
/// DC power into an MMC from its DC grid at its operating point (AC power and converter losses).
double mmcDcPowerIn(const MMC* m, double omega, double vterm);
/// Power flow on the DQsym network: operating points of the plants, 2LCs and MMCs (start of a run).
void resPowerFlow(const StateSpaceModel& ssm, std::vector<Injector>& inj,
    const std::map<std::string, std::vector<Eigen::MatrixXcd>>& elementStates, const Config& cfg,
    const std::vector<MmcStepInfo*>& mmcs = {});
/// The abc state groups of the output buses.
std::vector<int> abcGroupsForOutputs(const StateSpaceModel& ssm, Network* net, const std::vector<Bus*>& outputBuses,
    int ny, int nGroups);
/// MMC controller states of stored step k (continuing a run).
void restoreMmcControllers(Network* net, const DQsymResult& result, int k);
/// Linearisation of the converters and plants at the stored time t (eigenvalues, transfer functions).
void analyzeSnapshot(Network* net, const DQsymResult& result, double t, bool plotResults,
    double fStart = 0.1, double fEnd = 10000.0, int fPoints = 500);
/// The first kKeep steps of prefix followed by extra.
DQsymResult mergeDQsymResults(const DQsymResult& prefix, int kKeep, const DQsymResult& extra);
/// AC areas with grid-following devices but no voltage-forming element (empty: none).
std::string missingVoltageFormingAreas(Network* net, const std::unordered_map<std::string, Element*>& converters);

} // namespace dqsym_detail

#endif // DQSYM_DETAIL_H
