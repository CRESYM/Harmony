/**
 * @file network.cpp
 * @brief Implementation of Top-level electrical network container: buses, elements, connections, and hierarchical grids.
 */
#include "Bus.h"
#include "SubNetwork.h"
#include "Elements/Element.h"
#include "Elements/Converter/Converter.h"
#include "Elements/RES/RES_base.h"

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

// Eigen takes the block sizes of its matrix products and factorizations from the cache sizes of the core the
// process happens to run on when it first needs them. On a processor with two kinds of cores (performance and
// efficiency cores with different caches) the same run then has two results that differ in round-off (IEEE 118:
// 1e-8 relative in the stability outputs). Fixed sizes make a run reproducible on such a machine.
namespace {
const bool kEigenCacheSizesFixed = [] {
    Eigen::setCpuCacheSizes(32 * 1024, 2 * 1024 * 1024, 12 * 1024 * 1024);
    return true;
}();
}


Network::Network() = default;


Network::~Network() {
    if (live_)
        *live_ = false;
    empty_areas();
    ownedElements_.clear();
    elements.clear();
    ownedBuses_.clear();
    buses.clear();
    connections.clear();
}


void Network::addBusView(const std::string& busName, Bus* bus) {
    buses[busName] = bus;
    if (bus && !bus->isGround()) {
        pins += bus->getPinNumber();
    }
}


void Network::addBus(const std::string& busName, std::unique_ptr<Bus> bus) {
    Bus* raw = bus.get();
    if (ownsResources_) {
        ownedBuses_[busName] = std::move(bus);
    }
    addBusView(busName, raw);
}


void Network::addBus(Bus* bus) {
    addBus(bus->getBusName(), std::unique_ptr<Bus>(bus));
}


void Network::addBus(const std::string& busName, Bus* bus) {
    addBus(busName, std::unique_ptr<Bus>(bus));
}


void Network::addElementView(const std::string& designator, Element* elem) {
    elements[designator] = elem;
}


void Network::addElement(const std::string& designator, std::unique_ptr<Element> elem) {
    Element* raw = elem.get();
    if (ownsResources_) {
        ownedElements_[designator] = std::move(elem);
    }
    addElementView(designator, raw);
}


void Network::addElement(Element* elem) {
    addElement(elem->getElementSymbol(), std::unique_ptr<Element>(elem));
}


void Network::addElement(const std::string& designator, Element* elem) {
    addElement(designator, std::unique_ptr<Element>(elem));
}

// Function to connect an element to a bus
void Network::connectElementToBus(Element* elem, int terminal, Bus* bus) {
    if (elem == nullptr) {
        throw std::invalid_argument("Network::connectElementToBus: element is null");
    }
    if (bus == nullptr) {
        throw std::invalid_argument("Network::connectElementToBus: bus is null");
    }
    
    if (ownsResources_) {
        bool elemOwned = false;
        for (const auto& [key, owned] : ownedElements_) {
            if (owned.get() == elem) {
                elemOwned = true;
                break;
            }
        }
        if (!elemOwned && elem != nullptr) {
            ownedElements_[elem->getElementSymbol()].reset(elem);
        }

        bool busOwned = false;
        for (const auto& [key, owned] : ownedBuses_) {
            if (owned.get() == bus) {
                busOwned = true;
                break;
            }
        }
        if (!busOwned && bus != nullptr) {
            ownedBuses_[bus->getBusName()].reset(bus);
        }
    }

    if (elements.find(elem->getElementSymbol()) == elements.end()) {
        elements[elem->getElementSymbol()] = elem;
    }
    // Store bus if not already present (use bus name as key only if unique)
    bool busFound = false;
    for (auto& [key, b] : buses) {
        if (b == bus) { busFound = true; break; }
    }
    if (!busFound) {
        buses[bus->getBusName()] = bus;
    }

    // Pin-count validation (skip for ground — ground accepts any pin count)
    if (bus->getBusName() != "gnd") {
        int elemPins = 0;
        // Determine how many pins this terminal represents
        if (dynamic_cast<Converter*>(elem)) {
            // Converter: terminal 1 = input_pins (AC), terminal 2 = output_pins (DC)
            elemPins = (terminal == 1) ? elem->getInputPins() : elem->getOutputPins();
        }
        else {
            elemPins = elem->getInputPins();
        }

        if (elemPins != bus->getPinNumber()) {
            std::cerr << "[WARNING] Pin mismatch: " << elem->getElementSymbol()
                << " terminal " << terminal << " has " << elemPins
                << " pins, but bus " << bus->getBusName()
                << " has " << bus->getPinNumber() << " pins.\n";
        }
    }

    elem->attachBus(bus, terminal);
    bus->attachElement(elem);
    connections[bus].push_back(elem);
}

