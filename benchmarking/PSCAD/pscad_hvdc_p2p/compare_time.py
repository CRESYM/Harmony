"""Point-to-point link, time domain: overview figures and the README tables (power step and weak grid).

Uses the DQsym results of harmony/link_step.json and harmony/link_limit.json (run here, or given with --runs DIR
holding DIR/link_step/<station>_converter.csv and DIR/link_limit/...) and data/step.csv, data/limit.csv.
Writes results/step_overview.svg|pdf, results/limit_overview.svg|pdf and results/metrics_time.json, and prints
the two tables of the README.

    python benchmarking/PSCAD/pscad_hvdc_p2p/compare_time.py [--runs DIR]      # PYTHONPATH=bindings/python
"""
import argparse
import json
import subprocess
from pathlib import Path

import numpy as np

from harmony import plotting
from harmony.paths import find_executable

HERE = Path(__file__).resolve().parent
S_BASE = 800e6                              # station rating, VA
I_BASE = S_BASE / (1.5 * 179629.24780409972)  # converter current base, A peak (valve side, 220 kV)

ap = argparse.ArgumentParser()
ap.add_argument("--runs", help="folder with existing DQsym results (link_step/, link_limit/)")
args = ap.parse_args()
if args.runs:
    RUN = Path(args.runs)
else:
    RUN = HERE / ".work"
    for name in ("link_step", "link_limit"):
        case = json.load(open(HERE / "harmony" / f"{name}.json"))
        d = RUN / name
        d.mkdir(parents=True, exist_ok=True)
        case["simulation"]["output_directory"] = str(d)
        json.dump(case, open(d / "case.json", "w"))
        # the same lookup as the benchmark runner: HARMONY_EXE, PATH, then the usual build folders
        r = subprocess.run([str(find_executable()), "--json", str(d / "case.json"), "--no-plot"],
                           capture_output=True, text=True, cwd=d)
        if r.returncode != 0:
            raise SystemExit(f"Harmony failed on {name} (exit {r.returncode}):\n{(r.stdout + r.stderr)[-3000:]}")


def harmony(case, station):
    a = np.genfromtxt(RUN / case / f"{station}_converter.csv", delimiter=",", names=True)
    return a["t"], {"P": -a["P"] / S_BASE, "Vdc": a["Vdc"] / 1e3, "Idc": -a["idc"] / 1e3,
                    "I": np.hypot(a["id"], a["iq"]) / I_BASE}


def pscad(name):
    a = np.genfromtxt(HERE / "data" / name, delimiter=",", names=True)
    return a["t"], a


def mavg(x, n):   # edge-normalised moving average
    return np.convolve(x, np.ones(n), mode="same") / np.convolve(np.ones_like(x), np.ones(n), mode="same")


plt = plotting._plt()
C_H, C_P = plotting.series_style(0)["color"], plotting.series_style(1)["color"]
out = {}

# ------------------------------------------------------------------ power step
tp, ps = pscad("step.csv")
npav = int(round(0.02 / (tp[1] - tp[0])))
H = {s: harmony("link_step", s) for s in ("C1", "A1")}
SIG = [("P", "C1", "P_C1_pu", r"$P$ at C1 (pu, into converter)", "pu", 4),
       ("P", "A1", "P_A1_pu", r"$P$ at A1 (pu, into converter)", "pu", 4),
       ("Vdc", "C1", "Vdc_C1_kV", r"$V_{dc}$ at C1 (kV)", "kV", 2),
       ("Vdc", "A1", "Vdc_A1_kV", r"$V_{dc}$ at A1 (kV)", "kV", 2),
       ("Idc", "C1", "Idc_C1_kA", r"$I_{dc}$ at C1 (kA)", "kA", 4)]
