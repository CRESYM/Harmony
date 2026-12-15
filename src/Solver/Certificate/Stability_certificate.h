#ifndef HARMONY_SOLVER_CERTIFICATE_STABILITY_CERTIFICATE_H
#define HARMONY_SOLVER_CERTIFICATE_STABILITY_CERTIFICATE_H

/**
 * @file Stability_certificate.h
 * @brief Device-level passivity / phase / geometric metrics and plots.
 */

#include "core/Constants.h"
#include "ui/Visualization.h"
#include "Certificate_spec.h"
#include "Geometric_certificates.h"

#include <complex>
#include <string>
#include <vector>

class Element;
class StabilityEstimate;

/** @brief Frequency-domain certificate sweep for one device (or one H). */
struct CertificateSweep {
	std::vector<double> freq_Hz;
	std::vector<double> passivity_index;    ///< λ_min(Her Y) or Her(I+H)
	std::vector<double> shifted_passivity;  ///< λ_min(Her(Y+δI))
	std::vector<double> max_phase_deg;      ///< max |arg λ| (deg) — eigenphase heuristic
	std::vector<double> nr_phase_deg;       ///< numerical-range (small-phase) |arg W|
	std::vector<double> nr_zero_margin;     ///< >0 ⇒ 0 ∉ W(Y)
	std::vector<double> small_gain;         ///< σ_max(Y) or σ_max(H)
	std::vector<double> shortage_passivity; ///< max(0, -ν)
	std::vector<double> min_real_eig;       ///< min Re λ
	std::vector<double> dw_margin;          ///< NR zero-margin (DW-lite local screen)
	bool pass_passivity = false;
	bool pass_phase = false;
	bool pass_shifted = false;
	bool pass_nr_phase = false;
	bool pass_nr_zero = false;
	bool pass_small_gain = false;
	bool pass_dw = false;
	bool pass_sector = false;
	double worst_passivity = 0.0;
	double worst_shifted = 0.0;
	double worst_phase_deg = 0.0;
	double worst_nr_phase_deg = 0.0;
	double worst_nr_zero_margin = 0.0;
	double worst_small_gain = 0.0;
	double worst_shortage = 0.0;
	double worst_dw = 0.0;
	double phase_limit_deg = 90.0;
	double shift_delta = 0.0;
	double gain_limit = 1.0;
	/// Worst values above include the points of the adaptive refinement between grid points
	/// (device sweep), so they can be below/above every entry of the per-point vectors.
	int n_refined = 0;               ///< extra evaluations of the refinement
	int n_nonfinite = 0;             ///< grid/refinement points with a non-finite matrix (counted as failing)
	int open_loop_rhp_poles = -1;    ///< RHP eigenvalues of the device state matrix (-1: no state matrix)
	double max_gain_seen = 0.0;      ///< max σ_max over the sweep, scale for the relative tolerances
	std::string note;                ///< why a check failed beyond the metrics (non-finite, RHP poles)
};

/** @brief One sample of a (P,Q) operating-region certificate. */
struct OperatingRegionSample {
	double P = 0.0;
	double Q = 0.0;
	bool certified = false;
	double margin = 0.0;
	double phase_deg = 0.0;
	std::string note;
};

/** @brief Hermitian passivity index λ_min((Y+Y*)/2). */
double passivityIndex(const Eigen::MatrixXcd& Y);

/** @brief Shifted passivity λ_min(Her(Y + δ I)). */
double shiftedPassivityIndex(const Eigen::MatrixXcd& Y, double delta);

/**
 * @brief Hermitian DW-slice margin (legacy): λ_min(Her Y).
 * Prefer @ref certifyNumericalRange / @ref certifyDwShell for geometric certificates.
 */
double dwHermitianMargin(const Eigen::MatrixXcd& Y);

/** @brief Maximum |arg(λ)| over eigenvalues of Y, in degrees (heuristic). */
double maxEigenPhaseDeg(const Eigen::MatrixXcd& Y);

/** @brief True if all enabled @p spec gates pass on a completed sweep. */
bool sweepPassesSpec(const CertificateSweep& sweep, const CertificateSpec& spec);

/** @brief Extract the AC dq 2×2 block from a converter's 3×3 [dc, d, q] Y (a 2×2 Y is returned as is). */
Eigen::MatrixXcd extractAcDqBlock(const Eigen::MatrixXcd& Y);

