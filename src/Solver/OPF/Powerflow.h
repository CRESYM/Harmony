#ifndef HARMONY_SOLVER_OPF_POWERFLOW_H
#define HARMONY_SOLVER_OPF_POWERFLOW_H

/**
 * @file Powerflow.h
 * @brief AC/DC optimal power flow (OPF) solver and network data assembly.
 *
 * Loads MATPOWER-style case data, builds AC and DC network matrices from a
 * Harmony Network object, solves the combined OPF problem, and exposes
 * per-bus results for downstream use or visualization.
 */

#include "core/Constants.h"
#include "network/Bus.h"
#include "Solver/OPF/Opf_pair_table.h"

#include <string>
#include <unordered_map>
#include <map>
#include <vector>
#include <utility>
#include <stdexcept>
#include <cmath>
#include <algorithm>
#include <cctype>

class Element;
class Network;
class Bus;

/**
 * @brief How far the solution of the cone relaxation is from an AC power-flow solution (see solve_opf).
 *
 * The relaxation is exact on radial grids under mild conditions, not in general on meshed grids or with lossless
 * branches: then the cost is a lower bound and the reported (V, theta) does not satisfy the AC power-flow equations.
 */
struct OpfExactness {
    double angleClosureDeg = 0.0;      ///< largest loop-closure error of the recovered angles over the AC branches
    double maxPMismatchMW = 0.0;       ///< largest AC active-power mismatch at the reported (V, theta)
    double maxQMismatchMvar = 0.0;     ///< largest AC reactive-power mismatch at the reported (V, theta)
    int worstPGrid = 0, worstPBus = 0, worstQGrid = 0, worstQBus = 0;   ///< 1-based, where the mismatch is largest
    double maxConeGap = 0.0;           ///< largest (sqrt(c_ii c_jj) - |c_ij + j s_ij|) / sqrt(c_ii c_jj) over the branches
    int unreachedBuses = 0;            ///< AC buses without a recovered angle
    double maxDcLossResidualMW = 0.0;  ///< |a + b I + c I^2 - model loss| at the converter current, largest
    double relaxationCost = 0.0;       ///< $/h of the relaxation (lower bound)
    bool exact = true;                 ///< all of the above within tolerance (0.1 deg, 1e-3 pu)
    bool polishRun = false;            ///< AC power flow at the OPF dispatch was run (setAcPolish)
    bool polishConverged = false;
    bool polishApplied = false;        ///< the reported AC point is that power flow
    double polishCost = 0.0;           ///< $/h at the applied power flow
    double polishMaxDvPu = 0.0, polishMaxDthetaDeg = 0.0;   ///< change against the relaxed point
    int polishLimitViolations = 0;     ///< generators outside their P/Q limits at the applied power flow
    int polishVoltageViolations = 0;   ///< buses outside [Vmin, Vmax] at the applied power flow
    int polishQLimitBuses = 0;         ///< generator buses set to PQ at the reactive limit of their units
    bool exactRun = false;             ///< the exact AC OPF was asked for (setExactAc)
    bool exactApplied = false;         ///< it solved: the reported point is its solution (AC-feasible, a local optimum)
    double exactCost = 0.0;            ///< $/h at that point (upper bound on the optimum)
    double exactGapPercent = 0.0;      ///< 100 (exactCost - relaxationCost) / exactCost: bound on the distance to the global optimum
    double exactMaxPMismatchMW = 0.0;  ///< largest AC active-power mismatch at that point (S = V conj(Y V) against the injections)
    double exactMaxQMismatchMvar = 0.0;
    int thermalLimits = 0;             ///< AC branches with rateA > 0 (limited in the model at both ends)
    int bindingThermalLimits = 0;      ///< of these, |S| within 0.1 % of rateA at the reported point
    int violatedThermalLimits = 0;     ///< |S| above rateA by more than 0.1 % (only after the AC power flow)
    int bindingAngleLimits = 0;        ///< angle-difference bounds within 0.01 deg at the reported point
};

