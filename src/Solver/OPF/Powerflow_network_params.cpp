/**
 * @file Powerflow_network_params.cpp
 * @brief Implementation of PowerFlow network parameter assembly.
 */
#include <cctype>
#include "Powerflow.h"
#include "Solver/Helper_Functions/Helper_Functions.h"

#include "network/network.h"
#include "network/Bus.h"
#include "Elements/Element.h"
#include "Elements/Impedance/Impedance_base.h"
#include "Elements/Load/Load.h"
#include "Elements/Load/Load_PQ.h"
#include "Elements/Switch/Switch.h"
#include "Elements/Transformer/Transformer_base.h"
#include "Elements/Source/AC_source.h"
#include "Elements/Machine/Generator.h"
#include "Elements/Transmission_Line/Transmissionline.h"
#include "Elements/Transmission_Line/overhead_line.h"
#include "Elements/Transmission_Line/Cable.h"
#include "Elements/Converter/Converter.h"
#include "Elements/Converter/MMC.h"
#include "Elements/RES/RES_base.h"
#include "Elements/RES/WT4_plant.h"
#include "Elements/RES/WT3_plant.h"
#include "Elements/RES/PV_plant.h"
#include "Elements/Converter/MMC.h"
#include "Elements/RES/PV_plant.h"
#include "Elements/RES/WT3_plant.h"
#include "Elements/RES/WT4_plant.h"

#include <map>
#include <unordered_map>
#include <vector>
#include <iostream>
#include <algorithm>
#include <numeric>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

static void clampShortBranch(std::map<std::string, double>& br, bool dc, const std::string& name);

/**
 * @brief Voltage base (kV) of the AC or DC bus of an element.
 *
 * Every bus has its own base (bus opf_info "baseKV", else the base of the case), so a network can hold several
 * voltage levels joined by transformers: a converter behind its station transformer, DC grids at different voltages.
 * For a transformer this is the base of its secondary bus (the last one).
 */
double PowerFlow::busBaseKV(Element* element, bool ac, std::map<std::string, double>& global_params) const
{
    double kv = global_params[ac ? "ACbaseKV" : "DCbaseKV"];
    if (!busBasesDiffer_ || !element) return kv;
    for (Bus* b : element->getBuses()) {
        if (b->getBusName() == "gnd" || (b->getPinNumber() == 3) != ac) continue;
        const auto it = busBaseKV_.find(b->getBusName());
        if (it != busBaseKV_.end()) kv = it->second;
    }
    return kv;
}

/**
 * @brief Parameters of the case with the voltage bases of the buses of this element.
 *
 * The elements write their per-unit data from "ACbaseKV" / "ACZbase" and "DCbaseKV" / "DCZbase": here these are the
 * bases of the element's own AC and DC bus. A transformer gets the base of its secondary bus (its series impedance
 * is on that side) and that of its primary bus as "ACbaseKVfrom", which turns its voltage ratio into the per-unit
 * ratio. Any other element between two buses of different bases is refused. Without a bus of another base the
 * parameters of the case are returned as they are.
 */
std::map<std::string, double>& PowerFlow::paramsAt(Element* element, std::map<std::string, double>& global_params,
    std::map<std::string, double>& local) const
{
    if (!busBasesDiffer_ || !element) return global_params;
    double kvAc[2] = { 0.0, 0.0 }, kvDc[2] = { 0.0, 0.0 };   // first and last bus of each kind
    for (Bus* b : element->getBuses()) {
        if (b->getBusName() == "gnd") continue;
        const auto it = busBaseKV_.find(b->getBusName());
        if (it == busBaseKV_.end()) continue;
        double* kv = b->getPinNumber() == 3 ? kvAc : kvDc;
        if (kv[0] == 0.0) kv[0] = it->second;
        kv[1] = it->second;
    }
    const bool transformer = dynamic_cast<Transformer_base*>(element) != nullptr;
    for (const double* kv : { kvAc, kvDc }) {
        if (kv[0] == 0.0 || std::abs(kv[0] / kv[1] - 1.0) < 1e-9) continue;
        if (transformer && kv == kvAc) continue;
        throw std::runtime_error("[make_OPF] " + element->getElementSymbol() + " joins buses with the voltage bases "
            + std::to_string(kv[0]) + " kV and " + std::to_string(kv[1])
            + " kV (bus opf_info baseKV): only a transformer joins two voltage levels.");
    }
    local = global_params;
    const double baseMVA = global_params["baseMVA"];
    if (kvAc[1] > 0.0) {
        local["ACbaseKV"] = kvAc[1];
        local["ACZbase"] = kvAc[1] * kvAc[1] / baseMVA;
        if (transformer) local["ACbaseKVfrom"] = kvAc[0];
    }
    if (kvDc[1] > 0.0) {
        local["DCbaseKV"] = kvDc[1];
        local["DCZbase"] = kvDc[1] * kvDc[1] / baseMVA;
    }
    return local;
}

/**
 * @brief Renumber AC buses to ensure consistent indexing across all components.
 *
 * This function renumbers the AC bus indices so that the
 * `busAC`, `branchAC`, `genAC`, `gencostAC`, and `convDC` matrices share
 * consistent and continuous bus numbering for subsequent optimal power flow.
 *
 * @param busAC       Matrix of AC bus data.
 * @param branchAC    Matrix of AC branch data.
 * @param genAC       Matrix of AC generator data.
 * @param gencostAC   Matrix of generator cost data.
 * @param convDC      Matrix of DC converter data associated with AC buses.
 */
static void reNumberBusAC(Eigen::MatrixXd& busAC,
    Eigen::MatrixXd& branchAC,
    Eigen::MatrixXd& genAC,
    Eigen::MatrixXd& gencostAC,
    Eigen::MatrixXd& convDC);


/**
 * @brief Ensure generator availability when only RES units exist.
 *
 * This function checks whether the AC generator dataset
 * (`data["genAC"]`) is empty. If no generator exists
 * but RES units are available (`data["resAC"]`), a virtual
 * zero-output generator is automatically created at the RES-
 * connected bus.
 *
 * The virtual generator is introduced only to satisfy OPF
 * formulation requirements (e.g., generator data structure,
 * generation cost data structure, and reference bus assignment).
 * The generated unit has zero active and reactive power limits
 * and therefore does not participate in optimization dispatch.
 *
 * @param data  Nested map containing parsed AC network data.
 */
static void ensureRESGen(
    std::map<std::string,
    std::map<std::string, std::map<std::string, double>>>& data);


/**
 * @brief Add an AC bus entry to the system data table.
 *
 * Creates a new AC bus in `data["busAC"]`, initializes default parameters,
 * and updates the bus dictionary `dict_ac` and mapping `busName2Id_`.
 *
 * @param dict_ac        AC bus dictionary.
 * @param bus            Pointer to the Bus object.
 * @param global_params  Global parameters.
 * @param print_info     If true, print formatted bus data.
 */
void PowerFlow::addBusAC(std::vector<std::vector<std::string>>& dict_ac,
    Bus* bus, std::map<std::string, double>& global_params, bool print_info /* =false*/)
{
    int id = static_cast<int>(dict_ac.size()) + 1;

    std::string bus_id = std::to_string(id);
    std::string bus_name = bus->getBusName(); 

    std::string row = std::to_string(id - 1);
    auto& busRow = data["busAC"][row];
    busRow["bus_i"] = id;
    busRow["type"] = 1.0;
    busRow["Pd"] = 0.0;
    busRow["Qd"] = 0.0;
    busRow["Gs"] = 0.0;
    busRow["Bs"] = 0.0;
	busRow["Vm"] = 1.0; 
    busRow["Va"] = 0.0;
    busRow["baseKV"] = global_params["ACbaseKV"];
    busRow["zone"] = 1.0;
    busRow["Vmax"] = 1.1; // Default, but bus can overwrite it    
	busRow["Vmin"] = 0.9; // Default, but bus can overwrite it

	bus->computePowerFlowAC(busRow, global_params);

    // Voltage base of the bus (kV): opf_info "baseKV", else the base of the case. Vmax, Vmin and every per-unit
    // value of the elements at this bus are on it.
    if (!(busRow["baseKV"] > 0.0))
        throw std::runtime_error("[addBusAC] bus '" + bus->getBusName() + "': opf_info baseKV must be positive.");
    busBaseKV_[bus->getBusName()] = busRow["baseKV"];
    if (std::abs(busRow["baseKV"] / global_params["ACbaseKV"] - 1.0) > 1e-9) busBasesDiffer_ = true;

	string area_id = std::to_string(busRow["area"]);
	double v_upper = busRow["Vmax"];
    string v_upper_str = std::to_string(v_upper);
	double v_lower = busRow["Vmin"];
    string v_lower_str = std::to_string(v_lower);
	double rated_kv = busRow["baseKV"];
	string rated_kv_str = std::to_string(rated_kv);
	double base_mw = global_params["baseMVA"];
	string base_mw_str = std::to_string(base_mw);

    auto exists = std::any_of(dict_ac.begin(), dict_ac.end(),
        [&](const auto& row) { return row[0] == bus_name; });
    if (exists)
        throw std::runtime_error("[addBusAC] Error: Duplicate entry for bus '" + bus_name + "'.");

    dict_ac.push_back({
       bus_id,
       bus_name,
       area_id,
       base_mw_str,
       rated_kv_str,
       v_upper_str,
       v_lower_str
    });

    busName2Id_[bus_name] = id;

    if (print_info)
    {
        std::cout << "\n[data.busAC]  ("
            << data["busAC"].size() << " × " << 14
            << ")\n";

        const char* colOrder[14] = { "bus_i","type","Pd","Qd",
                                     "Gs","Bs","area","Vm","Va",
                                     "baseKV","zone","Vmax","Vmin","grid" };

        for (size_t r = 0; r < data["busAC"].size(); ++r)
        {
            const auto& row = data["busAC"][std::to_string(r)];
            for (int c = 0; c < 14; ++c)
                std::cout << std::setw(8) << row.at(colOrder[c]) << " ";
            std::cout << '\n';
        }
        std::cout << std::endl;
    }
}


/**
 * @brief Add a DC bus entry to the system data table.
 *
 * Creates and initializes a new DC bus in `data["busDC"]` with default parameters,
 * The function also updates the DC bus dictionary `dict_dc` and mapping `busName2Id_`.
 *
 * @param dict_dc        DC bus dictionary.
 * @param bus            Pointer to the Bus object.
 * @param global_params  Global parameters.
 * @param print_info     If true, print formatted DC bus data.
 */
void PowerFlow::addBusDC(std::vector<std::vector<std::string>>& dict_dc,
    Bus* bus, std::map<std::string, double>& global_params,
    bool  print_info /* =false*/)
{
    int id = static_cast<int>(dict_dc.size()) + 1;

    std::string bus_id = std::to_string(id);
    std::string bus_name = bus->getBusName(); 

    std::string row = std::to_string(id - 1);
    auto& busDCRow = data["busDC"][row];
    busDCRow["bus_i"] = id;
    busDCRow["type"] = 1.0;
    busDCRow["Pd"] = 0.0;
    busDCRow["Qd"] = 0.0;
    busDCRow["Gs"] = 0.0;
    busDCRow["Bs"] = 0.0;
    busDCRow["Vm"] = 1.0;
    busDCRow["Va"] = 0.0;
    busDCRow["baseKV"] = global_params["DCbaseKV"];
    busDCRow["zone"] = 1.0 ;
    busDCRow["Vmax"] = 1.1 ; 
    busDCRow["Vmin"] = 0.9 ;

    bus->computePowerFlowDC(busDCRow, global_params);

    // Voltage base of the bus (kV): opf_info "baseKV", else the base of the case. Vmax, Vmin and every per-unit
    // value of the elements at this bus are on it.
    if (!(busDCRow["baseKV"] > 0.0))
        throw std::runtime_error("[addBusDC] bus '" + bus->getBusName() + "': opf_info baseKV must be positive.");
    busBaseKV_[bus->getBusName()] = busDCRow["baseKV"];
    if (std::abs(busDCRow["baseKV"] / global_params["DCbaseKV"] - 1.0) > 1e-9) busBasesDiffer_ = true;

    string area_id = std::to_string(busDCRow["area"]);
    double v_upper = busDCRow["Vmax"];
    string v_upper_str = std::to_string(v_upper);
    double v_lower = busDCRow["Vmin"];
    string v_lower_str = std::to_string(v_lower);
    double rated_kv = busDCRow["baseKV"];
    string rated_kv_str = std::to_string(rated_kv);
    double base_mw = global_params["baseMVA"];
    string base_mw_str = std::to_string(base_mw);

    auto exists = std::any_of(dict_dc.begin(), dict_dc.end(),
        [&](const auto& row) { return row[0] == bus_name; });
    if (exists)
        throw std::runtime_error("[addBusDC] Error: Duplicate entry for bus '" + bus_name + "'.");

    dict_dc.push_back({
      bus_id,
      bus_name,
      rated_kv_str,
      v_upper_str,
      v_lower_str
    });

    busName2Id_[bus_name] = id;

    if (print_info)
    {
        std::cout << "\n[data.busDC] ("
            << data["busDC"].size() << " × " << 13
            << ")\n";

        const char* colOrder[14] = { "bus_i","type","Pd","Qd",
                                     "Gs","Bs","area","Vm","Va",
                                     "baseKV","zone","Vmax","Vmin" };

        for (size_t r = 0; r < data["busDC"].size(); ++r)
        {
            const auto& row = data["busDC"][std::to_string(r)];
            for (int c = 0; c < 13; ++c)
                std::cout << std::setw(8) << row.at(colOrder[c]) << " ";
            std::cout << '\n';
        }
        std::cout << std::endl;
    }

}


