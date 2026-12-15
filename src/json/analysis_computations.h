#pragma once

#include "simulation_builder.h"

/**
 * @file analysis_computations.h
 * @brief JSON computations: equivalent_impedance, eigen_analysis, certificate.
 *
 * Each writes CSV/JSON files to harmony_output::directory():
 *  - equivalent_impedance: <area>_Yeq.csv, <area>_Zeq.csv (standard complex-matrix CSV)
 *  - eigen_analysis:       <id>_eig.csv (mode, real, imag, freq_Hz, damping_ratio,
 *                          dominant_state, dominant_participation) and
 *                          <id>_participation.csv (state x mode, columns sum to 1)
 *  - certificate:          <id>_certificate.csv (local sweep),
 *                          <id>_<location>_certificate_system.csv (Her(I+H) sweep),
 *                          certificates.json (verdicts for all devices)
 */

namespace analysis_computations {

void runEquivalentImpedance(const JSON& calc, Network& network, const JSON& simulationConfig);
void runEigenAnalysis(const JSON& calc, Network& network, const JSON& simulationConfig);

/**
 * @brief Write files/<id>_eig.csv and <id>_participation.csv for one state-space device
 *        (MMC, 2LC, PV, WT3, WT4). @p relinearize re-solves the equilibrium and ABCD first.
 * @return false when the device has no state-space model.
 */
bool writeEigenFiles(Element* elem, const std::string& id, bool relinearize = true);

/**
 * @brief Throw when a study could not linearise some of its devices (@p failed: their ids). The study
 *        tries every device first, so that all failures are reported; a device left at an old operating
 *        point would otherwise enter the result silently.
 */
void throwIfLinearisationFailed(const std::vector<std::string>& failed, const std::string& study);
void runCertificate(const JSON& calc, Network& network, const JSON& simulationConfig, bool plottingEnabled);

/**
 * @brief Number of eigenvalues with Re > 0 over all state-space devices (each driven by
 *        ideal terminal voltages) = open-loop RHP poles of the nodal matrix for the generalized
 *        Nyquist count. @p details lists "id: count" for the devices that have any.
 */
int countOpenLoopRhpPoles(Network& network, std::vector<std::string>& details);

} // namespace analysis_computations