/**
 * @class PowerFlow
 * @brief Combined AC/DC optimal power flow solver.
 *
 * Manages case-data loading, network parameter extraction from Harmony
 * elements, OPF optimization, result storage, and optional visualization.
 */
class PowerFlow {
public:

    /** @brief Default constructor. */
    PowerFlow() {};

    /**
     * @brief Loads AC grid case data from bundled CSV files.
     * @param case_name Case identifier (e.g. "case57").
     * @return Map of matrix name to data (bus, branch, gen, gencost, res).
     */
    std::unordered_map<std::string, Eigen::MatrixXd> create_ac(const std::string& case_name);

    /**
     * @brief Loads DC grid case data from bundled CSV files.
     * @param case_name Case identifier.
     * @return Map of matrix name to data (bus, branch, conv).
     */
    std::unordered_map<std::string, Eigen::MatrixXd> create_dc(const std::string& case_name);

    /**
     * @brief Builds OPF data structures from a Harmony network and runs the solver.
     * @param net Network to optimize.
     * @param global_params Shared network parameters.
     * @param vscControl Enable VSC droop/control constraints (default true).
     * @param writeTxt Write text output files (default false).
     * @param plotResult Open OPF visualization (default false).
     * @param print_info Print diagnostic information (default false).
     * @param MISOCP Enable the strengthened MISOCP model; false keeps the original SOCP.
     */
    void make_OPF(Network* net, std::map<std::string, double>& global_params, bool vscControl = true, bool writeTxt = false,
        bool plotResult = false, bool print_info = false, bool include_dc = true, bool MISOCP = false);

    /**
     * @brief Builds AC-only OPF data from a Harmony network and runs the solver.
     *
     * Same as make_OPF with include_dc=false; DC buses, branches, and converters
     * are excluded from the optimization (hybrid elements in the network are ignored).
     */
    void make_AC_OPF(Network* net, std::map<std::string, double>& global_params, bool writeTxt = false,
        bool plotResult = false, bool print_info = false);

    /**
     * @brief Runs the combined AC/DC OPF optimization.
     * @param dc_name DC grid case name.
     * @param ac_name AC grid case name.
     * @param dataOPF Optional pointer to store/load case data; may be nullptr.
     * @param vscControl Enable VSC control constraints.
     * @param writeTxt Write text output files.
     * @param plotResult Open OPF visualization.
     * @param print_info Print diagnostic information.
     * @param MISOCP Enable piecewise current constraints and the station-loss objective (default false).
     */
    void solve_opf(const std::string& dc_name,
        const std::string& ac_name, std::unordered_map<std::string, Eigen::MatrixXd>* dataOPF,
        bool vscControl, bool writeTxt, bool plotResult, bool print_info, bool MISOCP = false);

    /**
     * @brief Returns the nested OPF result dictionary (read-only).
     * @return Map of grid → element → parameter → value.
     */
    const auto& getNetData() const { return data; }

    /** @brief True when the most recent @ref solve_opf completed with a usable solution. */
    bool opfSolved() const { return opf_solved_; }
    /// OPF solver: "gurobi", "clarabel", "scip", "ipopt", or "auto" (default). "auto" takes --opf-solver, else the
    /// environment variable HARMONY_OPF_SOLVER, else the first solver of this build that can solve the model
    /// (clarabel, ipopt, gurobi, scip; with integer variables clarabel, gurobi, scip). Throws on an unknown name.
    void setSolver(const std::string& name);
    const std::string& solver() const { return opf_solver_; }
    /// Solver of the last solve_opf().
    const std::string& solverUsed() const { return opf_solver_used_; }

    /** @brief Objective value of the most recent @ref solve_opf, in $/h. Zero if it did not solve. */
    double totalGenerationCost() const { return total_gen_cost_; }

    /** @brief Exactness measures of the most recent @ref solve_opf (also printed and written to opf_exactness.csv). */
    const OpfExactness& exactness() const { return exactness_; }