/**
 * @brief Add an AC branch entry to the system data table.
 *
 * Creates and initializes one new AC branch row in `data["branchAC"]` with default values,
 * then fills branch electrical parameters by calling `element->computePowerFlow(...)`.
 * The function identifies the from-bus and to-bus IDs using `busName2Id_` based on the
 * two terminal buses returned by `element->getBuses()`.
 *
 * If `print_info` is true, the function prints the formatted `data["branchAC"]` table.
 *
 * @param element        Pointer to the branch element object (should connect exactly two buses).
 * @param global_params  Global parameters used in power flow calculations (e.g., baseMVA, baseKV).
 * @param print_info     If true, print the formatted AC branch data table.
 *
 * @throw std::runtime_error If the element is not connected to exactly two buses.
 */
void PowerFlow::make_BranchAC(Element* element, std::map<std::string, double>& global_params,
    bool print_info /* = false */)
{
    std::string row = std::to_string(data["branchAC"].size());
    data["branchAC"][row] = {}; // Ensure there's at least one row
    std::vector<std::string> keys = {
        "fbus","tbus","r","x","b","rateA","rateB","rateC",
            "ratio","angle","status","angmin","angmax","grid"
    };

    for (const auto& key : keys) {
        data["branchAC"][row][key] = 0; // Empty structure for each
    }

    std::vector<Bus*> ends = element->getBuses();

    if (ends.size() != 2)
        throw std::runtime_error("[make_BrancADC] Error: DC Branch should just connected with two DC Buses");

    std::string branch_name = element->getElementSymbol();
    const std::string& fBus_name = ends[0]->getBusName();
    const std::string& tBus_name = ends[1]->getBusName();

    int fId = busName2Id_[fBus_name];
    int tId = busName2Id_[tBus_name];

    /* ------- Write data["branchAC"] ------- */
    auto& brRow = data["branchAC"][row];

	std::string area_id = "1"; // Default area ID, can be changed based on your logic

    brRow["fbus"] = fId;
    brRow["tbus"] = tId;
    brRow["rateA"] = 0.0;   // 0: no thermal limit (MATPOWER); a rating comes from opf_info (rateA / rateAC)
    brRow["rateB"] = 0.0;
    brRow["rateC"] = 0.0;
    brRow["ratio"] = 0.0;
    brRow["angle"] = 0.0;
    brRow["status"] = 1.0;
    brRow["angmin"] = -360.0;
    brRow["angmax"] = 360.0;

    std::map<std::string, double> localParams;
    std::map<std::string, double>& params = paramsAt(element, global_params, localParams);   // bases of its own buses
    element->computePowerFlow(data["branchAC"][row], params);
    // "rateAC" (older importer output and the examples' opf_info) is the MATPOWER rateA column
    if (auto it = brRow.find("rateAC"); it != brRow.end()) {
        brRow["rateA"] = it->second;
        brRow.erase(it);
    }
    clampShortBranch(brRow, false, element->getElementSymbol());

    if (print_info)
    {
        constexpr const char* cols[14] = {
            "fbus","tbus","r","x","b","rateA","rateB","rateC",
            "ratio","angle","status","angmin","angmax","grid"
        };
        std::cout << "\n[data.branchAC] (" << data["branchAC"].size() << " × 14)\n";
        for (size_t r = 0; r < data["branchAC"].size(); ++r)
        {
            const auto& rmap = data["branchAC"].at(std::to_string(r));
            for (int c = 0; c < 14; ++c)
                std::cout << std::setw(10) << rmap.at(cols[c]) << ' ';
            std::cout << '\n';
        }
        std::cout << std::endl;
    }
}


/// Location of an element: "DC..." (DC network) or "AC..." (AC network), as Element::isDcLocation.
static bool locationIsDc(Element* element)
{
    const std::string& loc = element->getElementLocation();
    return loc.size() >= 2 && std::toupper(static_cast<unsigned char>(loc[0])) == 'D'
        && std::toupper(static_cast<unsigned char>(loc[1])) == 'C';
}
static bool locationIsAc(Element* element)
{
    const std::string& loc = element->getElementLocation();
    return loc.size() >= 2 && std::toupper(static_cast<unsigned char>(loc[0])) == 'A'
        && std::toupper(static_cast<unsigned char>(loc[1])) == 'C';
}

/**
 * @brief Loop factor of a simple two-terminal element on a two-pin DC network.
 *
 * A two-pin DC bus is the pole pair (+, -) and the OPF works with the pole-to-pole voltage and the loop current
 * (pol = 1). A resistor, impedance, inductor, capacitor or switch with two pins has one conductor per pole, as in
 * the circuit model: a series branch is the loop 2R (both conductors carry the current), a shunt is R from each
 * pole to ground, V^2/(2R). computePowerFlow gives the value of one conductor (the first pin), so it is doubled.
 * Lines and cables already return the loop (Element::reduceDcY).
 */
static double dcLoopFactor(Element* element)
{
    const bool passive = dynamic_cast<Impedance_base*>(element) || dynamic_cast<Switch*>(element);
    return (passive && locationIsDc(element) && element->getInputPins() == 2) ? 2.0 : 1.0;
}

/**
 * @brief Add a DC branch entry to the system data table.
 *
 * Creates and initializes one new DC branch row in `data["branchDC"]` with default values,
 * then computes the branch electrical parameters by calling
 * `element->computePowerFlow(...)`.
 *
 * The function assumes that the DC branch element connects exactly two DC buses.
 * The from-bus and to-bus indices are obtained via `busName2Id_` using the bus names
 * returned by `element->getBuses()`.
 *
 * If `print_info` is enabled, the formatted DC branch data table is printed to stdout.
 *
 * @param element        Pointer to the DC branch element object (must connect exactly two DC buses).
 * @param global_params  Global parameters used in DC power flow calculations.
 * @param print_info     If true, print the formatted DC branch data table.
 *
 * @throw std::runtime_error If the branch element is not connected to exactly two buses.
 */
void PowerFlow::make_BranchDC(Element* element, std::map<std::string, double>& global_params,
    bool print_info /* = false */)

{
    std::string row = std::to_string(data["branchDC"].size());
	data["branchDC"][row] = {}; // Ensure there's at least one row
    std::vector<std::string> keys = {
        "fbus", "tbus", "r", "x", "b", "rateA", "rateB",
            "rateC", "ratio", "angle", "status", "angmin", "angmax"
    };

    for (const auto& key : keys) {
        data["branchDC"][row][key] = 0; // Empty structure for each
    }

    std::vector<Bus*> ends = element->getBuses();

    if (ends.size() != 2)
        throw std::runtime_error("[make_BranchDC] Error: DC Branch should just connected with two DC Buses");

    std::string branch_name = element->getElementSymbol();
    const std::string& fBus_name = ends[0]->getBusName();
    const std::string& tBus_name = ends[1]->getBusName(); 

    int fId = busName2Id_[fBus_name];
    int tId = busName2Id_[tBus_name];

    /* ------- Write data["branchDC"] ------- */
    auto& brRow = data["branchDC"][row];

    brRow["fbus"] = fId;
    brRow["tbus"] = tId;
    brRow["rateA"] = 0.0;   // 0: no limit; a rating (MW) comes from opf_info rateA
    brRow["rateB"] = 0.0;
    brRow["rateC"] = 0.0;
    brRow["ratio"] = 0.0;
    brRow["angle"] = 0.0;
    brRow["status"] = 1.0;
    brRow["angmin"] = -0.0;
    brRow["angmax"] = 0.0;

    std::map<std::string, double> localParams;
    std::map<std::string, double>& params = paramsAt(element, global_params, localParams);   // bases of its own buses
    element->computePowerFlow(data["branchDC"][row], params);
    brRow["r"] *= dcLoopFactor(element);
    clampShortBranch(brRow, true, element->getElementSymbol());

    if (print_info)
    {
        constexpr const char* cols[13] = {
            "fbus","tbus","r","x","b","rateA","rateB","rateC",
            "ratio","angle","status","angmin","angmax"
        };
        std::cout << "\n[data.branchDC] (" << data["branchDC"].size() << " × 13)\n";
        for (size_t r = 0; r < data["branchDC"].size(); ++r)
        {
            const auto& rmap = data["branchDC"].at(std::to_string(r));
            for (int c = 0; c < 13; ++c)
                std::cout << std::setw(10) << rmap.at(cols[c]) << ' ';
            std::cout << '\n';
        }
        std::cout << std::endl;
    }

}


/**
 * @brief Add a converter entry to the system data table.
 *
 * Creates and initializes one new converter row in `data["conv"]` with default parameters,
 * then updates converter electrical parameters by calling `element->computePowerFlow(...)`.
 *
 * The function requires the converter element to connect exactly two buses: one AC bus and one DC bus.
 * It identifies the AC/DC bus by `Bus::getPinNumber()` (pin = 3 treated as AC bus in current logic),
 * maps bus names to indices using `busName2Id_`, and writes `busac_i` / `busdc_i` into the converter row.
 *
 * The converter element pointer is also stored in `conv_point` for later use. If `print_info` is enabled,
 * the function prints the formatted `data["conv"]` table.
 *
 * @param element        Pointer to the converter element object (must connect exactly one AC bus and one DC bus).
 * @param global_params  Global parameters used in converter power flow calculations (e.g., baseKV, baseMVA).
 * @param print_info     If true, print the formatted converter data table.
 *
 * @throw std::runtime_error If the converter is not connected to exactly two buses.
 * @throw std::runtime_error If the two buses cannot be identified as one AC bus and one DC bus.
 */
void PowerFlow::make_Converter(Element* element, std::map<std::string, double>& global_params,
    bool print_info /*=false*/)
{
    std::string rowKey = std::to_string(data["conv"].size());
    auto& convRow = data["conv"][rowKey];
    std::map<std::string, double> localParams;
    std::map<std::string, double>& params = paramsAt(element, global_params, localParams);   // bases of its own buses

	// Initialize the converter row with default values
    constexpr const char* keys[20] = {
     "gridac","type_dc","type_ac",
     "rtf","xtf","bf","rc","xc",
     "basekVac","Vmmax","Vmmin","Imax",
     "LossA","LossB","LossCrec","LossCinv",
     "droop","Pdcset","Vdcset","dvdcset"
    };
    for (const auto& key : keys) {
        convRow[key] = 0.0; 
	}

	convRow["type_dc"] = 1; // Default type for DC
	convRow["type_ac"] = 1; // Default type for AC
	convRow["rtf"] = 0.0; // Default rftc
	convRow["xtf"] = 0.0; // Default xtfc
	convRow["bf"] = 0.0887; // Default bf
	convRow["rc"] = 0.0001; // Default rc
	convRow["xc"] = 0.16428; // Default xc
	convRow["basekVac"] = params["ACbaseKV"]; // Base voltage for AC (that of the converter's AC bus)
	convRow["Vmmax"] = 1.1; // Default maximum voltage
	convRow["Vmmin"] = 0.9; // Default minimum voltage
	convRow["Imax"] = 1.2; // Default maximum current (pu of the system base); setConverterCurrentLimits replaces it
	convRow["LossA"] = 1.103; // Default LossAC
	convRow["LossB"] = 0.887; // Default LossB
	convRow["LossCrec"] = 2.885; // Default LossCrec
	convRow["LossCinv"] = 4.371; // Default LossCinv
	convRow["droop"] = 0.0; // Default droop
	convRow["Pdcset"] = 0.0; // Default Pdcset
	convRow["Vdcset"] = 0.0; // Default Vdcset
	convRow["dvdcset"] = 0.0; // Default Dvdsetc
	convRow["busdc_i"] = 0; // Placeholder for DC bus index
	convRow["busac_i"] = 0; // Placeholder for AC bus index
	convRow["P_g"] = 0.0; // Default active power generation
	convRow["Q_g"] = 0.0; // Default reactive power generation
	convRow["Vtar"] = 1.0; // Default target voltage
	convRow["status"] = 1.0; // Default status (1 = active, 0 = inactive)
	// P/Q limits of the station at its AC bus (opf_info, MW / Mvar, power into the AC grid, as P_g and Q_g);
	// a pair with max > min is a limit, 0 / 0 is none
	convRow["Pacmax"] = 0.0; convRow["Pacmin"] = 0.0; convRow["Qacmax"] = 0.0; convRow["Qacmin"] = 0.0;
	// Largest AC modulation index 2 |v_M| / V_dc of the station (opf_info; 0 = no limit in the OPF)
	convRow["m_max"] = 0.0;
	// Note: The keys in convRow should match the expected keys in the OPF data structure

	element->computePowerFlow(convRow, params);

	// Two targets: Vtar is the AC voltage target (MatACDC; used with type_ac = 2) and Vdcset the DC voltage target
	// of a DC-voltage controlled converter (type_dc = 2). The converter writes its DC voltage into Vtar, and the
	// solver read both targets from it (the AC bus was held at the DC voltage in pu).
	if (auto* cv = dynamic_cast<Converter*>(element)) {
		if (static_cast<int>(convRow["type_dc"]) == 2)
			convRow["Vdcset"] = convRow["Vtar"];
		const double vac = cv->getVm() * std::sqrt(1.5) / 1e3 / params["ACbaseKV"];   // peak phase -> pu LL RMS
		convRow["Vtar"] = vac > 0.0 ? vac : 1.0;
	}

    std::vector<Bus*> ends = element->getBuses();

    if (ends.size() != 2)
        throw std::runtime_error("[make_Converter] Error: Converter must connect exactly 2 buses");

    Bus* acBus = nullptr;
    Bus* dcBus = nullptr;

    for (Bus* b : element->getBuses())
        (b->getPinNumber() == 3 ? acBus : dcBus) = b;

    if (!acBus || !dcBus)
        throw std::runtime_error("[make_Converter] Error: Need one AC-bus and one DC-bus");

    int busac_i = busName2Id_.at(acBus->getBusName());
    int busdc_i = busName2Id_.at(dcBus->getBusName());

    convRow["busdc_i"] = busdc_i;
    convRow["busac_i"] = busac_i;

    conv_point.push_back(element);

    constexpr const char* cols[] = {
        "busdc_i","busac_i","gridac","type_dc","type_ac",
        "P_g","Q_g","Vtar",
        "rtf","xtf","bf","rc","xc",
        "basekVac","Vmmax","Vmmin","Imax","status",
        "LossA","LossB","LossCrec","LossCinv",
        "droop","Pdcset","Vdcset","dvdcset"
    };
    const int nCols = sizeof(cols) / sizeof(cols[0]);

    if (print_info) {
        std::cout << "\n[data.conv] (" << data["conv"].size()
            << " × " << nCols << ")\n";
        for (size_t r = 0; r < data["conv"].size(); ++r) {
            const auto& m = data["conv"].at(std::to_string(r));
            for (int c = 0; c < nCols; ++c)
                std::cout << std::setw(12) << m.at(cols[c]) << ' ';
            std::cout << '\n';
        }
    }

}


