"""Built-in benchmarking: run Harmony, compare against stored references, plot.

A benchmark is a ``benchmark.json`` manifest next to its data. It names the
Harmony runs (JSON cases or ``--cpp`` examples), the reference data (CSV or NPZ
files produced once by PSCAD, MATLAB, ...), and the
comparisons to make::

    {
      "title": "PV plant: Harmony vs PSCAD",
      "runs": {"pv": {"json": "harmony/pv_plant.json", "frequencies_from": "pscad"}},
      "references": {"pscad": {"file": "data/pscad_Y.csv", "label": "PSCAD"}},
      "comparisons": [{
        "name": "pv_ydq", "title": "PV plant $Y_{dq}$",
        "model": {"run": "pv", "file": "PV1.csv"},
        "reference": {"ref": "pscad"},
        "entries": [[0, 0], [0, 1], [1, 0], [1, 1]], "names": ["dd", "dq", "qd", "qq"],
        "plot": "overlay_Y", "acceptance": {"mean": 0.005}
      }]
    }

``python -m harmony benchmark benchmarking/PSCAD/pscad_pv`` runs it and writes
``results/<plot>.svg|pdf|png``, ``results/metrics.json`` and
``results/summary.md``. ``python -m harmony benchmark --all benchmarking``
runs every manifest below a folder and writes ``benchmarking/results.md``.

Comparison options
------------------
``model`` / ``reference`` / ``others[]``  curve sources: ``{"run": id, "file": csv}`` or
    ``{"ref": id}``; optional ``label``, ``transform``.
``transform``      ``{"scale": s, "diag": [d1, d2, ...], "negate_rows": [i, ...],
    "select": [i, j, ...], "kron": [i, j, ...], "invert": true}`` applied as ``scale * S Y S`` (S = diag),
    ``select`` keeps a sub-matrix, ``kron`` keeps the listed ports and eliminates the others
    (Y11 − Y12 Y22⁻¹ Y21: the other ports left open), ``invert`` takes Y⁻¹ (impedance). A string names a preset:
    ``"dlia"`` maps Harmony's dq admittance to the DLIA scan convention (−T Y T, T = diag(1, −1)).
``kind``           ``bode`` (default), ``loci`` (Nyquist of characteristic loci),
    ``time`` (time-domain overlay of one CSV column, ``signal``; per source an optional ``scale``,
    and ``time_range: [t0, t1]`` limits the metrics to that window; ``plot_time_range: [t0, t1]``
    limits the figure to it. The model curve is drawn on top of the reference).
``frequency_range``  ``[f_min, f_max]`` window for metrics and plots.
``phase``          ``"unwrapped"`` for continuous phase (default wrapped to ±180°).
``reference_style``  ``"markers"`` draws the reference as dots and the model on its own
    (denser) grid; pair it with ``"dense_points": N`` in the run, which evaluates Harmony at the
    reference frequencies plus N log-spaced points (the metrics still use the reference points).
``reference_split``  ``{"max_Hz": f, "label": "...", "color": "#6a4fd8"}`` draws the reference points at f and
    below as a separate series (e.g. measured with a smaller injection); figure only, the metrics are unchanged.
``symbol`` / ``unit`` / ``db``  axis labels (LaTeX math).
Model samples are compared at the reference frequencies; when the grids differ
the model is interpolated (complex, linear in log f).
"""
from __future__ import annotations

import json
import os
import subprocess
import time
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from .case import Case
from .paths import find_executable, repo_root
from .results import FrequencyResponse, read_frequency_csv, read_time_csv
from . import plotting

_MPL_WARNED = False


class PrivateDataMissing(RuntimeError):
    """The recorded reference data of a benchmark (its ``data/`` folder) are not in this checkout."""


def _have_matplotlib() -> bool:
    """Metrics need only numpy; figures need matplotlib. Without it, warn once and skip the figures."""
    global _MPL_WARNED
    import importlib.util
    if importlib.util.find_spec("matplotlib") is not None:
        return True
    if not _MPL_WARNED:
        print("  matplotlib is not installed: metrics only, no figures (pip install matplotlib)")
        _MPL_WARNED = True
    return False

MANIFEST = "benchmark.json"


