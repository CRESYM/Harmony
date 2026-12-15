"""The station linearised about its periodic operating point (`y_matrix_hss`, `periodic_linearisation`) against PSCAD.

Data (read only): ../pscad_unbalanced/data (DLIA scans D-S1, D-S2, D-S3, E2 with their phasors; PLL sweeps D1-D3) and
the Harmony cases of ../pscad_unbalanced/harmony. Nothing is fitted.

Periodic input of the station: the 100 Hz component of its terminal voltage (the negative-sequence fundamental), from
(a) the frequency-domain model itself (`periodic_operating_point`: the station's harmonic balance against its grid at
50 and 150 Hz), and (b) a DQsym run of the same case from its steady state (0.3 s; mean and phasor by least squares
over the last 60 ms, where the start of the run has decayed). Both are carried through every comparison.
Everything else is the frequency-domain model: the periodic orbit by harmonic balance, H(f) over the bands
f + 100 k Hz (`harmony.hss`).

Sections (all by default; name some to recompute only those, the others are kept from results/metrics_hss.json):
  scans       E2, D-S1, D-S3 (and D-S2, the balanced grid): the grid seen through the series source of the scan, with
              the station as its lifted matrix (`harmony.hss.series_source_scan`), order 1 and 2, next to A0, Y_eff and
              the closed model of ../pscad_unbalanced/compare_scans.py; the station in operation; for E2 the station's
              coupling blocks D-+(f) (current at f -+ 100 Hz per voltage at f) against the blocks identified from the
              PSCAD and DQsym phasors, and its negative-sequence impedance at 50 Hz.
  boundaries  PLL-gain boundaries D1-D3 (`stability_assessment`, location system): A0, closed (the option without a
              periodic input), periodic linearisation to order 1 and 2; the transposed case with the option on and off.
  timing      time per frequency point of `y_matrix_hss` against `y_matrix`, and of one DQsym scan run.
  --dqsym     also rerun the DQsym scan of E2 with the sideband phasors kept (results/dqsym_e2_phasors.json; 25 runs
              of 3.5 s at 10 us), the second source of the identified coupling blocks.

    python benchmarking/PSCAD/pscad_unbalanced_hss/compare_hss.py [scans] [boundaries] [timing] [--dqsym]
    # PYTHONPATH=bindings/python; HARMONY_EXE or Harmony on PATH

Writes results/metrics_hss.json, results/summary_hss.md, results/hss_grid.*, results/hss_station.* (this folder only).
"""
import copy
import json
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
UNB = HERE.parent / "pscad_unbalanced"
sys.path.insert(0, str(UNB))
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
import compare_scans as cs                                          # noqa: E402
import compare_stability as st                                      # noqa: E402
import dqsym_scan as ds                                             # noqa: E402
from compare_passive import Table, abc_grid, run_harmony, zero_open  # noqa: E402
from harmony import hss, plotting                                   # noqa: E402
from harmony.paths import find_executable                           # noqa: E402

F0 = 50.0
RES = HERE / "results"
SCANS = ("e2_scan", "d_scan_u025", "d_scan_u0354", "d_scan_t025")
BAND = (25.0, 38.0)            # E2: the band of the closed model's residual
D_BAND = (15.0, 40.0)          # coupling blocks
T_OP = (0.24, 0.30)            # window of the operating-point run (an integer number of 10 ms periods)
Z_NEG_PSCAD = 42.9             # ohm, station negative-sequence impedance at 50 Hz in E2 (PSCAD)
I_NEG_PSCAD = 148.9            # A peak, station negative-sequence current in E2 (PSCAD)
BOUNDARY_CASES = {"D1": "untransposed", "D2": "e_0p3_yd", "D3": "e_0p4_ynd"}
BOUNDARY_K = {"D1": np.round(np.arange(0.375, 0.4451, 0.005), 4), "D2": np.round(np.arange(0.365, 0.4351, 0.005), 4),
              "D3": np.round(np.arange(0.445, 0.5351, 0.005), 4)}
BOUNDARY_MODELS = ("A0", "closed", "hss", "hss2", "hss_op")     # hss, hss2: input from DQsym; hss_op: solved with the grid
GAIN_STEP = 0.03               # acceptance of a boundary: within one 3 % gain step of PSCAD's bracket

cm = lambda d: np.array(d["re"]) + 1j * np.array(d["im"])
err = lambda a, b: float(np.linalg.norm(a - b) / np.linalg.norm(b))
inv = np.linalg.inv
ri = lambda z: [float(np.real(z)), float(np.imag(z))]


# --- runs -------------------------------------------------------------------------------------------------------------
def run_case(tag, doc, tmp):
    """Run a case in tmp/tag; returns (output folder, stdout, wall seconds)."""
    work = Path(tmp) / tag
    work.mkdir(parents=True, exist_ok=True)
    doc["simulation"]["output_directory"] = str(work / "out")
    p = work / "case.json"
    json.dump(doc, open(p, "w"))
    t0 = time.perf_counter()
    r = subprocess.run([str(find_executable()), "--json", str(p), "--no-plot"], capture_output=True, text=True, cwd=work)
    if r.returncode != 0:
        raise RuntimeError(f"{tag}: {(r.stdout + r.stderr)[-1500:]}")
    return work / "out", r.stdout, time.perf_counter() - t0


def signals(tag, doc, tmp):
    out, _, sec = run_case(tag, doc, tmp)
    return np.genfromtxt(out / "signals.csv", delimiter=",", names=True), sec


def operating_point(station, gp, tmp):
    """Mean and 100 Hz phasor of the station-terminal voltage and current: DQsym run of `station` (a case of
    ../pscad_unbalanced/harmony with the scan's series branch, no injection) at PLL Gp from its steady state.
    Frame 2 pi 50 t (`ripple_d`, `ripple_q`) and the frame with the mean voltage on d (`V`, `I`: PSCAD's q axis)."""
    d = ds.case(station=station)
    mmc = next(c for c in d["components"] if c["type"] == "mmc")
    mmc["controllers"]["pll"]["kp"] *= gp / 75.0                 # ds.case holds Gp 75
    d["computations"][0].update({"t_end": T_OP[1], "setpoint_events": []})
    data, sec = signals(f"op_{station}_{gp:g}", d, tmp)
    t, v = ds.dq(data, "stat")
    _, i = ds.dq(data, "LM")                                     # into the station
    sel = (t >= T_OP[0] - 1e-9) & (t < T_OP[1] - 1e-9)
    mean, rip, res = hss.fit_periodic(t[sel], v[:, sel], 2 * F0)
    _, ripI, _ = hss.fit_periodic(t[sel], i[:, sel], 2 * F0)
    phi = float(np.degrees(np.arctan2(mean[1], mean[0])))
    R = cs.rot(phi)
    Vr, Ir = R @ rip, R @ ripI
    return {"frame_deg": phi, "theta_rad": float(np.radians(phi)), "V_mean_V": float(np.hypot(*mean)),
            "ripple_d": ri(rip[0]), "ripple_q": ri(rip[1]), "V": [ri(z) for z in Vr], "I": [ri(z) for z in Ir],
            "V_neg_V": hss.negative_sequence(*Vr), "I_neg_A": hss.negative_sequence(*Ir),
            "fit_residual_rms_V": res, "seconds": sec}