/**
 * @brief Add a generator entry and its cost entry to the system data tables.
 *
 * Creates and initializes one generator row in `data["genAC"]` and one cost row in
 * `data["genCostAC"]`, then updates parameters using `element->computePowerFlow(...)`
 * and OPF data from `element->getOPFInfo()`.
 *
 * The generator is assumed to be connected to one AC bus and ground. The non-ground bus
 * is mapped to an internal bus index via `busName2Id_`. Bus voltage limits and bus type
 * (PV or SLACK) may be updated according to OPF information.
 *
 * @param element        Pointer to the generator element object.
 * @param global_params  Global parameters used in power flow and OPF data construction.
 * @param print_info     If true, print the formatted generator and cost tables.
 *
 * @throw std::runtime_error    If the generator is not properly connected to a bus.
 * @throw std::invalid_argument If generator power limits are inconsistent.
 */
void PowerFlow::make_Generator(Element* element, std::map<std::string, double>& global_params,
    bool print_info /* = false */)
{
    vector<Bus*> buses = element->getBuses();
	Bus* bus = nullptr;

    for (Bus* b : buses) {
        if (b->getBusName() != "gnd")
			bus = b;  
    }

    // Generators will be made connected to ground on the other side
    if (!bus) throw std::runtime_error("[make_Generator] Error: No bus connected");

    const std::string& bus_name = bus->getBusName();
    auto idIt = busName2Id_.find(bus_name);
    if (idIt == busName2Id_.end())
        throw std::runtime_error("[make_Generator] Error: Bus name unknown");
    int bus_id = idIt->second;


    const size_t genRowIndex = data["genAC"].size();
    std::string rowGen = std::to_string(genRowIndex);
    auto& gRow = data["genAC"][rowGen];
    if (gen_point_.size() <= genRowIndex) gen_point_.resize(genRowIndex + 1, nullptr);
    gen_point_[genRowIndex] = element;   // OPF result write-back (synchronous generators)
    std::vector<std::string> keys = {
            "bus","Pg","Qg","Qmax","Qmin","Vg","mBase","status","Pmax","Pmin",
            "Pc1","Pc2","Qc1min","Qc1max","Qc2min","Qc2max",
            "ramp_agc","ramp_10","ramp_30","ramp_q","apf","grid"
    };
    for (const auto& key : keys) {
        gRow[key] = 0; 
    }

    std::string rowCost = std::to_string(data["genCostAC"].size());
    auto& cRow = data["genCostAC"][rowCost];
    std::vector<std::string> cost_keys = {
        "model","startup","shutdown","n","c2","c1","c0","grid"
	};
    for (const auto& key : cost_keys) {
        cRow[key] = 0; 
    }

    std::map<std::string, double> localParams;
    std::map<std::string, double>& params = paramsAt(element, global_params, localParams);   // bases of its own buses
    gRow["bus"] = bus_id;
    gRow["Vg"] = 1.0;
    gRow["mBase"] = 100.0; // Default setting, can be changed
    gRow["status"] = 1.0;

	element->computePowerFlow(gRow, params); // Sets grid, area, Vg and Zsrc

    if (gRow["Pmax"] == 0.0 && gRow["Pmin"] == 0.0) {
        const double cap = 20.0 * global_params["baseMVA"];
        gRow["Pmax"] = cap;
        gRow["Pmin"] = -cap;
        if (gRow["Qmax"] == 0.0 && gRow["Qmin"] == 0.0) {
            gRow["Qmax"] = cap;
            gRow["Qmin"] = -cap;
        }
    }

    cRow["model"] = 2.0;
    cRow["startup"] = 1500.0;
    cRow["shutdown"] = 0.0;
    cRow["n"] = 3.0;   
	cRow["grid"] = gRow["grid"]; // Default, can be changed based on your logic

	// Here is easier to get the data from the element
	map<string, double> gen_info = element->getOPFInfo();


    for (const auto& [key, value] : gen_info) {
        if (key == "c0" || key == "c1" || key == "c2") {
            cRow[key] = value;  
        }
        else {
            gRow[key] = value;   
        }
    }

    // If gen_info contains "Vg", update corresponding bus Vmax/Vmin and fixed it to Vg
    auto it_vg = gen_info.find("Vg");
    if (it_vg != gen_info.end()) {
        double Vg_value = it_vg->second;  // e.g., 345 (in kV)
        double base_kv = params["ACbaseKV"];
        double Vg_pu = Vg_value / base_kv;
        gRow["Vg"] = Vg_pu;   // the loop above copied the kV value; the gen table holds Vg in pu (MATPOWER)

        std::string bus_row_key = std::to_string(bus_id - 1);
        if (data["busAC"].count(bus_row_key)) {
            auto& busRow = data["busAC"][bus_row_key];
            busRow["Vmax"] = Vg_pu;
            busRow["Vmin"] = Vg_pu;
            std::cout << "[make_Generator] Bus " << bus_name
                << " voltage limits updated by gen '" << element->getElementSymbol()
                << "': Vmax = Vmin = " << Vg_pu << " pu" << std::endl;
        }
    }

    // If gen_info contains "Ref", update corresponding bus type to "3"
    auto it_ref = gen_info.find("Ref");

    std::string bus_row_key = std::to_string(bus_id - 1);
    if (data["busAC"].count(bus_row_key)) {
        auto& busRow = data["busAC"][bus_row_key];

        if (it_ref != gen_info.end() && it_ref->second == 1.0) {
            busRow["type"] = 3.0;
            std::cout << "[make_Generator] Bus " << bus_name
                << " set as SLACK (type = 3) by generator '"
                << element->getElementSymbol() << "'\n";
        }
        else if (dynamic_cast<AC_source*>(element) && it_ref == gen_info.end()) {
            busRow["type"] = 3.0;
            std::cout << "[make_Generator] Bus " << bus_name
                << " set as SLACK (type = 3); AC source '"
                << element->getElementSymbol() << "' has no Ref flag\n";
        }
        else {
            busRow["type"] = 2.0;
            std::cout << "[make_Generator] Bus " << bus_name
                << " set as PV (type = 2) by generator '"
                << element->getElementSymbol() << "'\n";
        }
    }

	const std::string& gen_name = element->getElementSymbol();
    const std::string& area_id = to_string(gRow["area"]);
    const std::string& pmax_s = to_string(gRow["Pmax"]);
    const std::string& pmin_s = to_string(gRow["Pmin"]);
    const std::string& qmax_s = to_string(gRow["Qmax"]);
    const std::string& qmin_s = to_string(gRow["Qmin"]);

    double Pmax = std::stod(pmax_s), Pmin = std::stod(pmin_s);
    double Qmax = std::stod(qmax_s), Qmin = std::stod(qmin_s); 

    if (Pmin > Pmax) {
        throw std::invalid_argument("[make_Generator] Error: P_min > P_max for generator " + gen_name);
    }

    if (Qmin > Qmax) {
        throw std::invalid_argument("[make_Generator] Error: Q_min > Q_max for generator " + gen_name);
    }

    if (print_info)
    {
        constexpr const char* gCols[22] = {
            "bus","Pg","Qg","Qmax","Qmin","Vg","mBase","status","Pmax","Pmin",
            "Pc1","Pc2","Qc1min","Qc1max","Qc2min","Qc2max",
            "ramp_agc","ramp_10","ramp_30","ramp_q","apf","grid"
        };
        std::cout << "\n[data.genAC] (" << data["genAC"].size() << " × 22)\n";
        for (size_t r = 0; r < data["genAC"].size(); ++r) {
            const auto& rmap = data["genAC"].at(std::to_string(r));
            for (int c = 0; c < 22; ++c) std::cout << std::setw(9) << rmap.at(gCols[c]) << " ";
            std::cout << '\n';
        }

        constexpr const char* cCols[8] =
        { "model","startup","shutdown","n","c2","c1","c0","grid" };
        std::cout << "\n[data.genCostAC] (" << data["genCostAC"].size() << " × 8)\n";
        for (size_t r = 0; r < data["genCostAC"].size(); ++r) {
            const auto& rmap = data["genCostAC"].at(std::to_string(r));
            for (int c = 0; c < 8; ++c) std::cout << std::setw(9) << rmap.at(cCols[c]) << " ";
            std::cout << '\n';
        }
        std::cout << std::endl;
    }
}


/**
 * @brief Add a renewable energy source entry to the system data table.
 *
 * This function registers a renewable energy source (RES), such as a PV plant
 * or a type-3/type-4 wind turbine, in `data["resAC"]`. The RES is assumed to be
 * connected to one AC bus and ground. The non-ground bus is identified and mapped
 * to its internal bus index through `busName2Id_`.
 *
 * The function first obtains the grid ID from the corresponding `busAC` entry,
 * then determines the rated active power of the RES according to its specific
 * component type. If multiple RES units are connected to the same bus, their
 * maximum active power capacities are aggregated into a single `resAC` row.
 * Otherwise, a new RES row is created with default cost and capacity parameters.
 *
 * @param element        Pointer to the RES element object.
 * @param global_params  Global parameters used in power flow and OPF data construction.
 * @param print_info     If true, print the formatted RES data table.
 *
 * @throw std::runtime_error If the RES is not connected to any bus.
 * @throw std::runtime_error If the connected bus cannot be found in `data["busAC"]`.
 * @throw std::runtime_error If the RES type is not supported.
 */
