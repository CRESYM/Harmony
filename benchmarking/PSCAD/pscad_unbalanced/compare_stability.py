"""Case D: CIGRE B4 station C1 on the 250 km untransposed line, stability boundaries in the controller gains.

PSCAD (data/d_*, 25-26 Nov 2026): C1 of pscad_mmc_gfl (averaged arms, P = -640 MW at the valve side, Q = 0,
ideal 400 kV DC source) -> Yg/delta transformer 400/220 kV, 800 MVA, 0.006 + j0.18 pu -> 250 km line (section 2.1
of the instructions, frequency-dependent phase model) -> 400 kV source, R_s = 0.01 ohm. Variants: untransposed and
ideally transposed line. Sweeps from the steady state: D-PLL (PLL proportional gain Gp = 300 k), D-OCC (output
current controller Kp = 0.48 k, both axes, PLL Gp held at 75), D-OCC_gp300 (the same at the model PLL Gp 300);
verdict from the i_d envelope after a +0.02 pu Q step, rule 1.1 (sigma < 0 and envelope < 0.1 pu over the last
0.5 s; the stored runs re-evaluated in data/d_*/runs_rule11.json).
Case E (data/e3_*, 27-28 Nov 2026): the transposed variant with a series capacitor at the station end of the line,
phase c bypassed: candidate 1 k_s 0.3 with T1 Yd (star neutral floating), candidate 2 k_s 0.4 with YNd; PLL sweep
(Gp = 300 k), rule 1.1; harmony/e_0p3_yd.json, harmony/e_0p4_ynd.json.
Harmony: harmony/d_<variant>.json (the station of ../pscad_mmc_gfl/harmony/c1.json at this operating point, the
transformer, overhead_line with "transposed" for the transposed variant, the source); the generalized Nyquist
count of the system for each k, with the AC network as block A0 and as Y_eff. Nothing fitted: the gains are
multiplied as in PSCAD (PLL kp 0.0017404 = Gp 300, OCC kp 29.04 ohm = Kp 0.48 in PSCAD's per unit).

    python benchmarking/PSCAD/pscad_unbalanced/compare_stability.py   # PYTHONPATH=bindings/python; HARMONY_EXE or Harmony on PATH

Writes results/metrics_stability.json and results/summary_stability.md.
"""
import copy
import json
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony.paths import find_executable                          # noqa: E402

OCC_KP = 29.04          # PSCAD KpdInv 0.48 x 60.5 ohm (base 179.63 kV / 2.969 kA)
SWEEPS = {
    "d_pll": {"label": "D-PLL", "gain": "pll", "pll_factor": None, "k": np.round(np.geomspace(0.2, 2.0, 41), 4)},
    "d_occ": {"label": "D-OCC (PLL Gp 75)", "gain": "occ", "pll_factor": 0.25, "k": np.round(np.geomspace(1.0, 32.0, 41), 4)},
    "d_occ_gp300": {"label": "D-OCC (PLL Gp 300)", "gain": "occ", "pll_factor": 1.0, "k": np.round(np.geomspace(0.5, 4.0, 31), 4)},
}


MODELS = {"untransposed": "d_untransposed", "transposed": "d_transposed", "e_0p3_yd": "e_0p3_yd", "e_0p4_ynd": "e_0p4_ynd"}


YEFF_ORDER = 3
NETWORK_MODELS = (0, 1, YEFF_ORDER)   # the AC network as A0, as Y_eff, as Y_eff to order YEFF_ORDER (yeff_order)


def case(variant, sweep, k, yeff):
    d = json.load(open(HERE / "harmony" / f"{MODELS[variant]}.json"))
    mmc = next(c for c in d["components"] if c["type"] == "mmc")
    s = SWEEPS[sweep]
    if s["gain"] == "pll":
        mmc["controllers"]["pll"]["kp"] *= k          # the json: Gp 300 at the station's valve voltage
    else:
        mmc["controllers"]["occ"]["kp"] = OCC_KP * k
        mmc["controllers"]["pll"]["kp"] *= s["pll_factor"]
    for c in d["computations"]:
        if c["type"] == "stability_assessment":
            c["yeff"] = yeff > 0          # 0: A0, N >= 1: Y_eff to order N
            if yeff > 1:
                c["yeff_order"] = int(yeff)
    return d


def verdict(doc, tmp, tag):
    work = Path(tmp) / tag
    work.mkdir(parents=True, exist_ok=True)
    doc["simulation"]["output_directory"] = str(work / "out")
    p = work / "case.json"
    json.dump(doc, open(p, "w"))
    r = subprocess.run([str(find_executable()), "--json", str(p), "--no-plot"], capture_output=True, text=True, cwd=work)
    yeff = any(c.get("yeff") for c in doc["computations"])
    f = work / "out" / ("system_yeff_nyquist.json" if yeff else "system_nyquist.json")
    if r.returncode != 0 or not f.exists():
        return {"verdict": "error", "log": (r.stdout + r.stderr)[-600:]}
    n = json.load(open(f))
    m = json.load(open(work / "out" / ("system_yeff_margins.json" if yeff else "system_margins.json")))
    return {"verdict": n.get("verdict"), "Z": n.get("closed_loop_rhp_poles"),
            "f_crit_Hz": m.get("critical_mode_frequency_hz"), "zeta_crit": m.get("critical_mode_damping_ratio")}