def station_component(scan):
    """The `mmc` of the scan at its operating point (as compare_scans.station_Y)."""
    sc = cs.SCANS[scan]
    s = json.load(open(UNB / "data" / scan / "steady_test.json"))["valve_side_DLIA"]
    src = json.load(open(UNB / "harmony" / f"{sc['station']}.json"))
    mmc = copy.deepcopy(next(c for c in src["components"] if c["type"] == "mmc"))
    mmc["converter"]["V_ac"] = s["Vt_pu"] * cs.V_BASE
    mmc["converter"]["P_nom"] = mmc["converter"]["P_dc"] = -s["P_in_MW"] * 1e6
    mmc["converter"]["Q_nom"] = -s["Q_in_MVAr"] * 1e6
    mmc["controllers"]["pll"]["kp"] = sc["gp"] / mmc["converter"]["V_ac"]
    mmc["controllers"]["pll"]["ki"] = 200.0 / mmc["converter"]["V_ac"]
    return mmc


def dqsym_e2_phasors():
    """E2 in DQsym with the phasors at f, |f - 100| and f + 100 Hz kept (the runs of ../pscad_unbalanced/dqsym_scan.py):
    x = Re(X e^{j 2 pi f (t - T_ON)}), frame 2 pi 50 t, columns = d run, q run."""
    def lsq(t, x, f):
        sel = t >= ds.T_ON + ds.SETTLE
        tt = t[sel] - ds.T_ON
        fs = abs(f - 2 * F0)
        fr = [f] + ([fs] if fs > 1e-9 and abs(fs - f) > 1e-9 else []) + [f + 2 * F0]
        cols = [np.ones_like(tt), tt - tt.mean()]
        for g in fr:
            cols += [np.cos(2 * np.pi * g * tt), -np.sin(2 * np.pi * g * tt)]
        coef = np.linalg.lstsq(np.column_stack(cols), x[:, sel].T, rcond=None)[0]
        ph = {g: coef[2 + 2 * i] + 1j * coef[3 + 2 * i] for i, g in enumerate(fr)}
        return ph[f], ph.get(fs) if len(fr) == 3 else None, ph[f + 2 * F0]

    freqs = [float(x) for x in ds.FREQS]
    with tempfile.TemporaryDirectory() as tmp:
        base = signals("base", ds.case(), tmp)[0]
        with ThreadPoolExecutor(max_workers=6) as ex:
            futs = {(f, ax): ex.submit(signals, f"f{f:g}_{ax}", ds.case(f, ax), tmp) for f in freqs for ax in (0, 1)}
            res = {k: fu.result()[0] for k, fu in futs.items()}
    t, vb = ds.dq(base, "valve")
    vm = vb[:, t >= ds.T_END - 1.0].mean(axis=1)
    cplx = lambda M: {"re": np.real(M).tolist(), "im": np.imag(M).tolist()}
    out = {"frame_deg": float(np.degrees(np.arctan2(vm[1], vm[0]))), "time_reference_s": ds.T_ON,
           "units": "V, A; frame 2 pi 50 t (not rotated); I into the station; V = station terminal, Vg = transformer terminal",
           "points": {}}
    for f in freqs:
        P = {k: [np.zeros((2, 2), complex) for _ in range(3)] for k in ("Vg", "V", "I")}
        side = True
        for ax in (0, 1):
            for key, name in (("Vg", "valve"), ("V", "stat"), ("I", "LM")):
                tt, x = ds.dq(res[(f, ax)], name)
                a, s, p = lsq(tt, x - ds.dq(base, name)[1], f)
                P[key][0][:, ax], P[key][2][:, ax] = a, p
                if s is None:
                    side = False
                else:
                    P[key][1][:, ax] = s
        pt = {"f": f, "f_side": abs(f - 2 * F0) if side else None}
        for key in P:
            pt[key], pt[key + "_plus"] = cplx(P[key][0]), cplx(P[key][2])
            if side:
                pt[key + "_side"] = cplx(P[key][1])
        out["points"][f"{f:g}"] = pt
    json.dump(out, open(RES / "dqsym_e2_phasors.json", "w"), indent=1)


# --- identified coupling blocks (E2) ------------------------------------------------------------------------------------
def scan_phasors(scan):
    """PSCAD phasors of the scan at f, |f - 100|, f + 100 (scan frame; V at the station, I into it)."""
    s = json.load(open(UNB / "data" / scan / "scan_state_dt10us.json"))
    pts = {}
    for r in s["results"].values():
        p = {"V": cm(r["phasors"]["V"]), "I": cm(r["phasors"]["I"])}
        if "sideband" in r:
            p["Vs"], p["Is"] = cm(r["sideband"]["Vside"]), cm(r["sideband"]["Iside"])
        if "phasors_f_plus_100" in r:
            p["Vp"], p["Ip"] = cm(r["phasors_f_plus_100"]["V"]), cm(r["phasors_f_plus_100"]["I"])
        pts[float(r["f"])] = p
    return pts


def dqsym_phasors():
    p = RES / "dqsym_e2_phasors.json"
    if not p.exists():
        return {}, None
    s = json.load(open(p))
    R = cs.rot(s["frame_deg"])
    pts = {}
    for r in s["points"].values():
        q = {"V": R @ cm(r["V"]), "I": R @ cm(r["I"]), "Vp": R @ cm(r["V_plus"]), "Ip": R @ cm(r["I_plus"])}
        if r.get("f_side") is not None:
            q["Vs"], q["Is"] = R @ cm(r["V_side"]), R @ cm(r["I_side"])
        pts[float(r["f"])] = q
    return pts, float(s["frame_deg"])


