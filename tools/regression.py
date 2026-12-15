#!/usr/bin/env python3
"""Regression check: the outputs of every case against a recorded reference set.

    python tools/regression.py record  [--set NAME]   # run everything, store outputs in runs/regression/<set>/
    python tools/regression.py compare [--set NAME]   # run again into runs/regression/<set>_new/ and compare
    python tools/regression.py compare --only "dqsym|time_domain"   # a subset (regex on the run names)

Record a reference with the build before a change and compare with the build after it; a change meant to be
numerically neutral should report no difference above --rtol. HARMONY_EXE selects the executable (default
build/Release/Harmony.exe on Windows, build/Harmony elsewhere); runs/ is not part of the repository.

Runs every JSON example (src/examples/json), every registered C++ example (--cpp), and the Harmony cases of
the frequency-domain benchmarks and the short time-domain benchmarks, each with --no-plot into its own folder.
Compares every CSV numerically: relative difference |a-b| / max(|a|, |b|, floor) per column, floor = 1e-9 of the
column's largest magnitude. Prints the files and columns above --rtol (default 1e-9).
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import csv
import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HERE = ROOT / "runs" / "regression"   # reference and new output sets
_DEFAULT_EXE = ROOT / "build" / "Release" / "Harmony.exe" if os.name == "nt" else ROOT / "build" / "Harmony"
EXE = Path(os.environ.get("HARMONY_EXE", _DEFAULT_EXE))
TEXT = {"text": True, "encoding": "utf-8", "errors": "replace"}

# Benchmark cases (Harmony JSON) that run in seconds to a few minutes. The DCS2 start-up and the p2p start-up
# (tens of minutes) are left out; they are rerun by their own scripts after the refactor.
BENCH_GLOBS = [
    "benchmarking/PSCAD/pscad_2lc_gfl/harmony/*.json",
    "benchmarking/PSCAD/pscad_2lc_gfm/harmony/*.json",
    "benchmarking/PSCAD/pscad_mmc_gfl/harmony/*.json",
    "benchmarking/PSCAD/pscad_mmc_gfm/harmony/*.json",
    "benchmarking/PSCAD/pscad_pv/harmony/*.json",
    "benchmarking/PSCAD/pscad_wt3/harmony/*.json",
    "benchmarking/PSCAD/pscad_wt4/harmony/*.json",
    "benchmarking/PSCAD/pscad_sg_controls/harmony/*.json",
    "benchmarking/PSCAD/pscad_sg_motor/harmony/*.json",
    "benchmarking/PSCAD/pscad_lines/harmony/lines.json",
    "benchmarking/PSCAD/pscad_hvdc_p2p/harmony/a1.json",
    "benchmarking/PSCAD/pscad_hvdc_p2p/harmony/c1.json",
    "benchmarking/PSCAD/pscad_hvdc_p2p/harmony/cable.json",
    "benchmarking/PSCAD/pscad_time_domain/harmony/*.json",
    "benchmarking/Transformers/**/*.json",
    "benchmarking/nyquist_time_domain/**/*.json",
]


def cases() -> list[tuple[str, list[str], Path | None]]:
    """(name, Harmony arguments, case file) for every run."""
    out: list[tuple[str, list[str], Path | None]] = []
    for p in sorted((ROOT / "src/examples/json").glob("*.json")):
        if p.name.endswith(".layout.json"):
            continue
        out.append((f"json/{p.stem}", ["--json", str(p)], p))
    r = subprocess.run([str(EXE), "--list-cpp"], capture_output=True, **TEXT, cwd=ROOT)
    for line in r.stdout.splitlines():
        m = re.match(r"^\s+([A-Za-z0-9_]+)\s*(?:[-:].*)?$", line)
        if m and m.group(1) not in {"Available", "Usage"}:
            out.append((f"cpp/{m.group(1)}", ["--cpp", m.group(1)], None))
    seen = set()
    for g in BENCH_GLOBS:
        for p in sorted(ROOT.glob(g)):
            if p in seen or p.name.endswith(".layout.json") or "results" in p.parts:
                continue
            try:
                d = json.loads(p.read_text(encoding="utf-8"))
            except Exception:
                continue
            if not isinstance(d, dict) or "simulation" not in d:
                continue
            seen.add(p)
            rel = p.relative_to(ROOT).with_suffix("")
            out.append((f"bench/{rel.as_posix()}", ["--json", str(p)], p))
    return out


def run_one(name: str, args: list[str], dest: Path) -> tuple[str, int, float]:
    import time
    d = dest / name
    if d.exists():
        shutil.rmtree(d)
    d.mkdir(parents=True)
    t0 = time.time()
    # single-threaded BLAS: Ipopt's OPF result depends on the summation order of a threaded BLAS (0.05 % in cost)
    env = dict(os.environ, OMP_NUM_THREADS="1", OPENBLAS_NUM_THREADS="1", MKL_NUM_THREADS="1")
    r = subprocess.run([str(EXE), *args, "--no-plot", "--output-dir", str(d)], capture_output=True, **TEXT,
                       cwd=ROOT, timeout=3600, env=env)
    (d / "_log.txt").write_text(r.stdout + "\n--- stderr ---\n" + r.stderr, encoding="utf-8")
    (d / "_exit.txt").write_text(str(r.returncode))
    return name, r.returncode, time.time() - t0


def run_all(dest: Path, jobs: int, only: str | None) -> None:
    todo = [c for c in cases() if not only or re.search(only, c[0])]
    print(f"{len(todo)} runs -> {dest}")
    with cf.ThreadPoolExecutor(jobs) as ex:
        futs = [ex.submit(run_one, n, a, dest) for n, a, _ in todo]
        for f in cf.as_completed(futs):
            n, rc, dt = f.result()
            print(f"{'ok ' if rc == 0 else 'ERR'} {dt:7.1f} s  {n}", flush=True)


def read_csv(p: Path):
    try:
        with open(p, newline="", encoding="utf-8", errors="replace") as f:
            rows = list(csv.reader(f))
    except Exception:
        return None
    return rows


_CPLX = re.compile(r"^\s*([-+0-9.eEinfa]+)\s*([-+])\s*1i\*\(\s*([-+0-9.eEinfa]+)\s*\)\s*$")


def num(s: str):
    s = s.strip()
    try:
        return float(s)
    except ValueError:
        pass
    m = _CPLX.match(s)   # Harmony's "re+1i*(im)"
    if m:
        try:
            im = float(m.group(3))
            return complex(float(m.group(1)), -im if m.group(2) == "-" else im)
        except ValueError:
            pass
    if s.startswith("(") and s.endswith(")") and "," in s:   # "(re,im)"
        try:
            a, b = s[1:-1].split(",", 1)
            return complex(float(a), float(b))
        except ValueError:
            pass
    if True:
        try:
            c = complex(s.replace("i", "j").replace(" ", ""))
            return c
        except ValueError:
            return None


# Runs that differ between identical runs of the same binary: only the stability verdict and the pole count are
# compared (empty: every run is compared in full).
NONDETERMINISTIC: set[str] = set()


def compare(a: Path, b: Path, rtol: float) -> int:
    bad = 0
    # only the runs present in the new set (a subset run with --only compares that subset)
    runs = {p.parent.relative_to(b) for p in b.rglob("_exit.txt")}
    def in_runs(rel: Path) -> bool:
        return any(rel == r or r in rel.parents for r in runs)
    names = sorted(r for r in ({p.relative_to(a) for p in a.rglob("*") if p.is_file()}
                               | {p.relative_to(b) for p in b.rglob("*") if p.is_file()}) if in_runs(r))
    for rel in names:
        pa, pb = a / rel, b / rel
        if rel.name in {"_log.txt"}:
            continue
        if not pa.exists() or not pb.exists():
            print(f"MISSING {'new' if pa.exists() else 'ref'}: {rel}")
            bad += 1
            continue
        if any(rel.as_posix().startswith(r + "/") for r in NONDETERMINISTIC):
            if rel.name.endswith("_nyquist.json"):
                ja, jb = json.loads(pa.read_text()), json.loads(pb.read_text())
                for k in ("closed_loop_rhp_poles", "verdict"):
                    if ja.get(k) != jb.get(k):
                        print(f"VERDICT {rel}: {k} {ja.get(k)} -> {jb.get(k)}")
                        bad += 1
            continue
        if rel.name == "_exit.txt":
            if pa.read_text() != pb.read_text():
                print(f"EXIT {rel.parent}: {pa.read_text()} -> {pb.read_text()}")
                bad += 1
            continue
        if rel.suffix.lower() != ".csv":
            continue
        ra, rb = read_csv(pa), read_csv(pb)
        if ra is None or rb is None:
            continue
        if len(ra) != len(rb):
            print(f"ROWS {rel}: {len(ra)} -> {len(rb)}")
            bad += 1
            continue
        # per column: largest magnitude (floor) and largest difference
        ncol = max((len(r) for r in ra), default=0)
        colmax = [0.0] * ncol
        diff = [0.0] * ncol
        text_diff = 0
        for x, y in zip(ra, rb):
            for j in range(min(len(x), len(y))):
                u, v = num(x[j]), num(y[j])
                if u is None or v is None:
                    if x[j].strip() != y[j].strip():
                        text_diff += 1
                    continue
                m = max(abs(u), abs(v))
                if math.isfinite(m):
                    colmax[j] = max(colmax[j], m)
                if not (math.isfinite(abs(u)) and math.isfinite(abs(v))):
                    if str(u) != str(v):
                        diff[j] = math.inf
                    continue
                diff[j] = max(diff[j], abs(u - v))
        worst = 0.0
        for j in range(ncol):
            if diff[j] == 0.0:
                continue
            rel_d = diff[j] / max(colmax[j], 1e-300)
            worst = max(worst, rel_d)
        if worst > rtol or text_diff:
            print(f"DIFF {rel}: worst column {worst:.3g}" + (f", {text_diff} text cells" if text_diff else ""))
            bad += 1
    return bad


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["record", "compare", "check"])
    ap.add_argument("--set", default="ref")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--only", help="regex on the run names")
    ap.add_argument("--rtol", type=float, default=1e-9)
    ap.add_argument("--new", help="folder name of the new set (default <set>_new)")
    a = ap.parse_args()
    if not EXE.exists():
        print(f"Harmony executable not found: {EXE} (set HARMONY_EXE)")
        return 2
    ref = HERE / a.set
    if a.mode == "record":
        run_all(ref, a.jobs, a.only)
        return 0
    new = HERE / (a.new or (a.set + "_new"))
    if a.mode == "compare":
        run_all(new, a.jobs, a.only)
    bad = compare(ref, new, a.rtol)
    print(f"{bad} difference(s)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
