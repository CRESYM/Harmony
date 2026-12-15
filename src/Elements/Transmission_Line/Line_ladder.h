#pragma once
/**
 * @file Line_ladder.h
 * @brief Lumped T-section ladder of a (multi-conductor) line for the network state-space model.
 *
 * Per-unit-length R', L', G', C' (n x n) are taken from the line's own Z'(jw) and Y'(jw) at a
 * fit frequency (R' = Re Z', L' = Im Z'/w, G' = Re Y', C' = Im Y'/w). The line of length l is cut
 * into N sections of length d = l/N:
 *
 *   port 1 --[R'd/2, L'd/2]-- v_1 --[R'd, L'd]-- v_2 ... v_N --[R'd/2, L'd/2]-- port 2
 *                              |                          |
 *                          (G'd, C'd)                 (G'd, C'd)
 *
 * States: the N+1 series currents and the N shunt-node voltages (each an n-vector).
 * Port currents (into the element): i(1) = i_0, i(2) = -i_N; D = 0.
 * Frequency dependence of R', L' (skin effect, earth return) is frozen at the fit frequency.
 */
#include <Eigen/Dense>
#include <functional>
#include <string>
#include <vector>

/**
 * Wideband series impedance per unit length:
 *
 *   Z'(s) = R0 + s Linf + sum_m  s R_m / (s + p_m),   p_m > 0 real, R0, R_m >= 0, Linf > 0
 *
 * Each term is a resistance R_m in parallel with an inductance R_m / p_m (series Foster network), so
 * the model is passive by construction. It is fitted to the line's own Z'(jw) (skin effect, earth
 * return) with fixed, logarithmically spaced poles and non-negative least squares in the modal
 * domain of L' at the fit frequency (constant real transformation T, R_m = T diag(r_m) T^T).
 */
struct WidebandSeriesFit {
    Eigen::MatrixXd R0, Linf;
    std::vector<double> poles;             ///< rad/s
    std::vector<Eigen::MatrixXd> Rm;       ///< ohm/m
    double maxRelError = 0.0;              ///< max_k |Zfit - Z'|_F / |Z'|_F over the fitted band
    double fmin = 0.0, fmax = 0.0;
    Eigen::MatrixXcd evaluate(double omega) const;
};

class LadderLine {
public:
    virtual ~LadderLine() = default;
    /// @param sections number of T-sections (0 = automatic); @param fitFrequencyHz frequency for R', L', G', C'.
    void setLadderOptions(int sections, double fitFrequencyHz) {
        ladder_sections_ = sections;
        if (fitFrequencyHz > 0.0) ladder_fit_hz_ = fitFrequencyHz;
    }
    /// "ladder" (R', L' frozen at the fit frequency) or "wideband" (frequency-dependent series
    /// impedance fitted over [fmin, fmax] with @p poles real poles; 0 = one per decade, at least 3).
    void setLineModel(bool wideband, double fmaxHz = 0.0, int poles = 0, double fminHz = 0.0) {
        wideband_ = wideband;
        if (fmaxHz > 0.0) wideband_fmax_ = fmaxHz;
        if (fminHz > 0.0) wideband_fmin_ = fminHz;
        wideband_poles_ = poles;
    }
    /// Damping of the ladder's own cut-off for travelling-wave fronts (wideband model only; 0 = off).
    /// The fraction @p gamma of the high-frequency inductance of each section gets a parallel resistance with its
    /// corner at the section cut-off frequency 2 v / d, so the response below the cut-off is unchanged and the
    /// overshoot of the lumped ladder at a wavefront (about 25 % of the step, for any number of sections) goes away.
    void setFrontDamping(double gamma) { front_damping_ = gamma; }
    /// Scales the DC term R0 of the wideband fit (1 = the conductor data). PSCAD's cable with its
    /// DC correction (Type 1) has 0.979 of the geometric loop resistance (cable-only runs a1 / a2, 4.3474 / 4.4406 ohm).
    void setDcResistanceScale(double k) { dc_r_scale_ = k; wideband_fit_ = WidebandSeriesFit{}; }
    double frontDamping() const { return front_damping_; }
    bool isWideband() const { return wideband_; }
    double widebandMaxFrequency() const { return wideband_fmax_; }
    int ladderSections() const { return ladder_sections_; }
    double ladderFitFrequency() const { return ladder_fit_hz_; }

    /// Automatic section count: sections no longer than a tenth of the wavelength at kLadderMaxFrequency.
    static int autoSections(const Eigen::MatrixXd& Lp, const Eigen::MatrixXd& Cp, double length);

    /// Build the ladder port model; returns false if the data are not usable.
    static bool ladderStateSpace(const Eigen::MatrixXd& Rp, const Eigen::MatrixXd& Lp,
        const Eigen::MatrixXd& Gp, const Eigen::MatrixXd& Cp, double length, int sections,
        Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D);

    /// Fit Z'(jw) (n x n, ohm/m; @p Zp takes omega in rad/s) with the passive real-pole model above.
    static WidebandSeriesFit fitSeriesImpedance(const std::function<Eigen::MatrixXcd(double)>& Zp,
        double refHz, double fminHz, double fmaxHz, int poles);

    /// Ladder with the wideband series branch: extra states w_km (current of the inductor of term m in
    /// series branch k), dw_km/dt = p_m (i_k - w_km).
    static bool widebandStateSpace(const WidebandSeriesFit& fit,
        const Eigen::MatrixXd& Gp, const Eigen::MatrixXd& Cp, double length, int sections,
        Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D);

    /// Shared by the line elements: ladder or wideband port model from Z'(jw) and the frozen R', L', G', C'.
    bool linePortStateSpace(const std::string& name, const std::function<Eigen::MatrixXcd(double)>& Zp,
        const Eigen::MatrixXd& Rp, const Eigen::MatrixXd& Lp, const Eigen::MatrixXd& Gp, const Eigen::MatrixXd& Cp,
        double length, Eigen::MatrixXd& A, Eigen::MatrixXd& B, Eigen::MatrixXd& C, Eigen::MatrixXd& D) const;
    /// Fit of the last linePortStateSpace call (empty poles when the plain ladder was used).
    const WidebandSeriesFit& widebandFit() const { return wideband_fit_; }

    static constexpr double kLadderMaxFrequency = 2000.0;   ///< Hz, for the automatic section count
    static constexpr int kLadderMaxSections = 200;

protected:
    int ladder_sections_ = 0;       ///< 0 = automatic
    double ladder_fit_hz_ = 50.0;   ///< fit frequency for R', L', G', C'
    bool wideband_ = false;
    double wideband_fmin_ = 0.1, wideband_fmax_ = 10e3;
    int wideband_poles_ = 0;
    double front_damping_ = 0.0;    ///< 0 = off, 0.1 recommended for switching transients (sections of about 2.5 km for an OHL)
    double dc_r_scale_ = 1.0;       ///< scale of the wideband fit's DC term R0
    mutable WidebandSeriesFit wideband_fit_;
    mutable bool wideband_reported_ = false;
};
