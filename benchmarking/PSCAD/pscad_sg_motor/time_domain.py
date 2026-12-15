"""Synchronous motor in the time domain: PSCAD settling, Harmony's linear model and DQsym.

data/settling.csv is the PSCAD run into steady state (1-10 s, 1 ms): no defined disturbance, so the traces are not
overlaid on a simulation. What can be compared is the two slow modes they contain, the swing mode and the field
mode. This script
  1. takes the modes of Harmony's linear model from the poles of its admittance (harmony/sg_motor.json, machine on
     the 0.01 ohm source), by a rational (AAA) fit of Y(j w), 0.001-30 Hz;
  2. runs DQsym on harmony/sg_motor_step.json (torque step to the same operating point) and fits the ring-down;
  3. fits the PSCAD traces, free and with Harmony's modes fixed (only the amplitudes fitted).

    python time_domain.py            (needs the harmony Python package and scipy >= 1.15; HARMONY_EXE or Harmony on PATH)

Writes results/time_domain.json, results/settling_modes.svg|pdf (PSCAD and DQsym) and results/settling_pscad.svg|pdf
(the four PSCAD signals).
"""
import json, os, subprocess, sys, tempfile
from pathlib import Path
import numpy as np
from scipy.interpolate import AAA
from scipy.optimize import least_squares

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony import plotting                                   # noqa: E402
from harmony.results import read_frequency_csv                 # noqa: E402

R_SOURCE = 0.01


def run(case, edit=None):
    d = json.loads((HERE / "harmony" / case).read_text())
    tmp = Path(tempfile.mkdtemp())
    d["simulation"]["output_directory"] = str(tmp)
    if edit:
        edit(d)
    (tmp / "case.json").write_text(json.dumps(d))
    exe = os.environ.get("HARMONY_EXE", "Harmony")
    subprocess.run([exe, "--json", str(tmp / "case.json"), "--no-plot"], check=True, capture_output=True)
    return tmp


def linear_modes():
    f = np.logspace(-3, np.log10(30), 600)

    def edit(d):
        d["simulation"]["frequency_range"] = {"frequencies": [float(x) for x in f]}
    h = read_frequency_csv(run("sg_motor.json", edit) / "G1.csv")
    s = 2j * np.pi * h.frequency
    y = np.array([m @ np.linalg.inv(np.eye(2) + R_SOURCE * m) for m in h.values])   # with the source resistance
    a = AAA(s, y[:, 0, 1], rtol=1e-6)
    p, r = a.poles(), a.residues()
    osc = [(abs(rr), pp) for pp, rr in zip(p, r) if pp.real < 0 and 3 < pp.imag < 30]
    swing = max(osc)[1]
    a = AAA(s, y[:, 1, 0], rtol=1e-7)
    real = [(abs(rr), pp) for pp, rr in zip(a.poles(), a.residues()) if abs(pp.imag) < 1e-3 and -5 < pp.real < 0]
    return swing, max(real)[1].real


def fit_free(x, y):
    def res(p):
        return p[0] + p[1] * np.exp(-x / p[2]) + p[3] * np.exp(-x / p[4]) * np.cos(p[5] * x + p[6]) - y
    best = None
    for w in (8, 10, 12):
        for ph in (0, 1.5, 3, 4.5):
            r = least_squares(res, [y[-1], y[0] - y[-1], 2.5, 0.3 * np.ptp(y) + 1e-9, 0.8, w, ph])
            if best is None or r.cost < best.cost:
                best = r
    p = best.x
    sig = 1 / p[4]
    return {"f_Hz": abs(p[5]) / 2 / np.pi, "tau_s": p[4], "zeta": sig / np.hypot(sig, p[5]), "tau_real_s": p[2]}


def fit_modes(x, y, swing, lam):
    b = np.c_[np.ones_like(x), np.exp(lam * x), np.exp(swing.real * x) * np.cos(swing.imag * x),
              np.exp(swing.real * x) * np.sin(swing.imag * x)]
    fit = b @ np.linalg.lstsq(b, y, rcond=None)[0]
    return fit, float(np.sqrt(np.mean((fit - y) ** 2)) / np.ptp(y))


