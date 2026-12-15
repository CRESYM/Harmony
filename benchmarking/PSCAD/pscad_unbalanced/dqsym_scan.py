"""Case E2 in Harmony's time domain (DQsym): the DLIA scan of the station on the Case E grid, repeated with
Harmony's nonlinear MMC model (arm-averaged, harmonics kept) on the unbalanced network.

The DLIA block is a series voltage source between the transformer's valve-side terminal and the station: here an
ac_source (1 mOhm) with zero voltage whose magnitude is modulated A w(t) cos(2 pi f t) by ramp events; its angle
(0 or 90 deg) puts the tone on the d or q axis of the frame theta = 2 pi 50 t. A 1 uH inductor in series carries the
branch current as a state. Per frequency: a d run and a q run; one run without injection is subtracted from both
(the start-up transient and the steady 100 Hz ripple of the unbalanced operating point). Phasors by least squares
(DC, trend, f, |f - 100|, f + 100) over the window; then, as for the PSCAD scan:
    station side  Y_st   = I V_st^-1      (V at the station terminal, current into the station)
    grid side     Y_grid = -I V_grid^-1   (V at the transformer terminal)
rotated to the frame with the baseline valve voltage on the d axis (PSCAD's FrameDeg).

The MMC uses the measurement of an EMT program (instantaneous_measurement, measurement_step_delay at 10 us,
ccc_all_components): with the fundamental phasor alone the controller does not see the negative sequence.

    python benchmarking/PSCAD/pscad_unbalanced/dqsym_scan.py [f1 f2 ...]   # PYTHONPATH=bindings/python; HARMONY_EXE
    python benchmarking/PSCAD/pscad_unbalanced/dqsym_scan.py --compare     # comparison only

Writes results/dqsym_e2.json and results/summary_dqsym.md.
"""
import copy
import json
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony.paths import find_executable                          # noqa: E402

V_BASE = 179.63e3
F0 = 50.0
DT, OUT_STEP = 10e-6, 1e-4
T_ON, T_RAMP, SETTLE, WINDOW = 0.5, 0.3, 1.0, 2.0
T_END = T_ON + SETTLE + WINDOW
FREQS = [15, 20, 25, 28, 30, 33, 36, 38, 40, 45, 70, 140]


def amplitude(f):
    """DLIA amplitudes of the scan (pu of 179.63 kV): 0.003 at 5 Hz and below, 0.01 at 15-45 Hz, else 0.03."""
    return V_BASE * (0.003 if f <= 5 else 0.01 if 15 <= f <= 45 else 0.03)


def case(f=None, axis=0, station="e_0p3_yd"):
    d = json.load(open(HERE / "harmony" / f"{station}.json"))
    d["simulation"]["title"] = "e2_dqsym"
    mmc = next(c for c in d["components"] if c["type"] == "mmc")
    mmc["controllers"]["pll"]["kp"] *= 75.0 / 300.0          # the json: Gp 300 at the valve voltage
    # the controller of an EMT program: instantaneous measurements (the negative sequence reaches the current loop
    # as a 100 Hz ripple), one step of measurement delay at PSCAD's 10 us, the circulating-current P gain on every
    # component; with them the 50 Hz negative-sequence impedance of the station is 43.7 ohm (PSCAD 42.9 ohm; the
    # fundamental phasor alone gives 8 ohm, the arm impedance)
    mmc["control_options"].update({"instantaneous_measurement": True, "measurement_step_delay": True,
                                   "ccc_all_components": True})
    mmc["connected_buses"][0]["bus_id"] = "stat"
    d["buses"] += [{"id": "stat", "location": "AC1", "pins": 3}, {"id": "inj_m", "location": "AC1", "pins": 3}]
    # valve bus = transformer terminal (grid side of the block); inj source valve -> inj_m; 1 uH inj_m -> stat
    d["components"] += [
        {"id": "INJ", "location": "AC1", "type": "ac_source", "pins": 3, "voltage": 0.0, "values": [1e-3],
         "angle": 90.0 * axis,
         "connected_buses": [{"bus_id": "inj_m", "terminal": 1}, {"bus_id": "valve", "terminal": 2}], "enabled": True},
        {"id": "LM", "location": "AC1", "type": "inductor", "pins": 3, "values": [1e-6] * 3,
         "connected_buses": [{"bus_id": "inj_m", "terminal": 1}, {"bus_id": "stat", "terminal": 2}], "enabled": True}]
    ev = []
    if f is not None:
        A = amplitude(f)
        seg = min(1e-3, 1.0 / (40.0 * f))
        t = np.arange(T_ON, T_END + seg / 2, seg)
        w = np.where(t - T_ON < T_RAMP, 0.5 - 0.5 * np.cos(np.pi * (t - T_ON) / T_RAMP), 1.0)
        m = A * w * np.cos(2 * np.pi * f * (t - T_ON))
        ev = [{"component": "INJ", "quantity": "V", "time": float(t[0]), "value": float(m[0])}]
        ev += [{"component": "INJ", "quantity": "V", "time": float(a), "value": float(v), "ramp": float(b - a)}
               for a, b, v in zip(t[:-1], t[1:], m[1:])]
    d["computations"] = [{"type": "dqsym", "dt": DT, "t_start": 0.0, "t_end": T_END, "frequency": F0, "n_keep": 5,
                          "initial_state": "steady_state", "output_step": OUT_STEP, "store_history": False,
                          "signals_file": "signals.csv", "signal_bus_ids": ["valve", "stat"], "signal_element_ids": ["LM"],
                          "setpoint_events": ev, "plot": False}]
    return d


