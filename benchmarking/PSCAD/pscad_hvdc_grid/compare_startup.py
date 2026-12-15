"""CIGRE B4 DCS2, cold start from t = 0: DQsym against the PSCAD cold run (data/startup/dcs2_startup.csv).

PSCAD (data/startup/dcs2_startup.json, ../pscad_hvdc_p2p/data/startup/startup_sequence.md): all four stations
de-blocked at t = 0 with the arm capacitor sums at 400 kV, AC sources and arm voltage sources ramped from zero over
0.05 s, all controller states zero, P references ramped at 800 MW/s (B2 0.5 s, F1 0.625 s, B3 1.0 s), E1's V/f
magnitude ramped over 0.1 s, E1's load breaker closed at 1.0 s.
harmony/d1_startup.json: "initial_state": "zero", "mmc_start_ramp": 0.05, capacitor sums 400 kV, V events on the
three AC sources (E1: 0.1 s), P events from 0 on B2, B3, F1 with the PSCAD ramps, V_dc references from 0 through a 10 ms
lag, F1's DC-voltage limiter, and E1's load closed at 1.0 s by a timed breaker (switch_events).

Reported: the steady state after 1.3 s (all events done in both) and the largest difference in 1.3-2.5 s and in
0.3-1.3 s (P ramps, E1's load closing at 1.0 s); peaks, RMS and largest differences in 0-0.2 s. P and Q of Harmony pass the 16 Hz measurement filter of the PSCAD controller, as the PSCAD channels do.

    python benchmarking/PSCAD/pscad_hvdc_grid/compare_startup.py [--runs DIR]      # PYTHONPATH=bindings/python

Writes results/startup_overview.svg|pdf and results/metrics_startup.json and prints the README tables.
"""
import argparse
import json
import subprocess
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony import plotting                     # noqa: E402
from harmony.paths import find_executable        # noqa: E402

S_BASE = {"B2": 800e6, "B3": 1200e6, "F1": 800e6, "E1": 200e6}
T_SET, T_END = 1.3, 2.5
# Output every 10 us (the step): before the PLL release the PLL angle follows the measured voltage angle every step,
# as in PSCAD, and the terminal voltage turns at several kHz until the re-block; P sampled at 0.2 ms aliases it.
OUTPUT_STEP = 1e-5

ap = argparse.ArgumentParser()
ap.add_argument("--runs", help="folder with an existing DQsym result (d1_startup/<station>_converter.csv)")
args = ap.parse_args()
RUN = Path(args.runs) if args.runs else HERE / ".work"
if not args.runs:
    case = json.load(open(HERE / "harmony" / "d1_startup.json"))
    d = RUN / "d1_startup"
    d.mkdir(parents=True, exist_ok=True)
    case["simulation"]["output_directory"] = str(d)
    for c in case["computations"]:
        if c.get("type") == "dqsym":
            c["output_step"] = OUTPUT_STEP
    json.dump(case, open(d / "case.json", "w"))
    r = subprocess.run([str(find_executable()), "--json", str(d / "case.json"), "--no-plot"], capture_output=True, text=True, cwd=d)
    if r.returncode != 0:
        raise SystemExit(f"Harmony failed (exit {r.returncode}):\n{(r.stdout + r.stderr)[-3000:]}")


def lowpass2(t, x, zeta=0.7, wn=100.5):
    """Second-order low-pass of the PSCAD P/Q measurement, zero initial state."""
    y, v, out = 0.0, 0.0, np.zeros_like(x)
    for k in range(1, len(t)):
        h = t[k] - t[k - 1]
        n = max(1, int(np.ceil(h / 1e-4)))
        for _ in range(n):
            v += h / n * (wn * wn * (x[k] - y) - 2 * zeta * wn * v)
            y += h / n * v
        out[k] = y
    return out


p = np.genfromtxt(HERE / "data" / "startup" / "dcs2_startup.csv", delimiter=",", names=True)
tp = p["t_s"]
H = {}
for s in S_BASE:
    a = np.genfromtxt(RUN / "d1_startup" / f"{s}_converter.csv", delimiter=",", names=True)
    H[s] = {"t": a["t"], "Vdc": a["Vdc"] / 1e3, "P": lowpass2(a["t"], -a["P"] / S_BASE[s])}

plt = plotting._plt()
C_H, C_P = plotting.series_style(0)["color"], plotting.series_style(1)["color"]
out = {"steady_1.3_to_2.5_s": {}, "ramps_0.3_to_1.3_s": {}, "energisation_0_to_0.2_s": {}}
rows = [(s, "Vdc", f"$V_{{dc}}$ at {s} (kV)", f"{s}_Vdc_pp_kV", "kV") for s in S_BASE] + \
       [(s, "P", f"$P$ at {s} (pu)", f"{s}_P_valve_pu", "pu") for s in S_BASE]
