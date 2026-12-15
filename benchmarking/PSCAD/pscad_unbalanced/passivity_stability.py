"""D1, D2, D3 (PLL sweeps of Case D untransposed, Case E k_s 0.3 Yd, Case E k_s 0.4 YNd): stability boundary, passivity
indices and coupling measure with the grid as A0, as Y_eff and as the closed model, in Python from Harmony's element
admittances (the models of compare_scans.py).

What is computed, and how
-------------------------
Station  Y_st(f; k): `y_matrix` of the `mmc` of harmony/<case>.json with PLL kp = 300 k / V_ac, in load convention
         (current into the station, -T Y T) and PSCAD's frame (valve voltage on d).
Grid     A0(f); Y_eff(f) = A0 - C-(A0-)^-1 C+ - C+(A0+)^-1 C- (sideband currents zero);
         closed  Y_cl(f; k) = A0 - C-(A0- + Y_st(f - 100))^-1 C+ - C+(A0+ + Y_st(f + 100))^-1 C- (the station on the
         sidebands; it changes with k). Zero sequence open; frame rotated to the station's (the result does not depend
         on the angle: checked at 0 deg).
Stability  The closed-loop poles are the zeros of d(s) = det(Y_st + Y_grid). d is sampled on s = j 2 pi f (0.1 Hz
         steps, 15-60 Hz) and fitted by a rational function (AAA); its zeros next to the axis are the poles
         sigma + j 2 pi f_m. Verdict: unstable if a pole has sigma > 0. The route is compared with the generalized
         Nyquist count of compare_stability.py (C++) for A0 and Y_eff at every gain ("check_vs_nyquist"); the closed
         model exists in this route only. Gains to k = 0.8: further into the unstable range the pole leaves the
         strip of the fit, so only the first verdict change is a boundary.
Indices  ordinary  nu(Y)  = lambda_min(Y + Y^H);  rotated  rho(Y) = lambda_min(Y^H S^H + S Y), S = [[0, -1], [1, 0]]
         (eq. 15; both without the factor 1/2 of the certificate toolbox's lambda_min(Her Y)). For the grid model,
         for the station, and their sum grid + station (the left side of the merged condition); the index of the
         matrix Y_grid + Y_st is given as well ("of_sum").
f_ord    the frequency above which the summed ordinary index stays >= 0 (up to 100 Hz dq; null if negative there).
f_rot    the frequency up to which the summed rotated index stays >= 0 (from 1 Hz).
Delta f  = f_rot - f_ord: the overlap of the band certified by the rotated index (below f_rot) and the band certified
         by the ordinary index (above f_ord); negative = a gap neither index covers. "k_zero_delta_f": the gain where
         Delta f changes sign (linear interpolation between the neighbouring gains; null if it does not).
eps0     sqrt(|Y_PP - Y~0| / |Y_PP|) of the grid at the valve port (zero sequence open), at the abc frequencies
         50 -+ f_m of the critical mode at the boundary.

    python benchmarking/PSCAD/pscad_unbalanced/passivity_stability.py    # PYTHONPATH=bindings/python; HARMONY_EXE
    (after compare_stability.py: the closed boundaries are added to results/metrics_stability.json as "harmony_closed")

Writes results/passivity_margin.json, results/passivity_curves.json, results/epsilon0.json,
results/summary_passivity_stability.md.
"""
import copy
import os
import json
import subprocess
import sys
import tempfile
import warnings
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from scipy.interpolate import AAA

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
import compare_scans as cs                                          # noqa: E402
import compare_stability as cst                                    # noqa: E402
from compare_passive import S_ROT, Table, park_A0, park_Cm, park_Cp, run_harmony, zero_open  # noqa: E402
from harmony.paths import find_executable                          # noqa: E402
from harmony.results import read_frequency_csv                     # noqa: E402