step = {}
with plotting.style():
    fig, axs = plt.subplots(3, 2, figsize=(11, 8.5), sharex=True)
    for ax, (q, st, col, yl, unit, dig) in zip(axs.flat, SIG):
        th, h = H[st]
        y, p = h[q], ps[col]
        pa = mavg(p, npav)
        ha = mavg(y, int(round(0.02 / (th[1] - th[0]))))
        pi, pai = np.interp(th, tp, p), np.interp(th, tp, pa)
        w = (th >= 0.5) & (th <= 1.0)
        pre, post = (th >= 0.4) & (th < 0.5), (th >= 0.9) & (th <= 1.0)
        swing = pai[w].max() - pai[w].min()
        largest = np.abs(y - pai)[w].max()                          # README definition: PSCAD averaged over 20 ms
        o1, o2 = (ha - pai)[pre].mean(), (ha - pai)[post].mean()
        dyn = np.abs((ha - pai)[w] - np.interp(th[w], [0.5, 1.0], [o1, o2])).max()   # both averaged, offset removed
        # extreme: the largest excursion from the value before the step
        p0, h0 = pai[pre].mean(), ha[pre].mean()
        kp = np.flatnonzero((tp >= 0.5) & (tp <= 1.0))
        ip = kp[np.argmax(np.abs(pa[kp] - p0))]
        kh = np.flatnonzero(w)
        ih = kh[np.argmax(np.abs(ha[kh] - h0))]
        step[f"{q}_{st}"] = {"swing": float(swing), "largest_diff": float(largest),
                             "largest_diff_pct_of_swing": float(100 * largest / swing),
                             "offset_before": float(o1), "offset_after": float(o2),
                             "dynamic_diff_pct_of_swing": float(100 * dyn / swing),
                             "extreme_pscad": [float(pa[ip]), float(tp[ip])], "extreme_harmony": [float(ha[ih]), float(th[ih])],
                             "unit": unit, "digits": dig}
        m = (tp >= 0.4) & (tp <= 1.0)
        ax.plot(tp[m], p[m], color=C_P, lw=1.0, label="PSCAD", zorder=2)
        mh = (th >= 0.4) & (th <= 1.0)
        ax.plot(th[mh], y[mh], color=C_H, lw=1.5, label="Harmony (DQsym)", zorder=3)
        ax.set_ylabel(yl)
        ax.grid(True, alpha=0.4)
    axs[2, 1].axis("off")
    for ax in (axs[2, 0], axs[1, 1]):
        ax.set_xlabel("$t$ (s)")
        ax.xaxis.set_tick_params(labelbottom=True)
    axs[0, 0].set_xlim(0.4, 1.0)
    hd, lb = axs[0, 0].get_legend_handles_labels()
    axs[2, 1].legend(hd[::-1], lb[::-1], loc="center", frameon=False)
    fig.suptitle("CIGRE B4 point-to-point link: power step at C1, 0.8 to 0.7 pu at 0.5 s (rate 800 MW/s); "
                 "Harmony from its steady-state start")
    fig.tight_layout()
    plotting.save(fig, HERE / "results" / "step_overview", ("svg", "pdf"))
out["step"] = step

# ------------------------------------------------------------------ weak grid
tl, pl = pscad("limit.csv")
case = json.load(open(HERE / "harmony" / "link_limit.json"))["computations"][0]
events = [e["time"] for e in case["setpoint_events"]]
ends = events + [case["t_end"]]                       # each level is held until the next event
levels = [0.30] + [round(-e["value"] / S_BASE, 2) for e in case["setpoint_events"]]
th, h = harmony("link_limit", "C1")
_, hA = harmony("link_limit", "A1")
lim = []
for lev, te in zip(levels, ends):
    te = min(te, tl.max())            # the PSCAD windows end at 4.6 s; the last level uses 4.5-4.6 s for both
    wh = (th >= te - 0.1) & (th < te)
    wp = (tl >= te - 0.1) & (tl < te)
    lim.append({"level_pu": lev,
                "P": [float(np.nanmean(pl["P_C1_pu"][wp])), float(h["P"][wh].mean())],
                "I": [float(np.nanmean(pl["I_C1_pu"][wp])), float(h["I"][wh].mean())],
                "Vdc_C1": [float(np.nanmean(pl["Vdc_C1_kV"][wp])), float(h["Vdc"][wh].mean())],
                "Vdc_A1": [float(np.nanmean(pl["Vdc_A1_kV"][wp])), float(hA["Vdc"][wh].mean())]})
