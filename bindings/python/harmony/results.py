"""Readers for the CSV files Harmony writes to ``files/``.

Frequency-domain files (``<component>.csv``, ``<converter>_<location>.csv``,
``..._Zin.csv``, ``..._yeff.csv``) share one layout, one row per frequency::

    f, Y11, Y12, ..., Ynn,        each entry written as  re+1i*(im)

Time-domain files written by ``time_domain`` with ``csv_file`` have a header
row ``t, <group>_a, <group>_b, <group>_c, ...``.
"""
from __future__ import annotations

import csv
import math
import re
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

_COMPLEX = re.compile(r"^\s*([-+0-9.eEinfINFaN]+)\s*\+\s*1i\s*\*\s*\(\s*([-+0-9.eEinfINFaN]+)\s*\)\s*$")


def parse_complex(text: str) -> complex:
    """Parse Harmony's ``re+1i*(im)`` notation (plain numbers are accepted too)."""
    m = _COMPLEX.match(text)
    if m:
        return complex(float(m.group(1)), float(m.group(2)))
    return complex(float(text))


@dataclass
class FrequencyResponse:
    """A matrix-valued frequency response: ``values[k]`` is the n×n matrix at ``frequency[k]``."""

    name: str
    frequency: np.ndarray
    values: np.ndarray
    path: Path | None = None

    @property
    def size(self) -> int:
        return self.values.shape[1]

    def entry(self, i: int, j: int) -> np.ndarray:
        """Complex samples of entry (i, j), zero-based."""
        return self.values[:, i, j]

    def magnitude_db(self, i: int, j: int) -> np.ndarray:
        return 20.0 * np.log10(np.maximum(np.abs(self.entry(i, j)), 1e-300))

    def phase_deg(self, i: int, j: int) -> np.ndarray:
        return np.degrees(np.angle(self.entry(i, j)))

    def to_dict(self) -> dict:
        """JSON-friendly form (used by the GUI server)."""
        n = self.size
        return {
            "name": self.name,
            "kind": "frequency",
            "frequency": self.frequency.tolist(),
            "size": n,
            "entries": {
                f"{i + 1}{j + 1}": {
                    "re": self.values[:, i, j].real.tolist(),
                    "im": self.values[:, i, j].imag.tolist(),
                }
                for i in range(n) for j in range(n)
            },
        }


