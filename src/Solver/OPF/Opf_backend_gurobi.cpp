// Gurobi backend of the OPF model (see Opf_model.h).
//
// Gurobi is loaded at run time: Harmony is not linked to it, so every build starts and runs without
// Gurobi, and uses it when its library is found. Only the C API is used (its functions are looked up by name),
// so no Gurobi header or import library is needed at build time and any Gurobi 9.5 or newer works.
//
// The library is searched in this order (the first that loads is kept for the process):
//   1. HARMONY_GUROBI_LIBRARY: full path of gurobiXXX.dll / libgurobiXXX.so / libgurobiXXX.dylib;
//   2. GUROBI_HOME (set by the Gurobi installer): its bin (Windows) or lib folder;
//   3. the installation given with -DGUROBI_PATH at configure time (HARMONY_GUROBI_HINT);
//   4. the usual installation folders (C:\gurobi*\win64, /opt/gurobi*/linux64, /Library/gurobi*/macos_universal2);
//   5. the library names on the system search path (PATH, LD_LIBRARY_PATH, DYLD_LIBRARY_PATH).
// The newest version found in a folder is taken. A licence is checked only when an OPF is solved: a Gurobi
// without a licence is passed over by the automatic choice (see Model::optimize).
#include "Opf_model.h"
#ifdef HARMONY_HAVE_GUROBI

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
// The three kernel32 functions, declared here instead of <windows.h>: windows.h pulls in rpcndr.h, whose
// 'byte' clashes with std::byte under the precompiled header's 'using namespace std' (error C2872). The
// declarations match windows.h (HMODULE = HINSTANCE__*, FARPROC = INT_PTR (WINAPI*)(), BOOL = int).
struct HINSTANCE__;
extern "C" {
__declspec(dllimport) HINSTANCE__* __stdcall LoadLibraryExA(const char* name, void* file, unsigned long flags);
__declspec(dllimport) long long(__stdcall* __stdcall GetProcAddress(HINSTANCE__* module, const char* name))();
__declspec(dllimport) int __stdcall FreeLibrary(HINSTANCE__* module);
}
#else
#include <dlfcn.h>

using namespace std;
using namespace std::complex_literals;
using namespace Eigen;
#endif

namespace opf {

namespace {

// ---- the part of gurobi_c.h that is used (stable since Gurobi 9)
struct GRBenv;
struct GRBmodel;
constexpr double GRB_INFINITY = 1e100;
constexpr char GRB_CONTINUOUS = 'C', GRB_BINARY = 'B';
constexpr char GRB_LESS_EQUAL = '<', GRB_EQUAL = '=', GRB_GREATER_EQUAL = '>';
enum { GRB_OPTIMAL = 2, GRB_INFEASIBLE = 3, GRB_INF_OR_UNBD = 4, GRB_UNBOUNDED = 5, GRB_ITERATION_LIMIT = 7,
       GRB_TIME_LIMIT = 9, GRB_NUMERIC = 12, GRB_SUBOPTIMAL = 13 };

struct Api {
    bool ok = false;
    std::string path, error;
    int (*emptyenv)(GRBenv**) = nullptr;
    int (*emptyenvinternal)(GRBenv**, int, int, int) = nullptr;
    int (*startenv)(GRBenv*) = nullptr;
    void (*freeenv)(GRBenv*) = nullptr;
    int (*setintparam)(GRBenv*, const char*, int) = nullptr;
    int (*setdblparam)(GRBenv*, const char*, double) = nullptr;
    const char* (*geterrormsg)(GRBenv*) = nullptr;
    int (*newmodel)(GRBenv*, GRBmodel**, const char*, int, double*, double*, double*, char*, char**) = nullptr;
    int (*addconstr)(GRBmodel*, int, int*, double*, char, double, const char*) = nullptr;
    int (*addqconstr)(GRBmodel*, int, int*, double*, int, int*, int*, double*, char, double, const char*) = nullptr;
    int (*addqpterms)(GRBmodel*, int, int*, int*, double*) = nullptr;
    int (*setdblattr)(GRBmodel*, const char*, double) = nullptr;
    int (*optimize)(GRBmodel*) = nullptr;
    int (*getintattr)(GRBmodel*, const char*, int*) = nullptr;
    int (*getdblattrarray)(GRBmodel*, const char*, int, int, double*) = nullptr;
    GRBenv* (*getenv)(GRBmodel*) = nullptr;
    int (*freemodel)(GRBmodel*) = nullptr;
    void (*version)(int*, int*, int*) = nullptr;
    int (*reset)(GRBmodel*, int) = nullptr;   // optional: discard the last solve before a retry
};

#ifdef _WIN32
using Handle = HINSTANCE__*;
Handle openLib(const std::string& p) { return LoadLibraryExA(p.c_str(), nullptr, 0); }
void* sym(Handle h, const char* n) { return reinterpret_cast<void*>(GetProcAddress(h, n)); }
void closeLib(Handle h) { FreeLibrary(h); }
const std::regex kLibName(R"(gurobi(\d+)\.dll)", std::regex::icase);
const char* kSub[] = { "bin" };
#elif defined(__APPLE__)
using Handle = void*;
Handle openLib(const std::string& p) { return dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL); }
void* sym(Handle h, const char* n) { return dlsym(h, n); }
void closeLib(Handle h) { dlclose(h); }
const std::regex kLibName(R"(libgurobi(\d+)\.dylib)");
const char* kSub[] = { "lib" };
#else
using Handle = void*;
Handle openLib(const std::string& p) { return dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL); }
void* sym(Handle h, const char* n) { return dlsym(h, n); }
void closeLib(Handle h) { dlclose(h); }
const std::regex kLibName(R"(libgurobi(\d+)\.so(\.[0-9.]+)?)");
const char* kSub[] = { "lib" };
#endif