def main():
    swing, lam = linear_modes()
    lin = {"f_Hz": swing.imag / 2 / np.pi, "tau_s": -1 / swing.real, "zeta": -swing.real / abs(swing),
           "tau_real_s": -1 / lam}
    ps = np.genfromtxt(HERE / "data" / "settling.csv", delimiter=",", names=True)
    tp = ps["t"] - 1.0
    dq = np.genfromtxt(run("sg_motor_step.json") / "G1_injection.csv", delimiter=",", names=True)
    k = dq["t"] >= 1.05
    td = dq["t"][k] - 1.0
    out = {"harmony_linear": lin,
           "pscad": {q: fit_free(tp, ps[q]) for q in ("P_MW", "Q_MVAr", "angle_rad", "omega_rad_s")},
           "dqsym": {q: fit_free(td, dq[q][k] / 1e6) for q in ("P", "Q")}, "residual_with_harmony_modes": {}}
    rows = [("pscad", "P_MW", "$P$ (MW)"), ("pscad", "Q_MVAr", "$Q$ (MVAr)"),
            ("dqsym", "P", "$P$ (MW)"), ("dqsym", "Q", "$Q$ (MVAr)")]
    plt = plotting._plt()
    with plotting.style():
        fig, ax = plt.subplots(2, 2, figsize=(11, 6.5), sharex=True)
        s = [plotting.series_style(i) for i in range(3)]
        for a, (src, q, yl) in zip(ax.T.ravel(), rows):
            x, y = (tp, ps[q]) if src == "pscad" else (td, dq[q][k] / 1e6)
            fit, r = fit_modes(x, y, swing, lam)
            out["residual_with_harmony_modes"][f"{src}_{q}"] = r
            name = "PSCAD (settling)" if src == "pscad" else "Harmony (DQsym, torque step)"
            a.plot(x + 1, y, color=s[1 if src == "pscad" else 2]["color"], lw=1.0, label=name)
            a.plot(x + 1, fit, color=s[0]["color"], lw=1.5, ls="--", label="Modes of Harmony's linear model (amplitudes fitted)")
            a.set_ylabel(yl)
            a.grid(True, alpha=.4)
        for a in ax[1]:
            a.set_xlabel("$t$ (s)")
        ax[0, 0].set_xlim(1, 6)
        ax[0, 0].set_title("PSCAD")
        ax[0, 1].set_title("DQsym")
        hd, lb = [], []
        for a in (ax[0, 0], ax[0, 1]):
            for h_, l_ in zip(*a.get_legend_handles_labels()):
                if l_ not in lb:
                    hd.append(h_)
                    lb.append(l_)
        fig.legend(hd, lb, loc="lower center", ncol=3, frameon=False)
        fig.suptitle("Synchronous motor: swing and field modes in PSCAD, Harmony's linear model and DQsym")
        fig.tight_layout(rect=(0, 0.04, 1, 1))
        (HERE / "results").mkdir(exist_ok=True)
        plotting.save(fig, HERE / "results" / "settling_modes", ("svg", "pdf"))

        # second figure: the four PSCAD signals against Harmony's modes
        sig = [("P_MW", "$P$ (MW)"), ("Q_MVAr", "$Q$ (MVAr)"), ("angle_rad", "Power angle (rad)"),
               ("omega_rad_s", "$\\omega - \\omega_0$ (rad/s)")]
        fig, ax = plt.subplots(2, 2, figsize=(11, 6.5), sharex=True)
        for a, (q, yl) in zip(ax.ravel(), sig):
            yv = ps[q] - (2 * np.pi * 60 if q == "omega_rad_s" else 0.0)
            fit, r = fit_modes(tp, yv, swing, lam)
            out["residual_with_harmony_modes"][f"pscad_{q}"] = r
            a.plot(tp + 1, yv, color=s[1]["color"], lw=1.0, label="PSCAD (settling)")
            a.plot(tp + 1, fit, color=s[0]["color"], lw=1.5, ls="--", label="Modes of Harmony's linear model (amplitudes fitted)")
            a.set_ylabel(yl)
            a.grid(True, alpha=.4)
        for a in ax[1]:
            a.set_xlabel("$t$ (s)")
        ax[0, 0].set_xlim(1, 6)
        hd, lb = ax[0, 0].get_legend_handles_labels()
        fig.legend(hd, lb, loc="lower center", ncol=2, frameon=False)
        fig.suptitle("Synchronous motor: settling in PSCAD against the modes of Harmony's linear model")
        fig.tight_layout(rect=(0, 0.04, 1, 1))
        plotting.save(fig, HERE / "results" / "settling_pscad", ("svg", "pdf"))
    (HERE / "results" / "time_domain.json").write_text(json.dumps(out, indent=2))
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    main()
