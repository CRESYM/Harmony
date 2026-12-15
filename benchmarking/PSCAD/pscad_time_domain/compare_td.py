"""Time domain, PV / WT4 / WT3 / 2LC GFL / 2LC GFM / SG: DQsym against PSCAD for a P-reference step and a grid-voltage step.

Runs the 12 DQsym cases of harmony/ (or reuses them with --runs DIR holding DIR/<case>/<device>_injection.csv and
<device>_states.csv) and compares them with data/<case>.csv (PSCAD, 100 us up to 0.3 s after the event, 1 ms after).
Harmony starts in steady state at 0 s with the event at 0.5 s; its time axis is moved to the PSCAD event time t0.

Writes results/<device>_overview.svg|pdf, results/metrics_td.json and prints the README table.
Metrics per signal over the 3 s after the event, both signals averaged over one cycle of the fundamental:
  swing: largest excursion of PSCAD from its value before the event;
  largest difference in % of that swing, with the offset before the event included and with it removed (the
  response alone); no percentage when the swing is below 0.2 % of the signal's value (P, Q: of the rating), the
  difference is then given in the signal's unit;
  offset before: Harmony - PSCAD over the 0.1 s before the event;
  extremes: the largest excursion from the value before the event, value and time, for both.
Figures: an axis spans at least 0.4 % of the rating (P, Q) or of the value (voltages).
The recorded sample at the event instant is left out of both averages (it holds the instantaneous step response, a
spike of about 10 us, and would count for 100 us); the events of make_cases.py act at T0, so that the sample at T0
is after the step in both programs, as PSCAD's u(t - t0).

    python benchmarking/PSCAD/pscad_time_domain/compare_td.py [--runs DIR]      # PYTHONPATH=bindings/python
"""
import argparse
import json
import subprocess
from pathlib import Path

import numpy as np

from harmony import plotting
from harmony.paths import find_executable

HERE = Path(__file__).resolve().parent
T_EVENT = 0.5                       # Harmony event time (s)
WINDOW = 3.0                        # compared time after the event (s)

# device: (title, Harmony element id, fundamental Hz, signals)
# signal: (label, unit, PSCAD column, PSCAD scale, Harmony source, Harmony scale)
#   Harmony source: "P", "Q", "V" (terminal, from <id>_injection.csv: delivered power, line-line RMS) or "x<k>" (state k)
DEVICES = {
    "pv": ("PV plant (1.01 MW, 315 V, 50 Hz) on its imposed terminal voltage", "PV1", 50.0, [
        ("$P$", "MW", "P_W", 1e-6, "P", 1e-6), ("$Q$", "MVAr", "Q_var", 1e-6, "Q", 1e-6),
        ("$V_{rms}$", "V", "Vrms_V", 1.0, "V", 1.0), ("$V_{dc}$", "V", "Vdc_V", 1.0, "x3", 1.0),
        ("$V_{pv}$", "V", "Vpv_V", 1.0, "x0", 1.0)]),
    "wt4": ("Type-4 wind turbine (W1: 2 MW, 690 V, 60 Hz) behind a 0.15 pu grid impedance", "WT4", 60.0, [
        ("$P$", "MW", "P_MW", 1.0, "P", 1e-6), ("$Q$", "MVAr", "Q_MVAr", 1.0, "Q", 1e-6),
        ("$V_{rms}$", "kV", "Vrms_kV", 1.0, "V", 1e-3), ("$V_{dc}$", "kV", "Vdc_kV", 1.0, "x8", 1e-3),
        ("speed", "pu", "speed_pu", 1.0, "x6", 1 / 1.25664)]),
    "wt3": ("Type-3 wind turbine (T1: 2 MW, 33 kV, 60 Hz) behind a 0.15 pu grid impedance", "WT3", 60.0, [
        ("$P$", "MW", "P_MW", 1.0, "P", 1e-6), ("$Q$", "MVAr", "Q_MVAr", 1.0, "Q", 1e-6),
        ("$V_{rms}$", "kV", "Vrms_kV", 1.0, "V", 1e-3), ("$V_{dc}$", "kV", "Edc_pu", 1.45, "x27", 1e-3),
        ("speed", "pu", "speed_pu", 1.0, "x26", 1.0)]),
    "2lc_gfl": ("2LC grid-following (L1: one 0.25 MVA unit of 400, 650 V, 60 Hz), plant network referred to the unit", "VSC", 60.0, [
        ("$P$", "MW", "P_MW", 1.0, "P", 1e-6), ("$Q$", "MVAr", "Q_MVAr", 1.0, "Q", 1e-6),
        ("$V_{rms}$", "kV", "Vrms_kV", 1.0, "V", 1e-3)]),
    "2lc_gfm": ("2LC grid-forming (M1: one 0.25 MVA unit of 400, 650 V, 60 Hz), plant network referred to the unit", "VSC", 60.0, [
        ("$P$", "MW", "P_MW", 1.0, "P", 1e-6), ("$Q$", "MVAr", "Q_MVAr", 1.0, "Q", 1e-6),
        ("$V_{rms}$", "kV", "Vrms_kV", 1.0, "V", 1e-3)]),
    "sg": ("Synchronous machine (120 MVA, 13.8 kV, 60 Hz): governor case (P step), ST1A motor case (V step)", "G1", 60.0, [
        # P, Q: the machine's own monitors (as its operating point, see make_cases.py); V: at the scan point
        ("$P$", "MW", "P_gen_MW", 1.0, "P", 1e-6), ("$Q$", "MVAr", "Q_gen_MVAr", 1.0, "Q", 1e-6),
        ("$V_{rms}$", "kV", "Vrms_kV", 1.0, "V", 1e-3), ("speed", "pu", "omega_rad_s", 1 / 376.99111843077515, "x5", 1.0),
        ("$E_{fd}$", "pu", "Efd_pu", 1.0, "x9", 1.0)]),
}
RATING = {"pv": 1.0096, "wt4": 2.0, "wt3": 2.0, "2lc_gfl": 0.25, "2lc_gfm": 0.25, "sg": 120.0}   # MVA
RUNS = {"pstep": "P-reference step $-0.1$ pu", "vstep": "grid voltage $-5\\,\\%$"}