def run(tag, doc, tmp):
    work = Path(tmp) / tag
    work.mkdir(parents=True, exist_ok=True)
    doc["simulation"]["output_directory"] = str(work / "out")
    p = work / "case.json"
    json.dump(doc, open(p, "w"))
    r = subprocess.run([str(find_executable()), "--json", str(p), "--no-plot"], capture_output=True, text=True, cwd=work)
    sig = work / "out" / "signals.csv"
    if r.returncode != 0 or not sig.exists():
        raise RuntimeError(f"{tag}: {(r.stdout + r.stderr)[-1500:]}")
    data = np.genfromtxt(sig, delimiter=",", names=True)
    (HERE / "results" / "dqsym_logs").mkdir(parents=True, exist_ok=True)
    (HERE / "results" / "dqsym_logs" / f"{tag}.log").write_text(r.stdout[-4000:])
    return data


def dq(data, prefix):
    t = data["t"] if "t" in data.dtype.names else data[data.dtype.names[0]]
    a, b, c = (data[f"{prefix}_{p}"] for p in "abc")
    x = (2.0 / 3.0) * (a + np.exp(2j * np.pi / 3) * b + np.exp(-2j * np.pi / 3) * c) * np.exp(-2j * np.pi * F0 * t)
    return t, np.vstack([x.real, x.imag])


def lsq(t, x, f):
    """Phasors (complex coefficient of the real signal at +f, time reference T_ON) of x (2 x n) at f, |f-100|, f+100."""
    sel = t >= T_ON + SETTLE
    tt = t[sel] - T_ON
    cols = [np.ones_like(tt), tt]
    fr = [f, abs(f - 2 * F0), f + 2 * F0]
    for g in fr:
        if g > 1e-9:
            cols += [np.cos(2 * np.pi * g * tt), -np.sin(2 * np.pi * g * tt)]
    M = np.column_stack(cols)
    coef = np.linalg.lstsq(M, x[:, sel].T, rcond=None)[0]
    out = {}
    k = 2
    for g in fr:
        if g > 1e-9:
            out[g] = coef[k] + 1j * coef[k + 1]
            k += 2
    return out[f]