# --------------------------------------------------------------------------- data
@dataclass
class RunOutput:
    name: str
    workdir: Path
    seconds: float
    returncode: int
    log: str

    def file(self, name: str) -> Path:
        p = self.workdir / "files" / name
        if not p.exists():
            raise FileNotFoundError(f"run '{self.name}' did not write {name} (see {self.workdir}/log.txt)")
        return p


def read_reference(path: Path, spec: dict) -> FrequencyResponse:
    """CSV in Harmony layout (default), ``columns`` CSV, or NPZ (frequency, values)."""
    fmt = spec.get("format", "harmony" if path.suffix == ".csv" else "npz")
    if fmt == "harmony":
        return read_frequency_csv(path)
    if fmt == "npz":
        d = np.load(path)
        key = spec.get("key", "values")
        return FrequencyResponse(path.stem, np.asarray(d[spec.get("frequency_key", "frequency")], float),
                                 np.asarray(d[key], complex), path)
    if fmt == "re_im":
        # header row; frequency, then Re/Im column pairs of the n×n entries row-major
        data = np.genfromtxt(path, delimiter=",", skip_header=1, dtype=float, ndmin=2)
        f = data[:, 0]
        z = data[:, 1::2] + 1j * data[:, 2::2]
        n = int(round(z.shape[1] ** 0.5))
        order = spec.get("order", "C")          # "F": entries listed column by column (Y11, Y21, ...)
        return FrequencyResponse(path.stem, f, z.reshape(len(f), n, n, order=order), path)
    if fmt == "columns":
        # header row; frequency column + re/im column pairs listed row-major
        import csv
        with path.open(newline="", encoding="utf-8") as fh:
            rows = list(csv.reader(fh))
        header = [h.strip() for h in rows[0]]
        data = np.array([[float(x) for x in r] for r in rows[1:] if r], float)
        fcol = header.index(spec.get("frequency_column", header[0]))
        pairs = spec["entries_columns"]          # [[re_col, im_col], ...]
        n = int(round(len(pairs) ** 0.5))
        vals = np.stack([data[:, header.index(re)] + 1j * data[:, header.index(im)] for re, im in pairs], 1)
        return FrequencyResponse(path.stem, data[:, fcol], vals.reshape(len(data), n, n), path)
    raise ValueError(f"unknown reference format '{fmt}'")


def _matrix(spec, named: dict) -> np.ndarray:
    """A matrix from a nested list, a name in ``named``, or a list of names/lists
    assembled block-diagonally (e.g. ``["M", "I3"]``)."""
    def block_diag(*blocks):   # numpy only (no scipy needed)
        blocks = [np.atleast_2d(b) for b in blocks]
        out = np.zeros((sum(b.shape[0] for b in blocks), sum(b.shape[1] for b in blocks)), dtype=complex)
        r = c = 0
        for b in blocks:
            out[r:r + b.shape[0], c:c + b.shape[1]] = b
            r += b.shape[0]
            c += b.shape[1]
        return out
    if isinstance(spec, str):
        return np.asarray(named[spec], dtype=complex)
    if isinstance(spec, list) and spec and (isinstance(spec[0], str) or
                                            (isinstance(spec[0], list) and spec[0] and isinstance(spec[0][0], list))):
        return block_diag(*[_matrix(b, named) for b in spec])
    return np.asarray(spec, dtype=complex)


#: Named transforms. "dlia": Harmony (generator current, v_q = -V sin) to the DLIA scan
#: convention (current into the device, v_q = +V sin): Y_DLIA = -T Y T, T = diag(1, -1).
TRANSFORM_PRESETS = {
    "dlia": {"diag": [1, -1], "scale": -1},
}