std::string env(const char* n) {
    const char* v = std::getenv(n);
    return v ? std::string(v) : std::string();
}

// Gurobi libraries in a folder, newest version first.
std::vector<std::string> libsIn(const std::filesystem::path& dir) {
    std::vector<std::pair<int, std::string>> found;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return {};
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        std::smatch m;
        const std::string name = e.path().filename().string();
        if (std::regex_match(name, m, kLibName)) found.emplace_back(std::stoi(m[1].str()), e.path().string());
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::string> out;
    for (auto& f : found) out.push_back(f.second);
    return out;
}

// An installation folder (with bin/ or lib/), or the library folder itself.
void addInstallation(const std::string& root, std::vector<std::string>& c) {
    if (root.empty()) return;
    const std::filesystem::path r(root);
    for (const char* s : kSub)
        for (auto& p : libsIn(r / s)) c.push_back(p);
    for (auto& p : libsIn(r)) c.push_back(p);
}

// Folders such as C:\gurobi1301\win64 under a parent, newest first.
void addInstallationsUnder(const std::filesystem::path& parent, const char* platform, std::vector<std::string>& c) {
    std::error_code ec;
    if (!std::filesystem::is_directory(parent, ec)) return;
    std::vector<std::string> roots;
    for (const auto& e : std::filesystem::directory_iterator(parent, ec)) {
        const std::string name = e.path().filename().string();
        if (name.rfind("gurobi", 0) == 0) roots.push_back((e.path() / platform).string());
    }
    std::sort(roots.rbegin(), roots.rend());
    for (auto& r : roots) addInstallation(r, c);
}

std::vector<std::string> candidates() {
    std::vector<std::string> c;
    if (const std::string p = env("HARMONY_GUROBI_LIBRARY"); !p.empty()) c.push_back(p);
    addInstallation(env("GUROBI_HOME"), c);
#ifdef HARMONY_GUROBI_HINT
    addInstallation(HARMONY_GUROBI_HINT, c);
#endif
#ifdef _WIN32
    addInstallationsUnder("C:\\", "win64", c);
    for (int v : { 140, 130, 120, 110, 100, 95 }) c.push_back("gurobi" + std::to_string(v) + ".dll");
#elif defined(__APPLE__)
    addInstallationsUnder("/Library", "macos_universal2", c);
    addInstallationsUnder("/opt", "macos_universal2", c);
    for (int v : { 140, 130, 120, 110, 100, 95 }) c.push_back("libgurobi" + std::to_string(v) + ".dylib");
#else
    addInstallationsUnder("/opt", "linux64", c);
    addInstallationsUnder("/opt", "armlinux64", c);
    for (int v : { 140, 130, 120, 110, 100, 95 }) c.push_back("libgurobi" + std::to_string(v) + ".so");
#endif
    return c;
}

template <class F>
bool bind(Handle h, const char* name, F& f) {
    f = reinterpret_cast<F>(sym(h, name));
    return f != nullptr;
}

