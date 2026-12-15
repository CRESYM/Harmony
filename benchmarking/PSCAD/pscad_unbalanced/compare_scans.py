"""Cases D and E: the grid seen from the valve side and the station, Harmony vs PSCAD scans.

PSCAD (data/, 27-28 Nov 2026, 10 us):
  E1  data/e1_<k_s>_<trafo>[_v]: the Case E grid with the valves disconnected (T1 400/220 kV, Y neutral floating (Yd)
      or grounded (YNd), series capacitor at the station end with phase c bypassed, 250 km transposed line, source
      R 0.01 ohm), one dq tone per run at the valve-side terminal, fixed frame theta = 2 pi 50 t; current drive (no
      suffix) and voltage drive (_v); current into the grid; the 1e-4 S valve-side ground reference is subtracted.
  D-S1, D-S2, D-S3, E2  data/d_scan_u025, d_scan_t025, d_scan_u0354, e2_scan: DLIA scans of station C1 in operation
      (-640 MW at the valve side, Q = 0) at the valve-side terminal, frame 2 pi 50 t + FrameDeg (the valve voltage
      on the d axis): device side pscad_Y_offline (current into the station; baseline-subtracted phasors, which the
      native lock-in values equal within 0.7 % except at 200 and 300 Hz) and grid side pscad_Ygrid (current into the
      grid). D-S1 untransposed, D-S2 transposed (PLL Gp 75), D-S3 untransposed at PLL Gp 106; E2 on the Case E grid
      (k_s 0.3, Yd, PLL Gp 75). D-S3 at 28 Hz: the 0.003 pu point (pscad_Y_28Hz_0p003; 0.01 pu reaches the current limit).
Harmony:
  - the grid elements of harmony/grid_elements.json (y_matrix of T1 with the star neutral grounded / floating, the
    line untransposed / transposed, the series capacitors and the phase-c bypass, the source resistance), connected
    as in PSCAD and reduced to the valve-side terminal (3 x 3 abc admittance);
  - its dq models: A0 (sideband voltages zero; the voltage drive), Y_eff (sideband currents zero; the current drive),
    and for the DLIA scans the grid closed at the sidebands f -+ 100 Hz by the station:
        Y_grid = A0 - C_m (A0(f - 100) + Y_st(f - 100))^-1 C_p - C_p (A0(f + 100) + Y_st(f + 100))^-1 C_m,
    which is what the scan measures (an ideal series source at f only; at the sidebands the grid and the station
    are connected); all blocks rotated to the scan frame (FrameDeg);
  - the station Y_st: mmc y_matrix of the station alone at the scan's operating point (valve voltage, P, Q of
    steady_test.json, PLL Gp of the scan), mapped to the DLIA convention as -T Y T, T = diag(1, -1)
    (as ../pscad_mmc_gfl).
Nothing is fitted.

    python benchmarking/PSCAD/pscad_unbalanced/compare_scans.py   # PYTHONPATH=bindings/python; HARMONY_EXE or Harmony on PATH

Writes results/metrics_scans.json, results/summary_scans.md and figures results/e1_*, results/<scan>_*.
"""
import copy
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
sys.path.insert(0, str(HERE))
from harmony import plotting                                       # noqa: E402
from harmony.paths import find_executable                          # noqa: E402
from harmony.results import read_frequency_csv                     # noqa: E402
from compare_passive import (F0, F_ZERO, TQ, YEFF_ORDER, Table, _cplx, abc_grid, park_A0, park_Cm,   # noqa: E402
                             park_Cp, read_y_csv, rel_err, run_harmony, stats, zero_open)

V_BASE = 179.63e3                        # valve-side peak phase voltage base of the scans (DLIA VPeak)

E1 = {}                                  # scan -> (k_s tag, transformer, drive)
for p in sorted((HERE / "data").glob("e1_*/setup.json")):
    s = json.load(open(p))
    E1[p.parent.name] = (f"{s['k_s']:.1f}".replace(".", "p"), s["transformer_variant"],
                         "voltage" if p.parent.name.endswith("_v") else "current")