def apply_transform(resp: FrequencyResponse, tr: dict | str | None, named: dict | None = None) -> FrequencyResponse:
    if not tr:
        return resp
    if isinstance(tr, str):
        if tr not in TRANSFORM_PRESETS:
            raise ValueError(f"unknown transform preset '{tr}' (known: {', '.join(TRANSFORM_PRESETS)})")
        tr = TRANSFORM_PRESETS[tr]
    v = np.array(resp.values, dtype=complex)
    if "left" in tr or "right" in tr:     # congruence-type map  L · Y · R
        n = v.shape[1]
        L = _matrix(tr.get("left", np.eye(n).tolist()), named or {})
        R = _matrix(tr.get("right", np.eye(n).tolist()), named or {})
        v = L @ v @ R
    if "select" in tr:
        idx = list(tr["select"])
        v = v[:, idx][:, :, idx]
    if "kron" in tr:     # keep these ports, the others open (zero current): Schur complement
        keep = list(tr["kron"])
        drop = [i for i in range(v.shape[1]) if i not in keep]
        A, B = v[:, keep][:, :, keep], v[:, keep][:, :, drop]
        C, D = v[:, drop][:, :, keep], v[:, drop][:, :, drop]
        v = A - B @ np.linalg.solve(D, C)
    if tr.get("invert"):
        v = np.linalg.inv(v)
    if "diag" in tr:
        s = np.diag(np.asarray(tr["diag"], float))
        v = s @ v @ s
    for r in tr.get("negate_rows", []):
        v[:, r, :] *= -1
    v = v * complex(tr.get("scale", 1.0))
    return FrequencyResponse(resp.name, resp.frequency, v, resp.path)


def on_grid(resp: FrequencyResponse, f: np.ndarray) -> FrequencyResponse:
    """Interpolate ``resp`` onto frequencies ``f`` (exact grid -> no interpolation)."""
    f0 = np.asarray(resp.frequency, float)
    if len(f0) == len(f) and np.allclose(f0, f, rtol=1e-9, atol=0):
        return resp
    if f.min() < f0.min() * (1 - 1e-9) or f.max() > f0.max() * (1 + 1e-9):
        raise ValueError(f"{resp.name}: grid {f0.min():g}-{f0.max():g} Hz does not cover {f.min():g}-{f.max():g} Hz")
    x0, x = np.log(f0), np.log(f)
    v = resp.values
    out = np.empty((len(f),) + v.shape[1:], complex)
    for i in range(v.shape[1]):
        for j in range(v.shape[2]):
            out[:, i, j] = np.interp(x, x0, v[:, i, j].real) + 1j * np.interp(x, x0, v[:, i, j].imag)
    return FrequencyResponse(resp.name, np.asarray(f, float), out, resp.path)


def window(resp: FrequencyResponse, fr) -> FrequencyResponse:
    if not fr:
        return resp
    m = (resp.frequency >= fr[0] * (1 - 1e-12)) & (resp.frequency <= fr[1] * (1 + 1e-12))
    return FrequencyResponse(resp.name, resp.frequency[m], resp.values[m], resp.path)


def matrix_error(model: FrequencyResponse, ref: FrequencyResponse, entries=None) -> np.ndarray:
    """Relative Frobenius error per frequency, ‖Y − Y_ref‖_F / ‖Y_ref‖_F (over ``entries``)."""
    a, b = model.values, ref.values
    if entries:
        idx = tuple(np.array(entries).T)
        a = a[:, idx[0], idx[1]]
        b = b[:, idx[0], idx[1]]
    a = a.reshape(len(a), -1)
    b = b.reshape(len(b), -1)
    return np.linalg.norm(a - b, axis=1) / np.maximum(np.linalg.norm(b, axis=1), 1e-300)


def error_metrics(f: np.ndarray, e: np.ndarray, bands=None) -> dict:
    out = {"points": int(len(f)), "f_min_Hz": float(f.min()), "f_max_Hz": float(f.max()),
           "mean_rel_error": float(e.mean()), "max_rel_error": float(e.max()),
           "max_error_frequency_Hz": float(f[int(np.argmax(e))]),
           "median_rel_error": float(np.median(e))}
    if bands:
        out["band_mean_rel_error"] = {f"{lo:g}-{hi:g} Hz": float(e[(f >= lo) & (f < hi)].mean())
                                      for lo, hi in bands if np.any((f >= lo) & (f < hi))}
    return out