    /**
     * @brief After the solve, run an AC power flow (Newton) at the OPF dispatch and report that point instead of
     * the relaxed one when it converges: generator buses keep the OPF voltage and P, the angle reference takes the
     * balance, the other injections are those of the OPF. Off by default; the relaxation cost stays available.
     * The point is a consistent AC power flow, not an optimum: it may leave voltage, generator and branch thermal
     * limits (counted and warned), and its cost is no bound.
     */
    void setAcPolish(bool on) { ac_polish_ = on; }

    /**
     * @brief After the relaxation, solve the exact AC OPF (the same model with the AC and DC equations in place of
     * the cones) with Ipopt, started at the relaxed point, and report its solution when it solves: an AC-feasible
     * point inside all limits. Its cost is an upper bound and the relaxation cost a lower bound on the optimum, so
     * exactness().exactGapPercent bounds the distance to the global optimum. Off by default; needs Ipopt in the
     * build; not with the mixed-integer model. When it is applied, the AC power flow of setAcPolish is not run.
     */
    void setExactAc(bool on) { exact_ac_ = on; }

    /** @brief Time limit of each OPF solver in seconds (default 600; values <= 0 keep the default). */
    void setTimeLimit(double seconds) { if (seconds > 0.0) opf_time_limit_ = seconds; }

    /** @brief AC flows of the last solve summed per bus pair (from row bus to column bus), pu; grid ng (0-based). */
    const opf::PairTable<double>& acPairFlowP(int ng) const { return pij_ac_k.at(static_cast<size_t>(ng)); }
    const opf::PairTable<double>& acPairFlowQ(int ng) const { return qij_ac_k.at(static_cast<size_t>(ng)); }
    /** @brief Net AC injection of each bus at the reported point (pu) and squared voltage magnitude; grid ng. */
    const Eigen::VectorXd& acBusInjectionP(int ng) const { return pn_ac_k.at(static_cast<size_t>(ng)); }
    const Eigen::VectorXd& acBusInjectionQ(int ng) const { return qn_ac_k.at(static_cast<size_t>(ng)); }
    const Eigen::VectorXd& acBusVoltageSquared(int ng) const { return vn2_ac_k.at(static_cast<size_t>(ng)); }

private:
    std::unordered_map<std::string, Eigen::MatrixXd> network_ac;
    double baseMVA_ac;
    Eigen::MatrixXd bus_entire_ac, branch_entire_ac, gen_entire_ac, gencost_entire_ac, res_entire_ac;
    int ngrids;
    std::vector<Eigen::MatrixXd> bus_ac, branch_ac, generator_ac, gencost_ac, res_ac;
    std::vector<std::vector<int>> recRef;
    std::vector<Eigen::VectorXd> pd_ac, qd_ac, sres_ac;
    std::vector<int> nbuses_ac, nbranches_ac, ngens_ac, nress_ac;
    std::vector<Eigen::SparseMatrix<double>> GG_ac, BB_ac, GG_ft_ac, BB_ft_ac, GG_tf_ac, BB_tf_ac;
    std::vector<Eigen::VectorXi> fbus_ac, tbus_ac;
    std::vector<Eigen::MatrixXd> anglelim_rad;
    std::vector<Eigen::VectorXi> IDtoCountmap;
    std::vector<int> refbuscount_ac;

    std::unordered_map<std::string, Eigen::MatrixXd> network_dc;
    double baseMW_dc, pol_dc;
    int nbuses_dc, nbranches_dc, nconvs_dc;
    Eigen::MatrixXd bus_dc, branch_dc, conv_dc;
    Eigen::SparseMatrix<std::complex<double>> Y_dc;
    Eigen::SparseMatrix<double> y_dc;
    Eigen::VectorXcd ztfc_dc;
    Eigen::VectorXd rtf_dc, xtf_dc, bf_dc, rc_dc, xc_dc;
    Eigen::VectorXd gtfc_dc, btfc_dc, aloss_dc, bloss_dc, closs_dc;
    Eigen::VectorXd basekV_dc;
    Eigen::VectorXi convState_dc;
    Eigen::VectorXi fbus_dc, tbus_dc;