@dataclass
class TimeSeries:
    """Time-domain waveforms keyed by column name."""

    name: str
    time: np.ndarray
    signals: dict[str, np.ndarray] = field(default_factory=dict)
    path: Path | None = None

    def to_dict(self, max_points: int | None = None) -> dict:
        """JSON form. With ``max_points`` long runs are reduced to that many samples per
        signal (min/max per bucket, so peaks and the envelope are kept) for plotting."""
        t, sig = self.time, self.signals
        n = len(t)
        reduced = bool(max_points) and n > max_points
        if reduced:
            buckets = max(1, max_points // 2)
            edges = np.linspace(0, n, buckets + 1).astype(int)
            # per-signal envelope: take min/max of each signal in the same buckets
            out = {}
            for k, v in sig.items():
                vals = []
                for a, b in zip(edges[:-1], edges[1:]):
                    if b <= a:
                        continue
                    seg = v[a:b]
                    lo, hi = int(np.argmin(seg)), int(np.argmax(seg))
                    pair = [seg[lo], seg[hi]] if lo < hi else [seg[hi], seg[lo]]
                    vals.extend(pair if b - a >= 2 else [seg[0]])
                out[k] = np.asarray(vals)
            tt = []
            for a, b in zip(edges[:-1], edges[1:]):
                if b <= a:
                    continue
                tt.extend([t[a], t[b - 1]] if b - a >= 2 else [t[a]])
            t, sig = np.asarray(tt), out
        d = {
            "name": self.name,
            "kind": "time",
            "time": t.tolist(),
            "signals": {k: v.tolist() for k, v in sig.items()},
        }
        if reduced:
            d["samples"] = n
        return d


def read_frequency_csv(path: str | Path) -> FrequencyResponse:
    """Read a Harmony Y / TF / Zin CSV into a :class:`FrequencyResponse`."""
    path = Path(path)
    freqs: list[float] = []
    rows: list[list[complex]] = []
    with path.open(newline="", encoding="utf-8") as fh:
        for raw in csv.reader(fh):
            cells = [c for c in raw if c.strip() != ""]
            if not cells:
                continue
            freqs.append(float(cells[0]))
            rows.append([parse_complex(c) for c in cells[1:]])
    if not rows:
        raise ValueError(f"{path}: no data rows")
    width = len(rows[0])
    n = int(round(math.sqrt(width)))
    if n * n != width or any(len(r) != width for r in rows):
        raise ValueError(f"{path}: expected n*n complex entries per row, got {width}")
    values = np.array(rows, dtype=complex).reshape(len(rows), n, n)
    return FrequencyResponse(path.stem, np.array(freqs), values, path)


def read_time_csv(path: str | Path) -> TimeSeries:
    """Read a ``time_domain`` CSV (header row + numeric columns)."""
    path = Path(path)
    data = np.genfromtxt(path, delimiter=",", names=True)
    names = list(data.dtype.names or [])
    if not names:
        raise ValueError(f"{path}: missing header row")
    time = np.asarray(data[names[0]], dtype=float)
    signals = {name: np.asarray(data[name], dtype=float) for name in names[1:]}
    return TimeSeries(path.stem, time, signals, path)


@dataclass
class Table:
    """Column table from a CSV with a header row (eigenvalues, participation
    factors, certificate sweeps, ...). ``kind`` tells which Harmony output it is."""

    name: str
    kind: str
    columns: dict[str, list] = field(default_factory=dict)
    path: Path | None = None

    def to_dict(self) -> dict:
        return {"name": self.name, "kind": self.kind, "columns": self.columns}


def _read_table(path: Path, kind: str) -> Table:
    with path.open(newline="", encoding="utf-8") as fh:
        rows = list(csv.reader(fh))
    header = [h.strip() for h in rows[0]]
    cols: dict[str, list] = {h: [] for h in header}
    for row in rows[1:]:
        if not row:
            continue
        for h, cell in zip(header, row):
            try:
                cols[h].append(float(cell))
            except ValueError:
                cols[h].append(cell)
    return Table(path.stem, kind, cols, path)


TABLE_KINDS = {
    "mode": "eigen",            # <id>_eig.csv
    "state": "participation",   # <id>_participation.csv
    "freq_hz": "certificate",   # <id>_certificate.csv, <id>_<loc>_certificate_system.csv
    "id": "operating_point",    # harmony_linearization_op.csv
    "wideband_hz": "wideband_fit",   # <line id>_wideband_fit.csv (exact vs fitted series impedance)
    # OPF solution tables (files/opf_*.csv)
    "opf_bus": "opf_ac_buses",
    "opf_gen": "opf_generators",
    "opf_branch": "opf_ac_branches",
    "opf_dc_bus": "opf_dc_buses",
    "opf_dc_branch": "opf_dc_branches",
    "opf_converter": "opf_converters",
}


def read_result(path: str | Path) -> FrequencyResponse | TimeSeries | Table:
    """Read any Harmony result CSV, choosing the reader from the first line."""
    path = Path(path)
    with path.open(encoding="utf-8") as fh:
        first = fh.readline()
    head = first.split(",")[0].strip()
    try:
        float(head)
    except ValueError:
        if head.lower() in ("t", "time"):
            return read_time_csv(path)
        if head.lower() in TABLE_KINDS:
            return _read_table(path, TABLE_KINDS[head.lower()])
        raise ValueError(f"{path}: not a Harmony result CSV (first column '{head}')")
    return read_frequency_csv(path)


def read_certificates(path: str | Path) -> list[dict]:
    """Read ``certificates.json`` written by the ``certificate`` computation."""
    import json

    return json.loads(Path(path).read_text(encoding="utf-8"))