ap = argparse.ArgumentParser()
ap.add_argument("--runs", help="folder with existing DQsym results (<case>/...)")
ap.add_argument("--devices", nargs="*", default=list(DEVICES), help="subset of " + " ".join(DEVICES))
args = ap.parse_args()
RUN = Path(args.runs) if args.runs else HERE / ".work"
if not args.runs:
    for dev in args.devices:
        for run in RUNS:
            name = f"{dev}_{run}"
            case = json.load(open(HERE / "harmony" / f"{name}.json"))
            d = RUN / name
            d.mkdir(parents=True, exist_ok=True)
            case["simulation"]["output_directory"] = str(d)
            json.dump(case, open(d / "case.json", "w"))
            r = subprocess.run([str(find_executable()), "--json", str(d / "case.json"), "--no-plot"],
                               capture_output=True, text=True, cwd=d)
            if r.returncode != 0:
                raise SystemExit(f"Harmony failed on {name} (exit {r.returncode}):\n{(r.stdout + r.stderr)[-3000:]}")


def mavg(x, n):   # edge-normalised moving average
    return np.convolve(x, np.ones(n), mode="same") / np.convolve(np.ones_like(x), np.ones(n), mode="same")


def cycle_avg(t, y, f):
    """Average over one cycle on a uniform 0.1 ms grid (the PSCAD data change step at t0 + 0.3 s)."""
    tg = np.arange(t[0], t[-1], 1e-4)
    return tg, mavg(np.interp(tg, t, y), int(round(1.0 / f / 1e-4)))


def harmony(name, eid, src, scale):
    if src in ("P", "Q", "V"):
        a = np.genfromtxt(RUN / name / f"{eid}_injection.csv", delimiter=",", names=True)
        y = {"P": a["P"], "Q": a["Q"], "V": np.hypot(a["v_re"], a["v_im"]) * np.sqrt(1.5)}[src]
    else:
        a = np.genfromtxt(RUN / name / f"{eid}_states.csv", delimiter=",", names=True)
        y = a[src]
    return a["t"], y * scale