void PowerFlow::make_RES(Element* element, std::map<std::string, double>& global_params,
    bool print_info /* = false */)
{
    // Step 1. connected with bus
    Bus* attachedBus = nullptr;
    for (Bus* b : element->getBuses()) {
        if (b->getBusName() != "gnd")
            attachedBus = b;
    }

    if (!attachedBus)
        throw std::runtime_error("[make_RES] Error: RES not connected to any bus.");

    const std::string& bus_name = attachedBus->getBusName();
    int bus_id = busName2Id_.at(bus_name);
    std::string bus_row_key = std::to_string(bus_id - 1);

    // Step 2. Read the associated grid from the busAC table
    if (!data["busAC"].count(bus_row_key))
        throw std::runtime_error("[make_RES] Cannot find bus " + bus_name + " in busAC.");

    double grid_id = data["busAC"][bus_row_key]["grid"];

    // Step 3. Parse the type and rated power
    double Presmax = 0.0;
    if (auto* pv = dynamic_cast<PVplant*>(element))
        Presmax = pv->ratedPower() / 1e6;
    else if (auto* wt3_plant = dynamic_cast<WT3plant*>(element))
        Presmax = wt3_plant->ratedPower() / 1e6;
    else if (auto* wt4_plant = dynamic_cast<WT4plant*>(element))
        Presmax = wt4_plant->ratedPower() / 1e6;
    else
        throw std::runtime_error("[make_RES] Unknown RES type detected.");
    if (auto* rb = dynamic_cast<RES_base*>(element)) Presmax *= rb->units();   // N parallel units

    // Step 4. Write to resAC (same structure as genAC)
    std::string found_key;
    bool found = false;

    for (const auto& [k, r] : data["resAC"]) {
        auto it = r.find("bus");
        if (it != r.end() && static_cast<int>(it->second) == bus_id) {
            found_key = k;
            found = true;
            break;
        }
    }

    if (found) {
        // Update existing row (sum Presmax)
        auto& row = data["resAC"][found_key];
        row["Presmax"] += Presmax;
        row["Sresmax"] = 1.1 * row["Presmax"];
        row["grid"] = grid_id;   
        row["vm"] = 1.0;
        const int row_index = std::stoi(found_key);
        if (row_index >= 0 && row_index < static_cast<int>(res_point_.size()))
            res_point_[row_index].push_back(element);
    }
    else {
        // Create new row
        std::string key = std::to_string(data["resAC"].size());
        auto& row = data["resAC"][key];

        row["bus"] = static_cast<double>(bus_id);
        row["Presmax"] = Presmax;
        row["Sresmax"] = 1.1 * Presmax;
        row["model"] = 2.0;
        row["startup"] = 0.0;
        row["shutdown"] = 0.0;
        row["n"] = 3.0;
        row["c2"] = 0.0;
        row["c1"] = 0.0;
        row["c0"] = 0.0;
        row["vm"] = 1.0;
        row["grid"] = grid_id;
        res_point_.push_back({ element });
    }

    if (print_info)
    {
        std::cout << "[make_RES] Element: " << element->getElementSymbol()
            << ", attachedBus=" << bus_name
            << ", bus_id=" << bus_id
            << ", grid=" << grid_id
            << ", Presmax=" << Presmax << std::endl;

        constexpr const char* colOrder[11] = {
            "bus","Presmax","Sresmax","model","startup","shutdown","n","c2","c1","c0","grid"
        };

        std::cout << "\n[data.resAC]  (" << data["resAC"].size() << " × 11)\n";
        for (const auto& [key, row] : data["resAC"]) {
            for (int c = 0; c < 11; ++c)
                std::cout << std::setw(10) << row.at(colOrder[c]) << " ";
            std::cout << '\n';
        }
        std::cout << std::endl;
    }
}


/**
 * @brief Register an AC load by updating the corresponding busAC entry.
 *
 * Identifies the non-ground bus connected to the load element and updates
 * its load parameters in the `busAC` table via power flow computation.
 *
 * @param element        Pointer to the load element.
 * @param global_params  Global parameters used in power flow calculation.
 * @param print_info     If true, print the updated busAC table.
 *
 * @throw std::runtime_error
 *        If no valid AC bus is connected or the bus entry is not found.
 */
void PowerFlow::make_Load(Element* element, std::map<std::string, double>& global_params,
    bool print_info /* = false */, bool include_dc /* = true */)
{
    const std::string loc = element->getElementLocation();
    const bool dcLoad = loc.size() >= 2 && std::toupper(static_cast<unsigned char>(loc[0])) == 'D'
        && std::toupper(static_cast<unsigned char>(loc[1])) == 'C';
    Bus* attachedBus = nullptr;

    for (Bus* b : element->getBuses()) {
        if (b->getBusName() != "gnd")
            attachedBus = b;
    }

    if (!attachedBus)
        throw std::runtime_error(
            "[make_Load] Error: load element is not connected to any bus");

    const std::string& bus_name = attachedBus->getBusName();  
    int bus_id = busName2Id_.at(bus_name);        
    std::string row = std::to_string(bus_id - 1);   

    std::map<std::string, double> localParams;
    std::map<std::string, double>& params = paramsAt(element, global_params, localParams);   // bases of its own buses
    if (dcLoad) {
        // DC load: Pd (load_pq) or a conductance Gs (load) at the DC bus.
        if (!include_dc) return;
        if (!data["busDC"].count(row))
            throw std::runtime_error("[make_Load] DC bus of " + element->getElementSymbol() + " not found");
        element->computePowerFlow(data["busDC"][row], params);
        return;
    }

    if (!data["busAC"].count(row))
        throw std::runtime_error("[make_Load] AC bus not found)");

    auto& busRow = data["busAC"][row];

	element->computePowerFlow(busRow, params);

    if (print_info)
    {
        constexpr const char* colOrder[14] = {
            "bus_i","type","Pd","Qd","Gs","Bs","area","Vm","Va",
            "baseKV","zone","Vmax","Vmin","grid"
        };

        std::cout << "\n[data.busAC]  (" << data["busAC"].size()
            << " × 14)\n";

        for (size_t r = 0; r < data["busAC"].size(); ++r)
        {
            const auto& row = data["busAC"].at(std::to_string(r));
            for (int c = 0; c < 14; ++c)
                std::cout << std::setw(9) << row.at(colOrder[c]) << " ";
            std::cout << '\n';
        }
        std::cout << std::endl;
    }
}


/**
 * @brief Give a (near) zero-impedance branch 1e-4 pu.
 *
 * A closed switch, an inductor on a DC network or an almost ideal transformer would otherwise put
 * 1/z of 1e10 and more into the bus admittance matrix, and the conic solvers stop with a numerical
 * error. 1e-4 pu changes the power flow by less than the solver tolerance at normal loading.
 */
static void clampShortBranch(std::map<std::string, double>& br, bool dc, const std::string& name)
{
    constexpr double kShort = 1e-4;   // pu
    const double z = dc ? std::abs(br["r"]) : std::hypot(br["r"], br["x"]);
    if (z >= 1e-6) return;
    if (dc) br["r"] = kShort;
    else br["x"] = kShort;
    cout << "[make_OPF] " << name << ": impedance " << z << " pu, used as " << kShort << " pu.\n";
}

/**
 * @brief Add a two-terminal passive element to the OPF tables.
 *
 * Between two buses it is a branch (AC: r + jx, DC: r); a short circuit (closed switch, inductor
 * on a DC network, zero impedance) becomes 1e-4 pu. At one bus (the other terminal grounded) it is
 * a shunt: AC Gs + jBs, DC Gs, in MW at 1 pu. Open elements (open switch, capacitor on a DC network),
 * single-phase elements and DC elements without the DC network are left out.
 */
bool PowerFlow::make_Passive(Element* element, std::map<std::string, double>& global_params,
    bool include_dc, bool print_info /* = false */)
{
    const std::string name = element->getElementSymbol();
    const std::string loc = element->getElementLocation();
    const bool dc = loc.size() >= 2 && std::toupper(static_cast<unsigned char>(loc[0])) == 'D'
        && std::toupper(static_cast<unsigned char>(loc[1])) == 'C';
    if (dc && !include_dc) return false;
    if (!dc && element->getInputPins() != 3) {
        cout << "[make_OPF] " << name << ": " << element->getInputPins()
             << "-phase element, not part of the three-phase OPF.\n";
        return false;
    }

    std::vector<Bus*> ends;
    for (Bus* b : element->getBuses())
        if (b->getBusName() != "gnd" && busName2Id_.count(b->getBusName())) ends.push_back(b);
    if (ends.size() == 2 && ends[0] == ends[1]) ends.pop_back();

    std::map<std::string, double> localParams;
    std::map<std::string, double>& params = paramsAt(element, global_params, localParams);   // bases of its own buses
    std::map<std::string, double> row;
    try {
        element->computePowerFlow(row, params);
    }
    catch (const std::exception& ex) {
        throw std::runtime_error("[make_OPF] " + name + ": " + ex.what());
    }
    if (row.count("open") && row["open"] != 0.0) {
        cout << "[make_OPF] " << name << " carries no current at the power-flow frequency (open); left out.\n";
        return false;
    }
    const std::complex<double> z(row["r"] * (dc ? dcLoopFactor(element) : 1.0), dc ? 0.0 : row["x"]);

    if (ends.size() == 2) {
        const std::string table = dc ? "branchDC" : "branchAC";
        const std::string r = std::to_string(data[table].size());
        if (dc) make_BranchDC(element, global_params, print_info);
        else make_BranchAC(element, global_params, print_info);
        auto& br = data[table][r];
        // make_Branch* takes the buses in connection order and may include "gnd": use the found ones.
        br["fbus"] = busName2Id_.at(ends[0]->getBusName());
        br["tbus"] = busName2Id_.at(ends[1]->getBusName());
        return true;
    }
    if (ends.size() == 1) {
        if (std::abs(z) < 1e-9)
            throw std::runtime_error("[make_OPF] " + name + " short-circuits bus " + ends[0]->getBusName() + " to ground.");
        const std::complex<double> y = 1.0 / z;   // pu
        const double base = global_params["baseMVA"];
        auto& bus = data[dc ? "busDC" : "busAC"][std::to_string(busName2Id_.at(ends[0]->getBusName()) - 1)];
        bus["Gs"] += y.real() * base;
        if (!dc) bus["Bs"] += y.imag() * base;
        return true;
    }
    cout << "[make_OPF] " << name << " is not connected to a bus of the OPF; left out.\n";
    return false;
}


/**
 * @brief Current limit of every converter of a built network from its own rating (column Imax, pu of the system base).
 *
 * The limit was 1.2 pu of the system base for every station: a station larger than baseMVA could not carry its own
 * power, and the result depended on the base. In this order:
 *  1. opf_info "Imax" (pu of the system base, as in a MatACDC case) is kept;
 *  2. the converter's own current limit (MMC control_options i_ref_max, peak phase current in A);
 *  3. 1.2 x the nominal apparent power sqrt(P^2 + Q^2) of the station; a station whose power is no set-point
 *     (DC voltage or droop control) carries the balance of its DC grid: at least the sum of |P| of the other
 *     stations of that grid;
 *  4. without any of these (all powers zero): 1.2 pu of the system base, as before.
 */
void PowerFlow::setConverterCurrentLimits(std::map<std::string, double>& global_params)
{
    if (!data.count("conv")) return;
    auto& conv = data["conv"];
    const double baseMVA = global_params["baseMVA"];
    const size_t n = conv.size();
    if (n == 0 || !(baseMVA > 0.0) || conv_point.size() != n) return;
    auto gridOf = [&](const std::map<std::string, double>& row) {
        const auto b = data["busDC"].find(std::to_string(static_cast<int>(row.at("busdc_i")) - 1));
        return b != data["busDC"].end() && b->second.count("grid") ? b->second.at("grid") : 0.0;
    };
    for (size_t k = 0; k < n; ++k) {
        auto& row = conv[std::to_string(k)];
        Element* element = conv_point[k];
        if (element->getOPFInfo().count("Imax")) continue;
        if (const auto* mmc = dynamic_cast<const MMC*>(element); mmc && mmc->controlOptions().i_ref_max > 0.0) {
            const double iBase = std::sqrt(2.0 / 3.0) * baseMVA * 1e6 / (row["basekVac"] * 1e3);   // peak phase, A
            row["Imax"] = mmc->controlOptions().i_ref_max / iBase;
            continue;
        }
        double s = std::hypot(row["P_g"], row["Q_g"]);   // MW, Mvar
        if (static_cast<int>(row["type_dc"]) != 1) {
            double others = 0.0;
            for (size_t j = 0; j < n; ++j)
                if (j != k && gridOf(conv[std::to_string(j)]) == gridOf(row)) others += std::abs(conv[std::to_string(j)]["P_g"]);
            s = std::max(s, others);
        }
        if (s > 0.0) row["Imax"] = 1.2 * s / baseMVA;
    }
}

void PowerFlow::make_AC_OPF(Network* net, std::map<std::string, double>& global_params,
    bool writeTxt, bool plotResult, bool print_info)
{
    make_OPF(net, global_params, false, writeTxt, plotResult, print_info, false);
}