    Eigen::VectorXd pn_dc, Ic_dc, lc_dc;
    Eigen::VectorXd Ctt_dc, Ccc_dc, Ctc_dc, Stc_dc, Cct_dc, Sct_dc, convPloss_dc;

    std::vector<int> nbuses_ac_viz, ngens_ac_viz;
    int nconvs_dc_viz, nbuses_dc_viz, ngrids_viz;

    std::map<std::string, std::map<std::string, std::map<std::string, double>>> data;

    std::unordered_map<std::string, int> busName2Id_;

    /// Voltage base of every bus of a built network in kV (bus opf_info "baseKV", else the base of the case). The
    /// per-unit data of an element are on the base of its own bus, so a network can hold several voltage levels
    /// joined by transformers (a converter behind its station transformer, DC grids at different voltages).
    std::unordered_map<std::string, double> busBaseKV_;
    bool busBasesDiffer_ = false;   ///< a bus has another base than the case
    /// Voltage base (kV) of the AC or DC bus of an element (the secondary bus of a transformer).
    double busBaseKV(Element* element, bool ac, std::map<std::string, double>& global_params) const;
    /// The parameters of the case with the voltage bases of the buses of this element (@p local holds the copy).
    std::map<std::string, double>& paramsAt(Element* element, std::map<std::string, double>& global_params,
        std::map<std::string, double>& local) const;

    /**
     * @brief Appends an AC bus row to the OPF bus dictionary.
     * @param dict_ac AC bus table being assembled.
     * @param bus Harmony bus object.
     * @param global_params Shared network parameters (base MVA, etc.).
     * @param print_info If true, prints diagnostic information.
     */
    void addBusAC(std::vector<std::vector<std::string>>& dict_ac,
        Bus* bus, std::map<std::string, double>& global_params, bool print_info = false);

    /**
     * @brief Appends a DC bus row to the OPF bus dictionary.
     * @param dict_dc DC bus table being assembled.
     * @param bus Harmony bus object.
     * @param global_params Shared network parameters.
     * @param print_info If true, prints diagnostic information.
     */
    void addBusDC(std::vector<std::vector<std::string>>& dict_dc,
        Bus* bus, std::map<std::string, double>& global_params, bool print_info = false);

    /**
     * @brief Adds an AC branch (line/transformer) entry to the OPF data.
     * @param element Branch element (Line, Transformer, etc.).
     * @param global_params Shared network parameters.
     * @param print_info If true, prints diagnostic information.
     */
    void make_BranchAC(Element* element, std::map<std::string, double>& global_params,
        bool print_info = false);

    /**
     * @brief Adds a DC branch entry to the OPF data.
     * @param element DC branch element.
     * @param global_params Shared network parameters.
     * @param print_info If true, prints diagnostic information.
     */
    void make_BranchDC(Element* element, std::map<std::string, double>& global_params,
        bool print_info = false);

    /**
     * @brief Adds a synchronous generator entry to the OPF data.
     * @param element Generator element.
     * @param global_params Shared network parameters.
     * @param print_info If true, prints diagnostic information.
     */
    void make_Generator(Element* element, std::map<std::string, double>& global_params, 
        bool print_info = false);

    /**
     * @brief Adds a renewable energy source (RES) entry to the OPF data.
     * @param element RES element.
     * @param global_params Shared network parameters.
     * @param print_info If true, prints diagnostic information.
     */
    void make_RES(Element* element, std::map<std::string, double>& global_params,
        bool print_info = false);

    /**
     * @brief Adds a load entry to the OPF data.
     * @param element Load element.
     * @param global_params Shared network parameters.
     * @param print_info If true, prints diagnostic information.
     */
    void make_Load(Element* element, std::map<std::string, double>& global_params,
        bool print_info = false, bool include_dc = true);