SCANS = {   # DLIA scans: line, transformer, series capacitor, station model, PLL Gp
    "d_scan_u025": {"name": "D-S1", "line": "OHL250", "trafo": "YNd", "cap": None, "station": "d_untransposed", "gp": 75.0},
    "d_scan_t025": {"name": "D-S2", "line": "OHL250T", "trafo": "YNd", "cap": None, "station": "d_transposed", "gp": 75.0},
    "d_scan_u0354": {"name": "D-S3", "line": "OHL250", "trafo": "YNd", "cap": None, "station": "d_untransposed", "gp": 106.0},
    "e2_scan": {"name": "E2", "line": "OHL250T", "trafo": "Yd", "cap": "0p3", "station": "e_0p3_yd", "gp": 75.0},
}
BANDS = [(0.5, 10), (10, 50), (50, 100), (100, 500), (500, 2001)]


# --- grid seen from the valve side ----------------------------------------------------------------------------------
class Grid:
    """abc admittance at the valve-side terminal: T1 (primary to bus G, secondary = terminal V) - [series capacitor
    G-L] - line L-S - source resistance S-ground; internal buses Kron-reduced."""

    def __init__(self, el, line, trafo, cap):
        self.el, self.line, self.cap = el, line, cap
        self.T = el["T1_Yd" if trafo == "Yd" else "T1_YNd"]
        self.cache = {}

    def __call__(self, F):
        F = F if abs(F) > 1e-9 else F_ZERO
        key = round(float(F), 6)
        if key not in self.cache:
            self.cache[key] = self._reduce(F)
        return self.cache[key]

    def _reduce(self, F):
        el = self.el
        n = 12 if self.cap else 9
        V, G = slice(0, 3), slice(3, 6)
        L = slice(6, 9) if self.cap else G
        S = slice(n - 3, n)
        Y = np.zeros((n, n), complex)

        def stamp(Y6, a, b):
            idx = np.r_[np.arange(n)[a], np.arange(n)[b]]
            Y[np.ix_(idx, idx)] += Y6

        stamp(self.T(F), G, V)
        if self.cap:
            stamp(el[f"SC_{self.cap}"](F) + el["SC_BYP"](F), G, L)
        stamp(el[self.line](F), L, S)
        Y[S, S] += el["RS"](F)[:3, :3]
        k = np.arange(3)
        e = np.arange(3, n)
        return Y[np.ix_(k, k)] - Y[np.ix_(k, e)] @ np.linalg.solve(Y[np.ix_(e, e)], Y[np.ix_(e, k)])


def rot(deg):
    """Real dq rotation to the scan frame: x' = x e^(-j phi), phi = FrameDeg."""
    c, s = np.cos(np.radians(deg)), np.sin(np.radians(deg))
    return np.array([[c, s], [-s, c]])


def grid_models(W, f, phi=0.0, Yst=None):
    """A0, Y_eff and (with the station Y_st(f), DLIA frame) the grid closed by the station at f -+ 100 Hz, in the
    PSCAD frame rotated by phi. W: abc admittance; zero sequence open (Harmony's default; at a delta winding the
    terminal has no zero sequence anyway)."""
    R = rot(phi)
    P = lambda M: R @ TQ @ M @ TQ @ R.T
    Z = lambda F: zero_open(W(F))
    out = {"A0": [], "Yeff": [], "closed": []}
    for x in np.atleast_1d(f):
        Ym3, Ym1, Yp1, Yp3 = Z(x - 3 * F0), Z(x - F0), Z(x + F0), Z(x + 3 * F0)
        A0 = P(park_A0(Ym1, Yp1))
        Am, Ap = P(park_A0(Ym3, Ym1)), P(park_A0(Yp1, Yp3))
        Cm1, Cp1, Cp2, Cm2 = P(park_Cm(Ym1)), P(park_Cp(Ym1)), P(park_Cp(Yp1)), P(park_Cm(Yp1))
        out["A0"].append(A0)
        out["Yeff"].append(A0 - Cm1 @ np.linalg.solve(Am, Cp1) - Cp2 @ np.linalg.solve(Ap, Cm2))
        if Yst is not None:
            out["closed"].append(A0 - Cm1 @ np.linalg.solve(Am + Yst(x - 2 * F0), Cp1)
                                 - Cp2 @ np.linalg.solve(Ap + Yst(x + 2 * F0), Cm2))
        out.setdefault("Yeff3", []).append(chain(Z, x, P, None, YEFF_ORDER))
        if Yst is not None:
            out.setdefault("closed3", []).append(chain(Z, x, P, Yst, YEFF_ORDER))
    return {k: np.array(v) for k, v in out.items() if v}