void PowerFlow::make_OPF(Network* net, std::map<std::string, double>& global_params, bool vscControl,
    bool writeTxt, bool plotResult, bool print_info, bool include_dc, bool MISOCP)
{
    conv_point.clear();
    res_point_.clear();
    gen_point_.clear();
    busBaseKV_.clear();
    busBasesDiffer_ = false;
    opf_user_base_mva_ = global_params.count("baseMVA") ? global_params["baseMVA"] : 100.0;

    // Initialize specific elements of the data map
   
    data["source_type"]["matpower"]["0"] = 0;
    data["name"]["network"]["0"] = 0;
    data["source_version"]["0.0.0"]["0"] = 0;
    data["per_unit"]["true"]["0"] = 1;
    data["dcpol"]["2"]["0"] = 2;
    data["baseMVA"][std::to_string(static_cast<int>(opf_user_base_mva_))]["0"] = opf_user_base_mva_;


    // Initialize empty elements of the data map
    std::vector<std::string> keys = {
        "bus", "busdc", "shunt", "dcline", "storage", "switch",
        "load", "branch", "gen", "convdc", "res",
        // Canonical tables consumed below.  Initializing them explicitly is
        // required for component-built AC-only networks, where no DC/RES
        // element would otherwise create the corresponding map entry.
        "busAC", "branchAC", "genAC", "genCostAC", "resAC",
        "busDC", "branchDC", "conv"
    };

    for (const auto& key : keys) {
        data[key] = {}; // Empty structure for each
    }

    // Define and initialize data map

    cout << "\n[make_OPF] Start making OPF data...\n";

    std::vector<std::vector<std::string>> dict_ac;
    std::vector<std::vector<std::string>> dict_dc;

    std::vector<Bus*> acBuses, dcBuses;
    for (auto& kv : net->getBuses()) {
        Bus* b = kv.second;
        if (b->getBusName() == "gnd") continue;   // the ground node is not a bus of the power flow
        (b->getPinNumber() == 3 ? acBuses : dcBuses).push_back(b);
    }

    auto byName = [](Bus* a, Bus* b) { return a->getBusName() < b->getBusName(); };
    std::sort(acBuses.begin(), acBuses.end(), byName);
    std::sort(dcBuses.begin(), dcBuses.end(), byName);

    for (Bus* b : acBuses)
        addBusAC(dict_ac, b, global_params, print_info);

    if (include_dc) {
        for (Bus* b : dcBuses)
            addBusDC(dict_dc, b, global_params, print_info);
    }

	// Process elements: loads, generators, which contribute to the buses data    
    auto& elements = net->getElements();
    for (const auto& [element_name, element] : elements)
    {
        if (dynamic_cast<Load*>(element) || dynamic_cast<LoadPQ*>(element)) {
            make_Load(element, global_params, print_info, include_dc);
        }
        else if (dynamic_cast<Source_base*>(element) || dynamic_cast<Generator*>(element)) {
            // A source on a DC network (dc_source) is not an AC generator: the DC voltage of the OPF is
            // set by the converters' DC control, so the source is left out of the OPF tables.
            const std::string loc = element->getElementLocation();
            const bool ac = loc.size() >= 2 && std::toupper(static_cast<unsigned char>(loc[0])) == 'A'
                && std::toupper(static_cast<unsigned char>(loc[1])) == 'C';
            if (!ac) {
                // A DC voltage source fixes the voltage of its DC bus and absorbs or supplies any power
                // there (DC bus type -1); without the DC network in the OPF it is left out.
                auto* src = dynamic_cast<Source_base*>(element);
                Bus* dcBus = nullptr;
                for (Bus* b : element->getBuses())
                    if (b->getBusName() != "gnd" && b->getPinNumber() != 3) dcBus = b;
                auto idIt = dcBus ? busName2Id_.find(dcBus->getBusName()) : busName2Id_.end();
                if (include_dc && src && idIt != busName2Id_.end()) {
                    auto& row = data["busDC"][std::to_string(idIt->second - 1)];
                    row["type"] = -1.0;   // marker, not a bus index (CSV bus_dc files keep the AC bus there)
                    row["Vm"] = std::abs(src->getVspan()) / 1e3 / busBaseKV(element, false, global_params);
                    // The source voltage is imposed, so the bus limits must contain it (a case without
                    // simulation.dc_nominal_voltage has a 400 kV base).
                    row["Vmax"] = std::max(row["Vmax"], row["Vm"]);
                    row["Vmin"] = std::min(row["Vmin"], row["Vm"]);
                    cout << "[make_OPF] " << element_name << ": DC voltage source, DC bus "
                         << dcBus->getBusName() << " at " << row["Vm"] << " pu.\n";
                } else {
                    cout << "[make_OPF] " << element_name << " (location " << loc
                         << ") is not on an AC network; left out of the OPF.\n";
                }
                continue;
            }
            make_Generator(element, global_params, print_info);
        }
        else if (dynamic_cast<PVplant*>(element) ||
            dynamic_cast<WT3plant*>(element) ||
            dynamic_cast<WT4plant*>(element)) {
            make_RES(element, global_params, print_info);
        }
    }

	// Process branches: AC and DC branches, i.e., transmission lines, impedances, etc.
    for (const auto& [element_name, element] : elements)
    {
        const bool passive = dynamic_cast<Impedance_base*>(element) || dynamic_cast<Switch*>(element);
        const bool transformer = dynamic_cast<Transformer_base*>(element) != nullptr;
        const bool ohl = dynamic_cast<Overhead_Line*>(element) != nullptr;
        const bool cable = dynamic_cast<Cable*>(element) != nullptr;
        const bool tline = dynamic_cast<TransmissionLine*>(element) != nullptr;

        if (passive) {
            make_Passive(element, global_params, include_dc, print_info);
        }
        else if (transformer || ((ohl || cable || tline) && locationIsAc(element))) {
            make_BranchAC(element, global_params, print_info);
        }
        else if (include_dc && (ohl || cable || tline) && locationIsDc(element)) {
            make_BranchDC(element, global_params, print_info);
        }
        else if (include_dc && dynamic_cast<Converter*>(element)) {
            make_Converter(element, global_params, print_info);
        }
        else if (!include_dc && (((ohl || cable || tline) && locationIsDc(element)) || dynamic_cast<Converter*>(element))) {
            cout << "[make_OPF] " << element_name << ": DC side not in this OPF (include_dc false); left out.\n";
        }
        else if (!(dynamic_cast<Load*>(element) || dynamic_cast<LoadPQ*>(element)
            || dynamic_cast<Source_base*>(element) || dynamic_cast<Generator*>(element)
            || dynamic_cast<RES_base*>(element))) {
            cout << "[make_OPF] " << element_name << ": element type not represented in the OPF; left out.\n";
        }
    }

    // An AC source stays a generator at its terminal bus. Its source impedance was a lossless radial branch
    // (x = Zsrc / Zbase, r = 0) to an extra bus before: a lossless branch is not exact in the cone relaxation (it
    // produced Mvar that no reactance consumes, 54.75 Mvar in opf_pv). The internal EMF is recovered after the solve.

    ensureRESGen(data);
    setConverterCurrentLimits(global_params);

	cout << "[make_OPF] Finished processing elements.\n";

    /* 2. Transform to Eigen::MatrixXd */
        // Initialize specific elements of the data map
    MatrixXd busDC = map2dense(data.at("busDC"),
        { "bus_i","type","Pd","Qd","Gs","Bs","area",
          "Vm","Va","baseKV","zone","Vmax","Vmin" });


    MatrixXd branchDC = map2dense(data.at("branchDC"),
        { "fbus","tbus","r","x","b","rateA","rateB",
          "rateC","ratio","angle","status","angmin","angmax" });

    MatrixXd convDC = map2dense(data.at("conv"),
        { "busdc_i","busac_i","gridac","type_dc","type_ac",
          "P_g","Q_g","Vtar",
          "rtf","xtf","bf","rc","xc",
          "basekVac","Vmmax","Vmmin","Imax","status",
          "LossA","LossB","LossCrec","LossCinv",
          "droop","Pdcset","Vdcset","dvdcset",
          "Pacmax","Pacmin","Qacmax","Qacmin","m_max" });

    // The OPF model couples converter row i to DC bus i (pn_dc(i), vn2_dc(i)).
    // Elements come from an unordered_map, so re-order by BUSDC_I and keep
    // conv_point in the same order before write-back.
    if (convDC.rows() > 1
        && static_cast<size_t>(convDC.rows()) == conv_point.size()) {
        std::vector<int> order(static_cast<size_t>(convDC.rows()));
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return convDC(a, 0) < convDC(b, 0);
        });
        const MatrixXd convUnsorted = convDC;
        const std::vector<Element*> pts = conv_point;
        for (int i = 0; i < convDC.rows(); ++i) {
            convDC.row(i) = convUnsorted.row(order[static_cast<size_t>(i)]);
            conv_point[static_cast<size_t>(i)] = pts[static_cast<size_t>(order[static_cast<size_t>(i)])];
        }
    }

    MatrixXd busAC = map2dense(data.at("busAC"),
        { "bus_i","type","Pd","Qd",
          "Gs","Bs","area","Vm","Va",
          "baseKV","zone","Vmax","Vmin","grid" });

    MatrixXd branchAC = map2dense(data.at("branchAC"),
        { "fbus","tbus","r","x","b","rateA","rateB","rateC",
          "ratio","angle","status","angmin","angmax","grid" });

    MatrixXd genAC = map2dense(data.at("genAC"),
        { "bus","Pg","Qg","Qmax","Qmin","Vg","mBase","status",
          "Pmax","Pmin","Pc1","Pc2","Qc1min","Qc1max",
          "Qc2min","Qc2max","ramp_agc","ramp_10","ramp_30",
          "ramp_q","apf","grid" });

    MatrixXd gencostAC = map2dense(data.at("genCostAC"),
        { "model","startup","shutdown","n","c2","c1","c0","grid" });


    reNumberBusAC(busAC, branchAC, genAC, gencostAC, convDC);

    Eigen::MatrixXd resAC;
    if (data.find("resAC") != data.end()) {
        resAC = map2dense(data.at("resAC"),
            { "bus","Presmax","Sresmax","model","startup","shutdown","n","c2","c1","c0","vm","grid" });
    }
    else {
        // fallback to default
        //resAC = Eigen::MatrixXd::Zero(1, 12);
        //resAC(0, 11) = 1;
        //resAC(0, 0) = 1;
    }

    cout << "[make_OPF] Finished making OPF data.\n";

    /* 3. Put inside unordered_map<string, MatrixXd> */
    std::unordered_map<std::string, MatrixXd> dataOPF;
    dataOPF["busDC"] = std::move(busDC);
    dataOPF["branchDC"] = std::move(branchDC);
    dataOPF["converter"] = std::move(convDC);

    dataOPF["busAC"] = std::move(busAC);
    dataOPF["branchAC"] = std::move(branchAC);
    dataOPF["generator"] = std::move(genAC);
    dataOPF["gencost"] = std::move(gencostAC);
    dataOPF["res"] = std::move(resAC);

	cout << "[make_OPF] Finished transforming data to Eigen::MatrixXd.\n";

    solve_opf("", "", &dataOPF, vscControl, writeTxt, plotResult, print_info, MISOCP);

    // AC sources: internal EMF V_int = V_t + Z I with I = conj(S / V_t) (S the source output at its terminal) and
    // the power at the EMF S_int = S + Z |I|^2. Z is the source impedance Zsrc, a series resistance in every other
    // model of the AC source (MNA stamp, compute_y_parameters); the OPF took it as a reactance before. The angle
    // reference of a grid whose reference bus is an AC source terminal is moved to the EMF, as before (the source
    // behind its impedance was the reference): the angles handed to the devices below are referred to the EMF;
    // the printed OPF tables keep the terminal as reference.
    if (opf_solved_ && !gen_point_.empty()) {
        for (int ng = 0; ng < static_cast<int>(gen_source_row_.size()); ++ng) {
            if (ng >= static_cast<int>(pgen_ac_k.size()) || ng >= static_cast<int>(qgen_ac_k.size())
                || ng >= static_cast<int>(vn2_ac_k.size()) || ng >= static_cast<int>(theta_ac_k.size())
                || ng >= static_cast<int>(generator_ac.size()) || ng >= static_cast<int>(IDtoCountmap.size()))
                continue;
            const int refRow = ng < static_cast<int>(refBus_ac_.size()) ? refBus_ac_[static_cast<size_t>(ng)] : -1;
            bool shifted = false;
            for (int i = 0; i < static_cast<int>(gen_source_row_[ng].size()); ++i) {
                const int row = gen_source_row_[ng][i];
                if (row < 0 || row >= static_cast<int>(gen_point_.size())) continue;
                auto* src = dynamic_cast<AC_source*>(gen_point_[row]);
                if (!src || i >= pgen_ac_k[ng].size() || i >= qgen_ac_k[ng].size() || i >= generator_ac[ng].rows()) continue;
                const int slot = static_cast<int>(generator_ac[ng](i, 0)) - 1;
                if (slot < 0 || slot >= IDtoCountmap[ng].size()) continue;
                const int bus_row = IDtoCountmap[ng](slot);
                if (bus_row < 0 || bus_row >= vn2_ac_k[ng].size() || bus_row >= theta_ac_k[ng].size()) continue;
                const double v_pu = std::sqrt(std::max(0.0, vn2_ac_k[ng](bus_row)));
                if (v_pu <= 1e-9 || !std::isfinite(theta_ac_k[ng](bus_row))) continue;
                const double kvSrc = busBaseKV(src, true, global_params);
                const std::complex<double> z_pu(src->getZsrc() / (kvSrc * kvSrc / global_params["baseMVA"]), 0.0);
                const std::complex<double> Vt = std::polar(v_pu, theta_ac_k[ng](bus_row));
                const std::complex<double> S(pgen_ac_k[ng](i), qgen_ac_k[ng](i));
                const std::complex<double> I = std::conj(S / Vt);
                const std::complex<double> Vint = Vt + z_pu * I;
                const std::complex<double> Sint = S + z_pu * std::norm(I);
                const double st = generator_ac[ng](i, 7);
                std::cout << "[make_OPF] AC source " << src->getElementSymbol() << ": internal EMF " << std::abs(Vint)
                          << " pu / " << std::arg(Vint) * 180.0 / M_PI << " deg (terminal " << v_pu << " pu / "
                          << theta_ac_k[ng](bus_row) * 180.0 / M_PI << " deg), at the EMF " << Sint.real() * baseMVA_ac
                          << " MW / " << Sint.imag() * baseMVA_ac << " Mvar (terminal " << S.real() * baseMVA_ac
                          << " MW / " << S.imag() * baseMVA_ac << " Mvar).\n";
                // The P and Q limits of the source are applied at its terminal; the EMF adds Z |I|^2.
                if (Sint.real() > generator_ac[ng](i, 8) * st / baseMVA_ac + 1e-6 || Sint.real() < generator_ac[ng](i, 9) * st / baseMVA_ac - 1e-6
                    || Sint.imag() > generator_ac[ng](i, 3) * st / baseMVA_ac + 1e-6 || Sint.imag() < generator_ac[ng](i, 4) * st / baseMVA_ac - 1e-6)
                    std::cerr << "[WARN] OPF: AC source " << src->getElementSymbol() << ": at the internal EMF "
                              << Sint.real() * baseMVA_ac << " MW / " << Sint.imag() * baseMVA_ac
                              << " Mvar is outside its P or Q limits (the OPF applies them at the terminal).\n";
                if (!shifted && bus_row == refRow) {
                    const double delta = std::arg(Vint);   // EMF angle; after the shift the EMF is at 0
                    theta_ac_k[ng].array() -= delta;
                    for (int k = 0; k < nconvs_dc && k < theta_s_k.size() && k < conv_dc.rows(); ++k)
                        if (static_cast<int>(conv_dc(k, 2)) == ng + 1) {
                            theta_s_k(k) -= delta;
                            if (k < theta_c_k.size()) theta_c_k(k) -= delta;
                        }
                    shifted = true;
                }
            }
        }
    }

    // Update each converter (MMC, 2LC) with the OPF results
    if (!conv_point.empty() && opf_solved_
        && nconvs_dc > 0
        && static_cast<int>(conv_point.size()) == nconvs_dc
        && conv_dc.rows() == nconvs_dc
        && v2s_dc_k.size() == nconvs_dc
        && ps_dc_k.size() == nconvs_dc
        && qs_dc_k.size() == nconvs_dc
        && theta_s_k.size() == nconvs_dc
        && vn2_dc_k.size() > 0
        && pn_dc_k.size() == vn2_dc_k.size()) {
        std::cout << "\n=== Updating " << conv_point.size()
            << " MMC elements with OPF results ===" << std::endl;

        for (size_t k = 0; k < conv_point.size(); ++k) {
            Element* elem = conv_point[k];
            if (!elem) continue;

            const int dc_bus_idx = static_cast<int>(conv_dc(k, 0)) - 1;
            if (dc_bus_idx < 0 || dc_bus_idx >= vn2_dc_k.size()) {
                std::cerr << "[make_OPF] Skip converter update: invalid DC bus index "
                    << dc_bus_idx << " for converter " << k << std::endl;
                continue;
            }

            // MatACDC OPF injections (ps, qs, pn) use network-injection signs:
            // inverter: ps,pn ≤ 0 (power into AC network / out of DC network).
            // MMC machine: Pac>0 AC export, Pdc>0 DC import, Qac report Park
            // Q = 1.5(Vd Iq − Vq Id), vq = −Vm sin θ. Bridge: Pac = -ps, Qac = -qs, Pdc = -pn.
            const double Pac_MW = -ps_dc_k(k) * baseMW_dc;
            const double Qac_MVar = -qs_dc_k(k) * baseMW_dc;
            // AC filter-bus voltage / angle from OPF (v2s in pu^2 of the base of the converter's AC bus, LL-RMS,
            // theta_s in rad). MMC V_m is peak phase: Vpeak = Vll_rms * sqrt(2/3).
            const double Vll_rms_V = std::sqrt(std::max(0.0, v2s_dc_k(static_cast<Eigen::Index>(k))))
                * busBaseKV(elem, true, global_params) * 1e3;
            const double Vm_V = Vll_rms_V * std::sqrt(2.0 / 3.0);
            // theta_s_k is reconstructed with atan2 (radians), not degrees.
            const double theta_rad = theta_s_k(static_cast<Eigen::Index>(k));
            // DC bus-indexed OPF quantities
            const double Vdc_kV = std::sqrt(std::max(0.0, vn2_dc_k(dc_bus_idx))) * busBaseKV(elem, false, global_params);
            const double Pdc_MW = -(k < pcv_dc_k.size() ? pcv_dc_k(k) : pn_dc_k(dc_bus_idx)) * baseMW_dc;

            const double Pac_W = Pac_MW * 1e6;
            const double Qac_Var = Qac_MVar * 1e6;
            const double Vdc_V = Vdc_kV * 1e3;
            const double Pdc_W = Pdc_MW * 1e6;

            elem->update_operating_point(Vm_V, theta_rad, Pac_W, Qac_Var, Vdc_V, Pdc_W);

            auto* conv = dynamic_cast<Converter*>(elem);
            if (!conv) continue;
            auto* mmc = dynamic_cast<MMC*>(elem);

            try {
                conv->solveEquilibrium();
                conv->computeABCD();
            }
            catch (const std::exception& e) {
                // the converter would keep its previous equilibrium and linearization: results after it are wrong
                throw std::runtime_error("[make_OPF] converter equilibrium failed at the OPF operating point for "
                    + elem->getElementSymbol() + ": " + e.what());
            }

            if (print_info) {
                const double theta_deg = theta_rad * 180.0 / M_PI;
                std::cout << (mmc ? "[Updated MMC] " : "[Updated converter] ") << elem->getElementSymbol()
                    << " | Vm=" << Vm_V / 1e3 << " kVpk, theta=" << theta_deg
                    << " deg, Pac=" << Pac_MW << " MW, Qac=" << Qac_MVar
                    << " MVar, Vdc=" << Vdc_kV << " kV, Pdc=" << Pdc_MW
                    << " MW" << std::endl;
                const Eigen::VectorXd x_eq = conv->getEquilibriumState();
                std::cout << "Equilibrium state:\n" << x_eq.tail(std::min<Eigen::Index>(12, x_eq.size())).transpose() << "\n";
                conv->dumpLinearizationOp(elem->getElementSymbol());
            }
        }
    }
    else if (!conv_point.empty() && !opf_solved_) {
        std::cerr << "[make_OPF] OPF did not succeed; skipping converter updates.\n";
    }

    // DC constant-power loads: the operating voltage of their circuit model is the DC voltage of their bus.
    if (opf_solved_ && include_dc && vn2_dc_k.size() > 0) {
        for (const auto& [name, element] : net->getElements()) {
            auto* cpl = dynamic_cast<LoadPQ*>(element);
            if (!cpl || !cpl->onDcNetwork()) continue;
            for (Bus* b : element->getBuses()) {
                if (b->getBusName() == "gnd" || !busName2Id_.count(b->getBusName())) continue;
                const int idx = busName2Id_.at(b->getBusName()) - 1;
                if (idx < 0 || idx >= vn2_dc_k.size()) continue;
                const double v = std::sqrt(std::max(0.0, vn2_dc_k(idx))) * busBaseKV(element, false, global_params) * 1e3;
                if (v > 0.0) {
                    cpl->setDcOperatingVoltage(v);
                    std::cout << "[make_OPF] " << name << ": constant-power load at " << v / 1e3
                        << " kV (g = " << cpl->dcConductance() << " S).\n";
                }
            }
        }
    }

    // Synchronous generators: operating point (terminal voltage, angle, P, Q) from the OPF.
    if (opf_solved_ && !gen_point_.empty()) {
        for (int ng = 0; ng < static_cast<int>(gen_source_row_.size()); ++ng) {
            if (ng >= static_cast<int>(pgen_ac_k.size()) || ng >= static_cast<int>(qgen_ac_k.size())
                || ng >= static_cast<int>(vn2_ac_k.size()) || ng >= static_cast<int>(theta_ac_k.size())
                || ng >= static_cast<int>(generator_ac.size()) || ng >= static_cast<int>(IDtoCountmap.size()))
                continue;
            for (int i = 0; i < static_cast<int>(gen_source_row_[ng].size()); ++i) {
                const int row = gen_source_row_[ng][i];
                if (row < 0 || row >= static_cast<int>(gen_point_.size())) continue;
                auto* sg = dynamic_cast<Generator*>(gen_point_[row]);
                if (!sg || i >= pgen_ac_k[ng].size() || i >= generator_ac[ng].rows()) continue;
                const int slot = static_cast<int>(generator_ac[ng](i, 0)) - 1;
                if (slot < 0 || slot >= IDtoCountmap[ng].size()) continue;
                const int bus_row = IDtoCountmap[ng](slot);
                if (bus_row < 0 || bus_row >= vn2_ac_k[ng].size() || bus_row >= theta_ac_k[ng].size()) continue;
                const double v_pu = std::sqrt(std::max(0.0, vn2_ac_k[ng](bus_row)));
                const double Vm_V = v_pu * busBaseKV(sg, true, global_params) * 1e3 * std::sqrt(2.0 / 3.0);
                const double P_W = pgen_ac_k[ng](i) * baseMVA_ac * 1e6;
                const double Q_var = qgen_ac_k[ng](i) * baseMVA_ac * 1e6;
                // bus voltage -> machine terminal (unit transformer, "ideal_transformer")
                sg->update_operating_point(Vm_V / sg->voltageRatio(), theta_ac_k[ng](bus_row), P_W / sg->units(), Q_var / sg->units(), 0.0, 0.0);
                try {
                    sg->solveEquilibrium();
                    sg->computeABCD();
                }
                catch (const std::exception& ex) {
                    // The machine would keep its previous equilibrium and linearization, which do not belong to
                    // this operating point: every result after it would be wrong.
                    throw std::runtime_error("[make_OPF] generator equilibrium failed at the OPF operating point for "
                        + sg->getElementSymbol() + ": " + ex.what());
                }
                if (print_info)
                    std::cout << "[Updated SG] " << sg->getElementSymbol() << " | V=" << v_pu << " pu, theta="
                              << theta_ac_k[ng](bus_row) * 180.0 / M_PI << " deg, P=" << P_W / 1e6 << " MW, Q="
                              << Q_var / 1e6 << " MVAr, Efd=" << sg->fieldVoltage() << " pu\n";
            }
        }
    }

    if (opf_solved_ && !res_point_.empty()) {
        std::cout << "\n=== Updating " << res_point_.size()
            << " RES rows with OPF results ===" << std::endl;
        for (int ng = 0; ng < static_cast<int>(res_source_row_.size()); ++ng) {
            if (ng >= static_cast<int>(pres_ac_k.size()) || ng >= static_cast<int>(qres_ac_k.size())
                || ng >= static_cast<int>(vn2_ac_k.size()) || ng >= static_cast<int>(theta_ac_k.size())
                || ng >= static_cast<int>(res_ac.size()) || ng >= static_cast<int>(IDtoCountmap.size()))
                continue;
            for (int i = 0; i < static_cast<int>(res_source_row_[ng].size()); ++i) {
                const int source = res_source_row_[ng][i];
                if (source < 0 || source >= static_cast<int>(res_point_.size()))
                    continue;
                if (i >= pres_ac_k[ng].size() || i >= qres_ac_k[ng].size() || i >= res_ac[ng].rows())
                    continue;
                const int bus_id = static_cast<int>(res_ac[ng](i, 0));
                const int slot = bus_id - 1;
                if (slot < 0 || slot >= IDtoCountmap[ng].size())
                    continue;
                const int bus_row = IDtoCountmap[ng](slot);
                if (bus_row < 0 || bus_row >= vn2_ac_k[ng].size() || bus_row >= theta_ac_k[ng].size())
                    continue;

                const double v_pu = std::sqrt(std::max(0.0, vn2_ac_k[ng](bus_row)));
                const double theta_rad = theta_ac_k[ng](bus_row);
                const double Pac_W = pres_ac_k[ng](i) * baseMVA_ac * 1e6;
                const double Qac_Var = qres_ac_k[ng](i) * baseMVA_ac * 1e6;

                const auto& plants = res_point_[source];
                double rated_sum = 0.0;
                std::vector<double> rated(plants.size(), 0.0);
                for (size_t e = 0; e < plants.size(); ++e) {
                    if (auto* pv = dynamic_cast<PVplant*>(plants[e]))
                        rated[e] = std::abs(pv->ratedPower());
                    else if (auto* wt3_plant = dynamic_cast<WT3plant*>(plants[e]))
                        rated[e] = std::abs(wt3_plant->ratedPower());
                    else if (auto* wt4_plant = dynamic_cast<WT4plant*>(plants[e]))
                        rated[e] = std::abs(wt4_plant->ratedPower());
                    if (auto* rb = dynamic_cast<RES_base*>(plants[e])) rated[e] *= rb->units();
                    rated_sum += rated[e];
                }
                for (size_t e = 0; e < plants.size(); ++e) {
                    Element* plant = plants[e];
                    if (!plant) continue;
                    const double share = (rated_sum > 0.0) ? rated[e] / rated_sum
                        : 1.0 / static_cast<double>(plants.size());
                    // The OPF voltage is per-unit on the base of the plant's bus. A PV plant is built
                    // at its own line voltage, so scale that nominal peak by v_pu.
                    double Vm_V = v_pu * busBaseKV(plant, true, global_params) * 1e3 * std::sqrt(2.0 / 3.0);
                    // With "ideal_transformer" the unit transformer ratio refers the bus voltage to the unit.
                    auto* res_ratio = dynamic_cast<RES_base*>(plant);
                    if (res_ratio && res_ratio->gridVoltage() > 0.0)
                        Vm_V /= res_ratio->voltageRatio();
                    else if (auto* pv_nom = dynamic_cast<PVplant*>(plant))
                        Vm_V = pv_nom->nominalPeakVoltage() * v_pu;
                    else if (auto* wt4_nom = dynamic_cast<WT4plant*>(plant))
                        Vm_V = wt4_nom->nominalPeakVoltage() * v_pu;
                    else if (auto* wt3_nom = dynamic_cast<WT3plant*>(plant))
                        Vm_V = wt3_nom->nominalPeakVoltage() * v_pu;
                    const double nUnits = dynamic_cast<RES_base*>(plant) ? dynamic_cast<RES_base*>(plant)->units() : 1.0;
                    plant->update_operating_point(Vm_V, theta_rad, Pac_W * share / nUnits, Qac_Var * share / nUnits, 0.0, 0.0);
                    auto* pv = dynamic_cast<PVplant*>(plant);
                    auto* wt4_plant = dynamic_cast<WT4plant*>(plant);
                    auto* wt3_plant = dynamic_cast<WT3plant*>(plant);
                    if (!pv && !wt4_plant && !wt3_plant) continue;
                    try {
                        // WT3 too: its update_operating_point only stores the new references; without the
                        // re-solve the plant kept the equilibrium of its input data.
                        if (pv) { pv->solveEquilibrium(); pv->computeABCD(); }
                        else if (wt4_plant) { wt4_plant->solveEquilibrium(); wt4_plant->computeABCD(); }
                        else { wt3_plant->solveEquilibrium(); wt3_plant->computeABCD(); }
                    }
                    catch (const std::exception& ex) {
                        // the plant would keep its previous equilibrium and linearization: results after it are wrong
                        throw std::runtime_error("[make_OPF] plant equilibrium failed at the OPF operating point for "
                            + plant->getElementSymbol() + ": " + ex.what());
                    }
                    if (print_info) {
                        const double theta_deg = theta_rad * 180.0 / M_PI;
                        std::cout << "[Updated PV] " << plant->getElementSymbol()
                            << " | Vm=" << Vm_V << " Vpk, theta=" << theta_deg
                            << " deg, P=" << Pac_W * share / 1e6
                            << " MW, Q=" << Qac_Var * share / 1e6 << " MVAr" << std::endl;
                    }
                }
            }
        }
    }

}