def identified(f, p, Yst):
    """D-(f), D+(f) from the phasors of one point: D-+ = (I(f -+ 100) - Y_st(f -+ 100) V(f -+ 100)) V(f)^-1 (signed
    frequency: below 100 Hz the stored |f - 100| phasor is conjugated); None where the data lacks the sideband."""
    if "Vs" not in p or "Vp" not in p:
        return None, None
    Vi = inv(p["V"])
    Vs, Is = (p["Vs"].conj(), p["Is"].conj()) if f < 2 * F0 else (p["Vs"], p["Is"])
    return (Is - Yst(f - 2 * F0) @ Vs) @ Vi, (p["Ip"] - Yst(f + 2 * F0) @ p["Vp"]) @ Vi


# --- scans --------------------------------------------------------------------------------------------------------------
def scan(name, el, tmp):
    sc = cs.SCANS[name]
    f_dev, Yd_p, _, _, phiP = cs.read_dlia(name)
    fg, Yg = cs.grid_from_phasors(name, cs.GRID_MODE)
    op = operating_point(sc["station"], sc["gp"], tmp)
    Vr = np.array([complex(*z) for z in op["V"]])
    ripple = (Vr[0], -Vr[1])                                     # Harmony's q axis
    shift = np.exp(-2j * np.radians(phiP - op["frame_deg"]))     # DQsym's time reference -> PSCAD's
    mmc = station_component(name)
    # the input from the frequency-domain model: the station in the scan's network (series branch, no injection);
    # its frame has the mean terminal voltage on d at t = 0, PSCAD's has it at FrameDeg
    net = ds.case(station=sc["station"])
    i = next(k for k, c in enumerate(net["components"]) if c["type"] == "mmc")
    net["components"][i] = {**copy.deepcopy(mmc), "connected_buses": net["components"][i]["connected_buses"]}
    sol = hss.periodic_operating_point(net, Path(tmp) / f"{name}_op")[mmc["id"]]
    ripple_s, shift_s = (sol["vd"], sol["vq"]), np.exp(-2j * np.radians(phiP))
    # a band at exactly 0 Hz: 1 mHz beside it, as F_ZERO of the closed model
    fq = np.array([x + 1e-3 if min(abs(x - 2 * F0 * k) for k in (1, 2)) < 1e-9 else x for x in fg])
    with ThreadPoolExecutor(max_workers=4) as ex:
        r1 = ex.submit(hss.y_matrix_hss, mmc, fq, ripple, 1, 17, Path(tmp) / f"{name}_k1")
        r2 = ex.submit(hss.y_matrix_hss, mmc, fq, ripple, 2, 17, Path(tmp) / f"{name}_k2")
        r0 = ex.submit(hss.y_matrix_hss, mmc, fq, (0.0, 0.0), 1, 17, Path(tmp) / f"{name}_k0")
        rs = ex.submit(hss.y_matrix_hss, mmc, fq, ripple_s, 1, 17, Path(tmp) / f"{name}_ks")
        r1, r2, r0, rs = r1.result(), r2.result(), r0.result(), rs.result()
    fst = np.unique(np.round(np.abs(np.concatenate([fg + 2 * F0 * k for k in range(-cs.YEFF_ORDER, cs.YEFF_ORDER + 1)])), 6))
    Yst = cs.station_Y(name, np.where(fst < 1e-9, cs.F_ZERO, fst), tmp)
    W = cs.Grid(el, sc["line"], sc["trafo"], sc["cap"])
    Z = lambda F: zero_open(W(F))
    R = cs.rot(phiP)
    P = lambda M: R @ cs.TQ @ M @ cs.TQ @ R.T
    paper = cs.grid_models(W, fg, phiP, Yst)

    S1 = np.array([hss.device_blocks(H, shift=shift) for H in r1["H"]])
    S2 = np.array([hss.device_blocks(H, shift=shift) for H in r2["H"]])
    S0 = np.array([hss.device_blocks(H) for H in r0["H"]])
    Ss = np.array([hss.device_blocks(H, shift=shift_s) for H in rs["H"]])
    Y = {k: [] for k in ("A0", "Yeff", "closed", "closed_lifted", "hss", "hss2", "hss_op")}
    Ydev = {"hss": [], "lti": []}
    G1s = []
    for n, f in enumerate(fg):
        G1, G2 = hss.lifted_grid(Z, f, 1, F0, P), hss.lifted_grid(Z, f, 2, F0, P)
        G1s.append(G1)
        Y["closed_lifted"].append(hss.closed_grid(G1, S0[n]))
        yg, yd = hss.series_source_scan(G1, S1[n])
        Y["hss"].append(yg)
        Ydev["hss"].append(yd)
        Y["hss2"].append(hss.series_source_scan(G2, S2[n])[0])
        Y["hss_op"].append(hss.series_source_scan(G1, Ss[n])[0])
        Ydev["lti"].append(Yst(f))
    Y.update({"A0": paper["A0"], "Yeff": paper["Yeff"], "closed": paper["closed"]})
    Y = {k: np.array(v) for k, v in Y.items()}
    rows = [{"f": float(f), "err": {k: err(Y[k][n], Yg[n]) for k in ("A0", "Yeff", "closed", "hss", "hss2", "hss_op")}}
            for n, f in enumerate(fg)]
    for n, f in enumerate(fg):
        k = int(np.argmin(abs(f_dev - f)))
        if abs(f_dev[k] - f) < 1e-9:
            rows[n]["station"] = {"hss": err(Ydev["hss"][n], Yd_p[k]), "lti": err(Ydev["lti"][n], Yd_p[k])}
    out = {"name": sc["name"], "PLL_Gp": sc["gp"], "FrameDeg_pscad": phiP, "operating_point": op,
           "closed_lifted_vs_closed_max": float(max(err(a, c) for a, c in zip(Y["closed_lifted"], Y["closed"]))),
           "hss_vs_closed_max": float(max(err(a, c) for a, c in zip(Y["hss"], Y["closed"]))),
           "rows": rows}

    # the orbit: negative-sequence current (the e^{-j 2 w0 t} part of the 100 Hz dq phasor), into the station
    orbit = r1["orbit"]
    lab = orbit["state_labels"]
    ph = {x: complex(*orbit["phasor_100Hz"][lab.index(x)]) for x in ("iDelta_d", "iDelta_q")}
    Id, Iq = -ph["iDelta_d"], ph["iDelta_q"]                     # into the station; q mirrored
    Ir = np.array([complex(*z) for z in op["I"]])
    out["orbit"] = {"iterations": orbit["iterations"], "jacobian_norms_A_m": orbit["jacobian_norms_A_m"],
                    "I_neg_A": hss.negative_sequence(Id, Iq), "I_neg_dqsym_A": op["I_neg_A"],
                    "I_100Hz_phasor_vs_dqsym": err(np.array([Id, Iq]), Ir),
                    "Z_neg_ohm": op["V_neg_V"] / hss.negative_sequence(Id, Iq),
                    "Z_neg_dqsym_ohm": op["V_neg_V"] / op["I_neg_A"],
                    "V_neg_pct": 100 * op["V_neg_V"] / mmc["converter"]["V_ac"]}
    # the solved input in DQsym's time reference (the mean voltage at frame_deg at t = 0) against DQsym's
    Us = np.array(ripple_s) * np.exp(2j * np.radians(op["frame_deg"]))
    out["solved"] = {"vd": ri(sol["vd"]), "vq": ri(sol["vq"]), "V_neg_V": sol["V_neg"], "I_neg_A": sol["I_neg"],
                     "V_3rd_V": sol["V_3rd"], "V_neg_pct": 100 * sol["V_neg"] / mmc["converter"]["V_ac"],
                     "Z_neg_ohm": sol["V_neg"] / sol["I_neg"],
                     "source_scale": [float(abs(complex(*sol["source_scale"]))), float(np.degrees(np.angle(complex(*sol["source_scale"]))))],
                     "iterations": sol["iterations"], "residual": sol["residual"], "seconds": sol["seconds"],
                     "input_vs_dqsym": err(Us, np.array(ripple))}
    extra = {}
    if name == "e2_scan":
        extra = e2_station(out, fg, Yg, S1, G1s, Y, Yst)
    return out, {"fg": fg, "Yg": Yg, "Y": Y, **extra}


