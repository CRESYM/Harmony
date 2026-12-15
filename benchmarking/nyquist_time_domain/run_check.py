"""Time-domain check of the exact generalized Nyquist count.

PV plant on a weak grid (src/examples/json/dqsym_pv_plant.json with 5x the line inductance, SCR about 3):
the PLL gains are scaled until the system loses stability. For every gain, one Harmony run does both

  - the system stability study (exact count: closed-loop RHP poles Z), and
  - a DQsym run from the steady state (3 s): deviation of the plant power from its operating point.

Two more studies (--studies):

  csh  opf_all_components with a shunt capacitor C_sh at ACBUS02 (1 nF, 10 nF): count, closed-loop
       eigenvalues of the exported dq models (closed_loop_eigs_opf_all_components.py) and DQsym at
       5, 1 and 0.5 us (steady-state start, no event; growth rate of the resonance at ACBUS02).
  p2p  MMCs without energy, zero-sequence and circulating-current control, cable as one lumped pi
       section (src/examples/json/dqsym_p2p_hvdc.json): (a) both MMCs at 800 MW, (b) the DC-voltage
       station alone with the cable and a 10 kOhm load, without PLL. Closed-loop eigenvalues of the
       exported device models with the network written here, count and DQsym (growth rate of the
       DC-side mode in Vdc).

    export PYTHONPATH=bindings/python
    python benchmarking/nyquist_time_domain/run_check.py [--studies pll csh p2p]

Writes results/summary.md|json (pll), results/csh.md|json, results/p2p.md|json. The runs go to a
temporary folder (--work to keep them).
"""
from __future__ import annotations

import argparse
import copy
import csv
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "bindings" / "python"))

from harmony import Case, run  # noqa: E402
from harmony.stability import growth_rate  # noqa: E402

EXAMPLES = ROOT / "src" / "examples" / "json"


def example(name: str) -> dict:
    return json.loads((EXAMPLES / f"{name}.json").read_text(encoding="utf-8"))


def build(gain: float, line_factor: float = 5.0, t_end: float = 3.0) -> dict:
    d = example("dqsym_pv_plant")
    for c in d["components"]:
        if c["id"] == "Lline":
            c["values"] = [v * line_factor for v in c["values"]]
        if c["id"] == "PV1":
            c["controllers"]["pll"]["kp"] *= gain
            c["controllers"]["pll"]["ki"] *= gain
    dq = dict(d["computations"][0])
    dq.update({"t_end": t_end, "plot": False, "initial_state": "steady_state"})
    d["computations"] = [
        {"type": "stability_assessment", "location": "system", "skip_opf": True,
         "frequency_range": {"start": 1, "end": 1000, "points": 40}},
        dq,
    ]
    d["simulation"]["output_directory"] = "./files"
    return d