Api load() {
    Api a;
    std::string tried;
    for (const auto& path : candidates()) {
        Handle h = openLib(path);
        if (!h) { tried += (tried.empty() ? "" : ", ") + path; continue; }
        bool ok = true;
        ok &= bind(h, "GRBemptyenv", a.emptyenv) || bind(h, "GRBemptyenvinternal", a.emptyenvinternal);
        ok &= bind(h, "GRBstartenv", a.startenv);
        ok &= bind(h, "GRBfreeenv", a.freeenv);
        ok &= bind(h, "GRBsetintparam", a.setintparam);
        ok &= bind(h, "GRBsetdblparam", a.setdblparam);
        ok &= bind(h, "GRBgeterrormsg", a.geterrormsg);
        ok &= bind(h, "GRBnewmodel", a.newmodel);
        ok &= bind(h, "GRBaddconstr", a.addconstr);
        ok &= bind(h, "GRBaddqconstr", a.addqconstr);
        ok &= bind(h, "GRBaddqpterms", a.addqpterms);
        ok &= bind(h, "GRBsetdblattr", a.setdblattr);
        ok &= bind(h, "GRBoptimize", a.optimize);
        ok &= bind(h, "GRBgetintattr", a.getintattr);
        ok &= bind(h, "GRBgetdblattrarray", a.getdblattrarray);
        ok &= bind(h, "GRBgetenv", a.getenv);
        ok &= bind(h, "GRBfreemodel", a.freemodel);
        ok &= bind(h, "GRBversion", a.version);
        bind(h, "GRBreset", a.reset);
        if (!ok) {
            closeLib(h);
            a = Api();
            tried += (tried.empty() ? "" : ", ") + path + " (not a Gurobi C library)";
            continue;
        }
        a.ok = true;
        a.path = path;
        return a;   // the library stays loaded for the process
    }
    a.error = "the Gurobi library was not found (set GUROBI_HOME, as the Gurobi installer does, or "
              "HARMONY_GUROBI_LIBRARY to the full path of the library)";
    return a;
}

const Api& api() {
    static std::once_flag once;
    static Api a;
    std::call_once(once, [] { a = load(); });
    return a;
}

}  // namespace

bool gurobiLibraryFound(std::string* where) {
    const Api& a = api();
    if (where) {
        if (a.ok) {
            int maj = 0, min = 0, tech = 0;
            a.version(&maj, &min, &tech);
            *where = a.path + " (Gurobi " + std::to_string(maj) + "." + std::to_string(min) + "." + std::to_string(tech) + ")";
        }
        else {
            *where = a.error;
        }
    }
    return a.ok;
}