def e2_station(out, fg, Yg, S1, G1s, Y, Yst):
    """E2: the station's coupling blocks against the identified ones; the closed model with the identified blocks;
    DQsym's grid side."""
    b = lambda k: hss.band(1, k)
    ps = scan_phasors("e2_scan")
    dq, phiD = dqsym_phasors()
    rotq = np.exp(-2j * np.radians(out["FrameDeg_pscad"] - phiD)) if dq else 1.0
    ratio = lambda A, B: float(np.linalg.norm(A) / np.linalg.norm(B))
    phase = lambda A, B: float(np.degrees(np.angle(np.vdot(B, A))))      # of A against B
    fq, Ygq, _ = cs.dqsym_points() or (np.array([]), None, None)
    curves = {"f": [], "hss": [], "pscad": [], "f_dq": [], "dqsym": []}
    for n, f in enumerate(fg):
        row = out["rows"][n]
        Dm, Dp = S1[n][b(-1), b(0)], S1[n][b(1), b(0)]
        row["D"] = {"Dm_norm_S": float(np.linalg.norm(Dm)), "Dp_norm_S": float(np.linalg.norm(Dp))}
        Dmp, Dpp = identified(f, ps[f], Yst)
        if Dmp is not None:
            row["D"].update({"Dm_vs_pscad": err(Dm, Dmp), "Dp_vs_pscad": err(Dp, Dpp), "Dm_ratio": ratio(Dm, Dmp),
                             "Dm_phase_deg": phase(Dm, Dmp), "Dp_ratio": ratio(Dp, Dpp), "Dp_phase_deg": phase(Dp, Dpp)})
            curves["f"].append(f), curves["hss"].append(Dm), curves["pscad"].append(Dmp)
            # the closed model with the identified blocks and the station in operation (PSCAD's I V^-1)
            closed, g = Y["closed"][n], G1s[n]
            Km, Kp = inv(g[b(-1), b(-1)] + Yst(f - 2 * F0)), inv(g[b(1), b(1)] + Yst(f + 2 * F0))
            X = g[b(0), b(-1)] @ Km @ Dmp + g[b(0), b(1)] @ Kp @ Dpp
            row["err"]["closed+D identified"] = err(inv(np.eye(2) - X @ inv(ps[f]["I"] @ inv(ps[f]["V"]))) @ closed, Yg[n])
        if f in dq:
            Dmq, Dpq = identified(f, dq[f], Yst)
            if Dmq is not None:
                Dmq, Dpq = Dmq * rotq, Dpq * np.conj(rotq)
                row["D"].update({"Dm_vs_dqsym": err(Dm, Dmq), "Dp_vs_dqsym": err(Dp, Dpq),
                                 "Dp_phase_deg_dqsym": phase(Dp, Dpq)})
                curves["f_dq"].append(f), curves["dqsym"].append(Dmq)
        if len(fq) and np.min(abs(fq - f)) < 1e-9:
            row["err"]["DQsym"] = err(Ygq[int(np.argmin(abs(fq - f)))], Yg[n])
    return {"D": {k: np.array(v) for k, v in curves.items()}}


def scans_section():
    fall = np.unique(np.concatenate([cs.grid_from_phasors(n, cs.GRID_MODE)[0] for n in SCANS]))
    res, keep = {}, {}
    with tempfile.TemporaryDirectory() as tmp:
        fa = abc_grid(fall, cs.YEFF_ORDER)
        el = {k: Table(v.frequency, v.values) for k, v in run_harmony("grid_elements.json", fa, tmp).items()}
        for n in SCANS:
            res[n], keep[n] = scan(n, el, tmp)
            print(n, "done", flush=True)
    figures(res, keep)
    return res


# --- boundaries ---------------------------------------------------------------------------------------------------------
def boundary_case(variant, k, model, op):
    d = st.case(variant, "d_pll", k, 0)
    mmc = next(c for c in d["components"] if c["type"] == "mmc")
    for c in d["computations"]:
        if c["type"] != "stability_assessment" or model == "A0":
            continue
        c["periodic_linearisation"] = True
        c["hss_order"] = 2 if model == "hss2" else 1
        if model == "hss_op":
            c["periodic_operating_point"] = True
        elif model.startswith("hss"):
            # the input in the grid's Park frame: the station's angle = the angle of the mean terminal voltage;
            # Harmony's q axis is the mirror of the 2 pi 50 t frame's
            mmc["converter"]["theta_nom"] = op["theta_rad"]
            c["periodic_input"] = {mmc["id"]: {"vd": op["ripple_d"], "vq": [-op["ripple_q"][0], -op["ripple_q"][1]]}}
    return d


