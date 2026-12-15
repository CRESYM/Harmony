"""Case C: critical frequency against the increase of the phase-c shunt capacitance (Table I and Fig. 4 of the paper).

Per phase one pi-section R = 5 ohm, L = 0.1 H, C_sh = 62.5 uF (half per end), far end shorted, f0 = 50 Hz; phase c
shunt x (1 + increase). f_TH: first frequency above f0 at which the imaginary part of the positive-sequence
admittance changes sign from negative to positive; f_c = min(f_TH - f0, f0) (eq. 18). Three models:
A0 (Y_PP), Y_eff with the zero sequence open (Y~0, Harmony's default) and grounded (Y~, eq. 12).
Analytic element (the same R, L, C as Harmony's components in harmony/passive.json).

    python benchmarking/PSCAD/pscad_unbalanced/fc_sweep.py      # PYTHONPATH=bindings/python

Writes results/fc_sweep.json, results/fc_sweep.svg|pdf|png.
"""
import json
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
sys.path.insert(0, str(HERE))
from harmony import plotting                       # noqa: E402
import compare_passive as cp                       # noqa: E402

F0 = 50.0


def element(inc):
    cs = 31.25e-6 * np.array([1.0, 1.0, 1.0 + inc])

    def W(F):
        s = 2j * np.pi * F
        return np.diag(1 / (5 + s * 0.1) + s * cs)
    return W


def f_th(fun, W, lo=F0 + 0.01, hi=F0 + 150.0, n=15001):
    fa = np.linspace(lo, hi, n)
    im = np.array([fun(W(F)).imag for F in fa])
    for k in range(n - 1):
        if im[k] < 0 <= im[k + 1]:
            return float(fa[k] - im[k] * (fa[k + 1] - fa[k]) / (im[k + 1] - im[k]))
    return None


MODELS = {"A0": lambda Y: cp.seq(Y)[0], "Yeff": cp.ytilde0, "Yeff_grounded": cp.ytilde}


def main():
    incs = np.round(np.arange(0.0, 0.6001, 0.025), 4)
    out = {"increase": [float(x) for x in incs]}
    for key, fun in MODELS.items():
        th = [f_th(fun, element(x)) for x in incs]
        out[key] = {"fTH_Hz": th, "fc_Hz": [min(t - F0, F0) if t else F0 for t in th]}
    k43 = [f_th(fun, element(0.43)) for fun in MODELS.values()]
    out["table_1.43"] = {key: {"fTH_Hz": t, "fc_Hz": min(t - F0, F0)} for key, t in zip(MODELS, k43)}
    bal = f_th(MODELS["A0"], element(0.0))
    out["table_1.43"]["balanced"] = {"fTH_Hz": bal, "fc_Hz": min(bal - F0, F0)}
    (HERE / "results").mkdir(exist_ok=True)
    json.dump(out, open(HERE / "results" / "fc_sweep.json", "w"), indent=1)

    with plotting.style():
        plt = plotting._plt()
        fig, ax = plt.subplots(figsize=(plotting.SINGLE_COLUMN, 2.6))
        for key, lab, col, sty, mk in (("A0", r"$A_0$ ($Y_{PP}$)", 1, 1, "o"),
                                       ("Yeff", r"$Y_{\mathrm{eff}}$ ($\tilde Y_0$, zero sequence open)", 0, 0, "s"),
                                       ("Yeff_grounded", r"$Y_{\mathrm{eff}}$, zero sequence grounded ($\tilde Y$)", 3, 2, "^")):
            ax.plot(100 * incs, out[key]["fc_Hz"], color=plotting.COLORS[col], ls=plotting.STYLES[sty], marker=mk,
                    ms=3.5, lw=1.5, label=lab)
        ax.plot([43], [39.26], ls="none", marker="*", ms=9, color=plotting.COLORS[2], label="PSCAD current scan")
        ax.plot([43], [33.82], ls="none", marker="*", ms=9, mfc="white", color=plotting.COLORS[2],
                label="PSCAD voltage scan")
        ax.set_xlabel(r"increase of $C_{sh,c}$ [\%]")
        ax.set_ylabel(r"$f_c$ [Hz]")
        ax.legend(frameon=False, fontsize=6.5, loc="lower left")
        fig.tight_layout()
        plotting.save(fig, HERE / "results" / "fc_sweep")
        plt.close(fig)
    print(json.dumps(out["table_1.43"], indent=1))


if __name__ == "__main__":
    main()