def chain(Z, f, P, Yst, N):
    """The sideband chain f + 2k f0, k = -N..N, folded inward (apply_park_Yeff_order), with the station's
    admittance added on every sideband block when Yst is given; P maps Harmony's frame to the scan frame."""
    Zs = lambda F: Z(F if abs(F) > 1e-9 else F_ZERO)
    A0 = lambda x: P(park_A0(Zs(x - F0), Zs(x + F0))) + (Yst(x) if Yst is not None and abs(x - f) > 1e-9 else 0)
    Sm = A0(f - 2 * F0 * N)
    for k in range(N - 1, 0, -1):
        x = f - 2 * F0 * k
        Sm = A0(x) - P(park_Cm(Zs(x - F0))) @ np.linalg.solve(Sm, P(park_Cp(Zs(x - F0))))
    Sp = A0(f + 2 * F0 * N)
    for k in range(N - 1, 0, -1):
        x = f + 2 * F0 * k
        Sp = A0(x) - P(park_Cp(Zs(x + F0))) @ np.linalg.solve(Sp, P(park_Cm(Zs(x + F0))))
    return (A0(f) - P(park_Cm(Zs(f - F0))) @ np.linalg.solve(Sm, P(park_Cp(Zs(f - F0))))
            - P(park_Cp(Zs(f + F0))) @ np.linalg.solve(Sp, P(park_Cm(Zs(f + F0)))))


# --- station (mmc alone) ---------------------------------------------------------------------------------------------
def station_Y(scan, freqs, tmp):
    """Harmony's station admittance (DLIA convention, current into the station) at the scan's operating point."""
    sc = SCANS[scan]
    st = json.load(open(HERE / "data" / scan / "steady_test.json"))["valve_side_DLIA"]
    src = json.load(open(HERE / "harmony" / f"{sc['station']}.json"))
    mmc = copy.deepcopy(next(c for c in src["components"] if c["type"] == "mmc"))
    mmc["converter"]["V_ac"] = st["Vt_pu"] * V_BASE
    mmc["converter"]["P_nom"] = mmc["converter"]["P_dc"] = -st["P_in_MW"] * 1e6
    mmc["converter"]["Q_nom"] = -st["Q_in_MVAr"] * 1e6
    # PSCAD's PLL (tvekta) acts on the angle error (Gp, Gi in rad/s per rad); Harmony's on v_q in V
    mmc["controllers"]["pll"]["kp"] = sc["gp"] / mmc["converter"]["V_ac"]
    mmc["controllers"]["pll"]["ki"] = 200.0 / mmc["converter"]["V_ac"]
    mmc["connected_buses"] = [{"bus_id": "ac", "terminal": 1}, {"bus_id": "dc", "terminal": 2}]
    out = Path(tmp) / f"st_{scan}"
    doc = {"simulation": {"title": f"station_{scan}", "output_directory": str(out),
                          "frequency_range": {"frequencies": [float(x) for x in freqs]}},
           "buses": [{"id": "ac", "location": "AC1", "pins": 3}, {"id": "dc", "location": "DC1", "pins": 2}],
           "components": [mmc], "computations": [{"type": "y_matrix", "component_id": mmc["id"], "plot": False}]}
    case = Path(tmp) / f"st_{scan}.json"
    json.dump(doc, open(case, "w"))
    subprocess.run([str(find_executable()), "--json", str(case), "--no-plot", "--csv-precision", "17"],
                   check=True, capture_output=True, cwd=tmp)
    r = read_frequency_csv(out / f"{mmc['id']}.csv")
    Ydlia = np.array([-TQ @ y[1:, 1:] @ TQ for y in r.values])
    tab = Table(r.frequency, Ydlia)
    return lambda x: tab(x) if x > 0 else (tab(F_ZERO) if abs(x) < 1e-9 else tab(-x).conj())