/**
 * @brief Y of an element at f (Hz) in load convention (current into the device per terminal voltage).
 *
 * compute_y_parameters gives the AC rows of a Converter in generator convention ([dc, d, q]: the DC row
 * is load convention) and the whole Y of a plant/generator (RES_base) in generator convention; those
 * rows are negated here. Passive elements are returned unchanged. Same rule as the stability study
 * (Stability_estimate.cpp, device stamps). Passivity, phase, NR and sector tests need this convention.
 */
Eigen::MatrixXcd loadConventionAdmittance(Element& elem, double freq_Hz);

/**
 * @brief RHP eigenvalues of a state-space device's A (Re λ > 1e-9·max(1, max|λ|)); -1 if the element
 * has no (or an empty) state matrix.
 */
int deviceOpenLoopRhpPoles(Element& elem);

/**
 * @brief Load-convention Y of an element at f (Hz) (@ref loadConventionAdmittance); with
 * @p ac_dq_block the 2×2 AC dq block of a converter. Other elements are always used whole.
 */
Eigen::MatrixXcd elementAdmittance(
	Element& elem,
	double freq_Hz,
	bool ac_dq_block = true);

/**
 * @brief Sweep the load-convention device Y and evaluate certificates per @p spec.
 *
 * Between grid points each sampled local extremum of a metric (ν, shifted ν, eigenphase, NR phase,
 * NR zero margin, σ_max) is refined by a golden-section search in log f; the worst values include
 * those points. A device with RHP open-loop poles, or a non-finite Y at any point, fails.
 * The certificate covers [f_min_Hz, f_max_Hz] only.
 */
CertificateSweep sweepDeviceCertificate(
	Element& elem,
	const CertificateSpec& spec);

/** @brief Convenience overload with explicit grid. */
CertificateSweep sweepDeviceCertificate(
	Element& elem,
	double f_min,
	double f_max,
	int n_points,
	bool ac_block = true,
	double phase_limit_deg = 90.0);

/**
 * @brief Sweep H = Y Z_eq and report Her(I+H) passivity-style margins.
 *
 * passivity_index / nr_* / shifted are of I+H; small_gain and max_phase_deg (and their worst values)
 * are of H. Grid points only (no refinement); open-loop RHP poles of H are not counted here.
 */
CertificateSweep sweepReturnRatioCertificate(
	StabilityEstimate& stability,
	const std::string& converter_name,
	const std::string& location,
	const CertificateSpec& spec);

CertificateSweep sweepReturnRatioCertificate(
	StabilityEstimate& stability,
	const std::string& converter_name,
	const std::string& location,
	double f_min,
	double f_max,
	int n_points);

/** @brief Aggregate pass/fail from a completed sweep + spec. */
void finalizeCertificateSweep(CertificateSweep& sweep, const CertificateSpec& spec);

void writeCertificateSweepCsv(const CertificateSweep& sweep, const std::string& path);
void writeOperatingRegionCsv(
	const std::vector<OperatingRegionSample>& samples,
	const std::string& path);

// ----- Paper-style ImPlot figures -----

void plot_certificate_passivity(
	const CertificateSweep& sweep,
	const std::string& title = "Passivity index");

void plot_certificate_phase(
	const CertificateSweep& sweep,
	const std::string& title = "Device phase certificate");

void plot_certificate_gate(
	const CertificateSweep& sweep,
	const std::string& title = "Device gate certificate");

void plot_certificate_operating_region(
	const std::vector<OperatingRegionSample>& samples,
	const std::string& title = "Certified operating region (P,Q)");

void plot_certificate_local_vs_system(
	const CertificateSweep& local,
	const CertificateSweep& system_H,
	const std::string& title = "Local vs system certificate");

void plot_certificate_tuning_compare(
	const CertificateSweep& before,
	const CertificateSweep& after,
	const std::string& title = "Control tuning: passivity");

void plot_certificate_dw_slice(
	const Eigen::MatrixXcd& Y,
	double freq_Hz,
	const std::string& title = "DW-style Hermitian slice");

void plot_certificate_numerical_range(
	const Eigen::MatrixXcd& Y,
	double freq_Hz,
	double phase_limit_deg = 90.0,
	const std::string& title = "Numerical range W(Y)");

void plot_certificate_dw_shell(
	const Eigen::MatrixXcd& Y,
	double freq_Hz,
	const CertificateSpec& spec = {},
	const std::string& title = "DW shell (xz projection)");

void plot_certificate_geometric_sweep(
	const CertificateSweep& sweep,
	const std::string& title = "Geometric certificates");

#endif // HARMONY_SOLVER_CERTIFICATE_STABILITY_CERTIFICATE_H
