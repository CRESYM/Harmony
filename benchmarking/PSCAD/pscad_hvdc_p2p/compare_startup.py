"""Point-to-point link, cold start from t = 0: DQsym against the PSCAD cold runs.

References: energisation (0 - 0.2 s) PSCAD at a 2.5 us step (data/startup_dt/p2p_dt2p5us.csv; PSCAD's start-up is
not converged at 10 us: A1 Q dip -0.117 pu at 10 us, -0.043 at 5 us, -0.033 at 2.5 us, data/startup_dt/run_summary.md);
ramp and settling (0.2 - 2 s) the 10 us run (data/startup/p2p_startup.csv), the only record of that window.
harmony/link_startup.json runs at dt = 5 us.

PSCAD starts de-blocked with the arm capacitor sums at 400 kV, the AC sources and the arm voltage sources ramped
from zero over 0.05 s, all controller states zero and the P reference of C1 ramped at 800 MW/s
(data/startup/startup_sequence.md). harmony/link_startup.json does the same in DQsym: "initial_state": "zero",
"mmc_start_ramp": 0.05, set-point events V on the two AC sources (0.05 s ramp) and P on C1 (0.8 s ramp).

Two phases are reported:
  energisation (0 - 0.2 s): peaks, minima (A1's Q dip) and the RMS difference. PSCAD's insertion indices sit at their limits 0 and 1 for about 20 ms, its PLL
    is released at 0.05 s and the DC-voltage limiter of C1 acts; none of these is in the DQsym model.
  ramp and settling (0.2 - 2 s): largest difference in % of the swing of the PSCAD signal in that window.
P and Q: the PSCAD channels are the controller's measurements behind its 16 Hz filter (zeta 0.7, 100.5 rad/s);
Harmony's P and Q pass the same filter here.

    python benchmarking/PSCAD/pscad_hvdc_p2p/compare_startup.py [--runs DIR]      # PYTHONPATH=bindings/python
    python benchmarking/PSCAD/pscad_hvdc_p2p/compare_startup.py --dt-study        # A1's Q at 10/5/2.5/1.25 us, 0 - 0.2 s

Writes results/startup_overview.svg|pdf and results/metrics_startup.json and prints the README tables.
"""
import argparse
import json
import subprocess
from pathlib import Path

import numpy as np

from harmony import plotting
from harmony.paths import find_executable

HERE = Path(__file__).resolve().parent
S_BASE = 800e6
T_SPLIT, T_END = 0.2, 2.0
# Output every 10 us: before the PLL release (50 ms) the PLL angle follows the measured voltage angle every step, as
# in PSCAD (tvekta), and the terminal voltage of a station turns at several kHz until its re-block (PSCAD's thPLL
# turns as well, 6-10 kHz). P and Q sampled at 0.2 ms alias it, and the 16 Hz filter then depends on the step.
OUTPUT_STEP = 1e-5

ap = argparse.ArgumentParser()
ap.add_argument("--runs", help="folder with an existing DQsym result (link_startup/<station>_converter.csv)")
ap.add_argument("--dt-study", action="store_true",
                help="time-step study instead: 0 - 0.2 s at 10, 5, 2.5 and 1.25 us; prints A1's Q dip and Q at 33 ms")
args = ap.parse_args()
RUN = Path(args.runs) if args.runs else HERE / ".work"


def run_case(d, dt=None, t_end=None):
    case = json.load(open(HERE / "harmony" / "link_startup.json"))
    d.mkdir(parents=True, exist_ok=True)
    case["simulation"]["output_directory"] = str(d)
    for c in case["computations"]:
        if c.get("type") == "dqsym":
            c["output_step"] = OUTPUT_STEP
            if dt is not None:
                c["dt"] = dt
            if t_end is not None:
                c["t_end"] = t_end
    json.dump(case, open(d / "case.json", "w"))
    r = subprocess.run([str(find_executable()), "--json", str(d / "case.json"), "--no-plot"], capture_output=True, text=True, cwd=d)
    if r.returncode != 0:
        raise SystemExit(f"Harmony failed (exit {r.returncode}):\n{(r.stdout + r.stderr)[-3000:]}")


if not args.runs and not args.dt_study:
    run_case(RUN / "link_startup")