def read_dlia(scan):
    d = HERE / "data" / scan
    f, Yd = read_y_csv(d / "pscad_Y_offline_dt10us.csv")
    fg, Yg = read_y_csv(d / "pscad_Ygrid_dt10us.csv")
    lin = d / "pscad_Y_28Hz_0p003_dt10us.csv"
    if scan == "d_scan_u0354":             # D-S3: the 0.01 pu point at 28 Hz is at the current limit
        for line in open(lin):
            p = line.strip().split(",")
            if p[0] == "device":
                Yd[np.argmin(abs(f - float(p[1])))] = np.array([_cplx(x) for x in p[2:6]]).reshape(2, 2)
    setup = json.load(open(d / "setup.json"))
    return f, Yd, fg, Yg, float(setup["FrameDeg"])


DT = 10e-6
GRID_MODES = ("stored", "delay", "delay+frame")
GRID_MODE = "delay"


def grid_from_phasors(scan, mode):
    """Grid side recomputed from the stored phasors (scan_state_dt10us.json): Y_grid = -I (V + E_act)^-1, E = the
    commanded injection. mode "stored": E_act = E (as pscad_Ygrid); "delay": E_act = E e^(-j w dt), the source applies
    the previous step's value (EMTDC controlled sources); "delay+frame": also the frame advance of the abc signal over
    the step, E_act = Rot(w0 dt) E e^(-j w dt)."""
    s = json.load(open(HERE / "data" / scan / "scan_state_dt10us.json"))
    cm = lambda d: np.array(d["re"]) + 1j * np.array(d["im"])
    f, Y = [], []
    for r in sorted(s["results"].values(), key=lambda r: r["f"]):
        ph = r["phasors"]
        V, I, E = cm(ph["V"]), cm(ph["I"]), cm(ph["E"])
        if mode != "stored":
            E = E * np.exp(-2j * np.pi * r["f"] * DT)
        if mode == "delay+frame":
            E = rot(np.degrees(2 * np.pi * F0 * DT)) @ E
        f.append(r["f"])
        Y.append(-I @ np.linalg.inv(V + E))
    return np.array(f), np.array(Y)


def band_means(f, e):
    return {f"{lo:g}-{min(hi, 2000):g}": float(e[(f >= lo) & (f < hi)].mean()) for lo, hi in BANDS if ((f >= lo) & (f < hi)).any()}


def peaks(f, Y, lo=10.0, hi=46.0):
    """Local maxima of the largest singular value in lo..hi Hz (dq)."""
    s = np.array([np.linalg.svd(y, compute_uv=False)[0] for y in Y])
    k = [i for i in range(1, len(f) - 1) if lo <= f[i] <= hi and s[i] > s[i - 1] and s[i] >= s[i + 1]]
    return [{"f_Hz": float(f[i]), "sigma_max_S": float(s[i])} for i in k]


