"""Transformers: Harmony against PSCAD (DLIA dq scans, harmonic impedance solution, 50 Hz phasors).

Cases and PSCAD settings: data/<case>/setup.json. Harmony: the 6 x 6 phase admittance of every transformer and the
load admittance from harmony/transformers.json (y_matrix), connected as in PSCAD (load at the secondary, star
grounded; for the phase-shifter cases also the bypass branch in parallel with the transformer, Y <- Y + Y_bypass):
Y_in = Y11 - Y12 (Y22 + Y_load)^-1 Y21 at the primary.
  - dq scan: A0 = Park(Y_in(f - f0), Y_in(f + f0)) (harmony.hss.park_A0; a balanced element has no sidebands),
    in the frame of the scan (x_d + j x_q = x e^(-j theta): the q axis of Harmony's frame reversed);
  - dq scan at the secondary (transformer seen from its secondary terminal, the source of 1 micro-ohm at the
    primary): the same with Y_sec = Y22 - Y21 (Y11 + Y_source)^-1 Y12;
  - harmonic impedance: Z_abc = Y_in^-1;
  - phasors at 50 Hz for the balanced and the single-phase source.
Writes results/harmony_<case>_Ydq.csv, _Ydq_secondary.csv, _Zabc.csv, _phasors.json, and, for every PSCAD file present in data/<case>
(pscad_Ydq.csv, pscad_Ydq_secondary.csv, pscad_Z_abc.csv, phasors.json), the relative error to results/summary.md. Nothing is fitted.

    python benchmarking/PSCAD/pscad_transformers/compare_transformers.py   # PYTHONPATH=bindings/python; HARMONY_EXE
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony import plotting                                        # noqa: E402
from harmony.hss import park_A0                                     # noqa: E402
from harmony.paths import find_executable                           # noqa: E402
from harmony.results import FrequencyResponse, read_frequency_csv   # noqa: E402

F0 = 50.0
PSCAD_CASE = {"TYY": "TYY", "TYD": "TYD", "TDY": "TDY", "TDD": "TDD", "TCL": "TYY", "TPS0": "TPS0", "TPS20": "TPS20",
              "TPSM20": "TPSM20"}        # Harmony component -> folder of its PSCAD reference
Q_SIGN = np.diag([1.0, -1.0])           # park_A0 is in Harmony's dq frame; the scan frame of setup.json has the other q sign
R_SOURCE = 1e-6                         # ohm per phase, star grounded: the source at the primary (setup.json)
Z_FREQS = np.unique(np.round(np.logspace(0, np.log10(5000.0), 120)))


def run_harmony(freqs, tmp):
    d = json.load(open(HERE / "harmony" / "transformers.json"))
    d["simulation"]["frequency_range"] = {"frequencies": [float(x) for x in freqs]}
    d["simulation"]["output_directory"] = str(Path(tmp) / "files")
    case = Path(tmp) / "transformers.json"
    json.dump(d, open(case, "w"))
    subprocess.run([str(find_executable()), "--json", str(case), "--no-plot", "--csv-precision", "17"], check=True,
                   capture_output=True, cwd=tmp)
    return {c["component_id"]: read_frequency_csv(Path(tmp) / "files" / f"{c['component_id']}.csv") for c in d["computations"]}


class Table:
    """Y(F) on the abc grid of the run; a negative frequency is the conjugate (real circuit)."""
    def __init__(self, resp):
        self.f, self.v = np.asarray(resp.frequency), resp.values

    def __call__(self, F):
        k = int(np.argmin(np.abs(self.f - abs(F))))
        if abs(self.f[k] - abs(F)) > 1e-9 * max(1.0, abs(F)):
            raise KeyError(F)
        return self.v[k] if F >= 0 else np.conj(self.v[k])


class Circuit:
    """Transformer with its secondary load and, if any, the branch in parallel with it; 6 x 6 at (primary, secondary)."""
    def __init__(self, tr, load, bypass=None):
        self.tr, self.load, self.bypass = tr, load, bypass

    def __call__(self, F):
        Y = self.tr(F) + (self.bypass(F) if self.bypass else 0.0)
        return Y, self.load(F)[:3, :3]


def y_in(circuit, F):
    Y, Yl = circuit(F)
    return Y[:3, :3] - Y[:3, 3:] @ np.linalg.solve(Y[3:, 3:] + Yl, Y[3:, :3])


def y_sec(circuit, F):
    Y, _ = circuit(F)
    return Y[3:, 3:] - Y[3:, :3] @ np.linalg.solve(Y[:3, :3] + np.eye(3) / R_SOURCE, Y[:3, 3:])


def fmt(z):
    return f"{z.real:.12g}+1i*({z.imag:.12g})"


def read_matrix_csv(path, n):
    rows = [ln.strip().split(",") for ln in open(path) if ln.strip() and ln[0] not in "#f"]
    f = np.array([float(r[0]) for r in rows])
    m = np.array([[complex(c.replace("1i*(", "").replace(")", "j").replace("+-", "-")) for c in r[1:n * n + 1]] for r in rows])
    return f, m.reshape(len(rows), n, n)


def figure(stem, title, model, f_ref, m_ref, err, symbol, unit, entries, names):
    """Overlay in the style of the other benchmarks: Harmony as a line, PSCAD as dots, relative matrix error below."""
    fm = np.array(sorted(model))
    curves = [("Harmony", FrequencyResponse("harmony", fm, np.array([model[f] for f in fm]))),
              ("PSCAD", FrequencyResponse("pscad", f_ref, m_ref))]
    fig = plotting.bode(curves, entries=entries, names=names, markers=[False, True], unwrap=True, symbol=symbol, unit=unit,
                        title=title, error=(f_ref, err),
                        error_label=rf"$\|\Delta {symbol}\|_F/\|{symbol}_{{\mathrm{{ref}}}}\|_F$")
    plotting.save(fig, stem, ("svg", "pdf"))


def phasors(circuit):
    Y, Yl = circuit(F0)
    al = np.exp(2j * np.pi / 3)
    vpk = 400.0 * np.sqrt(2.0 / 3.0)
    out = {}
    for run, vp in (("balanced", vpk * np.array([1, al ** 2, al])), ("single_phase", vpk * np.array([1, 0, 0]))):
        vs = -np.linalg.solve(Y[3:, 3:] + Yl, Y[3:, :3] @ vp)
        ip = Y[:3, :3] @ vp + Y[:3, 3:] @ vs
        out[run] = {k: [[float(abs(x)), float(np.degrees(np.angle(x)))] for x in v]
                    for k, v in (("Vp", vp), ("Ip", ip), ("Vs", vs), ("Is", Yl @ vs))}
    return out


def main():
    res = HERE / "results"
    res.mkdir(exist_ok=True)
    setups = {p.parent.name: json.load(open(p)) for p in sorted((HERE / "data").glob("*/setup.json"))}
    dq = sorted({f for s in setups.values() for f in s["scan_dq"]["frequencies_Hz"]})
    grid = np.unique(np.abs(np.concatenate([np.array(dq) - F0, np.array(dq) + F0, Z_FREQS, [F0]])))
    with tempfile.TemporaryDirectory() as tmp:
        tabs = {k: Table(v) for k, v in run_harmony(grid, tmp).items()}
    parts = {k: tabs.pop(k) for k in ("LOAD", "LOADPS", "BYPASS")}
    lines = ["# Transformers: Harmony against PSCAD", "",
             "| Harmony | PSCAD case | Quantity | Points | Mean | Max (at) |", "|---|---|---|---:|---:|---:|"]
    for cid, table in tabs.items():
        ref = HERE / "data" / PSCAD_CASE[cid]
        su = setups[PSCAD_CASE[cid]]
        tr = Circuit(table, parts[su["load"].get("harmony_id", "LOAD")], parts[su["bypass"]["harmony_id"]] if "bypass" in su else None)
        fd = setups[PSCAD_CASE[cid]]["scan_dq"]["frequencies_Hz"]
        ydq = {f: Q_SIGN @ park_A0(y_in(tr, f - F0), y_in(tr, f + F0)) @ Q_SIGN for f in fd}
        ysd = {f: Q_SIGN @ park_A0(y_sec(tr, f - F0), y_sec(tr, f + F0)) @ Q_SIGN for f in fd}
        for tag, tab in (("Ydq", ydq), ("Ydq_secondary", ysd)):
            with open(res / f"harmony_{cid}_{tag}.csv", "w", newline="\n") as fh:
                for f, y in tab.items():
                    fh.write(",".join([f"{f:g}"] + [fmt(y[i, k]) for i in range(2) for k in range(2)]) + "\n")
        # a delta primary carries no zero-sequence current: Y_in is singular and there is no phase impedance matrix
        delta_primary = cid in ("TDY", "TDD")
        zabc = {} if delta_primary else {f: np.linalg.inv(y_in(tr, f)) for f in Z_FREQS}
        if zabc:
            with open(res / f"harmony_{cid}_Zabc.csv", "w", newline="\n") as fh:
                for f, z in zabc.items():
                    fh.write(",".join([f"{f:g}"] + [fmt(z[i, k]) for i in range(3) for k in range(3)]) + "\n")
        ph = phasors(tr)
        json.dump(ph, open(res / f"harmony_{cid}_phasors.json", "w", newline="\n"), indent=1)
        for name, n, model, quantity in (("pscad_Ydq.csv", 2, ydq, "Y_dq at the primary (DLIA)"),
                                          ("pscad_Ydq_secondary.csv", 2, ysd, "Y_dq at the secondary (DLIA)"),
                                          ("pscad_Z_abc.csv", 3, zabc, "Z_abc (harmonic impedance)")):
            if not model:
                continue
            if not (ref / name).exists():
                lines.append(f"| {cid} | {PSCAD_CASE[cid]} | {quantity} | | PSCAD data pending | |")
                continue
            f, m = read_matrix_csv(ref / name, n)
            keep = [i for i, x in enumerate(f) if any(abs(x - g) < 1e-9 for g in model)]
            err = np.array([np.linalg.norm(model[min(model, key=lambda g: abs(g - f[i]))] - m[i]) / np.linalg.norm(m[i]) for i in keep])
            lines.append(f"| {cid} | {PSCAD_CASE[cid]} | {quantity} | {len(keep)} | {err.mean():.2e} | {err.max():.2e} ({f[keep][err.argmax()]:g} Hz) |")
            if n == 2:
                side = "secondary" if "secondary" in name else "primary"
                figure(res / (f"{cid}_Ydq" + ("_secondary" if side == "secondary" else "")),
                       rf"{cid}: $Y_{{dq}}$ at the {side}, Harmony vs PSCAD", model, f[keep], m[keep], err, "Y", r"\mathrm{S}",
                       [(0, 0), (0, 1), (1, 0), (1, 1)], ["dd", "dq", "qd", "qq"])
            else:
                coupled = np.abs(m[keep][:, 0, 1]).max() > 1e-9 * np.abs(m[keep][:, 0, 0]).max()
                figure(res / f"{cid}_Zabc", rf"{cid}: phase impedance at the primary, Harmony vs PSCAD", model, f[keep], m[keep], err, "Z",
                       r"\Omega", [(0, 0), (0, 1)] if coupled else [(0, 0)], ["aa", "ab"] if coupled else ["aa"])
        if (ref / "phasors.json").exists():
            pp = json.load(open(ref / "phasors.json"))
            for run in ph:
                e = max(abs(a[0] * np.exp(1j * np.radians(a[1])) - b[0] * np.exp(1j * np.radians(b[1]))) / max(b[0] for b in pp[run][k])
                        for k in ("Ip", "Vs", "Is") for a, b in zip(ph[run][k], pp[run][k]))
                lines.append(f"| {cid} | {PSCAD_CASE[cid]} | 50 Hz phasors, {run} | 9 | | {e:.2e} |")
        else:
            lines.append(f"| {cid} | {PSCAD_CASE[cid]} | 50 Hz phasors | | PSCAD data pending | |")
    (res / "summary.md").write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    print("\n".join(lines))


if __name__ == "__main__":
    main()
