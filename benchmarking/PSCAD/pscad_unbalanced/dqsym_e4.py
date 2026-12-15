"""Case E4 in Harmony's time domain (DQsym): the PSCAD runs at the Case E stability boundaries, repeated.

PSCAD (data/e4_*/setup.json, 28 Nov 2026): Case E from its snapshot at t = 3 s, PLL Gp = 300 k, Q_ref + 0.02 pu
(16 MVAr into the station) at 4 s, 3 s recorded after the step; per candidate the last stable and the first unstable
gain of the E3 sweep (k_s 0.3 Yd: k 0.4024, 0.42; k_s 0.4 YNd: k 0.4787, 0.50).

DQsym: the network and station of dqsym_scan.py (harmony/e_*.json, station C1 `mmc` arm-averaged, n_keep 5, the
measurement of an EMT program; the DLIA block at 0 V carries the station current), 10 us, from the steady state,
PLL Gp 300 k (kp = 300 k / V_ac), 2 s to settle, then the same Q step and 3 s. Nothing fitted.

Both records are judged by the rule of the PSCAD runs (rule 1.1 of the DLIA instructions): i_d (pu of 2.969 kA) minus
its final mean and the steady 50-300 Hz lines fitted over the last 1 s; envelope = peak-to-peak in 50 ms windows;
sigma = slope of log(envelope) from 0.1 s after the step to the end; stable if sigma < 0 and the envelope over the
last 0.5 s < 0.1 pu. i_d is taken in the frame of the valve voltage (2 pi 50 t + its pre-step angle) from the abc
waveforms for both programs, so that the two use the same signal (PSCAD's own PLL-frame i_d and its stored sigma are
listed next to it).

    python benchmarking/PSCAD/pscad_unbalanced/dqsym_e4.py             # PYTHONPATH=bindings/python; HARMONY_EXE
    python benchmarking/PSCAD/pscad_unbalanced/dqsym_e4.py --compare   # comparison and figures only

Writes results/dqsym_e4/<run>.csv (DQsym waveforms, 100 us), results/metrics_dqsym_e4.json, summary_dqsym_e4.md and
the figures results/dqsym_e4_<candidate>.svg/.pdf.
"""
import json
import math
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
import dqsym_scan as ds                                             # noqa: E402
from harmony import plotting                                       # noqa: E402

F0 = 50.0
I_BASE, V_BASE, S_BASE = 2.9690660431627975e3, 179.63e3, 800e6
Q_STEP = 0.02 * S_BASE                       # into the station
T_PRE, T_POST = 2.0, 3.0                     # DQsym: settling before the step, record after it
T_STEP_PSCAD = 4.0
SUSTAINED_PU = 0.1
CANDIDATES = {
    "e4_0p3_yd": {"station": "e_0p3_yd", "label": r"$k_s = 0.3$, Yd", "k": [0.4024, 0.42]},
    "e4_0p4_ynd": {"station": "e_0p4_ynd", "label": r"$k_s = 0.4$, YNd", "k": [0.4787, 0.5]},
}
# DQsym's own boundary: further gains, same run and rule
SWEEP = {"e4_0p3_yd": [0.36, 0.38, 0.39, 0.41], "e4_0p4_ynd": [0.45, 0.47, 0.49, 0.51]}
OUT = HERE / "results" / "dqsym_e4"


def tag(c, k):
    return f"{c}_k{k:g}"


def case(c, k):
    d = ds.case(station=CANDIDATES[c]["station"])
    d["simulation"]["title"] = tag(c, k)
    mmc = next(x for x in d["components"] if x["type"] == "mmc")
    mmc["controllers"]["pll"]["kp"] = 300.0 * k / mmc["converter"]["V_ac"]   # Gp 300 k (angle-error PLL)
    comp = d["computations"][0]
    comp["t_end"] = T_PRE + T_POST
    # machine sign (export positive): 16 MVAr into the station is a reference of -16 MVAr
    comp["setpoint_events"] = [{"component": mmc["id"], "quantity": "Q", "time": T_PRE, "value": -Q_STEP}]
    return d