def main():
    data = HERE / "data"
    e1 = {c: read_y_csv(data / c / "pscad_Y_dt10us.csv") for c in E1}
    dlia = {c: read_dlia(c) for c in SCANS}
    dense = np.unique(np.concatenate([np.logspace(np.log10(0.5), np.log10(2000), 320), np.arange(10.0, 46.001, 0.05)]))
    dense = dense[~np.isin(np.round(dense, 6), [50.0, 100.0, 150.0])]
    f_e1 = np.unique(np.concatenate([f for f, _ in e1.values()]))
    f_dl = np.unique(np.concatenate([v[0] for v in dlia.values()] + [v[2] for v in dlia.values()]))
    dqs = np.unique(np.concatenate([dense, f_e1, f_dl]))

    with tempfile.TemporaryDirectory() as tmp:
        fa = abc_grid(dqs)
        fa = np.unique(np.where(abs(fa) < 1e-9, F_ZERO, fa))
        hg = run_harmony("grid_elements.json", fa, tmp)
        el = {k: Table(v.frequency, v.values) for k, v in hg.items()}
        side = lambda g: np.unique(np.concatenate([g] + [abs(g + 2 * F0 * k) for k in range(-YEFF_ORDER, YEFF_ORDER + 1) if k]))
        fst = side(np.unique(np.concatenate([dense, f_dl])))
        fst = np.unique(np.where(fst < 1e-9, F_ZERO, fst))
        Yst = {c: station_Y(c, fst, tmp) for c in SCANS}

    metrics = {"frame": "PSCAD frame (x_d + j x_q = (2/3)(x_a + a x_b + a^2 x_c) e^(-j theta)); DLIA scans rotated by FrameDeg",
               "error": "relative Frobenius error ||Y_Harmony - Y_PSCAD||_F / ||Y_PSCAD||_F per point", "e1": {}, "dlia": {}}

    # --- E1: passive grid ---------------------------------------------------------------------------------------
    pscad_res = json.load(open(data / "e1_resonances.json"))
    cur = {}
    for c, (k, trafo, drive) in E1.items():
        W = Grid(el, "OHL250T", trafo, k)
        f, Yp = e1[c]
        m = grid_models(W, f)
        e = {key: rel_err(m[key], Yp) for key in ("A0", "Yeff", "Yeff3")}
        model = "Yeff" if drive == "current" else "A0"
        md = grid_models(W, dense[(dense >= 10) & (dense <= 46)])
        fpk = dense[(dense >= 10) & (dense <= 46)]
        metrics["e1"][c] = {"k_s": k.replace("p", "."), "transformer": trafo, "drive": drive, "model": model,
                            "points": int(len(f)), "err_A0": stats(e["A0"], f), "err_Yeff": stats(e["Yeff"], f),
                            f"err_Yeff_order{YEFF_ORDER}": stats(e["Yeff3"], f),
                            f"Yeff_order{YEFF_ORDER}_vs_order1_max": float(rel_err(m["Yeff3"], m["Yeff"]).max()),
                            "bands_model": band_means(f, e[model]),
                            "per_frequency": {f"{x:g}": {"err_A0": float(a), "err_Yeff": float(b)} for x, a, b in zip(f, e["A0"], e["Yeff"])},
                            "resonances_harmony": peaks(fpk, md[model]), "resonances_pscad": pscad_res.get(c, [])}
        cur[c] = (W, f, Yp, e)

    # --- DLIA scans: station and grid side ----------------------------------------------------------------------
    fe1, Ye1 = e1["e1_0p3_yd"]                 # the E2 grid scanned passively (current drive)
    for c, sc in SCANS.items():
        f, Yd, fg_file, Yg_file, phi = dlia[c]
        Ys = Yst[c]
        Ydev = np.array([Ys(x) for x in f])
        ed = rel_err(Ydev, Yd)
        W = Grid(el, sc["line"], sc["trafo"], sc["cap"])
        modes = {}
        for mode in GRID_MODES:
            fg, Yg = grid_from_phasors(c, mode)
            if mode == "stored":
                assert np.allclose(fg, fg_file) and float(rel_err(Yg, Yg_file).max()) < 1e-8, c
            gm = grid_models(W, fg, phi, Ys)
            eg = {key: rel_err(v, Yg) for key, v in gm.items()}
            modes[mode] = {key: {"err": stats(v, fg), "bands": band_means(fg, v),
                                 "per_frequency": {f"{x:g}": float(y) for x, y in zip(fg, v)}} for key, v in eg.items()}
            if c == "e2_scan":                 # PSCAD against PSCAD: E1 current drive (Y_eff), rotated to the E2 frame
                R = rot(phi)
                pairs = [(x, R @ Ye1[np.argmin(abs(fe1 - x))] @ R.T, y) for x, y in zip(fg, Yg)
                         if x >= 100 and np.min(abs(fe1 - x)) < 1e-9]
                modes[mode]["pscad_e1_vs_e2_grid_ge_100Hz"] = {f"{x:g}": float(np.linalg.norm(a - b) / np.linalg.norm(b))
                                                               for x, a, b in pairs}
            if mode == GRID_MODE:
                dlia[c] = (f, Yd, fg, Yg, phi)
        metrics["dlia"][c] = {"name": sc["name"], "FrameDeg": phi, "PLL_Gp": sc["gp"], "points": int(len(f)),
                              "grid_side_injection": GRID_MODE,
                              "device": {"err": stats(ed, f), "bands": band_means(f, ed),
                                         "per_frequency": {f"{x:g}": float(v) for x, v in zip(f, ed)}},
                              "grid": modes[GRID_MODE],
                              "grid_injection_variants": {m: {k: v["err"] | {"bands": v["bands"]} for k, v in d.items() if k in ("A0", "Yeff", "closed")}
                                                          | ({"pscad_e1_vs_e2_grid_ge_100Hz": d["pscad_e1_vs_e2_grid_ge_100Hz"]} if "pscad_e1_vs_e2_grid_ge_100Hz" in d else {})
                                                          for m, d in modes.items()}}

    (HERE / "results").mkdir(exist_ok=True)
    json.dump(metrics, open(HERE / "results" / "metrics_scans.json", "w"), indent=1)
    with plotting.style():
        figures(el, cur, dlia, Yst, dense, metrics)
    summary(metrics)


