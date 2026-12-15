/**
 * @file Stability_scan.cpp
 * @brief Stability boundary scan, see Stability_scan.h.
 */
#include "Stability_scan.h"

#include "core/Output_paths.h"
#include "ui/Visualization.h"

#include "core/Json.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;

namespace {

double numberOr(const nlohmann::json& j, const char* key) {
    if (!j.contains(key) || !j.at(key).is_number()) return std::numeric_limits<double>::quiet_NaN();
    return j.at(key).get<double>();
}

std::string fmt(double v, int digits = 6) {
    if (!std::isfinite(v)) return "";
    std::ostringstream os;
    os << std::setprecision(digits) << v;
    return os.str();
}

std::string jsonNum(double v) { return std::isfinite(v) ? fmt(v, 10) : std::string("null"); }

std::string escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if (c == '\n') { o += "\\n"; continue; }
        o += c;
    }
    return o;
}

} // namespace

bool stabilityScanAcceptable(const StabilityScanPoint& p, const std::string& criterion, double threshold) {
    if (!p.evaluated) return false;
    // A mode at s = 0 (the common angle of an island) keeps Z = 0 "marginal": no pole in the right half-plane.
    const bool noRhp = p.Z == 0 && (p.verdict == "stable" || p.verdict == "marginal");
    if (criterion == "min_distance") return noRhp && std::isfinite(p.minDistance) && p.minDistance >= threshold;
    if (criterion == "damping") {
        // the least damped mode of all dips of the loci; the critical (closest-approach) mode only for older files
        const double z = std::isfinite(p.leastZetaPct) ? p.leastZetaPct : p.modeZetaPct;
        return noRhp && (!std::isfinite(z) || z >= threshold);
    }
    return noRhp;
}

StabilityScanPoint readStabilityScanPoint(const std::string& dir, const std::string& stem, double x) {
    StabilityScanPoint p;
    p.x = x;
    const std::filesystem::path base(dir);
    std::ifstream ny(base / (stem + "_nyquist.json"));
    if (!ny) { p.message = "no result of the stability study (" + stem + "_nyquist.json)"; return p; }
    try {
        const nlohmann::json n = nlohmann::json::parse(ny);
        p.Z = n.value("closed_loop_open_rhp_poles", n.value("closed_loop_rhp_poles", -1));
        p.verdict = n.value("verdict", std::string("undetermined"));
        p.evaluated = true;
        // the study recorded that it had no valid operating point (failed OPF / power flow)
        if (n.contains("operating_point") && n.at("operating_point").is_object()
            && n.at("operating_point").value("failed", false)) {
            p.evaluated = false;
            p.message = "no operating point: " + n.at("operating_point").value("source", std::string())
                + (n.at("operating_point").value("note", std::string()).empty() ? std::string()
                   : " (" + n.at("operating_point").value("note", std::string()) + ")");
            return p;
        }
    }
    catch (const std::exception& e) {
        p.message = std::string("unreadable count: ") + e.what();
        return p;
    }
    std::ifstream mg(base / (stem + "_margins.json"));
    if (mg) {
        try {
            const nlohmann::json m = nlohmann::json::parse(mg);
            p.minDistance = numberOr(m, "min_distance");
            p.minDistanceHz = numberOr(m, "min_distance_frequency_hz");
            p.modeHz = numberOr(m, "critical_mode_frequency_hz");
            const double z = numberOr(m, "critical_mode_damping_ratio");
            p.modeZetaPct = std::isfinite(z) ? 100.0 * z : z;
            if (m.contains("mode_shape") && m.at("mode_shape").is_array() && !m.at("mode_shape").empty()) {
                p.dominantDevice = m.at("mode_shape").at(0).value("device", std::string());
                p.dominantShare = numberOr(m.at("mode_shape").at(0), "participation");
            }
            const double zl = numberOr(m, "least_damped_mode_damping_ratio");
            p.leastHz = numberOr(m, "least_damped_mode_frequency_hz");
            p.leastZetaPct = std::isfinite(zl) ? 100.0 * zl : zl;
            if (m.contains("least_damped_mode_device") && m.at("least_damped_mode_device").is_string())
                p.leastDevice = m.at("least_damped_mode_device").get<std::string>();
        }
        catch (const std::exception&) {}
    }
    return p;
}