with plotting.style():
    fig, axs = plt.subplots(len(rows), 2, figsize=(12, 1.45 * len(rows) + 1.2), squeeze=False)
    for r, (s, key, lab, col, unit) in enumerate(rows):
        th, yh = H[s]["t"], H[s][key]
        yp = p[col]
        yi = np.interp(tp, th, yh)
        w, e = (tp >= T_SET) & (tp <= T_END), tp <= 0.2
        kp, kh = np.argmax(np.abs(yp[e])), np.argmax(np.abs(yi[e]))
        out["steady_1.3_to_2.5_s"][col] = {"label": lab, "unit": unit, "pscad": float(yp[w].mean()), "harmony": float(yi[w].mean()),
                                           "largest_diff": float(np.abs(yi - yp)[w].max())}
        wr = (tp >= 0.3) & (tp < T_SET)
        out["ramps_0.3_to_1.3_s"][col] = {"label": lab, "unit": unit, "largest_diff": float(np.abs(yi - yp)[wr].max()),
                                          "swing": float(yp[wr].max() - yp[wr].min())}
        out["energisation_0_to_0.2_s"][col] = {"label": lab, "unit": unit, "peak_pscad": [float(yp[e][kp]), float(tp[e][kp])],
                                               "peak_harmony": [float(yi[e][kh]), float(tp[e][kh])],
                                               "rms_diff": float(np.sqrt(np.mean((yi - yp)[e] ** 2))),
                                               "largest_diff": float(np.abs(yi - yp)[e].max())}
        for c, (a, b) in enumerate([(0.0, 0.2), (0.0, T_END)]):
            ax = axs[r, c]
            ax.plot(tp, yp, color=C_P, lw=2.4, alpha=0.75, label="PSCAD, 10 us step", zorder=2)
            ax.plot(th, yh, color=C_H, lw=1.0, label="Harmony (DQsym, 10 us step, measurement_step_delay)", zorder=3)
            ax.set_xlim(a, b)
            m = (tp >= a) & (tp <= b)
            lo, hi = min(yp[m].min(), yi[m].min()), max(yp[m].max(), yi[m].max())
            # a minimum span (0.1 pu for P, 20 kV for V_dc), so that a signal that hardly moves (E1's P before its
            # load closes: 0.001 pu) is not blown up to the full panel
            span = 0.1 if unit == "pu" else 20.0
            if hi - lo < span:
                mid = 0.5 * (hi + lo); lo, hi = mid - span / 2, mid + span / 2
            ax.set_ylim(lo - 0.06 * (hi - lo), hi + 0.06 * (hi - lo))
            ax.set_ylabel(lab)
            ax.grid(True, alpha=0.4)
            if c == 1:
                ax.axvline(1.0, color="0.6", lw=0.6, ls=":")
            if r == 0:
                ax.set_title(["energisation, 0 to 0.2 s", "P ramps, E1 load closed at 1.0 s, 0 to 2.5 s"][c])
    for c in (0, 1):
        axs[-1, c].set_xlabel("$t$ (s)")
    hd, lb = axs[0, 0].get_legend_handles_labels()
    fig.legend(hd, lb, loc="lower center", ncol=2, frameon=False)
    fig.suptitle("CIGRE B4 DCS2: cold start from $t = 0$")
    fig.tight_layout(rect=(0, 0.025, 1, 1))
    plotting.save(fig, HERE / "results" / "startup_overview", ("svg", "pdf"))
(HERE / "results").mkdir(exist_ok=True)
json.dump(out, open(HERE / "results" / "metrics_startup.json", "w"), indent=1)
print("| Signal | PSCAD, 1.3-2.5 s | Harmony, 1.3-2.5 s | Largest difference in 1.3-2.5 s |")
print("|---|---:|---:|---:|")
for v in out["steady_1.3_to_2.5_s"].values():
    print(f"| {v['label']} | ${v['pscad']:.4g}$ | ${v['harmony']:.4g}$ | ${v['largest_diff']:.3g}$ {v['unit']} |")
print()
print("| Signal | Swing (PSCAD), 0.3-1.3 s | Largest difference in 0.3-1.3 s |")
print("|---|---:|---:|")
for v in out["ramps_0.3_to_1.3_s"].values():
    print(f"| {v['label']} | ${v['swing']:.3g}$ {v['unit']} | ${v['largest_diff']:.3g}$ {v['unit']} |")
print()
print("| Signal | Peak, PSCAD | Peak, Harmony | RMS difference, 0-0.2 s | Largest difference, 0-0.2 s |")
print("|---|---:|---:|---:|---:|")
for v in out["energisation_0_to_0.2_s"].values():
    print(f"| {v['label']} | ${v['peak_pscad'][0]:.4g}$ at {1e3 * v['peak_pscad'][1]:.0f} ms | ${v['peak_harmony'][0]:.4g}$ at {1e3 * v['peak_harmony'][1]:.0f} ms | "
          f"${v['rms_diff']:.3g}$ | ${v['largest_diff']:.3g}$ |")