# --- figures ---------------------------------------------------------------------------------------------------------
def _db(y):
    return 20 * np.log10(np.maximum(abs(y), 1e-300))


def _panels(plt, curves, points, errs, title, out, xlim=(0.5, 2000)):
    """curves: [(f, Y, label, colour, style, lw)]; points: [(f, Y, label, marker, colour)]; errs: [(f, e, label, colour, marker)]."""
    fig = plt.figure(figsize=(plotting.DOUBLE_COLUMN, 6.6))
    gs = fig.add_gridspec(3, 2, height_ratios=[1, 1, 0.8], hspace=0.38, wspace=0.22)
    names = [["dd", "dq"], ["qd", "qq"]]
    for i in range(2):
        for j in range(2):
            ax = fig.add_subplot(gs[i, j])
            for f, Y, lab, col, sty, lw in curves:
                ax.semilogx(f, _db(Y[:, i, j]), color=plotting.COLORS[col], ls=plotting.STYLES[sty], lw=lw, label=lab)
            for f, Y, lab, mk, col in points:
                ax.semilogx(f, _db(Y[:, i, j]), ls="none", marker=mk, ms=4.6, mew=0.9, mfc="white",
                            mec=plotting.COLORS[col], zorder=4, label=lab)
            ax.set_xlim(*xlim)
            ax.set_title(rf"$|Y_{{{names[i][j]}}}|$")
            ax.set_ylabel(r"[dB S]" if j == 0 else "")
            if i == 0:
                ax.tick_params(labelbottom=False)
    ax = fig.add_subplot(gs[2, :])
    for f, e, lab, col, mk in errs:
        ax.loglog(f, e, marker=mk, ms=3.6, lw=0.9, color=plotting.COLORS[col], label=lab)
    ax.set_xlim(*xlim)
    ax.set_xlabel(r"Frequency [Hz] ($dq$)")
    ax.set_ylabel(r"$\|Y - Y_{\mathrm{PSCAD}}\|_F / \|Y_{\mathrm{PSCAD}}\|_F$")
    ax.legend(loc="upper left", frameon=False, fontsize="small", ncol=3)
    h, l = fig.axes[0].get_legend_handles_labels()
    fig.legend(h, l, loc="upper center", ncol=3, frameon=False, bbox_to_anchor=(0.5, 1.0))
    fig.suptitle(title, y=1.04)
    plotting.save(fig, HERE / "results" / out)
    plt.close(fig)


def dqsym_points():
    """E2 repeated in DQsym (dqsym_scan.py), in PSCAD's frame: (f, Y_grid, Y_station), or None before that run."""
    p = HERE / "results" / "dqsym_e2.json"
    if not p.exists():
        return None
    pts = json.load(open(p))["points"]
    fs = np.array(sorted(float(k) for k in pts))
    cm = lambda m: np.array([[complex(z) for z in row] for row in m])
    return (fs, np.array([cm(pts[f"{x:g}"]["Ygrid"]) for x in fs]), np.array([cm(pts[f"{x:g}"]["Ystation"]) for x in fs]))