def bracket(ks, v):
    return [[float(a), float(b)] for a, b, va, vb in zip(ks[:-1], ks[1:], v[:-1], v[1:]) if va == "stable" and vb != "stable"]


T_MODELS = ("A0", "closed", "hss", "hss_op")      # transposed line


def boundaries_section():
    res = {}
    kt = [float(k) for k in st.SWEEPS["d_pll"]["k"]]
    with tempfile.TemporaryDirectory() as tmp:
        with ThreadPoolExecutor(max_workers=6) as ex:
            fo = {(n, float(k)): ex.submit(operating_point, st.MODELS[BOUNDARY_CASES[n]], 300.0 * float(k), tmp)
                  for n in BOUNDARY_CASES for k in BOUNDARY_K[n]}
            fo[("T", 0.25)] = ex.submit(operating_point, st.MODELS["transposed"], 75.0, tmp)
            ops = {key: f.result() for key, f in fo.items()}
            fv = {(n, k, m): ex.submit(st.verdict, boundary_case(BOUNDARY_CASES[n], k, m, ops[(n, k)]), tmp, f"{n}_{k:g}_{m}")
                  for (n, k) in ops if n != "T" for m in BOUNDARY_MODELS}
            fv.update({("T", k, m): ex.submit(st.verdict, boundary_case("transposed", k, m, ops[("T", 0.25)]), tmp, f"T_{k:g}_{m}")
                       for k in kt for m in T_MODELS})
            ver = {key: f.result() for key, f in fv.items()}
            sol = {(n, k): json.load(open(next((Path(tmp) / f"{n}_{k:g}_hss_op" / "out").glob("*_hss_operating_point.json"))))
                   for (n, k, m) in ver if m == "hss_op"}
    for key, v in ver.items():
        if v["verdict"] == "error":
            raise RuntimeError(f"{key}: {v['log']}")
    for n in BOUNDARY_CASES:
        ks = [float(k) for k in BOUNDARY_K[n]]
        pts = st.pscad_runs(st.PSCAD[(BOUNDARY_CASES[n], "d_pll")])
        stab = [p[0] for p in pts if p[1] == "stable"]
        unst = [p[0] for p in pts if p[1] != "stable"]
        pb = [max(stab), min(unst)]
        r = {"k": ks, "V_neg_V": [ops[(n, k)]["V_neg_V"] for k in ks], "V_neg_solved_V": [sol[(n, k)]["V_neg"] for k in ks],
             "pscad": pb, "models": {}}
        for m in BOUNDARY_MODELS:
            v = [ver[(n, k, m)] for k in ks]
            br = bracket(ks, [x["verdict"] for x in v])
            r["models"][m] = {"verdict": [x["verdict"] for x in v], "Z": [x.get("Z") for x in v], "boundary": br,
                              "within_gain_step": bool(len(br) == 1 and br[0][1] >= pb[0] / (1 + GAIN_STEP)
                                                       and br[0][0] <= pb[1] * (1 + GAIN_STEP))}
        res[n] = r
    vt = {m: [ver[("T", k, m)] for k in kt] for m in T_MODELS}
    res["transposed"] = {"k": kt, "V_neg_V": ops[("T", 0.25)]["V_neg_V"], "V_neg_solved_V": max(sol[("T", k)]["V_neg"] for k in kt),
                         "verdict": {m: [x["verdict"] for x in v] for m, v in vt.items()},
                         "Z": {m: [x.get("Z") for x in v] for m, v in vt.items()},
                         "boundary": {m: bracket(kt, [x["verdict"] for x in v]) for m, v in vt.items()},
                         # the count of the lifted system has every unstable pole once per band: 3 Z at order 1
                         "same_as_A0": {m: bool(all(a["verdict"] == c["verdict"] and 3 * a.get("Z") == c.get("Z")
                                                    for a, c in zip(vt["A0"], vt[m]))) for m in T_MODELS[1:]}}
    return res


# --- timing -------------------------------------------------------------------------------------------------------------
def timing_section():
    """Wall times, one run at a time. Per point: the slope between a run with N1 and one with N2 frequencies."""
    N1, N2 = 40, 840
    mmc = station_component("e2_scan")
    grid = lambda n: np.logspace(0, 3, n)
    out = {"points": [N1, N2]}
    with tempfile.TemporaryDirectory() as tmp:
        op = operating_point("e_0p3_yd", 75.0, tmp)
        Vr = np.array([complex(*z) for z in op["V"]])
        rip = (Vr[0], -Vr[1])

        def pair(tag, **kw):
            t = [min(hss.y_matrix_hss(mmc, grid(n), workdir=Path(tmp) / f"{tag}_{n}_{i}", **kw)["seconds"] for i in range(2))
                 for n in (N1, N2)]
            return {"run_s": t, "per_point_ms": 1e3 * (t[1] - t[0]) / (N2 - N1), "fixed_s": t[0] - N1 * (t[1] - t[0]) / (N2 - N1)}

        y = pair("y", lifted=False)
        out["y_matrix"] = y
        for K in (1, 2):
            h = pair(f"h{K}", periodic_input=rip, order=K)
            out[f"y_matrix_hss_order{K}"] = {"run_s": h["run_s"], "per_point_ms": h["per_point_ms"] - y["per_point_ms"],
                                             "fixed_s": h["fixed_s"] - y["fixed_s"]}
        out["dqsym_operating_point_run_s"] = op["seconds"]
        out["dqsym_scan_run_s"] = signals("scan", ds.case(30.0, 0), tmp)[1]
        out["dqsym_scan_run"] = f"{ds.T_END:g} s at {1e6 * ds.DT:g} us (one axis of one frequency; a point needs two and the shared run without injection)"
        opk = operating_point("e_0p3_yd", 300.0 * 0.39, tmp)
        for m in BOUNDARY_MODELS:
            d = boundary_case("e_0p3_yd", 0.39, m, opk)
            out.setdefault("stability_assessment_s", {})[m] = min(run_case(f"s_{m}_{i}", copy.deepcopy(d), tmp)[2] for i in range(2))
    return out