def main():
    freqs = [float(x) for x in sys.argv[1:]] or FREQS
    with tempfile.TemporaryDirectory() as tmp:
        base = run("base", case(), tmp)
        jobs = {(f, ax): case(f, ax) for f in freqs for ax in (0, 1)}
        with ThreadPoolExecutor(max_workers=6) as ex:
            futs = {k: ex.submit(run, f"f{k[0]:g}_{k[1]}", v, tmp) for k, v in jobs.items()}
            res = {k: fu.result() for k, fu in futs.items()}
    t, vb = dq(base, "valve")
    _, ib = dq(base, "LM")
    tail = t >= T_END - 1.0
    vb_mean = vb[:, tail].mean(axis=1)
    ib_mean = ib[:, tail].mean(axis=1)
    phi = np.degrees(np.arctan2(vb_mean[1], vb_mean[0]))
    P = 1.5 * (vb_mean @ ib_mean)
    Q = 1.5 * (vb_mean[1] * ib_mean[0] - vb_mean[0] * ib_mean[1])
    c, s = np.cos(np.radians(phi)), np.sin(np.radians(phi))
    R = np.array([[c, s], [-s, c]])
    out = {"frame_deg": float(phi), "baseline": {"V_valve_pu": float(np.hypot(*vb_mean) / V_BASE),
                                                 "P_into_station_MW": float(P / 1e6), "Q_into_station_MVAr": float(Q / 1e6)},
           "points": {}}
    for f in freqs:
        V, Vs, I = (np.zeros((2, 2), complex) for _ in range(3))
        for ax in (0, 1):
            d = res[(f, ax)]
            for name, M in (("valve", V), ("stat", Vs), ("LM", I)):
                tt, x = dq(d, name)
                _, xb = dq(base, name)
                M[:, ax] = lsq(tt, x - xb, f)
        Yg = R @ (-I @ np.linalg.inv(V)) @ R.T
        Yst = R @ (I @ np.linalg.inv(Vs)) @ R.T
        out["points"][f"{f:g}"] = {"Ygrid": [[str(z) for z in row] for row in Yg], "Ystation": [[str(z) for z in row] for row in Yst]}
    (HERE / "results").mkdir(exist_ok=True)
    json.dump(out, open(HERE / "results" / "dqsym_e2.json", "w"), indent=1)
    print(json.dumps(out["baseline"]), out["frame_deg"])
    compare()


def compare():
    """DQsym against the PSCAD E2 scan (grid side with the one-step injection delay) and Harmony's frequency-domain
    models (compare_scans.py) -> results/summary_dqsym.md."""
    sys.path.insert(0, str(HERE))
    import compare_scans as cs
    from compare_passive import Table, abc_grid, run_harmony
    dq = json.load(open(HERE / "results" / "dqsym_e2.json"))
    fs = np.array(sorted(float(k) for k in dq["points"]))
    cm = lambda m: np.array([[complex(z) for z in row] for row in m])
    Yg = np.array([cm(dq["points"][f"{f:g}"]["Ygrid"]) for f in fs])
    Yst = np.array([cm(dq["points"][f"{f:g}"]["Ystation"]) for f in fs])
    f_dev, Ydev, _, _, phi = cs.read_dlia("e2_scan")
    fg, Ygp = cs.grid_from_phasors("e2_scan", cs.GRID_MODE)
    pick = lambda f, Y, x: Y[np.argmin(abs(f - x))]
    dqs = np.unique(np.concatenate([fs + 2 * j * F0 for j in range(-cs.YEFF_ORDER, cs.YEFF_ORDER + 1)]))   # closed to order 3
    with tempfile.TemporaryDirectory() as tmp:
        fa = abc_grid(dqs)
        fa = np.unique(np.where(abs(fa) < 1e-9, cs.F_ZERO, fa))
        el = {k: Table(v.frequency, v.values) for k, v in run_harmony("grid_elements.json", fa, tmp).items()}
        fst = np.unique(np.where(np.abs(dqs) < 1e-9, cs.F_ZERO, np.abs(dqs)))
        Ys = cs.station_Y("e2_scan", fst, tmp)
    sc = cs.SCANS["e2_scan"]
    gm = cs.grid_models(cs.Grid(el, sc["line"], sc["trafo"], sc["cap"]), fs, phi, Ys)
    err = lambda a, b: float(np.linalg.norm(a - b) / np.linalg.norm(b))
    lines = ["# E2 in DQsym vs PSCAD", "", f"Baseline: {dq['baseline']}", "",
             "| f (dq, Hz) | grid: DQsym | grid: closed (freq. domain) | grid: A0 | station: DQsym | station: freq. domain |",
             "|---:|---:|---:|---:|---:|---:|"]
    for k, f in enumerate(fs):
        yp, yd = pick(fg, Ygp, f), pick(f_dev, Ydev, f)
        lines.append(f"| {f:g} | {err(Yg[k], yp):.3f} | {err(gm['closed'][k], yp):.3f} | {err(gm['A0'][k], yp):.3f} | "
                     f"{err(Yst[k], yd):.3f} | {err(Ys(f), yd):.3f} |")
    (HERE / "results" / "summary_dqsym.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    if sys.argv[1:] == ["--compare"]:
        compare()
    else:
        main()