StabilityScanResult runStabilityScan(const StabilityScanSettings& settings, const StabilityScanRunner& run) {
    StabilityScanResult r;
    r.settings = settings;
    if (settings.values.empty()) throw std::invalid_argument("stability_scan: no values of the scan variable.");
    const std::filesystem::path outDir = harmony_output::directory();
    const std::filesystem::path pointRoot = outDir / (settings.name + "_scan");
    int counter = 0;
    auto evaluate = [&](double x, bool bisection) {
        const std::filesystem::path dir = pointRoot / ("point_" + std::to_string(counter++));
        std::filesystem::create_directories(dir);
        StabilityScanPoint p;
        p.x = x;
        std::string stem;
        // the study writes into the folder of the point; its console output goes to log.txt there
        std::ostringstream log;
        std::streambuf* oldOut = std::cout.rdbuf(log.rdbuf());
        std::streambuf* oldErr = std::cerr.rdbuf(log.rdbuf());
        harmony_output::setDirectory(dir);
        try {
            stem = run(x);
        }
        catch (const std::exception& e) {
            p.message = e.what();
        }
        std::cout.rdbuf(oldOut);
        std::cerr.rdbuf(oldErr);
        harmony_output::setDirectory(outDir);
        { std::ofstream lf(dir / "log.txt"); lf << log.str(); }
        if (log.str().find("power flow did not converge") != std::string::npos) {
            // the study would use the device set-points: not an operating point of this case
            p.message = "no operating point: the power flow did not converge";
            stem.clear();
        }
        if (!stem.empty()) {
            const std::string msg = p.message;
            p = readStabilityScanPoint(dir.string(), stem, x);
            if (!p.evaluated && !msg.empty()) p.message = msg;
        }
        else if (p.message.empty())
            p.message = "the study did not run (see " + (dir / "log.txt").string() + ")";
        if (!p.evaluated && p.message.find("power flow") == std::string::npos
            && p.message.rfind("no operating point", 0) != 0) {
            // name the first warning of the log, it says what failed
            const std::string text = log.str();
            const auto w = text.find("[WARN]");
            if (w != std::string::npos) p.message = text.substr(w, text.find('\n', w) - w);
        }
        p.bisection = bisection;
        const bool ok = stabilityScanAcceptable(p, settings.criterion, settings.threshold);
        std::cout << "[stability_scan] " << settings.variable << " = " << fmt(x) << (settings.unit.empty() ? "" : " " + settings.unit)
                  << ": ";
        if (!p.evaluated) std::cout << "not evaluated (" << p.message << ")";
        else {
            std::cout << "Z = " << p.Z << " (" << p.verdict << ")";
            if (std::isfinite(p.minDistance)) std::cout << ", min |1+lambda| = " << fmt(p.minDistance, 4) << " at " << fmt(p.minDistanceHz, 4) << " Hz";
            if (std::isfinite(p.modeZetaPct)) std::cout << ", critical mode " << fmt(p.modeHz, 4) << " Hz, damping " << fmt(p.modeZetaPct, 3) << "%";
            if (std::isfinite(p.leastZetaPct) && !(std::isfinite(p.modeHz) && std::abs(p.leastHz - p.modeHz) <= 1e-6 * p.leastHz))
                std::cout << ", least damped mode " << fmt(p.leastHz, 4) << " Hz, damping " << fmt(p.leastZetaPct, 3) << "%"
                          << (p.leastDevice.empty() ? std::string() : " (" + p.leastDevice + ")");
            std::cout << (ok ? " -> acceptable" : " -> NOT acceptable");
        }
        std::cout << std::endl;
        return p;
    };
    std::cout << "[stability_scan] " << settings.name << ": " << settings.values.size() << " values of " << settings.variable
              << ", criterion " << settings.criterion;
    if (settings.criterion != "stable") std::cout << " >= " << settings.threshold << (settings.criterion == "damping" ? " %" : "");
    std::cout << " (study files in " << pointRoot.string() << ")" << std::endl;

    std::vector<StabilityScanPoint> grid;
    for (double x : settings.values) grid.push_back(evaluate(x, false));
    // boundary: the first change from acceptable to unacceptable along the grid (both evaluated)
    std::vector<StabilityScanPoint> all = grid;
    for (size_t k = 0; k + 1 < grid.size(); ++k) {
        const bool a = stabilityScanAcceptable(grid[k], settings.criterion, settings.threshold);
        const bool b = stabilityScanAcceptable(grid[k + 1], settings.criterion, settings.threshold);
        if (!(grid[k].evaluated && grid[k + 1].evaluated) || a == b) continue;
        double good = a ? grid[k].x : grid[k + 1].x, bad = a ? grid[k + 1].x : grid[k].x;
        for (int it = 0; it < settings.bisectSteps; ++it) {
            const double mid = 0.5 * (good + bad);
            const StabilityScanPoint p = evaluate(mid, true);
            all.push_back(p);
            if (!p.evaluated) break;
            if (stabilityScanAcceptable(p, settings.criterion, settings.threshold)) good = mid; else bad = mid;
        }
        r.boundaryFound = true;
        r.boundary = good;
        r.boundaryUnacceptable = bad;
        break;
    }
    // keep the order of the variable (ascending or descending as given)
    const bool ascending = settings.values.size() < 2 || settings.values.back() >= settings.values.front();
    std::stable_sort(all.begin(), all.end(), [&](const StabilityScanPoint& a, const StabilityScanPoint& b) {
        return ascending ? a.x < b.x : a.x > b.x; });
    r.points = all;

    std::ostringstream sum;
    const std::string u = settings.unit.empty() ? "" : " " + settings.unit;
    int nOk = 0, nEval = 0;
    for (const auto& p : grid) { nEval += p.evaluated; nOk += stabilityScanAcceptable(p, settings.criterion, settings.threshold); }
    if (r.boundaryFound)
        sum << "boundary of " << settings.variable << ": " << fmt(r.boundary, 5) << u << " acceptable, "
            << fmt(r.boundaryUnacceptable, 5) << u << " not (" << settings.criterion << ")";
    else if (nEval == 0) sum << "no value could be evaluated";
    else if (nOk == nEval) sum << "acceptable over the whole range (" << settings.criterion << ")";
    else if (nOk == 0) sum << "not acceptable anywhere in the range (" << settings.criterion << ")";
    else sum << "acceptable and unacceptable values are separated by values that could not be evaluated";
    r.summary = sum.str();
    std::cout << "[stability_scan] " << settings.name << ": " << r.summary << " -> " << settings.name << "_scan.csv, "
              << settings.name << "_scan.json" << std::endl;

    {
        std::ofstream c(harmony_output::file(settings.name + "_scan.csv"));
        c << "x,evaluated,acceptable,Z,verdict,min_abs_1_plus_lambda,min_distance_hz,mode_hz,mode_damping_pct,dominant_device,dominant_share,bisection,message,"
             "least_damped_hz,least_damped_pct,least_damped_device\n";
        for (const auto& p : r.points) {
            std::string msg = p.message;
            std::replace(msg.begin(), msg.end(), ',', ';');
            std::replace(msg.begin(), msg.end(), '\n', ' ');
            c << std::setprecision(10) << p.x << ',' << p.evaluated << ','
              << stabilityScanAcceptable(p, settings.criterion, settings.threshold) << ',' << p.Z << ',' << p.verdict << ','
              << fmt(p.minDistance, 8) << ',' << fmt(p.minDistanceHz, 8) << ',' << fmt(p.modeHz, 8) << ','
              << fmt(p.modeZetaPct, 6) << ',' << p.dominantDevice << ',' << fmt(p.dominantShare, 6) << ','
              << p.bisection << ',' << msg << ',' << fmt(p.leastHz, 8) << ',' << fmt(p.leastZetaPct, 6) << ','
              << p.leastDevice << '\n';
        }
    }
    {
        std::ofstream j(harmony_output::file(settings.name + "_scan.json"));
        j << "{\n  \"kind\": \"stability_scan\",\n"
          << "  \"name\": \"" << escape(settings.name) << "\",\n"
          << "  \"variable\": \"" << escape(settings.variable) << "\",\n"
          << "  \"unit\": \"" << escape(settings.unit) << "\",\n"
          << "  \"criterion\": \"" << escape(settings.criterion) << "\",\n"
          << "  \"threshold\": " << jsonNum(settings.threshold) << ",\n"
          << "  \"boundary_found\": " << (r.boundaryFound ? "true" : "false") << ",\n"
          << "  \"boundary\": " << jsonNum(r.boundary) << ",\n"
          << "  \"boundary_unacceptable\": " << jsonNum(r.boundaryUnacceptable) << ",\n"
          << "  \"summary\": \"" << escape(r.summary) << "\",\n"
          << "  \"points\": [\n";
        for (size_t i = 0; i < r.points.size(); ++i) {
            const auto& p = r.points[i];
            j << "    {\"x\": " << jsonNum(p.x) << ", \"evaluated\": " << (p.evaluated ? "true" : "false")
              << ", \"acceptable\": " << (stabilityScanAcceptable(p, settings.criterion, settings.threshold) ? "true" : "false")
              << ", \"Z\": " << p.Z << ", \"verdict\": \"" << escape(p.verdict) << "\""
              << ", \"min_distance\": " << jsonNum(p.minDistance) << ", \"min_distance_hz\": " << jsonNum(p.minDistanceHz)
              << ", \"mode_hz\": " << jsonNum(p.modeHz) << ", \"mode_damping_pct\": " << jsonNum(p.modeZetaPct)
              << ", \"dominant_device\": \"" << escape(p.dominantDevice) << "\", \"dominant_share\": " << jsonNum(p.dominantShare)
              << ", \"least_damped_hz\": " << jsonNum(p.leastHz) << ", \"least_damped_pct\": " << jsonNum(p.leastZetaPct)
              << ", \"least_damped_device\": \"" << escape(p.leastDevice) << "\""
              << ", \"bisection\": " << (p.bisection ? "true" : "false")
              << ", \"message\": \"" << escape(p.message) << "\"}" << (i + 1 < r.points.size() ? "," : "") << "\n";
        }
        j << "  ]\n}\n";
    }
    if (settings.plot) {
        StabilityScanPlotData pd;
        pd.variable = settings.variable;
        pd.unit = settings.unit;
        pd.criterion = settings.criterion;
        pd.threshold = settings.threshold;
        pd.summary = settings.name + ": " + r.summary;
        pd.boundaryFound = r.boundaryFound;
        pd.boundary = r.boundary;
        pd.boundaryUnacceptable = r.boundaryUnacceptable;
        for (const auto& p : r.points) {
            if (!p.evaluated) continue;
            pd.x.push_back(p.x);
            pd.acceptable.push_back(stabilityScanAcceptable(p, settings.criterion, settings.threshold));
            pd.minDistance.push_back(p.minDistance);
            pd.modeZetaPct.push_back(std::isfinite(p.leastZetaPct) ? p.leastZetaPct : p.modeZetaPct);   // as the criterion
            pd.Z.push_back(p.Z);
        }
        stability_scan_plot_implot(pd, "Stability scan: " + settings.name);
    }
    return r;
}