def figures(el, cur, dlia, Yst, dense, metrics):
    plt = plotting._plt()
    d1 = dense[dense <= 1000]
    for c in [x for x in E1 if not x.endswith("_v")]:
        k, trafo, _ = E1[c]
        W, f, Yp, e = cur[c]
        m = grid_models(W, d1)
        pts = [(f, Yp, r"PSCAD current drive, $10\,\mu$s", "o", 2)]
        errs = [(f, e["Yeff"], r"$Y_{\mathrm{eff}}$ vs current drive", 0, "o")]
        if c + "_v" in cur:
            _, fv, Ypv, ev = cur[c + "_v"]
            pts.append((fv, Ypv, r"PSCAD voltage drive, $10\,\mu$s", "s", 4))
            errs.append((fv, ev["A0"], r"$A_0$ vs voltage drive", 1, "s"))
        _panels(plt, [(d1, m["A0"], r"Harmony $A_0$", 1, 1, 1.4), (d1, m["Yeff"], r"Harmony $Y_{\mathrm{eff}}$", 0, 0, 1.8),
                      (d1, m["Yeff3"], rf"Harmony $Y_{{\mathrm{{eff}}}}$, order {YEFF_ORDER}", 5, 5, 1.0)],
                pts, errs, rf"Case E1: grid at the valve side, $k_s = {k.replace('p', '.')}$, {trafo}", f"{c}_overlay", (1, 1000))
    for c, sc in SCANS.items():
        f, Yd, fg, Yg, phi = dlia[c]
        Ys = Yst[c]
        dd = dense
        Ydev = np.array([Ys(x) for x in dd])
        ed = metrics["dlia"][c]["device"]["per_frequency"]
        dq = dqsym_points() if c == "e2_scan" else None
        pts = [(f, Yd, r"PSCAD (DLIA, $10\,\mu$s)", "o", 2)]
        errs = [(f, np.array([ed[f"{x:g}"] for x in f]), "station", 0, "o")]
        if dq is not None:
            fq, _, Yqs = dq
            pts.append((fq, Yqs, r"Harmony DQsym, $10\,\mu$s", "D", 4))
            errs.append((fq, rel_err(Yqs, np.array([Yd[np.argmin(abs(f - x))] for x in fq])), "DQsym", 4, "D"))
        _panels(plt, [(dd, Ydev, "Harmony station", 0, 0, 1.8)], pts, errs,
                f"{sc['name']}: station C1 (PLL Gp {sc['gp']:g}), valve side", f"{c}_device")
        W = Grid(el, sc["line"], sc["trafo"], sc["cap"])
        gm = grid_models(W, dd, phi, Ys)
        eg = metrics["dlia"][c]["grid"]
        _panels(plt, [(dd, gm["A0"], r"Harmony $A_0$", 1, 1, 1.3), (dd, gm["Yeff"], r"Harmony $Y_{\mathrm{eff}}$", 3, 2, 1.3),
                      (dd, gm["closed"], "Harmony, sidebands closed by the station", 0, 0, 1.8),
                      (dd, gm["closed3"], f"closed, order {YEFF_ORDER}", 5, 3, 1.0)],
                [(fg, Yg, r"PSCAD (DLIA, $10\,\mu$s)", "o", 2)]
                + ([(dq[0], dq[1], r"Harmony DQsym, $10\,\mu$s", "D", 4)] if dq is not None else []),
                [(fg, np.array([eg[key]["per_frequency"][f"{x:g}"] for x in fg]), lab, col, "o")
                 for key, lab, col in (("A0", r"$A_0$", 1), ("Yeff", r"$Y_{\mathrm{eff}}$", 3), ("closed", "closed", 0))]
                + ([(dq[0], rel_err(dq[1], np.array([Yg[np.argmin(abs(fg - x))] for x in dq[0]])), "DQsym", 4, "D")]
                   if dq is not None else []),
                f"{sc['name']}: grid seen from the valve side", f"{c}_grid")
        # the curves of the two figures as numbers (2 x 2 per frequency, [re, im]; S, PSCAD's frame)
        ri = lambda Y: np.stack([np.real(Y), np.imag(Y)], axis=-1).tolist()
        doc = {"scan": sc["name"], "FrameDeg": phi, "PLL_Gp": sc["gp"], "format": "Y[k][i][j] = [re, im], i, j = d, q; S",
               "models": {"f_Hz": dd.tolist(), "grid_A0": ri(gm["A0"]), "grid_Yeff": ri(gm["Yeff"]),
                          "grid_closed": ri(gm["closed"]), f"grid_closed_order{YEFF_ORDER}": ri(gm["closed3"]),
                          "station": ri(Ydev)},
               "pscad": {"station": {"f_Hz": f.tolist(), "Y": ri(Yd)},
                         "grid": {"f_Hz": fg.tolist(), "Y": ri(Yg), "injection": GRID_MODE}}}
        if dq is not None:
            doc["dqsym"] = {"f_Hz": dq[0].tolist(), "grid": ri(dq[1]), "station": ri(dq[2])}
        json.dump(doc, open(HERE / "results" / f"{c}_models.json", "w"))


