"""Extract the PSCAD plant admittance from the recorded scans -> data/pscad_Y.csv.

The three PSCAD runs (baseline, d-axis and q-axis multi-tone injection; 120
integer tones 1-1000 Hz, 0.02 V each) are stored in data/axis{0,1,2}.npz. The
admittance is the DFT of the perturbed minus baseline currents over 4-6 s,
divided by the injected voltage. With a case name (v1 ... v5: operating points of Nov 2026, 10 s runs) the runs
are read from data/<case>/, the window from data/<case>/setup.json (8-10 s), and data/<case>/pscad_Y.csv is
written: `python make_reference.py v3`. Written in the MMC frame (v_q = -V sin) and the
Harmony CSV layout, so `python -m harmony benchmark benchmarking/PSCAD/pscad_pv` can
compare it directly with the Harmony PV plant. Re-run only after new PSCAD runs
(pscad/HarmonyPV_Plant.pscx, run_pscad.py).
"""
import json
import sys
from pathlib import Path

import numpy as np

BASE = Path(__file__).resolve().parent
freq = np.array(json.loads((BASE / "pscad/scan_frequencies.json").read_text()))
case = sys.argv[1] if len(sys.argv) > 1 else ""
DATA = BASE / "data" / case
window = json.loads((DATA / "setup.json").read_text())["window_s"] if case else [4.0, 6.0]
base = np.load(DATA / "axis0.npz")
Y = np.zeros((len(freq), 2, 2), complex)
for col, axis in enumerate([1, 2]):
    data = np.load(DATA / f"axis{axis}.npz")
    if not np.allclose(data["time"], base["time"]):
        raise ValueError("baseline and perturbation sample times differ")
    use = (data["time"] >= window[0]) & (data["time"] < window[1])   # after the transient, 2 s window
    t = data["time"][use]
    basis = np.exp(-2j * np.pi * freq[:, None] * t[None, :])
    uhat = basis @ data[["VdScan", "VqScan"][col]][use]
    if np.min(np.abs(uhat)) < 1e-3:
        raise RuntimeError("missing excitation tone")
    for row, name in enumerate(["IdPlant", "IqPlant"]):
        Y[:, row, col] = (basis @ (data[name][use] - base[name][use])) / uhat
s = np.diag([1.0, -1.0])           # PSCAD internal +q frame -> MMC frame (-q)
Y = s @ Y @ s
with (DATA / "pscad_Y.csv").open("w") as fh:
    for f, y in zip(freq, Y):
        fh.write(f"{f:.10g}," + ",".join(f"{z.real:.12g}+1i*({z.imag:.12g})" for z in y.flat) + "\n")
print(f"wrote {(DATA / 'pscad_Y.csv').relative_to(BASE)} ({len(freq)} frequencies)")
