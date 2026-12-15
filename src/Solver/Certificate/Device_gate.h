#ifndef HARMONY_SOLVER_CERTIFICATE_DEVICE_GATE_H
#define HARMONY_SOLVER_CERTIFICATE_DEVICE_GATE_H

/**
 * @file Device_gate.h
 * @brief Workflow 1 — local device gate before interconnect / PnP.
 */

#include "Certificate_spec.h"
#include "Stability_certificate.h"

#include <string>

class Element;

/** @brief Verdict of a device-level certificate gate. */
struct DeviceGateResult {
	std::string device_id;
	CertificateSweep sweep;
	bool allow = false;
	bool pass_passivity = false;
	bool pass_phase = false;
	bool pass_shifted = false;
	bool pass_nr_phase = false;
	bool pass_nr_zero = false;
	bool pass_small_gain = false;
	bool pass_dw = false;
	bool pass_sector = false;
	std::string reason;
};

/**
 * @brief Evaluate passivity / phase / geometric certificates on device Y(jω).
 *
 * ALLOW only if all enabled checks in @p spec pass on the load-convention Y, the device has no
 * open-loop RHP poles and Y is finite at every point. Holds only on [f_min_Hz, f_max_Hz].
 * Intended as a local plug-and-play gate before interconnecting into an unknown network.
 */
DeviceGateResult evaluateDeviceGate(
	Element& elem,
	const std::string& device_id,
	const CertificateSpec& spec);

/** @brief Register gate plots and print a one-line verdict. */
void reportDeviceGate(const DeviceGateResult& result, bool plotting_enabled = true);

#endif // HARMONY_SOLVER_CERTIFICATE_DEVICE_GATE_H