def summary(m):
    cell = lambda e: f"{e['median']:.2e} / {e['max']:.2e} ({e['max_at_Hz']:g})"
    out = ["# Cases D and E: grid and station scans, Harmony vs PSCAD", "", "## E1: grid at the valve side", "",
           f"| Scan | k_s | T1 | Drive | Points | A0 median / max | Y_eff median / max | Y_eff order {YEFF_ORDER} vs 1, max | "
           "Harmony peaks (Hz) | PSCAD peaks (Hz) |",
           "|---|---|---|---|---:|---|---|---:|---|---|"]
    for c, r in m["e1"].items():
        hp = ", ".join(f"{p['f_Hz']:.1f}" for p in r["resonances_harmony"])
        pp = ", ".join(f"{p['f_Hz']:g}" for p in r["resonances_pscad"])
        out.append(f"| {c} | {r['k_s']} | {r['transformer']} | {r['drive']} | {r['points']} | {cell(r['err_A0'])} | "
                   f"{cell(r['err_Yeff'])} | {r[f'Yeff_order{YEFF_ORDER}_vs_order1_max']:.1e} | {hp} | {pp} |")
    out += ["", "## DLIA scans", "", "| Scan | Side | Model | median / max | band means |", "|---|---|---|---|---|"]
    for c, r in m["dlia"].items():
        bm = lambda b: ", ".join(f"{k}: {v:.2e}" for k, v in b.items())
        out.append(f"| {r['name']} | station | Harmony | {cell(r['device']['err'])} | {bm(r['device']['bands'])} |")
        for key in ("A0", "Yeff", "Yeff3", "closed", "closed3"):
            g = r["grid"][key]
            out.append(f"| {r['name']} | grid | {key} | {cell(g['err'])} | {bm(g['bands'])} |")
    out += ["", "## Grid side: injected voltage as stored, delayed by one step, delayed + frame advance", "",
            "| Scan | Variant | closed median / max | band means |", "|---|---|---|---|"]
    for c, r in m["dlia"].items():
        for mode, v in r["grid_injection_variants"].items():
            out.append(f"| {r['name']} | {mode} | {cell(v['closed'])} | {', '.join(f'{k}: {x:.2e}' for k, x in v['closed']['bands'].items())} |")
            if "pscad_e1_vs_e2_grid_ge_100Hz" in v:
                out.append(f"| {r['name']} | {mode}: PSCAD E1 vs E2 grid side | " + ", ".join(
                    f"{k}: {x:.2e}" for k, x in v["pscad_e1_vs_e2_grid_ge_100Hz"].items()) + " | |")
    (HERE / "results" / "summary_scans.md").write_text("\n".join(out) + "\n")
    print("\n".join(out))


if __name__ == "__main__":
    main()