/// ========================================== debug start
/**
 * @brief Renumber AC buses within each grid and update associated data tables.
 *
 * This function renumbers the AC bus indices independently for each grid area
 * so that the bus numbering becomes continuous and starts from one.
 *
 * A mapping from the original bus indices to the new local indices is first
 * constructed for every grid. The mapping is then applied consistently to all
 * related data structures, including:
 * - `busAC` (bus indices),
 * - `branchAC` (from-bus and to-bus indices),
 * - `genAC` (generator connection buses), and
 * - `convDC` (AC-side converter connection buses).
 *
 * This preprocessing step ensures that each AC subsystem has contiguous local
 * bus numbering, which simplifies subsequent OPF model construction and matrix
 * indexing operations.
 *
 * @param busAC       Matrix containing AC bus data.
 * @param branchAC    Matrix containing AC branch data.
 * @param genAC       Matrix containing AC generator data.
 * @param gencostAC   Matrix containing AC generator cost data (kept for interface consistency).
 * @param convDC      Matrix containing converter data whose AC-side bus indices
 *                    need to be updated.
 */
static void reNumberBusAC(
    Eigen::MatrixXd& busAC,
    Eigen::MatrixXd& branchAC,
    Eigen::MatrixXd& genAC,
    Eigen::MatrixXd& gencostAC,
    Eigen::MatrixXd& convDC)  
{
    std::unordered_map<int, std::unordered_map<int, int>> newIds; 
    std::unordered_map<int, int> counters; 

    for (int i = 0; i < busAC.rows(); ++i) {
        int old_id = static_cast<int>(busAC(i, 0));
        int region = static_cast<int>(busAC(i, busAC.cols() - 1));
        int new_id = ++counters[region];
        newIds[region][old_id] = new_id;
    }

    for (int i = 0; i < busAC.rows(); ++i) {
        int old_id = static_cast<int>(busAC(i, 0));
        int region = static_cast<int>(busAC(i, busAC.cols() - 1));
        busAC(i, 0) = newIds[region][old_id];
    }

    for (int i = 0; i < branchAC.rows(); ++i) {
        int fbus = static_cast<int>(branchAC(i, 0));
        int tbus = static_cast<int>(branchAC(i, 1));
        int region = static_cast<int>(branchAC(i, branchAC.cols() - 1));
        if (newIds.count(region) && newIds[region].count(fbus))
            branchAC(i, 0) = newIds[region][fbus];
        if (newIds.count(region) && newIds[region].count(tbus))
            branchAC(i, 1) = newIds[region][tbus];
    }

    for (int i = 0; i < genAC.rows(); ++i) {
        int bus = static_cast<int>(genAC(i, 0));
        int region = static_cast<int>(genAC(i, genAC.cols() - 1));
        if (newIds.count(region) && newIds[region].count(bus))
            genAC(i, 0) = newIds[region][bus];
    }

    for (int i = 0; i < convDC.rows(); ++i) {
        int oldBusAC = static_cast<int>(convDC(i, 1));  
        int region = static_cast<int>(convDC(i, 2));  
        if (newIds.count(region) && newIds[region].count(oldBusAC)) {
            convDC(i, 1) = newIds[region][oldBusAC];
        }

    }

}