plt = plotting._plt()
C_H, C_P = plotting.series_style(0)["color"], plotting.series_style(1)["color"]
out = {}
for dev in args.devices:
    title, eid, f0, sigs = DEVICES[dev]
    rating = RATING[dev]
    out[dev] = {}
    with plotting.style():
        fig, axs = plt.subplots(len(sigs), 2, figsize=(12, 1.75 * len(sigs) + 1.2), sharex="col", squeeze=False)
        for col, run in enumerate(RUNS):
            name = f"{dev}_{run}"
            meta = json.load(open(HERE / "data" / f"{name}.json"))
            t0 = meta["t0_s"]
            p = np.genfromtxt(HERE / "data" / f"{name}.csv", delimiter=",", names=True)
            out[dev][run] = {}
            for row, (lab, unit, pcol, pscale, src, hscale) in enumerate(sigs):
                ax = axs[row, col]
                tp, yp = p["t_s"], p[pcol] * pscale
                th, yh = harmony(name, eid, src, hscale)
                th = th - T_EVENT + t0
                m = th >= tp[0]
                th, yh = th[m], yh[m]
                # the recorded sample at the event instant holds each program's instantaneous step response
                # (a spike of about 10 us) and would count for the whole 100 us interval in the averages; it is left
                # out of both signals (bridged by their neighbours)
                kp0, kh0 = np.abs(tp - t0) > 1e-7, np.abs(th - t0) > 1e-7
                tpa, ypa = cycle_avg(tp[kp0], yp[kp0], f0)
                tha, yha = cycle_avg(th[kh0], yh[kh0], f0)
                yhi = np.interp(tpa, tha, yha)
                pre = (tpa >= t0 - 0.1) & (tpa < t0)
                w = (tpa >= t0) & (tpa <= t0 + WINDOW)
                p0, h0 = ypa[pre].mean(), yhi[pre].mean()
                kp = np.flatnonzero(w)[np.argmax(np.abs(ypa[w] - p0))]
                kh = np.flatnonzero(w)[np.argmax(np.abs(yhi[w] - h0))]
                swing = abs(ypa[kp] - p0)
                base = rating if unit in ("MW", "MVAr") else 0.0
                small = bool(swing <= 2e-3 * max(abs(p0), base))
                diff = np.abs(yhi - ypa)[w].max()
                dyn = np.abs((yhi - h0) - (ypa - p0))[w].max()      # the offset before the event removed
                out[dev][run][pcol] = {
                    "label": lab, "unit": unit, "swing": float(swing), "largest_diff": float(diff),
                    # no percentage for a signal that hardly moves (swing below 0.2 % of its value or of the base)
                    "largest_diff_pct_of_swing": float(100 * diff / swing) if small is False else None,
                    "dynamic_diff": float(dyn), "dynamic_diff_pct_of_swing": float(100 * dyn / swing) if small is False else None,
                    "largest_diff_pct_of_rating": float(100 * diff / rating) if base else None,
                    "offset_before": float(h0 - p0), "value_before_pscad": float(p0),
                    "extreme_pscad": [float(ypa[kp]), float(tpa[kp] - t0)],
                    "extreme_harmony": [float(yhi[kh]), float(tpa[kh] - t0)]}
                ax.plot(tp, yp, color=C_P, lw=2.4, alpha=0.75, label="PSCAD", zorder=2)
                ax.plot(th, yh, color=C_H, lw=1.0, label="Harmony (DQsym)", zorder=3)
                ax.set_ylabel(f"{lab} ({unit})")
                # a signal that does not move is not magnified to its numerical noise: the axis spans at least
                # 0.4 % of the rating (P, Q) or of the value (voltages)
                span = 4e-3 * (rating if base else abs(p0) if unit in ("V", "kV") else 0.0)
                lo, hi = ax.get_ylim()
                if hi - lo < span:
                    ax.set_ylim(0.5 * (lo + hi) - 0.5 * span, 0.5 * (lo + hi) + 0.5 * span)
                ax.grid(True, alpha=0.4)
                if row == 0:
                    ax.set_title(RUNS[run] + f" at {t0:g} s")
            axs[-1, col].set_xlabel("$t$ (s)")
            axs[-1, col].set_xlim(t0 - 0.1, t0 + WINDOW)
        hd, lb = axs[0, 0].get_legend_handles_labels()
        fig.legend(hd, lb, loc="lower center", ncol=2, frameon=False)
        fig.suptitle(title)
        fig.tight_layout(rect=(0, 0.03, 1, 1))
        plotting.save(fig, HERE / "results" / f"{dev}_overview", ("svg", "pdf"))

(HERE / "results").mkdir(exist_ok=True)
old = {}
if (HERE / "results" / "metrics_td.json").exists() and set(args.devices) != set(DEVICES):
    old = json.load(open(HERE / "results" / "metrics_td.json"))
old.update(out)
json.dump(old, open(HERE / "results" / "metrics_td.json", "w"), indent=1)



def tex(x):
    """Number for a LaTeX table cell."""
    if abs(x) < 1e-12:
        return "0"
    if 1e-3 <= abs(x) < 1e5:
        return f"{x:.4g}"
    m, e = f"{x:.2e}".split("e")
    return f"{m}\\times 10^{{{int(e)}}}"


NAMES = {"pv": "PV", "wt4": "WT4", "wt3": "WT3", "2lc_gfl": "2LC GFL", "2lc_gfm": "2LC GFM", "sg": "SG"}
print("| Device | Step | Signal | Swing (PSCAD) | Largest difference | Offset removed | Of rating | Extreme, PSCAD | Extreme, Harmony |")
print("|---|---|---|---:|---:|---:|---:|---:|---:|")
for dev, runs in old.items():
    for run, sig in runs.items():
        for v in sig.values():
            u = v["unit"]
            pct = (f"${tex(v['largest_diff'])}$ {u}" if v["largest_diff_pct_of_swing"] is None
                   else f"${v['largest_diff_pct_of_swing']:.1f}\\,\\%$")
            dyn = (f"${tex(v['dynamic_diff'])}$ {u}" if v["dynamic_diff_pct_of_swing"] is None
                   else f"${v['dynamic_diff_pct_of_swing']:.1f}\\,\\%$")
            rat = "" if v["largest_diff_pct_of_rating"] is None else f"${v['largest_diff_pct_of_rating']:.2f}\\,\\%$"
            print(f"| {NAMES[dev]} | {'P' if run == 'pstep' else 'V'} | {v['label']} | ${tex(v['swing'])}$ {u} | {pct} | {dyn} | {rat} | "
                  f"${tex(v['extreme_pscad'][0])}$ at {v['extreme_pscad'][1]:.3f} s | "
                  f"${tex(v['extreme_harmony'][0])}$ at {v['extreme_harmony'][1]:.3f} s |")