def lowpass2(t, x, zeta=0.7, wn=100.5):
    """Second-order low-pass of the PSCAD P/Q measurement, zero initial state (semi-implicit Euler on the output grid)."""
    y, v, out = 0.0, 0.0, np.zeros_like(x)
    for k in range(1, len(t)):
        h = t[k] - t[k - 1]
        n = max(1, int(np.ceil(h / 1e-4)))
        for _ in range(n):
            v += h / n * (wn * wn * (x[k] - y) - 2 * zeta * wn * v)
            y += h / n * v
        out[k] = y
    return out


if args.dt_study:
    # A1's Q (output every 10 us, through the 16 Hz filter): the dip after the PLL release and the value at 33 ms
    print("| Step | Q dip at A1 (pu) | at (ms) | Q at A1, 33 ms (pu) |")
    print("|---:|---:|---:|---:|")
    for dt in (10e-6, 5e-6, 2.5e-6, 1.25e-6):
        d = RUN / f"link_startup_dt{dt * 1e6:g}us"
        if not args.runs:
            run_case(d, dt=dt, t_end=T_SPLIT)
        a = np.genfromtxt(d / "A1_converter.csv", delimiter=",", names=True)
        qf = lowpass2(a["t"], -a["Q"] / S_BASE)
        e = a["t"] <= T_SPLIT
        k = np.argmin(qf[e])
        print(f"| {dt * 1e6:g} us | {qf[e][k]:.3f} | {1e3 * a['t'][e][k]:.0f} | {np.interp(0.033, a['t'], qf):.3f} |")
    raise SystemExit(0)


p = np.genfromtxt(HERE / "data" / "startup" / "p2p_startup.csv", delimiter=",", names=True)              # PSCAD 10 us, 0 - 2 s
tp = p["t_s"]
q = np.genfromtxt(HERE / "data" / "startup_dt" / "p2p_dt2p5us.csv", delimiter=",", names=True,       # PSCAD 2.5 us, 0 - 0.2 s
                  usecols=("t_s", "A1_Vdc_pp_kV", "C1_Vdc_pp_kV", "C1_Idc_kA", "C1_P_valve_pu", "A1_P_valve_pu", "A1_Q_valve_pu"))
tq = q["t_s"]
H = {}
for s in ("A1", "C1"):
    a = np.genfromtxt(RUN / "link_startup" / f"{s}_converter.csv", delimiter=",", names=True)
    H[s] = {"t": a["t"], "Vdc": a["Vdc"] / 1e3, "Idc": -a["idc"] / 1e3,
            "P": lowpass2(a["t"], -a["P"] / S_BASE), "Q": lowpass2(a["t"], -a["Q"] / S_BASE)}
SIG = [("A1", "Vdc", "$V_{dc}$ at A1 (kV)", "A1_Vdc_pp_kV", "kV"), ("C1", "Vdc", "$V_{dc}$ at C1 (kV)", "C1_Vdc_pp_kV", "kV"),
       ("C1", "Idc", "$I_{dc}$ at C1 (kA)", "C1_Idc_kA", "kA"), ("C1", "P", "$P$ at C1 (pu)", "C1_P_valve_pu", "pu"),
       ("A1", "P", "$P$ at A1 (pu)", "A1_P_valve_pu", "pu"), ("A1", "Q", "$Q$ at A1 (pu)", "A1_Q_valve_pu", "pu")]