F0 = 50.0
CASES = {   # name: station json, line, transformer, capacitor, frame (deg), sweep key of metrics_stability.json
    "D1": {"json": "d_untransposed", "line": "OHL250", "trafo": "YNd", "cap": None, "phi": -86.553, "sweep": "untransposed_d_pll"},
    "D2": {"json": "e_0p3_yd", "line": "OHL250T", "trafo": "Yd", "cap": "0p3", "phi": -91.761, "sweep": "e_0p3_yd_d_pll"},
    "D3": {"json": "e_0p4_ynd", "line": "OHL250T", "trafo": "YNd", "cap": "0p4", "phi": -93.44, "sweep": "e_0p4_ynd_d_pll"},
}
SCANNED = {"D1": [0.25, 106.0 / 300.0], "D2": [0.25]}      # gains of the DLIA scans (Gp 75, 106)
K_MAX = 0.8
FINE = np.unique(np.round(np.concatenate([np.arange(1.0, 15.0, 0.5), np.arange(15.0, 60.0001, 0.1), np.arange(60.5, 100.01, 0.5)]), 6))
MODELS = ("A0", "Yeff", "closed")
inv = np.linalg.inv
DUMP = {}
nu = lambda Y: float(np.linalg.eigvalsh(Y + Y.conj().T).min())
rho = lambda Y: float(np.linalg.eigvalsh(Y.conj().T @ S_ROT.conj().T + S_ROT @ Y).min())


def station(case, k, freqs, tmp):
    d = json.load(open(HERE / "harmony" / f"{CASES[case]['json']}.json"))
    mmc = copy.deepcopy(next(c for c in d["components"] if c["type"] == "mmc"))
    mmc["controllers"]["pll"]["kp"] = 300.0 * k / mmc["converter"]["V_ac"]
    mmc["connected_buses"] = [{"bus_id": "ac", "terminal": 1}, {"bus_id": "dc", "terminal": 2}]
    out = Path(tmp) / f"st_{case}_{k:g}"
    doc = {"simulation": {"title": "st", "output_directory": str(out), "frequency_range": {"frequencies": [float(x) for x in freqs]}},
           "buses": [{"id": "ac", "location": "AC1", "pins": 3}, {"id": "dc", "location": "DC1", "pins": 2}],
           "components": [mmc], "computations": [{"type": "y_matrix", "component_id": mmc["id"], "plot": False}]}
    p = Path(tmp) / f"st_{case}_{k:g}.json"
    json.dump(doc, open(p, "w"))
    subprocess.run([str(find_executable()), "--json", str(p), "--no-plot", "--csv-precision", "17"], check=True, capture_output=True, cwd=tmp)
    r = read_frequency_csv(out / f"{mmc['id']}.csv")
    tab = Table(r.frequency, np.array([-cs.TQ @ y[1:, 1:] @ cs.TQ for y in r.values]))
    return lambda x: tab(cs.F_ZERO) if abs(x) < 1e-9 else (tab(x) if x > 0 else tab(-x).conj())


def grid_blocks(W, phi):
    R = cs.rot(phi)
    P = lambda M: R @ cs.TQ @ M @ cs.TQ @ R.T
    Z = lambda F: zero_open(W(F))
    B = {k: [] for k in ("A0", "Am", "Ap", "C0m", "Cm0", "C0p", "Cp0")}
    for f in FINE:
        Ym3, Ym1, Yp1, Yp3 = Z(f - 3 * F0), Z(f - F0), Z(f + F0), Z(f + 3 * F0)
        for key, M in (("A0", park_A0(Ym1, Yp1)), ("Am", park_A0(Ym3, Ym1)), ("Ap", park_A0(Yp1, Yp3)),
                       ("C0m", park_Cm(Ym1)), ("Cm0", park_Cp(Ym1)), ("C0p", park_Cp(Yp1)), ("Cp0", park_Cm(Yp1))):
            B[key].append(P(M))
    return {k: np.array(v) for k, v in B.items()}