out["limit"] = lim
ROWS = [("P_C1_pu", "P", r"$P$ at C1 (pu, into converter)"), ("I_C1_pu", "I", "current at C1 (pu, peak)"),
        ("Vdc_C1_kV", "Vdc", r"$V_{dc}$ at C1 (kV)"), ("Vdc_A1_kV", "VdcA", r"$V_{dc}$ at A1 (kV)")]
with plotting.style():
    fig, axs = plt.subplots(4, 1, figsize=(11, 10), sharex=True)
    for ax, (col, q, yl) in zip(axs, ROWS):
        y = hA["Vdc"] if q == "VdcA" else h[q]
        ax.plot(tl, pl[col], color=C_P, lw=1.0, label="PSCAD (each level: 0.1 s before to 0.35 s after its step)", zorder=2)
        ax.plot(th, y, color=C_H, lw=1.5, label="Harmony (DQsym), 0.45 s per level", zorder=3)
        ax.set_ylabel(yl)
        ax.grid(True, alpha=0.4)
    axs[-1].set_xlabel("$t$ (s), Harmony time axis")
    axs[-1].set_xlim(0.0, case["t_end"])
    hd, lb = axs[0].get_legend_handles_labels()
    fig.legend(hd[::-1], lb[::-1], loc="lower center", ncol=2, frameon=False)
    fig.suptitle(r"CIGRE B4 link, C1 grid impedance $\times$ 2: power raised from 0.30 to 0.80 pu in steps of 0.05 pu")
    fig.tight_layout(rect=(0, 0.04, 1, 1))
    plotting.save(fig, HERE / "results" / "limit_overview", ("svg", "pdf"))

json.dump(out, open(HERE / "results" / "metrics_time.json", "w"), indent=1)

# ------------------------------------------------------------------ README tables
NAMES = {"P_C1": "$P$ at C1", "P_A1": "$P$ at A1", "Vdc_C1": "$V_{dc}$ at C1", "Vdc_A1": "$V_{dc}$ at A1",
         "Idc_C1": "$I_{dc}$ at C1"}
print("| Signal | Largest difference | Offset removed, both averaged | Extreme, PSCAD | Extreme, Harmony |")
print("|---|---:|---:|---:|---:|")
for k, v in step.items():
    d = v["digits"]
    print(f"| {NAMES[k]} | ${v['largest_diff_pct_of_swing']:.1f}\\,\\%$ | ${v['dynamic_diff_pct_of_swing']:.2f}\\,\\%$ | "
          f"${v['extreme_pscad'][0]:.{d}f}$ {v['unit']} at {v['extreme_pscad'][1]:.3f} s | "
          f"${v['extreme_harmony'][0]:.{d}f}$ {v['unit']} at {v['extreme_harmony'][1]:.3f} s |")
print()
print("| Level (pu) | $P$, PSCAD | $P$, Harmony | Current, PSCAD | Current, Harmony | $V_{dc}$ at C1, PSCAD (kV) | Harmony (kV) |")
print("|---:|---:|---:|---:|---:|---:|---:|")
for r in lim:
    if round(r["level_pu"] * 100) % 10 == 0 or r["level_pu"] >= 0.75:
        print(f"| ${r['level_pu']:.2f}$ | ${r['P'][0]:.4f}$ | ${r['P'][1]:.4f}$ | ${r['I'][0]:.4f}$ | ${r['I'][1]:.4f}$ | "
              f"${r['Vdc_C1'][0]:.2f}$ | ${r['Vdc_C1'][1]:.2f}$ |")
