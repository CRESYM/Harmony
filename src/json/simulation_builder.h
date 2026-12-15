#ifndef HARMONY_JSON_SIMULATION_BUILDER_H
#define HARMONY_JSON_SIMULATION_BUILDER_H

#include "component_builder.h"

/**
 * @file simulation_builder.h
 * @brief Builds a @ref Network from a JSON simulation file and runs configured analyses.
 * @ingroup input
 */

/** @brief Frequency sweep specification parsed from JSON. */
struct FrequencyRange {
	double start = 1.0;  ///< Start frequency (Hz).
	double end = 1000.0; ///< End frequency (Hz).
	int points = 100;    ///< Number of logarithmic sweep points.
};

/**
 * @brief Orchestrates JSON validation, network assembly, and post-build computations.
 */
class SimulationBuilder {

public:

	SimulationBuilder() = default;
	~SimulationBuilder() = default;

	/**
	 * @brief Populate @p network from a full simulation JSON document.
	 * @param simJSON Root JSON object (`simulation`, `buses`, `components`, …).
	 * @param network Target network to populate.
	 */
	void buildFromJSON(const JSON& simJSON, Network& network);

	/**
	 * @brief Run analyses selected in the simulation JSON (OPF, stability, etc.).
	 * @param simJSON Root JSON object (must contain a `simulation` section).
	 * @param network Assembled network to analyse.
	 * @param plottingEnabled When false, JSON `plot` / `plot_result` flags are ignored (CLI `--no-plot`).
	 */
	void runComputations(const JSON& simJSON, Network& network, bool plottingEnabled = true) const;

	/** @return Number of failed computation steps (0 if none or no computations section). */
	int runComputationsWithStatus(const JSON& simJSON, Network& network, bool plottingEnabled = true) const;

	/** @brief Return the parsed `simulation` configuration object. */
	const JSON& getSimulationConfig() const { return simulationConfig_; }

	/** @brief Validate required top-level JSON sections and unique IDs. @param simJSON Root JSON object. */
	void validateJSON(const JSON& simJSON) const;

	/**
	 * @brief Network frequency [Hz]: `simulation.omega` when given, otherwise the rated frequency of the plants,
	 * machines and two-level converters when they all agree (a 60 Hz case), otherwise 50 Hz. buildFromJSON
	 * also takes the MMC omega_0 into account (it sets `simulation.omega` of its configuration when the MMCs
	 * decide it) and reports devices that disagree.
	 *
	 * Used for the dq transformation of every element, the numeric impedances (L = X/omega_0)
	 * and the default frequency of a time-domain run.
	 */
	static double networkFrequencyHz(const Network& network, const JSON& simCfg);

private:

	/**
	 * @brief Create buses from the `buses` array and add them to @p network.
	 * @param simJSON Root JSON object.
	 * @param network Target network.
	 */
	void buildBusesFromJSON(const JSON& simJSON, Network& network) const;

	/**
	 * @brief Wire components to buses using connection metadata in JSON.
	 * @param simJSON Root JSON object.
	 * @param network Network with elements already registered.
	 */
	void connectElementsToBuses(const JSON& simJSON, Network& network) const;

	/** @brief Parse a frequency-range object from JSON. @param rangeJson JSON sub-object. */
	static FrequencyRange parseFrequencyRange(const JSON& rangeJson);

	/**
	 * @brief Attach one element to the buses named in its JSON entry.
	 * @param comp Component JSON object.
	 * @param elem Built element pointer.
	 * @param network Target network.
	 */
	static void connectComponent(const JSON& comp, Element* elem, Network& network);

	JSON simulationConfig_;
	/// Devices with different rated frequencies and no simulation.omega (empty: none); see buildFromJSON.
	std::string ratedFrequencyConflict_;
};

#endif // HARMONY_JSON_SIMULATION_BUILDER_H