def study_pll(gains, work: Path, out: Path):
    rows = []
    for g in gains:
        res = run(Case(build(g)), workdir=work / f"pll_x{g:g}")
        files = res.workdir / "files"
        nyq = json.loads((files / "system_nyquist.json").read_text(encoding="utf-8"))
        inj = list(csv.DictReader(open(files / "PV1_injection.csv", encoding="utf-8")))
        p = [float(r["P"]) / 1e6 for r in inj]
        n = len(p)
        dev_first = max(abs(x - p[0]) for x in p[: n // 10])
        dev_last = max(abs(x - p[0]) for x in p[9 * n // 10:])
        left = dev_last > 0.01 * abs(p[0])
        rows.append({"pll_gain": g, "Z": nyq["closed_loop_rhp_poles"], "nyquist": nyq["verdict"],
                     "p0_mw": p[0], "dev_first_mw": dev_first, "dev_last_mw": dev_last,
                     "time_domain": "leaves the operating point" if left else "stays at the operating point",
                     "agree": (nyq["verdict"] == "unstable") == left})
    lines = ["| PLL gain | Z (Nyquist) | Nyquist verdict | max abs(P − P0), first 0.3 s (MW) | last 0.3 s (MW) | time domain | agree |",
             "|---:|---:|---|---:|---:|---|---|"]
    for r in rows:
        lines.append(f"| ×{r['pll_gain']:g} | {r['Z']} | {r['nyquist']} | {r['dev_first_mw']:.4f} | {r['dev_last_mw']:.4f} | "
                     f"{r['time_domain']} | {'yes' if r['agree'] else 'NO'} |")
    (out / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (out / "summary.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
    print("\n".join(lines))
    return all(r["agree"] for r in rows)


def count_of(files: Path, stem: str = "system") -> dict:
    nyq = json.loads((files / f"{stem}_nyquist.json").read_text(encoding="utf-8"))
    m = json.loads((files / f"{stem}_margins.json").read_text(encoding="utf-8"))
    return {"P": nyq["open_loop_rhp_poles"], "N": nyq["encirclements_closed_loop_det"], "Z": nyq["closed_loop_open_rhp_poles"],
            "verdict": nyq["verdict"], "critical_mode_hz": m.get("critical_mode_frequency_hz"),
            "critical_mode_real_part": m.get("critical_mode_real_part"), "critical_mode_basis": m.get("critical_mode_basis")}


def dqsym_block(dt: float, t_end: float, buses, events, signals="signals.csv") -> dict:
    return {"type": "dqsym", "dt": dt, "t_start": 0.0, "t_end": t_end, "frequency": 50.0, "n_keep": 5,
            "switch_count": 0, "switch_on_resistance": [], "switch_off_resistance": [], "switch_types": [],
            "output_bus_ids": list(buses), "signals_file": signals, "signal_bus_ids": list(buses),
            "store_history": False, "plot": False, "initial_state": "steady_state",
            "setpoint_events": events}


def read_signal(path: Path, columns):
    """Time and the named columns of a DQsym signals file (one column: 1-D)."""
    cols = [columns] if isinstance(columns, str) else list(columns)
    with open(path, encoding="utf-8") as fh:
        rows = list(csv.reader(fh))
    ks = [rows[0].index(c) for c in cols]
    data = np.array([[float(r[0])] + [float(r[k]) for k in ks] for r in rows[1:] if len(r) > max(ks)])
    return data[:, 0], (data[:, 1] if len(cols) == 1 and isinstance(columns, str) else data[:, 1:])


# --- opf_all_components with a shunt capacitor --------------------------------------------------------------
CSH_VALUES = (1e-9, 1e-8)
CSH_STEPS = (5e-6, 1e-6, 5e-7)
CSH_SETTLE = 0.004   # s, start of the fit (after the start transient of the run)


def csh_case(c_sh: float, computations: list) -> dict:
    d = example("opf_all_components")
    for comp in d["components"]:
        if comp["id"] == "C_sh":
            comp["values"] = [c_sh]
    d["computations"] = [d["computations"][0]] + computations
    d["simulation"]["output_directory"] = "./files"
    return d


def hf_eigenvalue(folder: Path, c_sh: float) -> dict:
    """Least damped eigenvalue above 2 kHz of closed_loop_eigs_opf_all_components.py."""
    r = subprocess.run([sys.executable, str(HERE / "closed_loop_eigs_opf_all_components.py"), str(folder), repr(c_sh)],
                       capture_output=True, text=True, check=True)
    best = None
    for line in r.stdout.splitlines():
        m = re.match(r"\s*HF\s+([-+0-9.eE]+)\s+([-+0-9.eE]+)\s*j\s*\(\s*([0-9.eE+]+)\s*Hz\)", line)
        if m and (best is None or float(m.group(1)) > best["re"]):
            best = {"re": float(m.group(1)), "f_hz": float(m.group(3))}
    rhp = re.search(r"RHP:\s*(\d+)", r.stdout)
    return {"rhp": int(rhp.group(1)) if rhp else None, "hf": best}


def study_csh(work: Path, out: Path, t_end: float = 0.04):
    rows = []
    for c_sh in CSH_VALUES:
        res = run(Case(csh_case(c_sh, [{"type": "eigen_analysis"},
                                       {"type": "stability_assessment", "location": "system", "plot": False,
                                        "frequency_range": {"start": 1, "end": 1e6, "points": 400}}])),
                  workdir=work / f"csh_{c_sh:g}")
        files = res.workdir / "files"
        row = {"C_sh": c_sh, "count": count_of(files), "eig": hf_eigenvalue(files, c_sh), "dqsym": {}}
        for dt in CSH_STEPS:
            # No event: the start of the run excites the resonance by a few volts, and the rate is read while the
            # oscillation is small (a reference step of some Mvar starts it at kV and it saturates within 20 ms).
            res = run(Case(csh_case(c_sh, [dqsym_block(dt, t_end, ["ACBUS02"], [])])), workdir=work / f"csh_{c_sh:g}_dt{dt:g}")
            t, v = read_signal(res.workdir / "files" / "signals.csv", ["ACBUS02_a", "ACBUS02_b", "ACBUS02_c"])
            f0 = row["eig"]["hf"]["f_hz"]
            g = growth_rate(t, v, 0.7 * f0, 1.3 * f0, t_from=CSH_SETTLE)
            row["dqsym"][f"{dt:g}"] = g
        rows.append(row)
        print(json.dumps(row), flush=True)
    lines = ["| C_sh | closed-loop eigenvalue above 2 kHz (dq models) | count | " + " | ".join(f"DQsym {dt * 1e6:g} µs" for dt in CSH_STEPS) + " |",
             "|---|---|---|" + "---|" * len(CSH_STEPS)]
    for r in rows:
        e = r["eig"]["hf"]
        cells = [f"{r['C_sh'] * 1e9:g} nF", f"{e['re']:+.0f} 1/s at {e['f_hz']:.0f} Hz", f"Z = {r['count']['Z']}"]
        for dt in CSH_STEPS:
            g = r["dqsym"][f"{dt:g}"]
            cells.append(f"{'grows' if g['sigma'] > 0 else 'decays'} ({g['sigma']:+.0f} 1/s, {g['frequency_hz'] / 1e3:.2f} kHz)")
        lines.append("| " + " | ".join(cells) + " |")
    (out / "csh.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (out / "csh.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
    print("\n".join(lines))


# --- MMC point-to-point link without energy and circulating-current control ---------------------------------
def p2p_case(variant: str, computations: list) -> dict:
    """variant "link": both MMCs at 800 MW; "load": the DC-voltage station alone, cable, 10 kOhm load, no PLL."""
    d = example("dqsym_p2p_hvdc")
    w0 = d["simulation"]["omega"]
    comps = []
    for c in d["components"]:
        if c["type"] == "mmc":
            for k in ("energy", "zcc", "ccc"):
                c["controllers"].pop(k, None)
        if c["id"] == "Cable":   # one pi section; a two-pin DC element stands in both poles
            R, L, G, C, length = c["values"]
            comps.append({"id": "Zcable", "location": "DC1", "type": "impedance", "pins": 2,
                          "complex": [R * length, w0 * L * length],
                          "connected_buses": [{"bus_id": "DC1", "terminal": 1}, {"bus_id": "DC2", "terminal": 2}], "enabled": True})
            for b in ("DC1", "DC2"):
                comps.append({"id": f"C_{b}", "location": "DC1", "type": "capacitor", "pins": 2, "values": [C * length / 2],
                              "connected_bus": {"bus_id": b, "terminal": 1}, "enabled": True})
            continue
        comps.append(c)
    if variant == "load":
        comps = [c for c in comps if c["id"] not in ("G1", "Z1", "MMC1")]
        for c in comps:
            if c["id"] == "MMC2":
                c["controllers"].pop("pll", None)
                p = -P2P_VDC ** 2 / P2P_RLOAD
                c["converter"].update({"P_nom": p, "P_dc": p})
                c["controllers"]["occ"]["ref"] = [p / 1.5 / c["converter"]["V_ac"], 0.0]
        comps.append({"id": "Rload", "location": "DC1", "type": "load", "pins": 2, "values": [P2P_RLOAD / 2, 0.0, 0.0],
                      "connected_bus": {"bus_id": "DC1", "terminal": 1}, "enabled": True})
        d["buses"] = [b for b in d["buses"] if b["id"] not in ("AC1G", "AC1C")]
    d["components"] = comps
    d["computations"] = computations
    d["simulation"]["output_directory"] = "./files"
    return d


P2P_VDC = 640e3
P2P_RLOAD = 1e4
J = np.array([[0.0, -1.0], [1.0, 0.0]])


def read_cplx_csv(path: Path):
    f, rows = [], []
    for line in open(path, encoding="utf-8"):
        parts = [p for p in line.strip().split(",") if p]
        if not parts:
            continue
        f.append(float(parts[0]))
        rows.append([complex(*map(float, re.match(r"(.+)\+1i\*\((.+)\)", p).groups())) for p in parts[1:]])
    return np.array(f), np.array(rows)


def p2p_closed_loop(files: Path, case: dict) -> dict:
    """Closed-loop eigenvalues from the exported MMC models (u = [vdc, vd, vq], y = [idc, id, iq]) and the
    network written here: Thevenin AC grids (source resistance + R-L branch, 1 uS shunt at the converter
    bus) and the DC pi section (pole to pole: 2R, 2L, half the per-pole capacitance at each end), optional
    load. The AC frame sign and the DC model are checked against <area>_Yeq.csv."""
    w0 = case["simulation"]["omega"]
    comp = {c["id"]: c for c in case["components"]}
    mmcs = [c for c in case["components"] if c["type"] == "mmc"]
    zc = comp["Zcable"]["complex"]
    Rpp, Lpp = 2 * zc[0], 2 * zc[1] / w0
    Cpp = comp["C_DC1"]["values"][0] / 2
    Gload = 1.0 / (2 * comp["Rload"]["values"][0]) if "Rload" in comp else 0.0
    gsh = 1e-6
    st = []
    for m in mmcs:
        bus_ac = next(b["bus_id"] for b in m["connected_buses"] if b["terminal"] == 1)
        bus_dc = next(b["bus_id"] for b in m["connected_buses"] if b["terminal"] == 2)
        z = next(c for c in case["components"] if c["type"] == "impedance" and c["location"] == m["location"].split("_")[0])
        src = next(c for c in case["components"] if c["type"] == "ac_source" and c["location"] == m["location"].split("_")[0])
        A, B, C, D = [np.loadtxt(files / f"{m['id']}_ss_{k}.csv", delimiter=",", ndmin=2) for k in "ABCD"]
        st.append({"id": m["id"], "dc": bus_dc, "area": m["location"].split("_")[0], "R": z["complex"][0] + src["values"][0],
                   "L": z["complex"][1] / w0, "A": A, "B": B, "C": C, "D": D})
    # frame sign of the AC branch from Harmony's area admittance
    checks = {}
    sign = None
    for s in st:
        f, Y = read_cplx_csv(files / f"{s['area']}_Yeq.csv")
        err = {}
        for sg in (+1, -1):
            e = 0.0
            for k, fk in enumerate(f):
                jw = 2j * np.pi * fk
                Ym = np.linalg.inv((s["R"] + jw * s["L"]) * np.eye(2) + sg * w0 * s["L"] * J) + gsh * np.eye(2)
                e = max(e, np.abs(Ym - Y[k].reshape(2, 2)).max() / np.abs(Y[k]).max())
            err[sg] = e
        sign = min(err, key=err.get)
        checks[f"{s['area']}_Yeq"] = err[sign]
    f, Y = read_cplx_csv(files / "DC1_Yeq.csv")
    dcb = sorted({s["dc"] for s in st} | ({"DC1"} if Gload else set()))
    e = 0.0
    for k, fk in enumerate(f):
        jw = 2j * np.pi * fk
        y = 1.0 / (Rpp + jw * Lpp)
        Ym = np.array([[y, -y], [-y, y]]) + jw * Cpp * np.eye(2) + np.diag([Gload, 0.0])
        if len(Y[k]) == 1:   # one device bus (DC2): the other node is reduced
            Ym = np.array([[Ym[1, 1] - Ym[1, 0] * Ym[0, 1] / Ym[0, 0]]])
        e = max(e, np.abs(Ym - Y[k].reshape(Ym.shape)).max() / np.abs(Y[k]).max())
    checks["DC1_Yeq"] = e
    # state vector: device states, AC branch currents, cable current, DC capacitor voltages (DC1, DC2)
    idx, n = {}, 0
    for s in st:
        idx["x" + s["id"]] = slice(n, n + s["A"].shape[0]); n += s["A"].shape[0]
        idx["i" + s["id"]] = slice(n, n + 2); n += 2
    idx["icab"] = slice(n, n + 1); n += 1
    idx["DC1"] = slice(n, n + 1); n += 1
    idx["DC2"] = slice(n, n + 1); n += 1

    def rhs(x):
        dx = np.zeros(n)
        idc = {"DC1": 0.0, "DC2": 0.0}
        for s in st:
            xs, ib, vdc = x[idx["x" + s["id"]]], x[idx["i" + s["id"]]], x[idx[s["dc"]]][0]
            # AC node: converter current (generator convention) = branch current + shunt current
            Dv = s["D"][1:3, 1:3]
            v = np.linalg.solve(Dv - gsh * np.eye(2), ib - s["C"][1:3] @ xs - s["D"][1:3, 0] * vdc)
            u = np.concatenate([[vdc], v])
            dx[idx["x" + s["id"]]] = s["A"] @ xs + s["B"] @ u
            dx[idx["i" + s["id"]]] = (v - s["R"] * ib - sign * w0 * s["L"] * J @ ib) / s["L"]
            idc[s["dc"]] += s["C"][0] @ xs + s["D"][0] @ u
        icab, v1, v2 = x[idx["icab"]][0], x[idx["DC1"]][0], x[idx["DC2"]][0]
        dx[idx["icab"]] = (v1 - v2 - Rpp * icab) / Lpp
        dx[idx["DC1"]] = (-idc["DC1"] - icab - Gload * v1) / Cpp
        dx[idx["DC2"]] = (-idc["DC2"] + icab) / Cpp
        return dx

    A = np.column_stack([rhs(col) for col in np.eye(n)])
    lam = np.linalg.eigvals(A)
    rhp = lam[lam.real > 1e-6]
    top = max(lam[lam.imag >= 0], key=lambda z: z.real)
    return {"checks": checks, "frame_sign": sign, "rhp": int(len(rhp)), "re": float(top.real), "f_hz": float(abs(top.imag) / 2 / np.pi),
            "states": n}


def study_p2p(work: Path, out: Path):
    rows = []
    for variant, t_end, dt in (("link", 2.0, 2e-5), ("load", 1.0, 2e-5)):
        dcbus = ["DC1", "DC2"]
        mmc_q = "MMC1" if variant == "link" else "MMC2"
        study = {"skip_opf": True, "operating_point": "power_flow"}
        comps = [dict(type="eigen_analysis", **study),
                 {"type": "equivalent_impedance", "frequency_range": {"start": 1, "end": 2000, "points": 60}},
                 dict(type="stability_assessment", location="system", plot=False,
                      frequency_range={"start": 1, "end": 10000, "points": 400}, **study),
                 dqsym_block(dt, t_end, dcbus, [{"component": mmc_q, "quantity": "Q", "time": 0.1, "value": 10e6}])]
        case = p2p_case(variant, comps)
        res = run(Case(case), workdir=work / f"p2p_{variant}")
        files = res.workdir / "files"
        row = {"case": variant, "eig": p2p_closed_loop(files, case), "count": count_of(files)}
        t, vdc = read_signal(files / "signals.csv", "DC1_p")
        big = np.where(~(np.abs(vdc - vdc[0]) < 0.2 * abs(vdc[0])))[0]   # up to a deviation of 20 % (or the end)
        if len(big):
            t, vdc = t[: big[0]], vdc[: big[0]]
        f0 = row["eig"]["f_hz"]
        row["dqsym"] = growth_rate(t, vdc, 0.7 * f0, 1.3 * f0, t_from=0.12)
        rows.append(row)
        print(json.dumps(row), flush=True)
    names = {"link": "two MMCs + pi cable, 800 MW", "load": "Vdc-controlled MMC + pi cable + 10 kΩ load"}
    lines = ["| case | dq model (closed-loop eigenvalue) | count | DQsym |", "|---|---|---|---|"]
    for r in rows:
        e, g = r["eig"], r["dqsym"]
        lines.append(f"| {names[r['case']]} | {e['re']:+.2f} 1/s at {e['f_hz']:.1f} Hz | Z = {r['count']['Z']} | "
                     f"{g['sigma']:+.1f} 1/s at {g['frequency_hz']:.0f} Hz |")
    (out / "p2p.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (out / "p2p.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
    print("\n".join(lines))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--gains", nargs="+", type=float, default=[1, 5, 8, 10, 12, 15, 20, 60])
    ap.add_argument("--studies", nargs="+", choices=["pll", "csh", "p2p"], default=["pll"])
    ap.add_argument("--work", default=None)
    args = ap.parse_args(argv)
    work = Path(args.work) if args.work else Path(tempfile.mkdtemp(prefix="harmony_nyq_td_"))
    out = HERE / "results"
    out.mkdir(exist_ok=True)
    ok = True
    if "pll" in args.studies:
        ok = study_pll(args.gains, work, out)
    if "csh" in args.studies:
        study_csh(work, out)
    if "p2p" in args.studies:
        study_p2p(work, out)
    if not args.work:
        shutil.rmtree(work, ignore_errors=True)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