def grid_models(B, Yst):
    out = {"A0": B["A0"], "Yeff": [], "closed": []}
    for i, f in enumerate(FINE):
        for key, a, b in (("Yeff", 0, 0), ("closed", Yst(f - 2 * F0), Yst(f + 2 * F0))):
            out[key].append(B["A0"][i] - B["C0m"][i] @ inv(B["Am"][i] + a) @ B["Cm0"][i] - B["C0p"][i] @ inv(B["Ap"][i] + b) @ B["Cp0"][i])
    return {k: np.array(v) for k, v in out.items()}


def poles(d, lo=15.0, hi=60.0):
    """Zeros of d(s) next to the axis, from a rational (AAA) fit of d(j 2 pi f) over lo-hi Hz: [(sigma, f)], the
    least damped first. Zeros that sit on a pole of the fit (numerical doublets) are dropped. In the closed model a
    mode at f also appears at 100 - f with the same sigma (the lifted system); the lower frequency is listed first."""
    sel = (FINE >= lo) & (FINE <= hi)
    s = 2j * np.pi * FINE[sel]
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        r = AAA(s, d[sel] / np.abs(d[sel]).max(), rtol=1e-10, max_terms=60)
    z, p = r.roots(), r.poles()
    out = []
    for x in z:
        f = x.imag / (2 * np.pi)
        if lo + 1 <= f <= hi - 1 and abs(x.real) < 2 * np.pi * 4 and (len(p) == 0 or np.min(np.abs(p - x)) > 1e-3 * abs(x)):
            out.append((float(x.real), float(f)))
    out.sort(key=lambda t: -t[0])
    if len(out) > 1 and abs(out[0][0] - out[1][0]) < 0.05 and abs(out[0][1] + out[1][1] - 2 * F0 * 1.0) < 0.5 and out[0][1] > out[1][1]:
        out[0], out[1] = out[1], out[0]          # the mirror pair f, 100 - f: the lower one first
    return out


def band_edges(so, sr):
    """f_ord: the frequency above which the summed ordinary index stays >= 0 (to the end of FINE; None if negative
    there). f_rot: the frequency up to which the summed rotated index stays >= 0 from the start of FINE."""
    neg = np.where(so < 0)[0]
    if len(neg) == 0:
        f_ord = float(FINE[0])
    elif neg[-1] == len(FINE) - 1:
        f_ord = None
    else:
        i = neg[-1]
        f_ord = float(FINE[i] + (FINE[i + 1] - FINE[i]) * (-so[i]) / (so[i + 1] - so[i]))
    neg = np.where(sr < 0)[0]
    if len(neg) == 0:
        f_rot = float(FINE[-1])
    elif neg[0] == 0:
        f_rot = float(FINE[0])
    else:
        i = neg[0] - 1
        f_rot = float(FINE[i] + (FINE[i + 1] - FINE[i]) * sr[i] / (sr[i] - sr[i + 1]))
    return f_ord, f_rot


def k_zero(ks, v):
    for a, b, x, y in zip(ks[:-1], ks[1:], v[:-1], v[1:]):
        if x is not None and y is not None and x * y < 0:
            return float(a + (b - a) * x / (x - y))
    return None


def eps0(W, F):
    a = np.exp(2j * np.pi / 3)
    A = np.array([[1, 1, 1], [1, a * a, a], [1, a, a * a]])
    Ys = inv(A) @ zero_open(W(F)) @ A                              # order 0, P, N; zero sequence open
    ypp, yt = Ys[1, 1], Ys[1, 1] - Ys[1, 2] * Ys[2, 1] / Ys[2, 2]
    return float(np.sqrt(abs(ypp - yt) / abs(ypp)))