def simulate(only=None):
    OUT.mkdir(parents=True, exist_ok=True)
    jobs = [(c, k) for c in CANDIDATES for k in CANDIDATES[c]["k"] + SWEEP[c]]
    jobs = [j for j in jobs if only is None or j in only]
    with tempfile.TemporaryDirectory() as tmp:
        with ThreadPoolExecutor(max_workers=6) as ex:
            futs = {j: ex.submit(ds.run, tag(*j), case(*j), tmp) for j in jobs}
            for (c, k), fu in futs.items():
                data = fu.result()
                t = data[data.dtype.names[0]] - T_PRE + T_STEP_PSCAD
                cols = {"t_s": t}
                for p in "abc":
                    cols[f"v_{p}_kV"] = data[f"valve_{p}"] / 1e3
                    cols[f"i_{p}_kA"] = data[f"LM_{p}"] / 1e3          # into the station
                np.savetxt(OUT / f"{tag(c, k)}.csv", np.column_stack(list(cols.values())), delimiter=",",
                           header=",".join(cols), comments="", fmt="%.7g")


def read(path):
    d = np.genfromtxt(path, delimiter=",", names=True)
    return {n: d[n] for n in d.dtype.names}


def park(t, a, b, c):
    return (2.0 / 3.0) * (a + np.exp(2j * np.pi / 3) * b + np.exp(-2j * np.pi / 3) * c) * np.exp(-2j * np.pi * F0 * t)


def signals(w, i_sign=1.0):
    """P, Q into the station (MW, MVAr, instantaneous), i_d, i_q (pu) in the frame of the pre-step valve voltage."""
    t = w["t_s"]
    v = park(t, w["v_a_kV"], w["v_b_kV"], w["v_c_kV"]) * 1e3
    i = i_sign * park(t, w["i_a_kA"], w["i_b_kA"], w["i_c_kA"]) * 1e3
    pre = (t > T_STEP_PSCAD - 0.5) & (t <= T_STEP_PSCAD)
    rot = np.exp(-1j * np.angle(v[pre].mean()))
    v, i = v * rot, i * rot
    S = 1.5 * v * np.conj(i)
    return {"t": t, "P": S.real / 1e6, "Q": S.imag / 1e6, "id": i.real / I_BASE, "iq": i.imag / I_BASE}


def notch(t):
    cols = [np.ones_like(t), t - t[0]]
    for f in (50.0, 100.0, 150.0, 200.0, 300.0):
        cols += [np.cos(2 * np.pi * f * t), np.sin(2 * np.pi * f * t)]
    return np.column_stack(cols)


def rule11(t, idv, t_step, t_end):
    """The PSCAD runs' rule 1.1 (harmony-verification/scripts/unb_d_run.py, verdict and rule11)."""
    m = t > t_step
    tt, x = t[m], idv[m]
    last = tt > t_end - 1.0
    M = notch(tt)
    coef = np.linalg.lstsq(M[last], x[last], rcond=None)[0]
    xs = x - M[:, 2:] @ coef[2:] - coef[0] - coef[1] * (tt - tt[0])
    edges = np.arange(t_step, t_end + 1e-9, 0.05)
    env_t, env = [], []
    for a, b in zip(edges[:-1], edges[1:]):
        w = (tt > a) & (tt <= b)
        if w.sum() > 3:
            env_t.append(0.5 * (a + b))
            env.append(float(np.ptp(xs[w])))
    env_t, env = np.array(env_t), np.array(env)
    lastv = float(env[env_t >= t_end - 0.5].max())
    k = (env_t > t_step + 0.1) & (env > 0)
    sigma = float(np.polyfit(env_t[k] - t_step, np.log(env[k]), 1)[0])
    w = tt > t_end - 1.0
    F = np.fft.rfftfreq(w.sum(), np.median(np.diff(tt)))
    Y = np.abs(np.fft.rfft(xs[w] * np.hanning(w.sum())))
    band = F >= 1.5
    f_dom = float(F[band][np.argmax(Y[band])])
    stable = sigma < 0 and lastv < SUSTAINED_PU
    return {"verdict": "stable" if stable else "unstable", "sigma_1_per_s": sigma, "env_last_0p5s_pu": lastv,
            "f_dom_Hz": f_dom, "zeta": float(-sigma / math.hypot(sigma, 2 * np.pi * f_dom)),
            "env_t": env_t, "env": env, "t": tt, "x": xs}