    /**
     * @brief Adds a two-terminal passive element (resistor, inductor, capacitor, impedance,
     * admittance, switch): a branch between two buses, or a shunt (Gs, Bs) at one bus.
     * @return false if the element is not part of the OPF (open, single-phase, DC without DC network).
     */
    bool make_Passive(Element* element, std::map<std::string, double>& global_params,
        bool include_dc, bool print_info = false);
    /// Current limit of every converter from its own rating (opf_info Imax, the converter's current limit, or
    /// 1.2 x its nominal power) in place of 1.2 pu of the system base.
    void setConverterCurrentLimits(std::map<std::string, double>& global_params);

    /**
     * @brief Adds a VSC/MMC converter entry to the OPF data.
     * @param element Converter element.
     * @param global_params Shared network parameters.
     * @param print_info If true, prints diagnostic information.
     */
    void make_Converter(Element* element, std::map<std::string, double>& global_params,
        bool print_info = false);

    /**
     * @brief Applies solved AC OPF parameters back to a named AC grid.
     * @param acgrid_name Name of the AC sub-grid.
     * @param dataOPF Solved OPF data matrices.
     */
    void load_params_ac(const std::string& acgrid_name, const std::unordered_map<std::string, Eigen::MatrixXd>& dataOPF);

    /**
     * @brief Applies solved DC OPF parameters back to a named DC grid.
     * @param dcgrid_name Name of the DC sub-grid.
     * @param dataOPF Solved OPF data matrices.
     */
    void load_params_dc(const std::string& dcgrid_name, const std::unordered_map<std::string, Eigen::MatrixXd>& dataOPF);

    Eigen::MatrixXd readCSVtoCpp(const std::string& filename);
    Eigen::SparseMatrix<std::complex<double>> makeYbus(double baseMVA, const Eigen::MatrixXd& bus, const Eigen::MatrixXd& branch);

    Eigen::VectorXd vn2_dc_k;
    Eigen::VectorXd pn_dc_k;
    Eigen::VectorXd pcv_dc_k;   // DC power of each converter (conv_dc row order), pu
    opf::PairTable<double> pij_dc_k;   // bus-pair tables: only the pairs with a branch are stored
    opf::PairTable<double> lij_dc_k;
    Eigen::VectorXd ps_dc_k, qs_dc_k;
    Eigen::VectorXd pc_dc_k, qc_dc_k;
    Eigen::VectorXd theta_s_k, theta_c_k; // PCC / converter angles [rad]
    Eigen::VectorXd v2s_dc_k, v2c_dc_k;
    Eigen::VectorXd convPloss_dc_k;

    std::vector<Eigen::VectorXd> vn2_ac_k;
    std::vector<Eigen::VectorXd> theta_ac_k;
    std::vector<int> refBus_ac_;   ///< per AC grid: row of the angle reference bus of the last solve (-1: none)
    std::vector<Eigen::VectorXd> pn_ac_k;
    std::vector<Eigen::VectorXd> qn_ac_k;
    std::vector<Eigen::VectorXd> pgen_ac_k;
    std::vector<Eigen::VectorXd> qgen_ac_k;
    std::vector<opf::PairTable<double>> pij_ac_k;
    std::vector<opf::PairTable<double>> qij_ac_k;
    std::vector<opf::PairTable<double>> ss_ac_k;
    std::vector<opf::PairTable<double>> cc_ac_k;

    std::vector<Element*> conv_point;
    std::vector<std::vector<Element*>> res_point_;
    std::vector<std::vector<int>> res_source_row_;
    std::vector<Element*> gen_point_;                 ///< genAC row -> element (synchronous generators)
    std::vector<std::vector<int>> gen_source_row_;    ///< per AC grid: genAC rows of its generators
    std::vector<Eigen::VectorXd> pres_ac_k;
    std::vector<Eigen::VectorXd> qres_ac_k;

    double opf_user_base_mva_ = 100.0;
    bool opf_solved_ = false;
    std::string opf_solver_ = "auto";
    std::string opf_solver_used_;
    double total_gen_cost_ = 0.0;
    bool ac_polish_ = false;
    bool exact_ac_ = false;
    double opf_time_limit_ = 600.0;
    OpfExactness exactness_;

};

#endif // HARMONY_SOLVER_OPF_POWERFLOW_H