def main():
    met = json.load(open(HERE / "results" / "metrics_stability.json"))
    dq = np.unique(np.round(np.concatenate([FINE, FINE - 2 * F0, FINE + 2 * F0]), 6))
    fa = np.unique(np.round(np.concatenate([dq - F0, dq + F0, -(dq - F0), -(dq + F0)]), 9))
    fa = np.unique(np.where(np.abs(fa) < 1e-9, cs.F_ZERO, fa))
    fst = np.unique(np.round(np.abs(dq), 6))
    fst = np.unique(np.concatenate([[cs.F_ZERO], fst[fst > 1e-9]]))
    margin, curves, epsd, lines = {}, {}, {}, []
    ri = lambda x: np.asarray(x).tolist()
    with tempfile.TemporaryDirectory() as tmp:
        el = {k: Table(v.frequency, v.values) for k, v in run_harmony("grid_elements.json", fa, tmp).items()}
        for case, cd in CASES.items():
            W = cs.Grid(el, cd["line"], cd["trafo"], cd["cap"])
            B = grid_blocks(W, cd["phi"])
            sw = met["sweeps"][cd["sweep"]]
            ks = [k for k in sw["harmony_A0"]["k"] if k <= K_MAX]
            kall = sorted(set(ks) | set(SCANNED.get(case, [])))
            with ThreadPoolExecutor(max_workers=4) as ex:
                Yst = dict(zip(kall, ex.map(lambda k: station(case, k, fst, tmp), kall)))
            res = {m: {"k": ks, "verdict": [], "sigma_1_per_s": [], "f_crit_Hz": [], "f_ord_Hz": [], "f_rot_Hz": [],
                       "delta_f_Hz": [], "modes": []} for m in MODELS}
            for k in kall:
                ys = np.array([Yst[k](f) for f in FINE])
                gm = grid_models(B, Yst[k])
                idx = {"station": {"ordinary": [nu(y) for y in ys], "rotated": [rho(y) for y in ys]}}
                for m in MODELS:
                    g = gm[m]
                    io, ir = np.array([nu(y) for y in g]), np.array([rho(y) for y in g])
                    so, sr = io + np.array(idx["station"]["ordinary"]), ir + np.array(idx["station"]["rotated"])
                    idx[m] = {"ordinary": ri(io), "rotated": ri(ir), "sum_ordinary": ri(so), "sum_rotated": ri(sr),
                              "of_sum_ordinary": [nu(a + b) for a, b in zip(g, ys)], "of_sum_rotated": [rho(a + b) for a, b in zip(g, ys)]}
                    if k in ks:
                        dd = np.array([np.linalg.det(a + b) for a, b in zip(g, ys)])
                        DUMP[f"{case}|{m}|{k}"] = dd
                        ps = poles(dd)
                        sg, fm = ps[0] if ps else (None, None)
                        fo, fr = band_edges(so, sr)
                        r = res[m]
                        r["verdict"].append("unstable" if sg is not None and sg > 0 else "stable")
                        r["sigma_1_per_s"].append(sg); r["f_crit_Hz"].append(fm)
                        r["f_ord_Hz"].append(fo); r["f_rot_Hz"].append(fr)
                        r["delta_f_Hz"].append(None if fo is None else fr - fo)
                        r["modes"].append([[round(a, 4), round(f, 3)] for a, f in ps[:4]])
                if any(abs(k - s) < 1e-9 for s in SCANNED.get(case, [])):
                    curves.setdefault(case, {})[f"k={k:.4g}"] = {"PLL_Gp": 300.0 * k, **idx}
            margin[case] = {}
            epsd[case] = {}
            for m in MODELS:
                r = res[m]
                r["boundary"] = cst.boundary(ks, r["verdict"])
                r["sigma_zero_k"] = k_zero(ks, r["sigma_1_per_s"])
                r["k_zero_delta_f"] = k_zero(ks, r["delta_f_Hz"])
                if m != "closed":       # the route against the C++ Nyquist count
                    ref = dict(zip(sw[f"harmony_{m}"]["k"], sw[f"harmony_{m}"]["verdict"]))
                    r["check_vs_nyquist"] = {"same": int(sum(ref[k] == v for k, v in zip(ks, r["verdict"]))), "of": len(ks),
                                             "different_at_k": [k for k, v in zip(ks, r["verdict"]) if ref[k] != v]}
                margin[case][m] = r
                # eps0 at the mode of the first unstable gain
                iu = next((i for i, v in enumerate(r["verdict"]) if v == "unstable"), None)
                if iu is not None and r["f_crit_Hz"][iu] is not None:
                    fm = r["f_crit_Hz"][iu]
                    fg = float(FINE[np.argmin(np.abs(FINE - fm))])        # the grid point next to the mode
                    epsd[case][m] = {"k": ks[iu], "f_mode_Hz": fm, "evaluated_at_dq_Hz": fg, "abc_Hz": [F0 - fg, F0 + fg],
                                     "eps0": [eps0(W, F0 - fg), eps0(W, F0 + fg)]}
            sw["harmony_closed"] = {"k": ks, "verdict": res["closed"]["verdict"], "f_crit_Hz": res["closed"]["f_crit_Hz"],
                                    "sigma_1_per_s": res["closed"]["sigma_1_per_s"], "boundary": res["closed"]["boundary"],
                                    "method": "poles of det(Y_st + Y_cl), passivity_stability.py"}
            b = lambda m: res[m]["boundary"]
            lines.append((case, b, res, epsd[case]))
    if os.environ.get("PS_DUMP"):
        np.savez(os.environ["PS_DUMP"], f=FINE, **DUMP)
    json.dump(met, open(HERE / "results" / "metrics_stability.json", "w"), indent=1)
    json.dump({"f_Hz_definition": "dq", "cases": margin}, open(HERE / "results" / "passivity_margin.json", "w"), indent=1)
    json.dump({"f_Hz": FINE.tolist(), "unit": "S", "cases": curves}, open(HERE / "results" / "passivity_curves.json", "w"))
    json.dump(epsd, open(HERE / "results" / "epsilon0.json", "w"), indent=1)

    fmt = lambda x, n=3: "–" if x is None else f"{x:.{n}f}"
    out = ["# D1-D3: boundaries, passivity margin and eps0 (passivity_stability.py)", "",
           "| Case | Model | boundary k (last stable - first unstable) | k at sigma = 0 | mode (Hz) | agrees with Nyquist count | "
           "f_ord / f_rot / delta f at k = 0.3991 (Hz) | k where delta f = 0 | eps0 at 50 -+ f_m |", "|---|---|---|---:|---:|---|---|---:|---|"]
    for case, b, res, e in lines:
        for m in MODELS:
            r = res[m]
            iu = next((i for i, v in enumerate(r["verdict"]) if v == "unstable"), None)
            chk = r.get("check_vs_nyquist")
            i0 = r["k"].index(0.3991)
            bt = "; ".join(f"{x['from']:g} - {x['to']:g} ({x['change']})" for x in b(m)) or "none"
            out.append(f"| {case} | {m} | {bt} | {fmt(r['sigma_zero_k'])} | {fmt(r['f_crit_Hz'][iu] if iu is not None else None, 1)} | "
                       f"{'–' if chk is None else str(chk['same']) + '/' + str(chk['of']) + (' (not at k ' + ', '.join(f'{x:g}' for x in chk['different_at_k']) + ')' if chk['different_at_k'] else '')} | "
                       f"{fmt(r['f_ord_Hz'][i0], 1)} / {fmt(r['f_rot_Hz'][i0], 1)} / {fmt(r['delta_f_Hz'][i0], 1)} | {fmt(r['k_zero_delta_f'])} | "
                       f"{'–' if m not in e else ' / '.join(f'{x:.3f}' for x in e[m]['eps0'])} |")
    (HERE / "results" / "summary_passivity_stability.md").write_text("\n".join(out) + "\n", encoding="utf-8")
    print("\n".join(out))


if __name__ == "__main__":
    main()
