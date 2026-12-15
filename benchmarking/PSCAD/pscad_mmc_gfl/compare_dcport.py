"""DC-port scan of station C1: Harmony against PSCAD (series injection in the DC loop, AC side on its grid).

PSCAD (data/dcport, 22 Nov 2026): C1 of the scan benchmark (P control, -640 MW, Q = 0) on its ideal 400 kV DC source,
4 kV pole to pole injected in series at 100-1200 Hz; Y_dcdc = I_dc / V_dc (current into the station) and the AC
currents per DC voltage, i_d / V_dc and i_q / V_dc, in the DLIA frame.
Harmony: the 3x3 admittance (dc, d, q) of harmony/c1.json with the AC side closed by the grid and transformer of the
PSCAD model (the composition of ../pscad_hvdc_p2p/compose_scan.py); nothing fitted.

    python benchmarking/PSCAD/pscad_mmc_gfl/compare_dcport.py      # PYTHONPATH=bindings/python; HARMONY_EXE or Harmony on PATH

Writes results/overlay_dcport_c1.svg|pdf and results/metrics_dcport.json.
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
sys.path.insert(0, str(HERE.parent / "pscad_hvdc_p2p"))
import compose_scan as cs                                        # noqa: E402  (Z_AC, frame matrices)
from harmony import plotting                                     # noqa: E402
from harmony.paths import find_executable                        # noqa: E402
from harmony.results import FrequencyResponse, read_frequency_csv    # noqa: E402

p = np.genfromtxt(HERE / "data" / "dcport" / "c1_Ydc.csv", delimiter=",", names=True, usecols=range(7))
fp = p["f_Hz"]
meas = np.stack([p["Ydcdc_re_S"] + 1j * p["Ydcdc_im_S"], p["idV_re_S"] + 1j * p["idV_im_S"],
                 p["iqV_re_S"] + 1j * p["iqV_im_S"]], axis=1)
freqs = np.unique(np.concatenate([fp, np.logspace(2, np.log10(1200), 250), np.arange(140.0, 160.01, 0.25)]))

with tempfile.TemporaryDirectory() as tmp:
    d = json.load(open(HERE / "harmony" / "c1.json"))
    d["simulation"]["frequency_range"] = {"frequencies": [float(x) for x in freqs]}
    d["simulation"]["output_directory"] = str(Path(tmp) / "out")
    json.dump(d, open(Path(tmp) / "case.json", "w"))
    subprocess.run([str(find_executable()), "--json", str(Path(tmp) / "case.json"), "--no-plot"], check=True,
                   capture_output=True, cwd=tmp)
    y = np.einsum("ij,fjk,kl->fil", cs.S @ cs.T, read_frequency_csv(Path(tmp) / "out" / "MMC1.csv").values, cs.T)

har = np.zeros((len(freqs), 3), complex)
for k, f in enumerate(freqs):
    s = 2j * np.pi * f
    zp, zn = cs.Z_AC["C1"](s + 1j * cs.W0), cs.Z_AC["C1"](s - 1j * cs.W0)
    z = 0.5 * np.array([[zp + zn, 1j * (zp - zn)], [-1j * (zp - zn), zp + zn]])
    vac = -np.linalg.solve(np.eye(2) + z @ y[k][1:, 1:], z @ y[k][1:, 0])      # AC voltage per DC voltage
    har[k, 0] = y[k][0, 0] + y[k][0, 1:] @ vac
    har[k, 1:] = y[k][1:, 0] + y[k][1:, 1:] @ vac

idx = [int(np.argmin(abs(freqs - x))) for x in fp]
h = har[idx]
err_dc = abs(h[:, 0] - meas[:, 0]) / abs(meas[:, 0])
err_all = np.linalg.norm(h - meas, axis=1) / np.linalg.norm(meas, axis=1)
band = lambda e: {f"{a:g}-{b:g} Hz": float(e[(fp >= a) & (fp < b)].mean()) for a, b in [(100, 200), (200, 500), (500, 1201)]}
metrics = {"points": int(len(fp)),
           "Y_dcdc": {"mean": float(err_dc.mean()), "median": float(np.median(err_dc)), "max": float(err_dc.max()),
                      "max_at_Hz": float(fp[err_dc.argmax()]), "bands": band(err_dc),
                      "phase_deg_at_1000_Hz": {"harmony": float(np.degrees(np.angle(h[fp == 1000, 0]))[0]),
                                               "pscad": float(np.degrees(np.angle(meas[fp == 1000, 0]))[0])},
                      "equivalent_inductance_mH_at_1000_Hz": {"harmony": float(1e3 / (2 * np.pi * 1000 * abs(h[fp == 1000, 0][0]))),
                                                              "pscad": float(1e3 / (2 * np.pi * 1000 * abs(meas[fp == 1000, 0][0])))}},
           "all_three": {"mean": float(err_all.mean()), "median": float(np.median(err_all)), "max": float(err_all.max()),
                         "max_at_Hz": float(fp[err_all.argmax()]), "bands": band(err_all)},
           "per_frequency": {f"{f:g}": {"Y_dcdc": float(a), "all": float(b)} for f, a, b in zip(fp, err_dc, err_all)}}
(HERE / "results").mkdir(exist_ok=True)
json.dump(metrics, open(HERE / "results" / "metrics_dcport.json", "w"), indent=1)

ENT = [(0, 0), (0, 1), (0, 2)]
fig = plotting.bode([("Harmony (AC side closed by its grid)", FrequencyResponse("h", freqs, har.reshape(-1, 1, 3))),
                     ("PSCAD (series injection in the DC loop, 10 $\\mu$s)", FrequencyResponse("p", fp, meas.reshape(-1, 1, 3)))],
                    entries=ENT, names=["dc,dc", "d,dc", "q,dc"], symbol="Y", unit="S", error=(fp, err_all),
                    error_label=r"$\|\Delta Y\|/\|Y_{\mathrm{PSCAD}}\|$", markers=[False, True], unwrap=True,
                    title="DC port of station C1 (P control, 0.8 pu): Harmony vs PSCAD")
plotting.save(fig, HERE / "results" / "overlay_dcport_c1", ("svg", "pdf"))
print(json.dumps({k: v for k, v in metrics.items() if k != "per_frequency"}, indent=1))