/**
 * @brief Ensure the existence of at least one generator for OPF formulation.
 *
 * This function checks whether the AC generator dataset (`data["genAC"]`)
 * is empty. If no generator exists but renewable energy source (RES)
 * information is available in `data["resAC"]`, a virtual zero-output
 * generator is automatically created at the first RES-connected bus.
 *
 * The virtual generator is introduced solely to satisfy the structural
 * requirements of the OPF formulation, which assumes the existence of at
 * least one generator and one reference (slack) bus. The generated unit
 * has zero active and reactive power capability and zero generation cost,
 * and therefore does not participate in the optimization dispatch.
 *
 * The corresponding RES-connected bus is assigned as the slack bus
 * (`type = 3`), and a matching zero-cost entry is added to
 * `data["genCostAC"]`.
 *
 * @param data  Nested map containing AC network, generator, and RES data.
 *
 * @throw std::runtime_error If neither generators nor RES units exist in the
 *                           network.
 * @throw std::runtime_error If the RES-connected bus cannot be found in
 *                           `data["busAC"]`.
 */
static void ensureRESGen(
    std::map<std::string,
    std::map<std::string, std::map<std::string, double>>>& data)
{
    if (!data["genAC"].empty()) return;

    if (data["resAC"].empty())
        throw std::runtime_error("the OPF needs an AC source, a generator or a renewable plant in the AC network "
            "(none found: a device-only case has no power flow).");

    const auto& resRow = data["resAC"].begin()->second;

    int bus_id = static_cast<int>(resRow.at("bus"));
    int grid_id = static_cast<int>(resRow.at("grid"));

    std::string bus_row_key = std::to_string(bus_id - 1);
    if (!data["busAC"].count(bus_row_key))
        throw std::runtime_error("[ensureRESGen] RES-connected bus not found in busAC.");

    auto& busRow = data["busAC"][bus_row_key];
    busRow["type"] = 3.0;

    auto& gRow = data["genAC"]["0"];
    gRow["bus"] = bus_id;
    gRow["Pg"] = 0.0;
    gRow["Qg"] = 0.0;
    gRow["Qmax"] = 0.0;
    gRow["Qmin"] = 0.0;
    gRow["Vg"] = 1.0;
    gRow["mBase"] = 100.0;
    gRow["status"] = 1.0;
    gRow["Pmax"] = 0.0;
    gRow["Pmin"] = 0.0;
    gRow["Pc1"] = 0.0;
    gRow["Pc2"] = 0.0;
    gRow["Qc1min"] = 0.0;
    gRow["Qc1max"] = 0.0;
    gRow["Qc2min"] = 0.0;
    gRow["Qc2max"] = 0.0;
    gRow["ramp_agc"] = 0.0;
    gRow["ramp_10"] = 0.0;
    gRow["ramp_30"] = 0.0;
    gRow["ramp_q"] = 0.0;
    gRow["apf"] = 0.0;
    gRow["grid"] = grid_id;

    auto& cRow = data["genCostAC"]["0"];
    cRow["model"] = 2.0;
    cRow["startup"] = 0.0;
    cRow["shutdown"] = 0.0;
    cRow["n"] = 3.0;
    cRow["c2"] = 0.0;
    cRow["c1"] = 0.0;
    cRow["c0"] = 0.0;
    cRow["grid"] = grid_id;

    std::cout << "[ensureRESGen] Added a zero-output virtual generator at RES bus "
        << bus_id << " in grid " << grid_id << ".\n";
}


/// ========================================== debug end
/**
 * @brief Load and preprocess AC network parameters for OPF formulation.
 *
 * This function loads AC-side network data either from a predefined AC test
 * case or from an externally constructed OPF data map. The loaded data include
 * AC bus, branch, generator, generator cost, and renewable energy source (RES)
 * information.
 *
 * After loading the data, the function identifies the number of AC grids based
 * on the grid identifier stored in the bus data. It then partitions the full
 * AC network dataset into individual AC subsystems and initializes the
 * corresponding member variables used by the OPF model.
 *
 * For each AC grid, the function extracts local buses, branches, generators,
 * generation costs, RES units, active/reactive loads, branch terminal indices,
 * reference bus information, and bus-index mapping. It also builds the AC bus
 * admittance matrix and stores its real and imaginary parts for later use in
 * the OPF constraints.
 *
 * @param acgrid_name  Name of the predefined AC grid case to be loaded when
 *                     `dataOPF` is empty.
 * @param dataOPF      Optional OPF input data map. If non-empty, AC data are
 *                     loaded directly from this map instead of external files.
 *
 * @note The function assumes that the last column of `busAC` and `branchAC`
 *       stores the AC grid identifier, that column 21 of `genAC` stores the
 *       generator grid identifier, and that column 11 of `resAC` stores the
 *       RES grid identifier.
 *
 * @note AC load values and RES capacities are normalized by `baseMVA_ac`.
 */