def boundary(ks, verdicts):
    """Last stable and first unstable k going up from the smallest k (the PSCAD bisection pair)."""
    out = []
    for a, b, va, vb in zip(ks[:-1], ks[1:], verdicts[:-1], verdicts[1:]):
        if va != vb:
            out.append({"from": float(a), "to": float(b), "change": f"{va} -> {vb}"})
    return out


PSCAD = {   # data/d_*/runs.json: last stable / first unstable k
    ("untransposed", "d_pll"): "d_pll_untransposed", ("transposed", "d_pll"): "d_pll_transposed",
    ("untransposed", "d_occ"): "d_occ_untransposed", ("transposed", "d_occ"): "d_occ_transposed",
    ("untransposed", "d_occ_gp300"): "d_occ_untransposed_gp300",
    ("e_0p3_yd", "d_pll"): "e3_0p3_yd", ("e_0p4_ynd", "d_pll"): "e3_0p4_ynd",
}


def pscad_runs(folder):
    """PSCAD verdicts with rule 1.1 (sigma < 0 and envelope < 0.1 pu over the last 0.5 s): runs_rule11.json where the
    stored runs were re-evaluated with it (Case D), else runs.json (Case E, run with rule 1.1)."""
    p11 = HERE / "data" / folder / "runs_rule11.json"
    r = json.load(open(p11 if p11.exists() else HERE / "data" / folder / "runs.json"))
    runs = r["runs"] if isinstance(r, dict) and "runs" in r else r
    key = "verdict_rule11" if p11.exists() else "verdict"
    pts = sorted(((float(x["k"]), x[key], x.get("f_dom_Hz")) for x in runs), key=lambda t: t[0])
    return pts


def main():
    jobs = []
    for variant in MODELS:
        for sweep, s in SWEEPS.items():
            if (variant, sweep) not in PSCAD:
                continue
            for k in s["k"]:
                for yeff in NETWORK_MODELS:
                    jobs.append((variant, sweep, float(k), yeff))
    res = {}
    with tempfile.TemporaryDirectory() as tmp:
        with ThreadPoolExecutor(max_workers=6) as ex:
            futs = {j: ex.submit(verdict, case(*j), tmp, f"{j[0]}_{j[1]}_{j[2]:g}_{j[3]}") for j in jobs}
            for j, fu in futs.items():
                res[j] = fu.result()
    metrics = {"model": "generalized Nyquist count of the system (stability_assessment, location system, skip_opf)",
               "sweeps": {}}
    lines = ["# Cases D and E: stability boundaries, Harmony vs PSCAD", "",
             f"| Variant | Sweep | PSCAD boundary k | Harmony A0 | Harmony Y_eff | Harmony Y_eff order {YEFF_ORDER} |",
             "|---|---|---|---|---|---|"]
    for (variant, sweep), folder in PSCAD.items():
        ks = [float(k) for k in SWEEPS[sweep]["k"]]
        va = [res[(variant, sweep, k, 0)]["verdict"] for k in ks]
        ve = [res[(variant, sweep, k, 1)]["verdict"] for k in ks]
        v3 = [res[(variant, sweep, k, YEFF_ORDER)]["verdict"] for k in ks]
        pts = pscad_runs(folder)
        pb = boundary([p[0] for p in pts], [p[1] for p in pts])
        entry = {"pscad_runs": [{"k": p[0], "verdict": p[1], "f_dq_Hz": p[2]} for p in pts], "pscad_boundary": pb,
                 "harmony_A0": {"k": ks, "verdict": va, "Z": [res[(variant, sweep, k, 0)].get("Z") for k in ks], "f_crit_Hz": [res[(variant, sweep, k, 0)].get("f_crit_Hz") for k in ks],
                                "boundary": boundary(ks, va)},
                 "harmony_Yeff": {"k": ks, "verdict": ve, "Z": [res[(variant, sweep, k, 1)].get("Z") for k in ks], "f_crit_Hz": [res[(variant, sweep, k, 1)].get("f_crit_Hz") for k in ks],
                                  "boundary": boundary(ks, ve)},
                 f"harmony_Yeff_order{YEFF_ORDER}": {"k": ks, "verdict": v3,
                                  "f_crit_Hz": [res[(variant, sweep, k, YEFF_ORDER)].get("f_crit_Hz") for k in ks],
                                  "boundary": boundary(ks, v3)},
                 "errors": {f"{k:g}": res[(variant, sweep, k, y)]["log"] for k in ks for y in NETWORK_MODELS
                            if res[(variant, sweep, k, y)]["verdict"] == "error"}}
        metrics["sweeps"][f"{variant}_{sweep}"] = entry
        fmt = lambda b: "; ".join(f"{x['from']:g}-{x['to']:g} ({x['change']})" for x in b) or "none in range"
        lines.append(f"| {variant} | {SWEEPS[sweep]['label']} | {fmt(pb)} | {fmt(entry['harmony_A0']['boundary'])} | "
                     f"{fmt(entry['harmony_Yeff']['boundary'])} | {fmt(boundary(ks, v3))} |")
    (HERE / "results").mkdir(exist_ok=True)
    json.dump(metrics, open(HERE / "results" / "metrics_stability.json", "w"), indent=1)
    (HERE / "results" / "summary_stability.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