# --------------------------------------------------------------------------- runner
@dataclass
class Benchmark:
    folder: Path
    spec: dict
    exe: Path | None = None
    keep: bool = False
    runs: dict = field(default_factory=dict)
    refs: dict = field(default_factory=dict)

    @classmethod
    def load(cls, path: str | os.PathLike, **kw) -> "Benchmark":
        p = Path(path)
        if p.is_dir():
            p = p / MANIFEST
        return cls(p.parent.resolve(), json.loads(p.read_text(encoding="utf-8")), **kw)

    @property
    def named(self) -> dict:
        """Matrices named in the manifest (``"matrices": {"Tv": [[...]], ...}``); ``I<n>`` is built in."""
        out = {f"I{n}": np.eye(n) for n in range(1, 13)}
        for k, m in self.spec.get("matrices", {}).items():
            scale = 1.0
            if isinstance(m, dict):
                scale = eval(str(m.get("scale", 1.0)), {"sqrt": np.sqrt, "pi": np.pi})
                m = m["values"]
            out[k] = scale * np.asarray(m, dtype=complex)
        return out

    @property
    def results_dir(self) -> Path:
        return self.folder / self.spec.get("results", "results")

    # ---- references
    def reference(self, rid: str) -> FrequencyResponse:
        if rid not in self.refs:
            spec = self.spec["references"][rid]
            resp = read_reference(self.folder / spec["file"], spec)
            self.refs[rid] = apply_transform(resp, spec.get("transform"), self.named)
        return self.refs[rid]

    # ---- Harmony runs
    def _exe(self) -> Path:
        if self.exe is None:
            self.exe = find_executable()
        return self.exe

    def run(self, rid: str) -> RunOutput:
        if rid in self.runs:
            return self.runs[rid]
        spec = self.spec["runs"][rid]
        work = self.folder / ".work" / rid
        if work.exists():
            for p in sorted(work.rglob("*"), reverse=True):
                p.unlink() if p.is_file() else p.rmdir()
        (work / "files").mkdir(parents=True, exist_ok=True)
        cmd = [str(self._exe())]
        if "json" in spec:
            case = Case.load(self._path(spec["json"]))
            if "points" in spec:     # denser grid than the case file
                for d in [case.doc.get("simulation", {})] + case.doc.get("computations", []):
                    if isinstance(d.get("frequency_range"), dict):
                        d["frequency_range"]["points"] = int(spec["points"])
            if "frequencies_from" in spec:
                f = self.reference(spec["frequencies_from"]).frequency
                if spec.get("dense_points"):   # reference points + a dense log grid for the plot
                    f = np.unique(np.concatenate([f, np.logspace(np.log10(f.min()), np.log10(f.max()),
                                                                 int(spec["dense_points"]))]))
                case.doc.setdefault("simulation", {})["frequency_range"] = {"frequencies": [float(x) for x in f]}
                for c in case.doc.get("computations", []):
                    c.pop("frequency_range", None)
            case_path = case.save(work / "case.json")
            cmd += ["--json", str(case_path), "--output-dir", str((work / "files").resolve())]
        elif "cpp" in spec:
            cmd += ["--cpp", spec["cpp"]]
        else:
            raise ValueError(f"run '{rid}' needs 'json' or 'cpp'")
        cmd.append("--no-plot")
        # Full-precision result CSVs, so the comparison is not limited by 6 printed digits.
        cmd += ["--csv-precision", str(int(spec.get("csv_precision", 15)))]
        for k, v in spec.get("set", {}).items():
            cmd += ["--set", f"{k}={json.dumps(v)}"]
        env = {**os.environ}
        root = repo_root()
        if root:
            env.setdefault("HARMONY_DATA_DIR", str(root / "src" / "data"))
        t0 = time.perf_counter()
        proc = subprocess.run(cmd, cwd=work, capture_output=True, text=True, encoding="utf-8", errors="replace", env=env,
                              timeout=spec.get("timeout", 3600))
        seconds = time.perf_counter() - t0
        log = proc.stdout + proc.stderr
        (work / "log.txt").write_text(" ".join(cmd) + "\n\n" + log, encoding="utf-8")
        if proc.returncode != 0:
            raise RuntimeError(f"run '{rid}' failed ({proc.returncode}); last lines:\n" + "\n".join(log.splitlines()[-15:]))
        out = RunOutput(rid, work, seconds, proc.returncode, log)
        self.runs[rid] = out
        print(f"  [{rid}] {' '.join(cmd[1:3])} -> {seconds:.2f} s")
        return out

    def _path(self, rel: str) -> Path:
        p = Path(rel)
        if p.is_absolute():
            return p
        if (self.folder / p).exists():
            return self.folder / p
        root = repo_root()
        if root and (root / p).exists():
            return root / p
        return self.folder / p

    def curve(self, src: dict) -> tuple[str, FrequencyResponse]:
        if "derive" in src:
            # Converter Yn and grid Zeq at a cut from H = Yn Zeq and Zin = (Yn + Yeq)^-1.
            _, H = self.curve(src["h"])
            _, Z = self.curve(src["zin"])
            Z = on_grid(Z, H.frequency)
            I = np.eye(H.values.shape[1])
            Yin = np.linalg.inv(Z.values)
            Yeq = np.linalg.solve(I + H.values, Yin)       # (I+H)^-1 Zin^-1
            v = {"yn": Yin - Yeq, "zeq": np.linalg.inv(Yeq)}[src["derive"]]
            resp = FrequencyResponse(src["derive"], H.frequency, v)
            return src.get("label", "Harmony"), apply_transform(resp, src.get("transform"), self.named)
        if "ref" in src:
            resp = self.reference(src["ref"])
            label = src.get("label", self.spec["references"][src["ref"]].get("label", src["ref"]))
        else:
            resp = read_frequency_csv(self.run(src["run"]).file(src["file"]))
            label = src.get("label", "Harmony")
        return label, apply_transform(resp, src.get("transform"), self.named)

    # ---- comparisons
    def compare(self, comp: dict) -> dict:
        kind = comp.get("kind", "bode")
        if kind == "time":
            return self._compare_time(comp)
        m_label, model = self.curve(comp["model"])
        r_label, ref = self.curve(comp["reference"])
        ref = window(ref, comp.get("frequency_range"))
        dots = comp.get("reference_style") == "markers"
        span = [float(ref.frequency.min()), float(ref.frequency.max())]
        model_plot = window(model, span) if dots else None
        model = on_grid(model, ref.frequency)
        others, others_plot = [], []
        for o in comp.get("others", []):
            lab, resp = self.curve(o)
            others.append((lab, on_grid(resp, ref.frequency)))
            others_plot.append((lab, window(resp, span) if dots else others[-1][1]))
        entries = [tuple(e) if not isinstance(e, str) else (int(e[-2]) - 1, int(e[-1]) - 1)
                   for e in comp.get("entries", [])] or None
        err = matrix_error(model, ref, entries)
        metrics = error_metrics(ref.frequency, err, comp.get("bands"))
        metrics.update({"model": m_label, "reference": r_label})
        for lab, resp in others:
            e2 = matrix_error(resp, ref, entries)
            metrics.setdefault("others", {})[lab] = error_metrics(ref.frequency, e2)
        acc = comp.get("acceptance")
        if acc:
            metrics["acceptance"] = acc
            metrics["passed"] = bool(metrics["mean_rel_error"] <= acc.get("mean", np.inf)
                                     and metrics["max_rel_error"] <= acc.get("max", np.inf))
        stem = self.results_dir / comp.get("plot", comp["name"])
        if not _have_matplotlib():
            metrics["figures"] = []
            return metrics
        curves = [(m_label, model), (r_label, ref)] + others
        if dots:
            curves = [(m_label, model_plot), (r_label, ref)] + others_plot
        colors = None
        split = comp.get("reference_split")
        if split and kind != "loci":
            lo = ref.frequency <= float(split["max_Hz"])
            if lo.any() and (~lo).any():
                part = lambda m: FrequencyResponse(ref.name, ref.frequency[m], ref.values[m])
                curves = [curves[0], (split.get("high_label", r_label), part(~lo)), (split["label"], part(lo))] + curves[2:]
                colors = [None, None, split.get("color", "#6a4fd8")] + [None] * (len(curves) - 3)
        if kind == "loci":
            from .stability import characteristic_loci
            metrics["kind"] = "loci"
            fig = plotting.nyquist([(lab, characteristic_loci(r.values)) for lab, r in curves],
                                   title=comp.get("title"), symbol=comp.get("symbol", r"\lambda"),
                                   mirror=comp.get("mirror", False), zoom=comp.get("zoom"))
        else:
            pe = [tuple(e) if not isinstance(e, str) else (int(e[-2]) - 1, int(e[-1]) - 1)
                  for e in comp.get("plot_entries", [])] or entries
            names = comp.get("names") or ([e[:-2].replace("Y", "") + e[-2:] if False else e[1:] for e in comp["plot_entries"]]
                                          if comp.get("plot_entries") and isinstance(comp["plot_entries"][0], str) else None)
            fig = plotting.bode(curves, entries=pe, names=names, markers=[False] + [dots] * (len(curves) - 1) if dots else None,
                                colors=colors,
                                unwrap=comp.get("phase") == "unwrapped",
                                symbol=comp.get("symbol", "Y"), unit=comp.get("unit", r"\mathrm{S}"),
                                db=comp.get("db", True), title=comp.get("title"),
                                error=(ref.frequency, err) if comp.get("error_panel", True) else None,
                                error_label=comp.get("error_label",
                                                     rf"$\|\Delta {comp.get('symbol', 'Y')}\|_F/\|{comp.get('symbol', 'Y')}_{{\mathrm{{ref}}}}\|_F$"))
        files = plotting.save(fig, stem, comp.get("formats", self.spec.get("formats", ("svg", "pdf"))))
        metrics["figures"] = [p.relative_to(self.folder).as_posix() for p in files]
        return metrics

    def _compare_time(self, comp: dict) -> dict:
        curves, metrics = [], {}
        base = None
        for src in [comp["model"], comp["reference"]] + comp.get("others", []):
            if "ref" in src:
                path = self.folder / self.spec["references"][src["ref"]]["file"]
                label = src.get("label", self.spec["references"][src["ref"]].get("label", src["ref"]))
            else:
                path = self.run(src["run"]).file(src["file"])
                label = src.get("label", "Harmony")
            ts = read_time_csv(path)
            col = src.get("signal", comp.get("signal"))
            y = ts.signals[col] * float(src.get("scale", 1.0))
            curves.append((label, ts.time, y))
            if base is None:
                base = (ts.time, y)
            else:
                yi = np.interp(base[0], ts.time, y)
                tr = comp.get("time_range")
                m = np.ones(len(base[0]), bool) if not tr else (base[0] >= tr[0]) & (base[0] <= tr[1])
                metrics[label] = {"max_abs_diff": float(np.max(np.abs(yi[m] - base[1][m]))),
                                  "rel_rms_diff": float(np.sqrt(np.mean((yi[m] - base[1][m]) ** 2)) /
                                                        max(np.sqrt(np.mean(base[1][m] ** 2)), 1e-300))}
                if tr:
                    metrics[label]["time_range"] = list(tr)
        if not _have_matplotlib():
            metrics["figures"] = []
            return metrics
        pr = comp.get("plot_time_range")           # optional: show this part of the time axis only
        if pr:
            curves = [(lb, t[(t >= pr[0]) & (t <= pr[1])], y[(t >= pr[0]) & (t <= pr[1])]) for lb, t, y in curves]
        fig = plotting.time_series(curves, comp.get("ylabel", "$y$"), title=comp.get("title"))
        files = plotting.save(fig, self.results_dir / comp.get("plot", comp["name"]), self.spec.get("formats", ("svg", "pdf")))
        metrics["figures"] = [p.relative_to(self.folder).as_posix() for p in files]
        return metrics

    def timings(self) -> dict:
        spec = self.spec.get("timings")
        if not spec:
            return {}
        rows = {}
        for rid in spec.get("runs", list(self.spec["runs"])):
            rows[rid] = self.run(rid).seconds
        for name, sec in spec.get("external", {}).items():   # measured elsewhere, kept for the chart
            rows[name] = float(sec)
        import re, shutil, sys
        for name, c in spec.get("commands", {}).items():     # other implementations (Python, Julia, ...)
            cmd = [sys.executable if a == "{python}" else a for a in c["cmd"]]
            if shutil.which(cmd[0]) is None and not Path(cmd[0]).exists():
                print(f"  [{name}] skipped: {cmd[0]} not found")
                continue
            t0 = time.perf_counter()
            proc = subprocess.run(cmd, cwd=self.folder, capture_output=True, text=True, encoding="utf-8", errors="replace",
                                  timeout=c.get("timeout", 3600))
            wall = time.perf_counter() - t0
            out = proc.stdout + proc.stderr
            m = re.search(c["regex"], out) if c.get("regex") else None
            rows[name] = float(m.group(1)) if m else wall
            print(f"  [{name}] {rows[name]:.4g} s")
        for rid, c in spec.get("harmony_regex", {}).items():  # time printed by Harmony itself
            m = re.search(c, self.run(rid).log)
            if m:
                rows[rid] = float(m.group(1))
        labels = list(rows)
        if spec.get("sort", True):
            labels.sort(key=lambda k: -rows[k])
        if not _have_matplotlib():
            names = spec.get("labels", {})
            return {"seconds": {names.get(k, k): rows[k] for k in labels}, "figures": []}
        fig = plotting.bars([spec.get("labels", {}).get(k, k) for k in labels], [rows[k] for k in labels],
                            xlabel=r"wall time (s)", title=spec.get("title"), log=spec.get("log", False))
        files = plotting.save(fig, self.results_dir / spec.get("plot", "timings"), self.spec.get("formats", ("svg", "pdf")))
        names = spec.get("labels", {})
        rows = {names.get(k, k): rows[k] for k in labels}
        return {"seconds": rows, "figures": [p.relative_to(self.folder).as_posix() for p in files]}

    def prepare(self) -> None:
        """Regenerate reference data with external tools when they are installed;
        otherwise the stored files are used."""
        import shutil, sys
        for step in self.spec.get("prepare", []):
            tool = step["cmd"][0]
            exe = sys.executable if tool == "{python}" else shutil.which(tool)
            if exe is None:
                print(f"  prepare: {tool} not found; using stored {', '.join(step.get('creates', [])) or 'data'}")
                continue
            if os.environ.get("HARMONY_BENCH_SKIP_PREPARE"):
                continue
            cmd = [exe] + [a.replace("{folder}", str(self.folder)) for a in step["cmd"][1:]]
            t = time.perf_counter()
            proc = subprocess.run(cmd, cwd=self.folder / step.get("cwd", "."), capture_output=True, text=True, encoding="utf-8", errors="replace",
                                  timeout=step.get("timeout", 7200))
            if proc.returncode != 0:
                raise RuntimeError(f"prepare step {' '.join(step['cmd'])} failed:\n" + (proc.stdout + proc.stderr)[-2000:])
            print(f"  prepare: {' '.join(step['cmd'][:3])} ({time.perf_counter() - t:.1f} s)")

    def missing_private_data(self) -> bool:
        """True when the manifest reads a ``data/`` folder that is not there (the recorded PSCAD data are not part
        of the public repository)."""
        return not (self.folder / "data").exists() and '"data/' in json.dumps(self.spec)

    def execute(self, only: list[str] | None = None) -> dict:
        if self.missing_private_data():
            raise PrivateDataMissing(f"{self.folder.name}: the recorded PSCAD reference data (data/) are not in this "
                                     f"checkout (see benchmarking/benchmarking.md)")
        t0 = time.perf_counter()
        self.results_dir.mkdir(parents=True, exist_ok=True)
        print(f"== {self.spec.get('title', self.folder.name)}")
        self.prepare()
        report = {"title": self.spec.get("title", self.folder.name), "comparisons": {}}
        for comp in self.spec.get("comparisons", []):
            if only and comp["name"] not in only:
                continue
            try:
                report["comparisons"][comp["name"]] = self.compare(comp)
                m = report["comparisons"][comp["name"]]
                if "mean_rel_error" in m and m.get("kind") != "loci":
                    print(f"  {comp['name']}: mean {m['mean_rel_error']:.3e}, max {m['max_rel_error']:.3e}"
                          f" at {m['max_error_frequency_Hz']:.4g} Hz")
            except Exception as ex:  # keep going; report it
                report["comparisons"][comp["name"]] = {"error": str(ex)}
                print(f"  {comp['name']}: FAILED - {ex}")
        if self.spec.get("timings"):
            report["timings"] = self.timings()
        for ex in self.spec.get("exports", []):   # copy run outputs used by external tools
            import shutil
            dst = self.folder / ex["to"]
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(self.run(ex["run"]).file(ex["file"]), dst)
            report.setdefault("exports", []).append(ex["to"])
        report["harmony_seconds"] = {k: round(v.seconds, 3) for k, v in self.runs.items()}
        report["wall_seconds"] = round(time.perf_counter() - t0, 2)
        (self.results_dir / "metrics.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        (self.results_dir / "summary.md").write_text(summary_markdown(report, self.spec), encoding="utf-8")
        if not self.keep:
            import shutil
            shutil.rmtree(self.folder / ".work", ignore_errors=True)
        return report


def _fmt(x: float) -> str:
    """Number in Markdown math; $`...`$ keeps GitHub's Markdown off the LaTeX (tools/check_markdown_math.py)."""
    return "$`" + plotting.latex_sci(x) + "`$"


_MD_UNICODE = [(r"$\mu$", "µ"), (r"\ \mu$", "$ µ"), (r"$^\circ$", "°"), (r"$^2$", "²"), (r"$\pm$", "±"),
               (r"$\Omega$", "Ω"), (r"$\times$", "×")]


def _md_text(s) -> str:
    """Plot labels in Markdown: the matplotlib-only LaTeX fragments of units ($\\mu$s, W/m$^2$, $^\\circ$C) as
    Unicode. GitHub's math parser fails on a closing $ glued to text ("10 $\\mu$s"), which breaks the line."""
    s = str(s)
    for a, b in _MD_UNICODE:
        s = s.replace(a, b)
    return s.replace("$$", "")


def summary_markdown(report: dict, spec: dict | None = None) -> str:
    lines = [f"# {_md_text(report['title'])}", ""]
    if spec and spec.get("description"):
        lines += [_md_text(spec["description"]), ""]
    comps = {k: v for k, v in report["comparisons"].items()
             if "mean_rel_error" in v and v.get("kind") != "loci"}
    if comps:
        lines += ["| Comparison | Model vs reference | Points | Mean | Max | at |",
                  "|---|---|---:|---:|---:|---:|"]
        for name, m in comps.items():
            lines.append(f"| {name} | {_md_text(m['model'])} vs {_md_text(m['reference'])} | {m['points']} | {_fmt(m['mean_rel_error'])}"
                         f" | {_fmt(m['max_rel_error'])} | {m['max_error_frequency_Hz']:.4g} Hz |")
        lines.append("")
    for name, m in report["comparisons"].items():
        if "error" in m:
            lines.append(f"- **{name}** failed: `{m['error']}`")
        for fig in m.get("figures", []):
            if fig.endswith(".svg"):
                rel = Path(fig).as_posix()          # relative to the benchmark folder; summary.md is in results/
                rel = rel[len("results/"):] if rel.startswith("results/") else "../" + rel
                lines += [f"![{name}]({rel})", ""]
    if report.get("timings"):
        lines += ["| Run | Wall time (s) |", "|---|---:|"]
        for k, v in sorted(report["timings"]["seconds"].items(), key=lambda kv: -kv[1]):
            lines.append(f"| {k} | {v:.3f} |")
        lines.append("")
    lines.append(f"Harmony runs: " + ", ".join(f"{k} {v:.2f} s" for k, v in report["harmony_seconds"].items()))
    return "\n".join(lines) + "\n"


def find_manifests(root: str | os.PathLike) -> list[Path]:
    return sorted(p for p in Path(root).rglob(MANIFEST) if ".work" not in p.parts)


def run_all(root: str | os.PathLike, exe=None, keep=False) -> dict:
    """Run every manifest below ``root``; write ``root/results.md``."""
    root = Path(root)
    reports = {}
    skipped = []
    for m in find_manifests(root):
        b = Benchmark.load(m, exe=exe, keep=keep)
        if b.missing_private_data():
            print(f"== {m.parent.name}: skipped, recorded PSCAD reference data (data/) not in this checkout")
            skipped.append(str(m.parent.relative_to(root).as_posix()))
            continue
        reports[str(m.parent.relative_to(root).as_posix())] = b.execute()
    lines = ["# Benchmark results", "",
             "Generated by `python -m harmony benchmark --all benchmarking`.", "",
             "| Benchmark | Comparison | Mean | Max | at |", "|---|---|---:|---:|---:|"]
    for folder, rep in reports.items():
        for name, m in rep["comparisons"].items():
            if "mean_rel_error" in m and m.get("kind") != "loci":
                lines.append(f"| [{folder}]({folder}/results/summary.md) | {name} | {_fmt(m['mean_rel_error'])} | "
                             f"{_fmt(m['max_rel_error'])} | {m['max_error_frequency_Hz']:.4g} Hz |")
            elif "error" in m:
                lines.append(f"| {folder} | {name} | failed | | |")
    if skipped:
        # Do not overwrite the table of a full run with a partial one.
        print(f"{len(skipped)} benchmark(s) skipped without their PSCAD data; results.md left unchanged")
        return reports
    (root / "results.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return reports