void PowerFlow::load_params_ac(const std::string& acgrid_name, const std::unordered_map<std::string, Eigen::MatrixXd>& dataOPF) {
    // Load AC data
    if (dataOPF.empty()) {
        // From file
        network_ac = create_ac(acgrid_name);
        baseMVA_ac = network_ac["baseMVA"](0, 0);
        bus_entire_ac = network_ac["bus"];
        branch_entire_ac = network_ac["branch"];
        gen_entire_ac = network_ac["generator"];
        gencost_entire_ac = network_ac["gencost"];
        res_entire_ac = network_ac["res"];
    }
    else {
        // From OPF input map
        baseMVA_ac = opf_user_base_mva_;
        bus_entire_ac = dataOPF.at("busAC");
        branch_entire_ac = dataOPF.at("branchAC");
        gen_entire_ac = dataOPF.at("generator");
        gencost_entire_ac = dataOPF.at("gencost");
        res_entire_ac = dataOPF.at("res");
    }
    // An empty RES file reads as one zero entry: no RES (the filters below index column 11, which a matrix
    // with fewer columns does not have).
    if (res_entire_ac.cols() < 12)
        res_entire_ac.resize(0, 12);



    std::set<int> unique_areas;
    for (int i = 0; i < bus_entire_ac.rows(); ++i) {
        unique_areas.insert(static_cast<int>(bus_entire_ac(i, 13)));
    }
    ngrids = static_cast<int>(unique_areas.size());

    // Resize containers
    bus_ac.resize(ngrids);
    branch_ac.resize(ngrids);
    generator_ac.resize(ngrids);
    gencost_ac.resize(ngrids);
    res_ac.resize(ngrids);
    res_source_row_.assign(ngrids, {});
    gen_source_row_.assign(ngrids, {});
    pd_ac.resize(ngrids);
    qd_ac.resize(ngrids);
    sres_ac.resize(ngrids);
    nbuses_ac.resize(ngrids);
    nbranches_ac.resize(ngrids);
    ngens_ac.resize(ngrids);
    nress_ac.resize(ngrids);
    GG_ac.resize(ngrids);
    BB_ac.resize(ngrids);
    fbus_ac.resize(ngrids);
    tbus_ac.resize(ngrids);
    GG_ft_ac.resize(ngrids);
    BB_ft_ac.resize(ngrids);
    GG_tf_ac.resize(ngrids);
    BB_tf_ac.resize(ngrids);
    IDtoCountmap.resize(ngrids);
    refbuscount_ac.resize(ngrids, -1);
    recRef.resize(ngrids);

    // Partition per grid
    for (int ng = 0; ng < ngrids; ++ng) {
        std::vector<int> bus_rows, branch_rows, gen_rows, gencost_rows, res_rows;

        // Filter buses
        for (int i = 0; i < bus_entire_ac.rows(); ++i) {
            if (static_cast<int>(bus_entire_ac(i, 13)) == ng + 1)
                bus_rows.push_back(i);
        }
        bus_ac[ng].resize(bus_rows.size(), bus_entire_ac.cols());
        for (size_t i = 0; i < bus_rows.size(); ++i)
            bus_ac[ng].row(i) = bus_entire_ac.row(bus_rows[i]);

        // Filter branches
        for (int i = 0; i < branch_entire_ac.rows(); ++i) {
            if (static_cast<int>(branch_entire_ac(i, 13)) == ng + 1)
                branch_rows.push_back(i);
        }
        branch_ac[ng].resize(branch_rows.size(), branch_entire_ac.cols());
        for (size_t i = 0; i < branch_rows.size(); ++i)
            branch_ac[ng].row(i) = branch_entire_ac.row(branch_rows[i]);

        // Filter generators
        for (int i = 0; i < gen_entire_ac.rows(); ++i) {
            if (static_cast<int>(gen_entire_ac(i, 21)) == ng + 1)
                gen_rows.push_back(i);
        }
        generator_ac[ng].resize(gen_rows.size(), gen_entire_ac.cols());
        for (size_t i = 0; i < gen_rows.size(); ++i)
            generator_ac[ng].row(i) = gen_entire_ac.row(gen_rows[i]);
        gen_source_row_[ng] = gen_rows;

        // Filter gencosts
        for (int i = 0; i < gencost_entire_ac.rows(); ++i) {
            if (static_cast<int>(gencost_entire_ac(i, 7)) == ng + 1)
                gencost_rows.push_back(i);
        }
        gencost_ac[ng].resize(gencost_rows.size(), gencost_entire_ac.cols());
        for (size_t i = 0; i < gencost_rows.size(); ++i)
            gencost_ac[ng].row(i) = gencost_entire_ac.row(gencost_rows[i]);

        // Filter RES data
        for (int i = 0; i < res_entire_ac.rows(); ++i) {
            if (static_cast<int>(res_entire_ac(i, 11)) == ng + 1) {
                res_rows.push_back(i);
            }
        }
        res_ac[ng] = Eigen::MatrixXd(res_rows.size(), res_entire_ac.cols());
        for (size_t i = 0; i < res_rows.size(); ++i) {
            res_ac[ng].row(i) = res_entire_ac.row(res_rows[i]);
        }
        res_source_row_[ng] = res_rows;

        //Local index and references
        nbuses_ac[ng] = static_cast<int>(bus_ac[ng].rows());
        nbranches_ac[ng] = static_cast<int>(branch_ac[ng].rows());
        ngens_ac[ng] = static_cast<int>(generator_ac[ng].rows());
        nress_ac[ng] = static_cast<int>(res_ac[ng].rows());

        IDtoCountmap[ng] = Eigen::VectorXi::Zero(nbuses_ac[ng]);
        for (int i = 0; i < nbuses_ac[ng]; ++i) {
            int bus_id = static_cast<int>(bus_ac[ng](i, 0));
            IDtoCountmap[ng](bus_id - 1) = i;
            if (bus_ac[ng](i, 1) == 3) {
                refbuscount_ac[ng] = i+1;
            }
        }
        recRef[ng].push_back(refbuscount_ac[ng]);

        //Compute admittance matrix
        Eigen::SparseMatrix<std::complex<double>> YY_ac = makeYbus(baseMVA_ac, bus_ac[ng], branch_ac[ng]);
        GG_ac[ng] = YY_ac.real();
        BB_ac[ng] = YY_ac.imag();

        //from/to buses and loads
        fbus_ac[ng] = branch_ac[ng].col(0).cast<int>();
        tbus_ac[ng] = branch_ac[ng].col(1).cast<int>();
        pd_ac[ng] = bus_ac[ng].col(2) / baseMVA_ac;
        qd_ac[ng] = bus_ac[ng].col(3) / baseMVA_ac;

        // Normalize RES capacity
        if (res_ac[ng].size() == 0) {
            sres_ac[ng] = Eigen::VectorXd::Zero(0);
            continue;
        }
        else {
            sres_ac[ng] = res_ac[ng].col(2) / baseMVA_ac;
        }

        //// mapping from "busname" to "id"

    }
}

/**
 * @brief Load and preprocess DC network parameters for OPF formulation.
 *
 * This function loads the DC-side network data either from a predefined
 * DC test case or from an externally constructed OPF data map. The loaded
 * data include DC buses, DC branches, and converter information.
 *
 * After loading the data, the function initializes the fundamental network
 * dimensions and extracts key converter parameters, including transformer
 * impedance, converter impedance, filter susceptance, and converter loss
 * coefficients. It also constructs the DC bus admittance matrix and computes
 * the corresponding conductance matrix used in the OPF formulation.
 *
 * Furthermore, the function determines the operating direction of each
 * converter (rectifier or inverter) according to its active power injection
 * and selects the corresponding converter loss coefficients. Finally, all
 * converter loss parameters are normalized into the per-unit system.
 *
 * @param dcgrid_name  Name of the predefined DC grid case to be loaded when
 *                     `dataOPF` is empty.
 * @param dataOPF      Optional OPF input data map. If `dcgrid_name` is empty,
 *                     the DC data are loaded directly from this map.
 *
 * @note The converter operating state (`convState_dc`) is determined from the
 *       sign of the active power injection (`P_g`), where a non-negative value
 *       denotes inverter operation and a negative value denotes rectifier
 *       operation (convState_dc 1 = inverter, 0 = rectifier). It selects
 *       LossCinv / LossCrec. The direction is imposed (vsc_control) only for
 *       P-controlled converters (type_dc 1); a DC-voltage or droop converter
 *       takes the direction the optimum needs, and a warning is printed when
 *       it differs from the one of the loss coefficient.
 *
 * @note The converter loss coefficients (`aloss_dc`, `bloss_dc`, and
 *       `closs_dc`) are converted into the per-unit system using the system
 *       base power and converter base voltage.
 */

void PowerFlow::load_params_dc(const std::string& dcgrid_name, const std::unordered_map<std::string, Eigen::MatrixXd>& dataOPF) {
    if (!dcgrid_name.empty()) {
        // Load DC grid from file
        network_dc = create_dc(dcgrid_name);
        baseMW_dc = network_dc["baseMW"](0, 0);
        pol_dc = network_dc["pol"](0, 0);
        bus_dc = network_dc["bus"];
        branch_dc = network_dc["branch"];
        conv_dc = network_dc["converter"];
    }
    else if (dataOPF.count("busDC") && dataOPF.count("branchDC") && dataOPF.count("converter")) {
        // Load DC grid from OPF dictionary
        baseMW_dc = opf_user_base_mva_;
        pol_dc = 1.0;
        bus_dc = dataOPF.at("busDC");
        branch_dc = dataOPF.at("branchDC");
        conv_dc = dataOPF.at("converter");
    }
    else {
        // AC-only OPF: no DC subsystem
        baseMW_dc = opf_user_base_mva_;
        pol_dc = 1.0;
        bus_dc = Eigen::MatrixXd(0, 13);
        branch_dc = Eigen::MatrixXd(0, 13);
        conv_dc = Eigen::MatrixXd(0, 26);
    }

    /// debug
    Eigen::IOFormat fmt(Eigen::StreamPrecision, 0, ", ", "\n", "[", "]");

    std::cout << "\n=== baseMW_dc ===\n";
    std::cout << baseMW_dc << "\n";

    std::cout << "\n=== pol_dc ===\n";
    std::cout << pol_dc << "\n";

    std::cout << "\n=== bus_dc (" << bus_dc.rows()
        << " x " << bus_dc.cols() << ") ===\n";
    std::cout << bus_dc.format(fmt) << "\n";

    std::cout << "\n=== branch_dc (" << branch_dc.rows()
        << " x " << branch_dc.cols() << ") ===\n";
    std::cout << branch_dc.format(fmt) << "\n";

    std::cout << "\n=== conv_dc (" << conv_dc.rows()
        << " x " << conv_dc.cols() << ") ===\n";
    std::cout << conv_dc.format(fmt) << "\n";

    // Sizes
    nbuses_dc = bus_dc.rows();
    nbranches_dc = branch_dc.rows();
    nconvs_dc = conv_dc.rows();

    fbus_dc = branch_dc.rows() > 0 ? branch_dc.col(0).cast<int>() : Eigen::VectorXi();
    tbus_dc = branch_dc.rows() > 0 ? branch_dc.col(1).cast<int>() : Eigen::VectorXi();

    Y_dc = makeYbus(baseMW_dc, bus_dc, branch_dc);
    y_dc = absoluteSparseMatrix(Y_dc);

    if (nconvs_dc == 0) {
        basekV_dc = Eigen::VectorXd();
        rtf_dc = xtf_dc = bf_dc = rc_dc = xc_dc = Eigen::VectorXd();
        ztfc_dc = Eigen::VectorXcd();
        gtfc_dc = btfc_dc = aloss_dc = bloss_dc = closs_dc = Eigen::VectorXd();
        convState_dc = Eigen::VectorXi();
        return;
    }

    basekV_dc = conv_dc.col(13);

    rtf_dc = conv_dc.col(8);
    xtf_dc = conv_dc.col(9);
    bf_dc = conv_dc.col(10);
    rc_dc = conv_dc.col(11);
    xc_dc = conv_dc.col(12);
    // Not in the converter model of this OPF: the filter between transformer and reactor (rtf + jxtf and rc + jxc
    // are one series impedance) and the status column (every row is in service).
    for (int i = 0; i < nconvs_dc; ++i) {
        if (bf_dc(i) != 0.0)
            std::cerr << "[WARN] OPF: converter " << i + 1 << ": filter susceptance bf = " << bf_dc(i)
                << " pu is not modelled (ignored).\n";
        if (conv_dc(i, 17) == 0.0)
            std::cerr << "[WARN] OPF: converter " << i + 1 << " has status 0; converter status is not supported, "
                "it is in the OPF.\n";
    }

    ztfc_dc = (rtf_dc + rc_dc).array().cast<std::complex<double>>()
        + std::complex<double>(0.0, 1.0) * (xtf_dc + xc_dc).array().cast<std::complex<double>>();

    gtfc_dc = ztfc_dc.array().inverse().real();
    btfc_dc = ztfc_dc.array().inverse().imag();

    closs_dc = Eigen::VectorXd::Zero(nconvs_dc);
    convState_dc = Eigen::VectorXi::Zero(nconvs_dc);

    for (int i = 0; i < nconvs_dc; ++i) {
        if (conv_dc(i, 5) >= 0) {
            closs_dc(i) = conv_dc(i, 21);
            convState_dc(i) = 1;
        }
        else {
            closs_dc(i) = conv_dc(i, 20);
            convState_dc(i) = 0;
        }
    }

    // MatACDC units and per-unit rule (the column names, defaults 1.103 MW / 0.887 kV / 2.885 and 4.371 Ohm and the
    // case data are MatACDC's): LossA [MW], LossB [MW/kA], LossC [MW/kA^2] with the phase current in kA and
    // I_base = S_base / (sqrt(3) basekVac). So b_pu = LossB / (sqrt(3) kV) and c_pu = LossC S_base / (3 kV^2).
    // It was LossB / kV and LossC S_base / kV^2 (losses too large by sqrt(3) and 3).
    aloss_dc = conv_dc.col(18) / baseMW_dc;
    bloss_dc = conv_dc.col(19).array() / (std::sqrt(3.0) * basekV_dc.array());
    closs_dc = closs_dc.array() * baseMW_dc / (3.0 * basekV_dc.array().square());

}
