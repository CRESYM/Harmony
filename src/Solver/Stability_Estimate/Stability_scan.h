#pragma once
/**
 * @file Stability_scan.h
 * @brief Stability boundary scan: the small-signal verdict over one scan variable.
 *
 * A scan variable x (share of grid-following generation, short-circuit ratio, a controller gain,
 * ...) is stepped over a grid of values. At every value the caller builds the case, finds its
 * operating point and runs a stability study into the output folder of that point; the scan reads
 * the verdict of the exact generalized Nyquist count (Z), the closest approach of the characteristic
 * loci to -1 and the critical mode (frequency, damping ratio) from the files of the study.
 * Between the last acceptable and the first unacceptable value of the grid the boundary is then
 * bisected. Criteria: "stable" (Z = 0), "min_distance" (min |1 + lambda| >= threshold) and
 * "damping" (damping ratio of the least damped mode of the loci >= threshold, in %: a mode is estimated at
 * every dip of every locus, see StabilityEstimate::LociData::modes; older files without that list: the critical mode).
 *
 * Output: <name>_scan.csv (one row per evaluated value, sorted), <name>_scan.json (settings,
 * points, boundary) and the per-point study files in <name>_scan/point_<k>/.
 *
 * The JSON computation "stability_scan" drives it from a case file; C++ examples call
 * runStabilityScan with their own build function (example_gfl_gfm_share).
 */
#include <functional>
#include <limits>
#include <string>
#include <vector>

struct StabilityScanPoint {
    double x = 0.0;
    bool evaluated = false;          ///< the study ran and wrote its result files
    std::string message;             ///< why not (no operating point, failed study, ...)
    int Z = -1;                      ///< closed-loop RHP poles of the exact count (-1: unknown)
    std::string verdict;             ///< stable / marginal / unstable / undetermined
    double minDistance = std::numeric_limits<double>::quiet_NaN();     ///< closest approach |1 + lambda|
    double minDistanceHz = std::numeric_limits<double>::quiet_NaN();
    double modeHz = std::numeric_limits<double>::quiet_NaN();          ///< critical mode frequency
    double modeZetaPct = std::numeric_limits<double>::quiet_NaN();     ///< critical mode damping ratio (%)
    std::string dominantDevice;      ///< largest participation in the mode shape
    double dominantShare = std::numeric_limits<double>::quiet_NaN();
    double leastHz = std::numeric_limits<double>::quiet_NaN();         ///< least damped mode of the loci (all dips)
    double leastZetaPct = std::numeric_limits<double>::quiet_NaN();    ///< its damping ratio (%): the "damping" criterion
    std::string leastDevice;         ///< largest participation in the least damped mode
    bool bisection = false;          ///< added by the bisection (not on the grid)
};

struct StabilityScanSettings {
    std::string name = "scan";
    std::string variable = "x";      ///< axis label
    std::string unit;
    std::vector<double> values;      ///< grid (ascending or descending; the scan keeps its order)
    std::string criterion = "stable";
    double threshold = 0.0;          ///< min_distance: |1 + lambda|; damping: %
    int bisectSteps = 6;
    bool plot = false;               ///< HarmonyUI plot after the scan
};

struct StabilityScanResult {
    StabilityScanSettings settings;
    std::vector<StabilityScanPoint> points;   ///< in the order of the variable
    bool boundaryFound = false;
    double boundary = std::numeric_limits<double>::quiet_NaN();   ///< last acceptable value (bisected)
    double boundaryUnacceptable = std::numeric_limits<double>::quiet_NaN();   ///< first unacceptable value
    std::string summary;
};

/// Runs one point: build the case for @p x, solve its operating point, run the study so that its
/// files land in the current harmony_output directory. @return the file stem of the study (e.g.
/// "system", "MMC1_AC"); throw or return "" when the point cannot be evaluated.
using StabilityScanRunner = std::function<std::string(double x)>;

/// Is the point acceptable under the criterion? (false if not evaluated)
bool stabilityScanAcceptable(const StabilityScanPoint& p, const std::string& criterion, double threshold);

/// Reads the result files <stem>_nyquist.json and <stem>_margins.json in @p dir.
StabilityScanPoint readStabilityScanPoint(const std::string& dir, const std::string& stem, double x);

/// Runs the grid and the bisection, writes <name>_scan.csv / .json to the current output folder
/// (point folders below it) and, with settings.plot, opens the HarmonyUI plot.
StabilityScanResult runStabilityScan(const StabilityScanSettings& settings, const StabilityScanRunner& run);