# --- figures, summary ---------------------------------------------------------------------------------------------------
def figures(res, keep):
    with plotting.style():
        plt = plotting._plt()
        names = [n for n in SCANS if n != "d_scan_t025"]
        fig, axs = plt.subplots(len(names), 1, figsize=(plotting.DOUBLE_COLUMN, 6.4), sharex=True)
        sty = (("A0", r"$A_0$", 1, "^"), ("closed", "closed", 0, "o"), ("hss", "periodic linearisation", 2, "s"),
               ("DQsym", "DQsym", 4, "D"))
        for ax, n in zip(axs, names):
            rows = res[n]["rows"]
            for key, lab, col, mk in sty:
                x = [r["f"] for r in rows if key in r["err"]]
                if x:
                    ax.loglog(x, [r["err"][key] for r in rows if key in r["err"]], marker=mk, ms=3.4, lw=0.9,
                              color=plotting.COLORS[col], label=lab)
            ax.set_title(f"{res[n]['name']}: grid seen from the valve side")
            ax.set_ylabel(r"$\|Y - Y_{\mathrm{PSCAD}}\|_F / \|Y_{\mathrm{PSCAD}}\|_F$")
            ax.set_xlim(5, 500)
        axs[0].legend(frameon=False, fontsize="small", ncol=4, loc="lower right")
        axs[-1].set_xlabel(r"Frequency [Hz] ($dq$)")
        fig.tight_layout()
        plotting.save(fig, RES / "hss_grid")
        plt.close(fig)

        D = keep["e2_scan"]["D"]
        fig, axs = plt.subplots(2, 2, figsize=(plotting.DOUBLE_COLUMN, 4.6), sharex=True)
        for i in range(2):
            for j in range(2):
                ax = axs[i, j]
                ax.loglog(D["f"], np.abs(D["hss"][:, i, j]), color=plotting.COLORS[0], lw=1.4, label="Harmony, periodic linearisation")
                ax.loglog(D["f"], np.abs(D["pscad"][:, i, j]), ls="none", marker="o", ms=3.6, mfc="white", mec=plotting.COLORS[2], label="PSCAD")
                if len(D["f_dq"]):
                    ax.loglog(D["f_dq"], np.abs(D["dqsym"][:, i, j]), ls="none", marker="D", ms=3.4, mfc="white", mec=plotting.COLORS[4], label="Harmony DQsym")
                ax.set_title(rf"$|D_{{-,{'dq'[i]}{'dq'[j]}}}|$")
                ax.set_ylabel("[S]" if j == 0 else "")
                if i == 1:
                    ax.set_xlabel(r"Frequency [Hz] ($dq$)")
        axs[0, 0].legend(frameon=False, fontsize="small")
        fig.suptitle("Case E2: station coupling block, current at $f - 100$ Hz per voltage at $f$")
        fig.tight_layout()
        plotting.save(fig, RES / "hss_station")
        plt.close(fig)


def med_max(rows, key, sel=lambda r: True, sub="err"):
    v = [r[sub][key] for r in rows if sub in r and key in r[sub] and sel(r)]
    return (float(np.median(v)), float(np.max(v)), len(v)) if v else None


def checks(m):
    """The acceptance table: (check, reference, value, met)."""
    out = []
    mm = lambda x: "–" if x is None else f"{x[0]:.3f} / {x[1]:.3f} ({x[2]})"
    yes = lambda b: "met" if b else "NOT met"
    if "scans" in m:
        e2 = m["scans"]["e2_scan"]
        inD = lambda r: D_BAND[0] <= r["f"] <= D_BAND[1]
        dm, dp = med_max(e2["rows"], "Dm_vs_pscad", inD, "D"), med_max(e2["rows"], "Dp_vs_pscad", inD, "D")
        ph = [abs(r["D"]["Dm_phase_deg"]) for r in e2["rows"] if inD(r) and "Dm_phase_deg" in r.get("D", {})]
        rt = [r["D"]["Dm_ratio"] for r in e2["rows"] if inD(r) and "Dm_ratio" in r.get("D", {})]
        out.append((f"Station coupling block D-(f), E2, {D_BAND[0]:g}-{D_BAND[1]:g} Hz", "PSCAD-identified; median 20 %, same sign and trend",
                    f"median / max {mm(dm)}; magnitude ratio {min(rt):.2f}-{max(rt):.2f}, phase within {max(ph):.0f} deg; D+ {mm(dp)}",
                    yes(dm[0] <= 0.20 and max(ph) < 45 and 0.5 < min(rt) and max(rt) < 2.0)))
        z = e2["orbit"]["Z_neg_ohm"]
        out.append(("Station negative-sequence impedance at 50 Hz, E2", f"{Z_NEG_PSCAD:g} ohm (PSCAD), within 5 %",
                    f"{z:.1f} ohm ({100 * (z / Z_NEG_PSCAD - 1):+.1f} %); DQsym {e2['orbit']['Z_neg_dqsym_ohm']:.1f} ohm", yes(abs(z / Z_NEG_PSCAD - 1) <= 0.05)))
        s = e2["solved"]
        out.append(("Operating point solved with the grid, E2: negative-sequence current and voltage",
                    f"PSCAD {I_NEG_PSCAD:g} A, {Z_NEG_PSCAD * I_NEG_PSCAD:.0f} V; within 5 %",
                    f"{s['I_neg_A']:.1f} A ({100 * (s['I_neg_A'] / I_NEG_PSCAD - 1):+.1f} %), {s['V_neg_V']:.0f} V "
                    f"({100 * (s['V_neg_V'] / (Z_NEG_PSCAD * I_NEG_PSCAD) - 1):+.1f} %); DQsym {e2['orbit']['I_neg_dqsym_A']:.1f} A, "
                    f"{e2['operating_point']['V_neg_V']:.0f} V",
                    yes(abs(s["I_neg_A"] / I_NEG_PSCAD - 1) <= 0.05 and abs(s["V_neg_V"] / (Z_NEG_PSCAD * I_NEG_PSCAD) - 1) <= 0.05)))
        inB = lambda r: BAND[0] <= r["f"] <= BAND[1]
        common = [r for r in e2["rows"] if inB(r) and "DQsym" in r["err"]]
        ok = all(r["err"]["hss"] <= 2 * max(r["err"]["DQsym"], 0.02) for r in common)
        out.append((f"E2 grid side, {BAND[0]:g}-{BAND[1]:g} Hz", "PSCAD in operation; at most 2 x DQsym's error (floor 2 %)",
                    f"periodic {mm(med_max(e2['rows'], 'hss', inB))}; closed {mm(med_max(e2['rows'], 'closed', inB))}; "
                    f"DQsym {mm(med_max(e2['rows'], 'DQsym', inB))}", yes(ok)))
        for key, label, sel in (("e2_scan", "E2 grid side, elsewhere", lambda r: not inB(r)), ("d_scan_u025", "D-S1 grid side", lambda r: True),
                                ("d_scan_u0354", "D-S3 grid side", lambda r: True)):
            h, c = med_max(m["scans"][key]["rows"], "hss", sel), med_max(m["scans"][key]["rows"], "closed", sel)
            worse = [r["f"] for r in m["scans"][key]["rows"] if sel(r) and r["err"]["hss"] > r["err"]["closed"] + 0.005]
            out.append((label, "PSCAD; not worse than closed", f"periodic {mm(h)}; closed {mm(c)}"
                        + (f"; worse by more than 0.005 at {', '.join(f'{x:g}' for x in worse)} Hz" if worse else ""),
                        yes(h[0] <= c[0] + 0.002 and not worse)))
        for key, label in (("e2_scan", "E2"), ("d_scan_u025", "D-S1"), ("d_scan_u0354", "D-S3")):
            rows = m["scans"][key]["rows"]
            sel = inB if key == "e2_scan" else (lambda r: True)
            hs, h = med_max(rows, "hss_op", sel), med_max(rows, "hss", sel)
            worse = [r["f"] for r in rows if r["err"]["hss_op"] > max(r["err"]["hss"], r["err"]["closed"]) + 0.005]
            out.append((f"{label} grid side with the solved operating point" + (f", {BAND[0]:g}-{BAND[1]:g} Hz" if key == "e2_scan" else ""),
                        "PSCAD; as with the input from DQsym (0.005)", f"solved {mm(hs)}; from DQsym {mm(h)}"
                        + (f"; worse by more than 0.005 at {', '.join(f'{x:g}' for x in worse)} Hz" if worse else ""),
                        yes(hs[0] <= h[0] + 0.005 and not worse)))
    if "boundaries" in m:
        for n in BOUNDARY_CASES:
            r = m["boundaries"][n]
            br = r["models"]["hss"]["boundary"]
            bs = r["models"]["hss_op"]["boundary"]
            out.append((f"PLL boundary {n}", f"PSCAD {r['pscad'][0]:g}-{r['pscad'][1]:g}; within one 3 % gain step",
                        "periodic, solved operating point " + (", ".join(f"{a:g}-{c:g}" for a, c in bs) or "none")
                        + "; input from DQsym " + (", ".join(f"{a:g}-{c:g}" for a, c in br) or "none"),
                        yes(r["models"]["hss"]["within_gain_step"] and r["models"]["hss_op"]["within_gain_step"])))
        t = m["boundaries"]["transposed"]
        out.append(("Balanced grid (transposed line), PLL sweep", "verdict independent of the option; count 3 Z (once per band)",
                    f"{len(t['k'])} gains; boundary " + ", ".join(f"{a:g}-{c:g}" for a, c in t["boundary"]["hss"]),
                    yes(all(t["same_as_A0"].values()))))
    return out