// Function to delete an element from the network
void Network::deleteElement(const std::string& designator) {
    auto it = elements.find(designator);
    if (it == elements.end()) {
        throw std::invalid_argument("Element not found");
    }

    Element* elem = it->second;

    for (auto& [bus, elemList] : connections) {
        elemList.erase(std::remove(elemList.begin(), elemList.end(), elem), elemList.end());
    }

    for (auto& [busName, bus] : buses) {
        bus->detachElement(elem);
    }

    converters.erase(designator);
    elements.erase(it);
    ownedElements_.erase(designator);
}

// Function to delete a bus from the network
void Network::deleteBus(const std::string& busName) {
    auto it = buses.find(busName);
    if (it == buses.end()) {
        throw std::invalid_argument("Bus not found");
    }

    Bus* bus = it->second;

    auto conn_it = connections.find(bus);
    if (conn_it != connections.end() && !conn_it->second.empty()) {
        throw std::invalid_argument("Cannot delete bus with connected elements");
    }

    connections.erase(bus);
    if (!bus->isGround()) {
        pins -= bus->getPinNumber();
    }

    buses.erase(it);
    ownedBuses_.erase(busName);
}

// Function to print the connections between elements and buses
void Network::printConnections() {
    for (const auto& connection : connections) {
        Bus* bus = connection.first;
        std::cout << "Bus " << bus->getBusName() << " has the following elements attached:\n";
        for (Element* elem : connection.second) {
            std::cout << "  - " << elem->getElementSymbol() << std::endl; // Use the getter method
        }
    }
}

void Network::printBuses() {
    for (const auto& bus : buses) {
        std::cout << "Bus: " << bus.first << ", Pin Number: " << bus.second->getPinNumber() << std::endl;
    }
}

void Network::printElements() {
    for (const auto& elem : elements) {
        std::cout << "Element: " << elem.first << ", Symbol: " << elem.second->getElementSymbol() << std::endl;
    }
}

/**
 * @brief Prints a summary of the detected AC/DC grids and converters.
 */
void Network::print_summary() const {
    std::cout << "\n================= NETWORK SUMMARY =================\n";

    // --- AC Grids ---
    std::cout << "\n--- AC Grids (" << ac_grids.size() << ") ---\n";
    if (ac_grids.empty()) {
        std::cout << "No AC subnetworks found.\n";
    }
    else {
        for (const auto& [name, sub] : ac_grids) {
            std::cout << "AC Grid: " << name << "\n";
            std::cout << "  Buses (" << sub->getBuses().size() << "): ";
            for (const auto& [busName, busPtr] : sub->getBuses())
                std::cout << busName << " ";
            std::cout << "\n  Elements (" << sub->getElements().size() << "): ";
            for (const auto& [elName, elPtr] : sub->getElements())
                std::cout << elName << " ";
            std::cout << "\n  Outputs (" << sub->getOutputs().size() << "): ";
            for (auto& [outName, outBus] : sub->getOutputs())
                std::cout << outName << " ";
            std::cout << "\n\n";
        }
    }

    // --- DC Grids ---
    std::cout << "\n--- DC Grids (" << dc_grids.size() << ") ---\n";
    if (dc_grids.empty()) {
        std::cout << "No DC subnetworks found.\n";
    }
    else {
        for (const auto& [name, sub] : dc_grids) {
            std::cout << "DC Grid: " << name << "\n";
            std::cout << "  Buses (" << sub->getBuses().size() << "): ";
            for (const auto& [busName, busPtr] : sub->getBuses())
                std::cout << busName << " ";
            std::cout << "\n  Elements (" << sub->getElements().size() << "): ";
            for (const auto& [elName, elPtr] : sub->getElements())
                std::cout << elName << " ";
            std::cout << "\n  Outputs (" << sub->getOutputs().size() << "): ";
            for (auto& [outName, outBus] : sub->getOutputs())
                std::cout << outName << " ";
            std::cout << "\n\n";
        }
    }

    // --- Converters ---
    std::cout << "\n--- Converters (" << converters.size() << ") ---\n";
    if (converters.empty()) {
        std::cout << "No converters detected.\n";
    }
    else {
        for (const auto& [name, elem] : converters) {
            std::cout << "Converter: " << name << "\n";
        }
    }

    std::cout << "\n===============================================================\n";
}