def compare():
    plt = plotting._plt()
    metrics, rows, sweep = {}, [], {}
    for c, cd in CANDIDATES.items():
        setup = json.load(open(HERE / "data" / c / "setup.json"))
        fig, axs = plt.subplots(3, 2, figsize=(plotting.DOUBLE_COLUMN, 6.8))
        for j, k in enumerate(cd["k"]):
            run = next(r for r in setup["runs"] if abs(r["k"] - k) < 1e-9)
            wp = read(HERE / "data" / c / run["file"])
            # PSCAD's I2 ammeter: the sign that gives its own P column (into the station)
            sp = signals(wp)
            sgn = 1.0 if np.mean(sp["P"]) * np.mean(wp["P_MW"]) > 0 else -1.0
            sp = signals(wp, sgn)
            sh = signals(read(OUT / f"{tag(c, k)}.csv"))
            t_end = T_STEP_PSCAD + T_POST
            res = {}
            for name, s in (("PSCAD", sp), ("DQsym", sh)):
                r = rule11(s["t"], s["id"], T_STEP_PSCAD, t_end)
                pre = (s["t"] > T_STEP_PSCAD - 0.5) & (s["t"] <= T_STEP_PSCAD)
                post = s["t"] > t_end - 0.5
                res[name] = {key: r[key] for key in ("verdict", "sigma_1_per_s", "env_last_0p5s_pu", "f_dom_Hz", "zeta")}
                res[name].update({"P_MW": float(s["P"][pre].mean()), "Q_before_MVAr": float(s["Q"][pre].mean()),
                                  "Q_after_MVAr": float(s["Q"][post].mean()),
                                  "Q_ripple_ptp_before_MVAr": float(np.ptp(s["Q"][pre]))})
                res[name]["_r"] = r
            rp = rule11(wp["t_s"], wp["i_d_pu"], T_STEP_PSCAD, t_end)
            res["PSCAD_pll_frame"] = {"sigma_1_per_s": rp["sigma_1_per_s"], "env_last_0p5s_pu": rp["env_last_0p5s_pu"],
                                      "f_dom_Hz": rp["f_dom_Hz"], "verdict": rp["verdict"],
                                      "stored_sigma_1_per_s": run["sigma_1_per_s"], "stored_verdict": run["verdict_rule11_3s"]}
            ax = axs[0, j]
            for name, s, col, sty in (("PSCAD", sp, 2, 0), ("DQsym", sh, 0, 1)):
                z = (s["t"] > T_STEP_PSCAD - 0.1) & (s["t"] < T_STEP_PSCAD + 0.3)
                ax.plot(s["t"][z], s["Q"][z], color=plotting.COLORS[col], ls=plotting.STYLES[sty], lw=0.9,
                        label=r"PSCAD, $10\,\mu$s" if name == "PSCAD" else r"Harmony DQsym, $10\,\mu$s")
            ax.set_ylabel(r"$Q$ [MVAr]" if j == 0 else "")
            ax.set_title(rf"$k = {k:g}$ ($G_p = {300 * k:.1f}$), PSCAD {run['verdict_rule11_3s']}")
            for name, col, sty in (("PSCAD", 2, 0), ("DQsym", 0, 1)):
                r = res[name]["_r"]
                axs[1, j].plot(r["t"], r["x"], color=plotting.COLORS[col], ls=plotting.STYLES[sty], lw=0.6)
            axs[1, j].set_ylabel(r"$i_d$, lines removed [pu]" if j == 0 else "")
            ax = axs[2, j]
            for name, col, sty in (("PSCAD", 2, 0), ("DQsym", 0, 1)):
                r = res[name].pop("_r")
                ax.semilogy(r["env_t"], r["env"], color=plotting.COLORS[col], ls=plotting.STYLES[sty], lw=1.2,
                            label=rf"{name}: $\sigma = {r['sigma_1_per_s']:+.2f}$ 1/s, {r['f_dom_Hz']:.0f} Hz")
            ax.set_ylabel(r"$i_d$ envelope [pu]" if j == 0 else "")
            ax.legend(frameon=False, fontsize="small", loc="upper left")
            for ax in axs[:, j]:
                ax.set_xlabel("Time [s]")
            axs[1, j].set_xlim(T_STEP_PSCAD, T_STEP_PSCAD + T_POST)
            axs[2, j].set_xlim(T_STEP_PSCAD, T_STEP_PSCAD + T_POST)
            metrics[tag(c, k)] = res
            rows.append((cd["label"], k, res))
        sweep[c] = []
        for k in sorted(set(cd["k"] + SWEEP[c])):
            f = OUT / f"{tag(c, k)}.csv"
            if f.exists():
                sh = signals(read(f))
                r = rule11(sh["t"], sh["id"], T_STEP_PSCAD, T_STEP_PSCAD + T_POST)
                sweep[c].append((k, r["verdict"], r["sigma_1_per_s"], r["f_dom_Hz"]))
        h, l = axs[0, 0].get_legend_handles_labels()
        fig.tight_layout()
        fig.legend(h, l, loc="upper center", ncol=2, frameon=False, bbox_to_anchor=(0.5, 1.04))
        fig.suptitle(rf"Case E4, {cd['label']}: $+0.02$ pu $Q$ step at 4 s", y=1.08)
        plotting.save(fig, HERE / "results" / f"dqsym_{c}")
        plt.close(fig)
    metrics["dqsym_sweep"] = {c: [{"k": k, "verdict": v, "sigma_1_per_s": s, "f_dom_Hz": f} for k, v, s, f in L]
                              for c, L in sweep.items()}
    json.dump(metrics, open(HERE / "results" / "metrics_dqsym_e4.json", "w"), indent=1)
    lines = ["# Case E4: PSCAD vs DQsym at the stability boundaries", "",
             "| Candidate | k | PSCAD verdict | PSCAD sigma (1/s) | PSCAD f (Hz) | DQsym verdict | DQsym sigma (1/s) | "
             "DQsym f (Hz) | PSCAD PLL-frame sigma / stored | Q after step PSCAD / DQsym (MVAr) | Q ripple p-p PSCAD / DQsym (MVAr) |",
             "|---|---:|---|---:|---:|---|---:|---:|---:|---:|---:|"]
    for lab, k, r in rows:
        p, h, pl = r["PSCAD"], r["DQsym"], r["PSCAD_pll_frame"]
        lines.append(f"| {lab} | {k:g} | {p['verdict']} | {p['sigma_1_per_s']:+.3f} | {p['f_dom_Hz']:.0f} | {h['verdict']} | "
                     f"{h['sigma_1_per_s']:+.3f} | {h['f_dom_Hz']:.0f} | {pl['sigma_1_per_s']:+.3f} / {pl['stored_sigma_1_per_s']:+.3f} | "
                     f"{p['Q_after_MVAr'] - p['Q_before_MVAr']:.2f} / {h['Q_after_MVAr'] - h['Q_before_MVAr']:.2f} | "
                     f"{p['Q_ripple_ptp_before_MVAr']:.0f} / {h['Q_ripple_ptp_before_MVAr']:.0f} |")
    lines += ["", "DQsym over the PLL gain (same run, same rule):", "",
              "| Candidate | k | verdict | sigma (1/s) | f (Hz) |", "|---|---:|---|---:|---:|"]
    for c, L in sweep.items():
        for k, v, s, f in L:
            lines.append(f"| {CANDIDATES[c]['label']} | {k:g} | {v} | {s:+.3f} | {f:.0f} |")
    (HERE / "results" / "summary_dqsym_e4.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    if sys.argv[1:] != ["--compare"]:
        simulate()
    with plotting.style():
        compare()
