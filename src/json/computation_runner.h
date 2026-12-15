#ifndef HARMONY_JSON_COMPUTATION_RUNNER_H
#define HARMONY_JSON_COMPUTATION_RUNNER_H

#include "simulation_builder.h"

#include <functional>
#include <string>
#include <unordered_map>

/**
 * @file computation_runner.h
 * @brief Extensible registry for post-build JSON computations (OPF, DQsym, …).
 */

class ComputationRunner {
public:
	using Handler = std::function<void(const JSON&, Network&, const JSON& simulationConfig)>;

	explicit ComputationRunner(bool plottingEnabled = true);

	/** @return Number of computation steps that failed or used an unknown type. */
	int runAll(const JSON& sim, Network& network, const JSON& simulationConfig) const;

	/// Devices with different rated frequencies and no simulation.omega (SimulationBuilder): the network-wide
	/// frequency-domain studies (stability_assessment, certificate, equivalent_impedance) then fail with this text.
	void setRatedFrequencyConflict(const std::string& text) { ratedFrequencyConflict_ = text; }

private:
	bool plottingEnabled_;
	std::string ratedFrequencyConflict_;
	/// Operating point of the present stability step (set by runAll, passed on by the stability handler).
	struct OperatingPointInfo {
		std::string source = "parameters";
		int vscControl = -1;   ///< vsc_control of the OPF (1/0), -1: no OPF
		std::string note;
		bool failed = false;
	};
	mutable OperatingPointInfo opInfo_;
	std::unordered_map<std::string, Handler> handlers_;

	void registerBuiltins();
	static std::string normalizeType(const JSON& calc);
};

#endif // HARMONY_JSON_COMPUTATION_RUNNER_H