Status solveGurobi(Model& m, const SolveOptions& opt) {
    const Api& g = api();
    if (!g.ok) throw std::runtime_error("Gurobi: " + g.error);

    GRBenv* env = nullptr;
    GRBmodel* model = nullptr;
    auto fail = [&](const std::string& what, int code) {
        const std::string msg = env ? std::string(g.geterrormsg(env)) : std::string();
        if (model) g.freemodel(model);
        if (env) g.freeenv(env);
        throw std::runtime_error("Gurobi error " + std::to_string(code) + " (" + what + ")" + (msg.empty() ? "" : ": " + msg));
    };
    int err = 0;
    if (g.emptyenv) err = g.emptyenv(&env);
    else {
        int maj = 0, min = 0, tech = 0;
        g.version(&maj, &min, &tech);
        err = g.emptyenvinternal(&env, maj, min, tech);
    }
    if (err) fail("environment", err);
    g.setintparam(env, "OutputFlag", opt.solverLog ? 1 : 0);   // before the start: no licence banner
    if ((err = g.startenv(env))) fail("licence or environment start", err);

    const int n = m.numVars();
    QuadExpr objective = m.objective;
    objective.compress();
    // Merged terms, as in the LP file: c_ii^2 - c_ii c_ii of the diagonal cones and repeated indices were passed
    // term by term, and the barrier stalled at its first step on models that it solves from the LP file.
    std::vector<QuadExpr> lins, quads;
    for (const auto& c : m.linear) { lins.push_back(c.expr); lins.back().compress(); }
    for (const auto& c : m.quadratic) { quads.push_back(c.expr); quads.back().compress(); }
    // Columns in the order of their first appearance (objective, linear rows, quadratic rows), as Gurobi's LP reader
    // numbers them. The barrier for quadratic constraints is sensitive to the column order: with the model's own
    // order it stopped with numerical trouble on case9 + HVDC with every setting of the retries below, from the LP
    // file (HARMONY_OPF_WRITE_LP) it solves.
    std::vector<int> col(static_cast<size_t>(n), -1), var;   // model variable -> Gurobi column, and back
    auto see = [&](int v) { if (col[static_cast<size_t>(v)] < 0) { col[static_cast<size_t>(v)] = static_cast<int>(var.size()); var.push_back(v); } };
    auto seeAll = [&](const QuadExpr& e) {
        for (const auto& t : e.lin.terms) see(t.first);
        for (const auto& t : e.quad) { see(t.i); see(t.j); }
    };
    seeAll(objective);
    for (const auto& e : lins) seeAll(e);
    for (const auto& e : quads) seeAll(e);
    for (int i = 0; i < n; ++i) see(i);
    std::vector<double> obj(static_cast<size_t>(n), 0.0), lb(static_cast<size_t>(n)), ub(static_cast<size_t>(n));
    std::vector<char> vt(static_cast<size_t>(n));
    for (const auto& t : objective.lin.terms) obj[static_cast<size_t>(col[static_cast<size_t>(t.first)])] += t.second;
    for (int i = 0; i < n; ++i) {
        const size_t k = static_cast<size_t>(i), c = static_cast<size_t>(col[k]);
        lb[c] = m.lb[k] == -kInf ? -GRB_INFINITY : m.lb[k];
        ub[c] = m.ub[k] == kInf ? GRB_INFINITY : m.ub[k];
        vt[c] = m.type[k] == Binary ? GRB_BINARY : GRB_CONTINUOUS;
    }
    if ((err = g.newmodel(env, &model, "harmony_opf", n, obj.data(), lb.data(), ub.data(), vt.data(), nullptr)))
        fail("model", err);
    GRBenv* menv = g.getenv(model);
    g.setdblparam(menv, "TimeLimit", opt.timeLimit);
    g.setintparam(menv, "Threads", opt.threads);
    g.setintparam(menv, "Presolve", 2);
    g.setintparam(menv, "OutputFlag", opt.solverLog ? 1 : 0);

    auto sense = [](Sense s) { return s == Sense::LessEqual ? GRB_LESS_EQUAL : s == Sense::Equal ? GRB_EQUAL : GRB_GREATER_EQUAL; };
    std::vector<int> li, qi, qj;
    std::vector<double> lv, qv;
    auto split = [&](const QuadExpr& e) {   // expr (sense) 0  ->  linear + quadratic terms (sense) -constant
        li.clear(); lv.clear(); qi.clear(); qj.clear(); qv.clear();
        for (const auto& t : e.lin.terms) { li.push_back(col[static_cast<size_t>(t.first)]); lv.push_back(t.second); }
        for (const auto& t : e.quad) {
            qi.push_back(col[static_cast<size_t>(t.i)]); qj.push_back(col[static_cast<size_t>(t.j)]); qv.push_back(t.coef);
        }
        return -e.lin.constant;
    };
    // A row without terms is left out (as in the LP file) when its constant satisfies it; otherwise it is passed and
    // makes the model infeasible.
    auto trivial = [](const QuadExpr& e, Sense s) {
        if (!e.lin.terms.empty() || !e.quad.empty()) return false;
        const double c = e.lin.constant;
        return s == Sense::LessEqual ? c <= 0.0 : s == Sense::GreaterEqual ? c >= 0.0 : c == 0.0;
    };
    for (size_t r = 0; r < lins.size(); ++r) {
        if (trivial(lins[r], m.linear[r].sense)) continue;
        const double rhs = split(lins[r]);
        if ((err = g.addconstr(model, static_cast<int>(li.size()), li.data(), lv.data(), sense(m.linear[r].sense), rhs, nullptr)))
            fail("linear constraint", err);
    }
    for (size_t r = 0; r < quads.size(); ++r) {
        if (trivial(quads[r], m.quadratic[r].sense)) continue;
        const double rhs = split(quads[r]);
        if ((err = g.addqconstr(model, static_cast<int>(li.size()), li.data(), lv.data(), static_cast<int>(qi.size()),
                 qi.data(), qj.data(), qv.data(), sense(m.quadratic[r].sense), rhs, nullptr)))
            fail("quadratic constraint", err);
    }
    if (!objective.quad.empty()) {
        split(objective);
        if ((err = g.addqpterms(model, static_cast<int>(qi.size()), qi.data(), qj.data(), qv.data())))
            fail("objective", err);
    }
    // The objective constant is not passed (Model::optimize adds it to the objective value): with it, the barrier
    // stalled with numerical trouble on case9 + HVDC that it solves without it.

    if ((err = g.optimize(model))) fail("optimize", err);
    int st = 0;
    g.getintattr(model, "Status", &st);
    // The barrier for quadratic constraints can stop with numerical trouble on the cone relaxation with the branch
    // thermal cones (Gurobi 12.0.2). Which setting solves a case is erratic; on the shipped OPF cases every case was
    // solved by one of these (from the LP files: opf_slo with Aggregate = 0 only, opf_csv_1 with Presolve = 1,
    // ScaleFlag = 2 or Presolve = -1, opf_ieee39_hvdc with the default or BarHomogeneous = 1, NumericFocus = 3).
    // Retry with them before giving up; each try starts from the settings above.
    const std::vector<std::vector<std::pair<const char*, int>>> retries = {
        { { "Aggregate", 0 } },
        { { "Presolve", 1 }, { "ScaleFlag", 2 } },
        { { "Presolve", -1 } },
        { { "BarHomogeneous", 1 }, { "NumericFocus", 3 } },
    };
    const std::vector<std::pair<const char*, int>> defaults = {
        { "Presolve", 2 }, { "Aggregate", 1 }, { "ScaleFlag", -1 }, { "BarHomogeneous", -1 }, { "NumericFocus", 0 } };
    // "Sub-optimal termination" (the barrier stopped short of its tolerances) is no solution: such points passed
    // the acceptance test of Model::optimize (scaled violation below 1e-4) and were 0.02 % (opf_single_area),
    // 0.08 % and 3.5 % (a 415-bus case, with ScaleFlag = 2 and Aggregate = 0) below the optimum. It is treated as
    // numerical trouble: the retries run, and only a point that Gurobi reports optimal is taken.
    bool shortOfTolerances = st == GRB_SUBOPTIMAL;
    if (shortOfTolerances) st = GRB_NUMERIC;
    for (size_t r = 0; r < retries.size() && st == GRB_NUMERIC; ++r) {
        for (const auto& p : defaults) g.setintparam(menv, p.first, p.second);
        std::string what;
        for (const auto& p : retries[r]) {
            g.setintparam(menv, p.first, p.second);
            what += std::string(what.empty() ? "" : ", ") + p.first + " = " + std::to_string(p.second);
        }
        if (opt.verbose)
            std::cout << "[OPF] gurobi: " << (shortOfTolerances ? "stopped short of its tolerances" : "numerical trouble")
                      << ", solving again with " << what << "\n";
        if (g.reset) g.reset(model, 0);
        if ((err = g.optimize(model))) fail("optimize", err);
        g.getintattr(model, "Status", &st);
        // only a solution is taken from a retry: after numerical trouble an "infeasible" is not trusted
        shortOfTolerances = st == GRB_SUBOPTIMAL;
        if (st != GRB_OPTIMAL) st = GRB_NUMERIC;
    }
    Status result = Status::Error;
    if (st == GRB_OPTIMAL) {
        std::vector<double> x(static_cast<size_t>(n));
        if ((err = g.getdblattrarray(model, "X", 0, n, x.data()))) fail("solution", err);
        for (int i = 0; i < n; ++i) m.x[static_cast<size_t>(i)] = x[static_cast<size_t>(col[static_cast<size_t>(i)])];
        result = Status::Optimal;
    }
    else if (st == GRB_NUMERIC) {
        if (opt.verbose)
            std::cout << "[OPF] gurobi: no optimal point with any of its settings (numerical trouble or stopped short "
                         "of its tolerances); a point that Gurobi does not report optimal is not taken\n";
    }
    else if (st == GRB_INFEASIBLE || st == GRB_INF_OR_UNBD) result = Status::Infeasible;
    else if (st == GRB_UNBOUNDED) result = Status::Unbounded;
    else if (st == GRB_TIME_LIMIT || st == GRB_ITERATION_LIMIT) result = Status::Limit;
    g.freemodel(model);
    g.freeenv(env);
    return result;
}

}  // namespace opf

#endif  // HARMONY_HAVE_GUROBI