def summary(m):
    L = ["# Station linearised about its periodic operating point: Harmony vs PSCAD", "",
         "Errors: relative Frobenius norm against PSCAD, median / max (points).", "",
         "| Check | Reference and acceptance | Harmony | |", "|---|---|---|---|"]
    L += [f"| {a} | {b} | {c} | {d} |" for a, b, c, d in checks(m)]
    if "scans" in m:
        e2 = m["scans"]["e2_scan"]
        o = e2["orbit"]
        L += ["", "## Periodic operating point", "",
              "Solved with the grid (`periodic_operating_point`) and from the DQsym run; V_neg in % of the valve voltage, "
              "currents in A peak.", "",
              "| Scan | PLL Gp | V_neg: solved / DQsym | I_neg: solved / DQsym input / DQsym | Solved input against DQsym's (relative) | "
              "Factor on the source | Iterations: grid / orbit | Run (s) | \\|A_m\\|, m = 0..4 (relative to m = 0) |",
              "|---|---:|---:|---:|---:|---:|---:|---:|---|"]
        for n in SCANS:
            s = m["scans"][n]
            a, q = s["orbit"]["jacobian_norms_A_m"], s["solved"]
            L.append(f"| {s['name']} | {s['PLL_Gp']:g} | {q['V_neg_pct']:.2f} / {s['orbit']['V_neg_pct']:.2f} | "
                     f"{q['I_neg_A']:.1f} / {s['orbit']['I_neg_A']:.1f} / {s['orbit']['I_neg_dqsym_A']:.1f} | "
                     + (f"{q['input_vs_dqsym']:.3f}" if s["operating_point"]["V_neg_V"] > 100.0 else "–") + " | "
                     f"{q['source_scale'][0]:.4f} | {q['iterations']} / {s['orbit']['iterations']} | {q['seconds']:.1f} | "
                     + ", ".join(f"{x / a[0]:.1e}" for x in a) + " |")
        L += ["", f"E2 solved: negative-sequence impedance {e2['solved']['Z_neg_ohm']:.1f} ohm, positive-sequence 150 Hz voltage "
              f"{e2['solved']['V_3rd_V']:.0f} V. PSCAD: {I_NEG_PSCAD:g} A, {Z_NEG_PSCAD:g} ohm."]
        L += ["", f"E2: 100 Hz dq current phasor of the orbit against DQsym {o['I_100Hz_phasor_vs_dqsym']:.3f} (relative).", "",
              "## Grid seen from the valve side", "",
              "| Scan | Band (Hz) | A0 | Y_eff | closed | periodic, order 1 | periodic, order 2 | periodic, solved operating point | DQsym |",
              "|---|---|---|---|---|---|---|---|---|"]
        mm = lambda x: "–" if x is None else f"{x[0]:.3f} / {x[1]:.3f} ({x[2]})"
        for n in SCANS:
            s = m["scans"][n]
            for lab, sel in (("all", lambda r: True), ("10-50", lambda r: 10 <= r["f"] <= 50), (f"{BAND[0]:g}-{BAND[1]:g}", lambda r: BAND[0] <= r["f"] <= BAND[1])):
                L.append(f"| {s['name']} | {lab} | " + " | ".join(mm(med_max(s["rows"], k, sel)) for k in ("A0", "Yeff", "closed", "hss", "hss2", "hss_op", "DQsym")) + " |")
        L += ["", "Station in operation (I V^-1 at f), 10-50 Hz: " + "; ".join(
            f"{m['scans'][n]['name']} periodic {mm(med_max(m['scans'][n]['rows'], 'hss', lambda r: 10 <= r['f'] <= 50, 'station'))}, "
            f"`y_matrix` {mm(med_max(m['scans'][n]['rows'], 'lti', lambda r: 10 <= r['f'] <= 50, 'station'))}" for n in SCANS), "",
              "Ripple zero: the lifted model against the closed model of `compare_scans.py`, max over the points: " + ", ".join(
                  f"{m['scans'][n]['name']} {m['scans'][n]['closed_lifted_vs_closed_max']:.1e}" for n in SCANS)
              + f". D-S2 (transposed line): periodic against closed {m['scans']['d_scan_t025']['hss_vs_closed_max']:.1e}.", "",
              "## E2 per frequency", "",
              "| f (dq, Hz) | closed | closed + identified D | periodic, order 1 | order 2 | DQsym | D-: error / ratio / phase (deg) | D+: error / ratio / phase (deg) | D- vs DQsym-identified |",
              "|---:|---:|---:|---:|---:|---:|---|---|---:|"]
        g = lambda d, k, n=3: "–" if k not in d else f"{d[k]:.{n}f}"
        for r in e2["rows"]:
            if 10 <= r["f"] <= 160:
                D = r.get("D", {})
                tri = lambda p: "–" if f"{p}_vs_pscad" not in D else f"{D[f'{p}_vs_pscad']:.3f} / {D[f'{p}_ratio']:.2f} / {D[f'{p}_phase_deg']:+.1f}"
                L.append(f"| {r['f']:g} | {g(r['err'], 'closed')} | {g(r['err'], 'closed+D identified')} | {g(r['err'], 'hss')} | {g(r['err'], 'hss2')} | "
                         f"{g(r['err'], 'DQsym')} | {tri('Dm')} | {tri('Dp')} | {g(D, 'Dm_vs_dqsym')} |")
    if "boundaries" in m:
        L += ["", "## PLL-gain boundaries", "", "Last stable - first unstable k (PLL Gp = 300 k), gain step 0.005; generalized Nyquist count.", "",
              "| Case | A0 | closed | periodic, order 1 | periodic, order 2 | periodic, solved operating point | PSCAD (rule 1.1) | "
              "V_neg at PSCAD's first unstable gain: DQsym / solved (V) |", "|---|---|---|---|---|---|---|---:|"]
        for n in BOUNDARY_CASES:
            r = m["boundaries"][n]
            cell = lambda k: ", ".join(f"{a:g}-{c:g}" for a, c in r["models"][k]["boundary"]) or "none"
            L.append(f"| {n} | " + " | ".join(cell(k) for k in BOUNDARY_MODELS) + f" | {r['pscad'][0]:g}-{r['pscad'][1]:g} | "
                     f"{np.interp(r['pscad'][1], r['k'], r['V_neg_V']):.0f} / {np.interp(r['pscad'][1], r['k'], r['V_neg_solved_V']):.0f} |")
        t = m["boundaries"]["transposed"]
        L += ["", f"Transposed line (V_neg {t['V_neg_V']:.1f} V from DQsym, at most {t['V_neg_solved_V']:.1f} V solved), {len(t['k'])} gains "
              f"from {t['k'][0]:g} to {t['k'][-1]:g}: boundary "
              + "; ".join(f"{k} " + (", ".join(f"{a:g}-{c:g}" for a, c in t["boundary"][k]) or "none") for k in T_MODELS) + "."]
    if "timing" in m:
        t = m["timing"]
        L += ["", "## Time", "", "Station of E2 alone, wall time of the executable; per point from runs with "
              f"{t['points'][0]} and {t['points'][1]} frequencies.", "",
              "| | per frequency point (ms) | once per run (s) |", "|---|---:|---:|",
              f"| `y_matrix` | {t['y_matrix']['per_point_ms']:.2f} | {t['y_matrix']['fixed_s']:.2f} (equilibrium, linearisation) |"]
        for K in (1, 2):
            h = t[f"y_matrix_hss_order{K}"]
            L.append(f"| `y_matrix_hss`, order {K} | {h['per_point_ms']:.2f} | {h['fixed_s']:.2f} (periodic orbit, periodic Jacobians) |")
        s = t["stability_assessment_s"]
        L += ["", f"`stability_assessment` of D2 (one run): A0 {s['A0']:.1f} s, closed {s['closed']:.1f} s, periodic order 1 {s['hss']:.1f} s, "
              f"order 2 {s['hss2']:.1f} s, order 1 with the operating point solved {s['hss_op']:.1f} s.", "",
              f"DQsym: the operating-point run ({T_OP[1]:g} s at 10 us) {t['dqsym_operating_point_run_s']:.1f} s; one scan run {t['dqsym_scan_run_s']:.0f} s "
              f"({t['dqsym_scan_run']})."]
    L += ["", "## Sources", "",
          "- From DQsym: the 100 Hz phasor of the station-terminal voltage of each case and gain (the periodic input of the columns "
          "`periodic, order 1` and `order 2`); the second set of identified coupling blocks (`results/dqsym_e2_phasors.json`).",
          "- By harmonic balance in the frequency-domain model: the station's periodic orbit, its periodic A, B, C, D and the "
          "harmonic transfer function; the grid's blocks from the abc admittances; with `periodic_operating_point` also the "
          "periodic input (the columns `solved operating point`: no time-domain run).",
          "- From PSCAD: the references only."]
    (RES / "summary_hss.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))


def main():
    args = sys.argv[1:]
    RES.mkdir(exist_ok=True)
    if "--dqsym" in args:
        dqsym_e2_phasors()
    which = [a for a in args if not a.startswith("--")] or ["scans", "boundaries", "timing"]
    p = RES / "metrics_hss.json"
    m = json.load(open(p)) if p.exists() else {}
    for name, fun in (("scans", scans_section), ("boundaries", boundaries_section), ("timing", timing_section)):
        if name in which:
            m[name] = fun()
            json.dump(m, open(p, "w"), indent=1)
    summary(m)


if __name__ == "__main__":
    main()