/**
 * @brief Populates AC and DC grid subnetworks from the main network.
 *
 * This function iterates through all buses in the provided network, categorizes them
 * into AC or DC areas based on their location string, and groups them into
 * `SubNetwork` objects. It also identifies and separates MMC converters.
 *
 * @param net Pointer to the main Network object.
 */
void Network::empty_areas() {
    ownedGrids_.clear();
    ac_grids.clear();
    ac_grid_names.clear();
    dc_grids.clear();
    dc_grid_names.clear();
    converters.clear();
}


void Network::add_areas() {
    // This function can be implemented to categorize and add AC and DC grids to the system

    // Iterate over all buses in the network
    for (const auto& bus_pair : buses) {
        Bus* bus = bus_pair.second;
        if (!bus) continue;

        std::string area = bus->getBusLocation(); // Assume Bus has getBusLocation()

        // Skip if location string is invalid
        if (area.empty()) continue;

        bool is_ac = (area[0] == 'A' || area[0] == 'a') && (area[1] == 'C' || area[1] == 'c');
        bool is_dc = (area[0] == 'D' || area[0] == 'd') && (area[1] == 'C' || area[1] == 'c');

        // Pointer to selected map
        auto& grid_map = is_ac ? ac_grids : dc_grids;
        auto& grid_names = is_ac ? ac_grid_names : dc_grid_names;

        if (!is_ac && !is_dc)
            continue; // Ignore buses not belonging to AC/DC areas

        // Create subnetwork if not already existing
        if (grid_map.find(area) == grid_map.end()) {
            auto sub = std::make_unique<SubNetwork>(area);
            grid_map[area] = sub.get();
            ownedGrids_[area] = std::move(sub);
            grid_names.push_back(area);
        }
        else if (std::find(grid_names.begin(), grid_names.end(), area) == grid_names.end()) {
            // created earlier from a converter location ("ACi_DCj") before any of its buses was visited
            grid_names.push_back(area);
        }

        // Retrieve the SubNetwork
        SubNetwork* sub = grid_map[area];

        // Add bus to the SubNetwork
        sub->addBusView(bus->getBusName(), bus);

        // Add connected elements
        auto conn_it = connections.find(bus);
        if (conn_it != connections.end()) {
            for (auto& elem : conn_it->second) {
                if (!elem) continue;

                // --- Check if element is a Converter dynamically ---
                Converter* converter = dynamic_cast<Converter*>(elem);
                if (converter) {
                    std::string conv_name = elem->getElementSymbol();
                    if (converters.find(conv_name) == converters.end()) {
                        converters[conv_name] = elem;
                    }

                    std::string loc = converter->getElementLocation();
                    if (loc.empty()) continue;

                    // Normalize and parse format "ACi_DCj" (case-insensitive)
                    std::string loc_upper = loc;
                    std::transform(loc_upper.begin(), loc_upper.end(), loc_upper.begin(), ::toupper);

                    std::regex pattern(R"(AC(\d+)_DC(\d+))", std::regex::icase);
                    std::smatch match;
                    if (std::regex_search(loc_upper, match, pattern) && match.size() == 3) {
                        std::string ac_area = "AC" + match[1].str();
                        std::string dc_area = "DC" + match[2].str();

                        // Ensure both grids exist
                        if (ac_grids.find(ac_area) == ac_grids.end()) {
                            auto sub = std::make_unique<SubNetwork>(ac_area);
                            ac_grids[ac_area] = sub.get();
                            ownedGrids_[ac_area] = std::move(sub);
                        }
                        if (dc_grids.find(dc_area) == dc_grids.end()) {
                            auto sub = std::make_unique<SubNetwork>(dc_area);
                            dc_grids[dc_area] = sub.get();
                            ownedGrids_[dc_area] = std::move(sub);
                        }

                        // Identify converter terminal buses (AC and DC)
                        auto conns = converter->getConnections();
                        Bus* ac_bus = nullptr;
                        Bus* dc_bus = nullptr;

                        for (const auto& [bus, terminal] : conns) {
                            if (!bus) continue;
                            std::string bname = bus->getBusLocation();
                            std::string bname_lower = bname;
                            std::transform(bname_lower.begin(), bname_lower.end(), bname_lower.begin(), ::tolower);

                            if (bname_lower.rfind("ac", 0) == 0)
                                ac_bus = bus;
                            else if (bname_lower.rfind("dc", 0) == 0)
                                dc_bus = bus;
                        }

                        // Add buses as outputs for their corresponding grids
                        if (ac_bus) {
                            ac_grids[ac_area]->addOutput(ac_bus->getBusName(), ac_bus);
                        }
                        if (dc_bus) {
                            dc_grids[dc_area]->addOutput(dc_bus->getBusName(), dc_bus);
                        }
                        // A terminal bus in another area than the location names puts the converter's port into an
                        // area without that bus (no study sees it). An area without any bus (e.g. a DC side with
                        // only the converter on it) is a normal configuration and is not reported.
                        for (const auto& [tbus, want] : { std::make_pair(ac_bus, ac_area), std::make_pair(dc_bus, dc_area) }) {
                            if (!tbus) continue;
                            std::string bl = tbus->getBusLocation();
                            std::transform(bl.begin(), bl.end(), bl.begin(), ::toupper);
                            if (bl != want)
                                std::cerr << "[WARN] Converter " << converter->getElementSymbol() << ": location '" << loc
                                    << "' names area " << want << " but its bus '" << tbus->getBusName() << "' is in "
                                    << tbus->getBusLocation() << ".\n";
                        }
                    }
                    else {
                        // Location without "ACi_DCj" (e.g. "AC1"): take the areas from
                        // the connected buses, so the converter is still a port of both areas.
                        bool registered = false;
                        for (const auto& [cbus, terminal] : converter->getConnections()) {
                            (void)terminal;
                            if (!cbus) continue;
                            std::string bl = cbus->getBusLocation();
                            std::string bu = bl;
                            std::transform(bu.begin(), bu.end(), bu.begin(), ::toupper);
                            const bool cac = bu.rfind("AC", 0) == 0, cdc = bu.rfind("DC", 0) == 0;
                            if (!cac && !cdc) continue;
                            auto& gmap = cac ? ac_grids : dc_grids;
                            auto& gnames = cac ? ac_grid_names : dc_grid_names;
                            if (gmap.find(bl) == gmap.end()) {
                                auto sub = std::make_unique<SubNetwork>(bl);
                                gmap[bl] = sub.get();
                                ownedGrids_[bl] = std::move(sub);
                                gnames.push_back(bl);
                            }
                            gmap[bl]->addOutput(cbus->getBusName(), cbus);
                            registered = true;
                        }
                        if (!registered)
                            std::cerr << "[WARN] Converter " << converter->getElementSymbol()
                                << " has invalid location format: " << loc << "\n";
                    }
                }
                else if (dynamic_cast<RES_base*>(elem)) {
                    // AC plant: DC link is internal, so the cut is the AC port only.
                    std::string plant_name = elem->getElementSymbol();
                    if (converters.find(plant_name) == converters.end())
                        converters[plant_name] = elem;
                    if (is_ac)
                        sub->addOutput(bus->getBusName(), bus);
                }
                else {
                    sub->addElementView(elem->getElementSymbol(), elem);

                }

                elem->setTransformation(sub->getTransformation()); // Set transformation flag for non-MMC elements

            }
        }
    }
}