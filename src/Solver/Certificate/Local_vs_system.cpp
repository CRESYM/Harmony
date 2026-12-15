/**
 * @file Local_vs_system.cpp
 */
#include "Local_vs_system.h"

#include <iostream>
#include <sstream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

LocalVsSystemResult compareLocalVsSystem(
	Element& elem,
	StabilityEstimate& stability,
	const std::string& converter_name,
	const std::string& location,
	const CertificateSpec& spec)
{
	LocalVsSystemResult r;
	r.local = sweepDeviceCertificate(elem, spec);
	r.system_H = sweepReturnRatioCertificate(stability, converter_name, location, spec);

	// Local verdict: the same rule as the device gate (every require_* flag of the spec).
	r.local_pass = sweepPassesSpec(r.local, spec);

	// System check: Her(I+H) passivity is the primary interconnection proxy. The Nyquist argument behind
	// it needs H without RHP poles: the device's own are known here (those of the rest of the network are
	// not; the JSON certificate study counts them all).
	r.system_pass = r.system_H.pass_passivity && r.system_H.n_nonfinite == 0
		&& r.local.open_loop_rhp_poles <= 0;
	r.consistent = (r.local_pass == r.system_pass);

	std::ostringstream oss;
	oss << "local " << (r.local_pass ? "PASS" : "FAIL")
		<< " (nu=" << r.local.worst_passivity << ")"
		<< " | system I+H " << (r.system_pass ? "PASS" : "FAIL")
		<< " (nu=" << r.system_H.worst_passivity << ")"
		<< " | " << (r.consistent ? "consistent" : "DISAGREE");
	r.message = oss.str();
	return r;
}

void reportLocalVsSystem(const LocalVsSystemResult& result, bool plotting_enabled)
{
	std::cout << "[LocalVsSystem] " << result.message << "\n";
	if (plotting_enabled)
		plot_certificate_local_vs_system(result.local, result.system_H, "Local vs system H");
}