plt = plotting._plt()
C_H, C_P = plotting.series_style(0)["color"], plotting.series_style(1)["color"]
C_P10 = plotting.series_style(2)["color"]          # PSCAD at 10 us (ramp column), apart from the 2.5 us run
out = {"energisation_0_to_0.2_s": {}, "ramp_0.2_to_2_s": {}}
with plotting.style():
    fig, axs = plt.subplots(len(SIG), 2, figsize=(12, 1.7 * len(SIG) + 1.2), squeeze=False)
    for row, (st, key, lab, col, unit) in enumerate(SIG):
        th, yh = H[st]["t"], H[st][key]
        yp = p[col]
        yi = np.interp(tp, th, yh)
        yq, yiq = q[col], np.interp(tq, th, yh)
        e, w = tq <= T_SPLIT, (tp >= T_SPLIT) & (tp <= T_END)
        kp, kh = np.argmax(np.abs(yq[e])), np.argmax(np.abs(yiq[e]))
        out["energisation_0_to_0.2_s"][col] = {"label": lab, "unit": unit, "peak_pscad": [float(yq[e][kp]), float(tq[e][kp])],
                                               "peak_harmony": [float(yiq[e][kh]), float(tq[e][kh])],
                                               "min_pscad": [float(yq[e].min()), float(tq[e][np.argmin(yq[e])])],
                                               "min_harmony": [float(yiq[e].min()), float(tq[e][np.argmin(yiq[e])])],
                                               "rms_diff": float(np.sqrt(np.mean((yiq - yq)[e] ** 2))),
                                               "largest_diff": float(np.abs(yiq - yq)[e].max())}
        swing = float(yp[w].max() - yp[w].min())
        diff = float(np.abs(yi - yp)[w].max())
        fin = tp >= T_END - 0.2
        out["ramp_0.2_to_2_s"][col] = {"label": lab, "unit": unit, "swing": swing, "largest_diff": diff,
                                       "largest_diff_pct_of_swing": 100 * diff / swing if swing > 0 else None,
                                       "final_pscad": float(yp[fin].mean()), "final_harmony": float(yi[fin].mean())}
        for c, (a, b) in enumerate([(0.0, T_SPLIT), (0.0, T_END)]):
            ax = axs[row, c]
            tr, yr, yr_i = (tq, yq, yiq) if c == 0 else (tp, yp, yi)
            ax.plot(tr, yr, color=[C_P, C_P10][c], lw=2.4, alpha=0.75, label=["PSCAD, 2.5 us step", "PSCAD, 10 us step"][c], zorder=2)
            ax.plot(th, yh, color=C_H, lw=1.0, label="Harmony (DQsym, 5 us step)", zorder=3)
            ax.set_xlim(a, b)
            m = (tr >= a) & (tr <= b)
            lo, hi = min(yr[m].min(), yr_i[m].min()), max(yr[m].max(), yr_i[m].max())
            ax.set_ylim(lo - 0.06 * (hi - lo), hi + 0.06 * (hi - lo))
            ax.set_ylabel(lab)
            ax.grid(True, alpha=0.4)
            if row == 0:
                ax.set_title(["energisation, 0 to 0.2 s (PSCAD 2.5 us)", "ramp of $P$ at 800 MW/s and settling, 0 to 2 s (PSCAD 10 us)"][c])
    for c in (0, 1):
        axs[-1, c].set_xlabel("$t$ (s)")
    hd, lb = axs[0, 0].get_legend_handles_labels()
    hd2, lb2 = axs[0, 1].get_legend_handles_labels()
    fig.legend(hd + hd2[:1], lb + lb2[:1], loc="lower center", ncol=3, frameon=False)
    fig.suptitle("CIGRE B4 point-to-point link: cold start from $t = 0$")
    fig.tight_layout(rect=(0, 0.03, 1, 1))
    plotting.save(fig, HERE / "results" / "startup_overview", ("svg", "pdf"))
(HERE / "results").mkdir(exist_ok=True)
json.dump(out, open(HERE / "results" / "metrics_startup.json", "w"), indent=1)

print("| Signal | Swing (PSCAD) | Largest difference | In % of the swing | Final, PSCAD | Final, Harmony |")
print("|---|---:|---:|---:|---:|---:|")
for v in out["ramp_0.2_to_2_s"].values():
    print(f"| {v['label']} | ${v['swing']:.4g}$ | ${v['largest_diff']:.3g}$ | ${v['largest_diff_pct_of_swing']:.1f}\\,\\%$ | "
          f"${v['final_pscad']:.4g}$ | ${v['final_harmony']:.4g}$ |")
print()
print("| Signal | Peak, PSCAD 2.5 us | Peak, Harmony | RMS difference | Largest difference |")
print("|---|---:|---:|---:|---:|")
for v in out["energisation_0_to_0.2_s"].values():
    print(f"| {v['label']} | ${v['peak_pscad'][0]:.4g}$ at {1e3 * v['peak_pscad'][1]:.0f} ms | ${v['peak_harmony'][0]:.4g}$ at {1e3 * v['peak_harmony'][1]:.0f} ms | "
          f"${v['rms_diff']:.3g}$ | ${v['largest_diff']:.3g}$ |")
v = out["energisation_0_to_0.2_s"]["A1_Q_valve_pu"]
print(f"\n| {v['label']}, dip | ${v['min_pscad'][0]:.3f}$ at {1e3 * v['min_pscad'][1]:.0f} ms | "
      f"${v['min_harmony'][0]:.3f}$ at {1e3 * v['min_harmony'][1]:.0f} ms |")
