"""WT3 T1a: the passive part of T1 (unit transformer and GSC AC filter) against PSCAD.

PSCAD T1a (data/t1a): T1 with both converters blocked, the stator breaker open and the GSC reactor removed, so the
33 kV terminal sees the three-winding transformer (stator winding open) with the AC filter on its GSC winding.
Harmony: the same network with the values WT3_plant builds from the plant block of harmony/t1.json (the formulas of
src/Elements/RES/WT3_plant.cpp: star equivalent of the leakages, CuL/3 per winding, magnetising branch at the star
point, filter from f_cut and Lgsc), as a balanced admittance Y(s) seen in the dq frame of the scan:
Y_dd = Y_qq = (Y(j(w + w0)) + Y*(j(w0 - w))) / 2, Y_dq = -Y_qd = j (Y(j(w + w0)) - Y*(j(w0 - w))) / 2.

    python benchmarking/PSCAD/pscad_wt3/compare_t1a.py       # PYTHONPATH=bindings/python

Writes results/overlay_t1a.svg|pdf and results/metrics_t1a.json.
"""
import json
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony import plotting                                      # noqa: E402
from harmony.results import FrequencyResponse                     # noqa: E402


def read(path):
    rows = [[complex(x.replace("+1i*(", "+").replace(")", "j").replace("+-", "-")) for x in ln.strip().split(",")]
            for ln in open(path) if ln.strip()]
    a = np.array(rows)
    return a[:, 0].real, a[:, 1:].reshape(-1, 2, 2)


p = json.load(open(HERE / "harmony" / "t1.json"))["components"][0]["plant"]
W0 = 2 * np.pi * p["f_Hz"]
ZHV = p["Vll_rms"] ** 2 / p["Smachine"]
N2 = p["Vll_rms"] / p["Vgsc"]


def admittance(s):
    """HV winding - star point (magnetising branch) - GSC winding - AC filter; the stator winding is open."""
    x1 = 0.5 * (p["Xl12"] + p["Xl13"] - p["Xl23"])
    x2 = 0.5 * (p["Xl12"] + p["Xl23"] - p["Xl13"])
    rw = p["CuL"] / 3.0 * ZHV
    ym = 1 / (s * ZHV / p["Imag_pu"] / W0) + p["NLL_pu"] / ZHV
    cf = 1 / ((2 * np.pi * p["f_cut"]) ** 2 * p["Lgsc"])
    ld, cd = 5 * p["Lgsc"], 0.5 * cf
    rd = np.sqrt(ld / cd)
    yf = s * cf + 1 / (1 / (s * cd) + 1 / (1 / rd + 1 / (s * ld)))
    return 1 / (rw + s * x1 * ZHV / W0 + 1 / (ym + 1 / (rw + s * x2 * ZHV / W0 + N2 ** 2 / yf)))


def dq(f):
    a, b = admittance(1j * (2 * np.pi * f + W0)), np.conj(admittance(1j * (W0 - 2 * np.pi * f)))
    return np.array([[(a + b) / 2, 1j * (a - b) / 2], [-1j * (a - b) / 2, (a + b) / 2]])


fp, yp = read(HERE / "data" / "t1a_Y.csv")
fd = np.unique(np.concatenate([fp, np.logspace(0, np.log10(2000), 400)]))
yh = np.array([dq(f) for f in fd])
at = np.array([dq(f) for f in fp])
err = np.linalg.norm(at - yp, axis=(1, 2)) / np.linalg.norm(yp, axis=(1, 2))
metrics = {"points": len(fp), "mean": float(err.mean()), "max": float(err.max()), "max_at_Hz": float(fp[err.argmax()]),
           "per_frequency": {f"{f:g}": float(e) for f, e in zip(fp, err)}}
(HERE / "results").mkdir(exist_ok=True)
json.dump(metrics, open(HERE / "results" / "metrics_t1a.json", "w"), indent=1)
fig = plotting.bode([("Harmony (transformer and filter values of WT3\\_plant)", FrequencyResponse("h", fd, yh)),
                     ("PSCAD (DLIA, 10 $\\mu$s)", FrequencyResponse("p", fp, yp))],
                    entries=[(0, 0), (0, 1), (1, 0), (1, 1)], names=["dd", "dq", "qd", "qq"], symbol="Y", unit="S",
                    error=(fp, err), error_label=r"$\|\Delta Y\|_F/\|Y_{\mathrm{PSCAD}}\|_F$", markers=[False, True], unwrap=True,
                    title="T1a: passive part of the type-3 turbine (unit transformer and GSC filter): Harmony vs PSCAD")
plotting.save(fig, HERE / "results" / "overlay_t1a", ("svg", "pdf"))
print(json.dumps(metrics, indent=1))
