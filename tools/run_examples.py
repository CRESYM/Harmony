#!/usr/bin/env python3
"""Validate and run every JSON example (CI helper, also handy before a commit).

    python tools/run_examples.py --exe build/Release/Harmony.exe
    python tools/run_examples.py --exe build/Harmony --no-opf        # build without an OPF solver
    python tools/run_examples.py --exe build/Harmony --opf-solver scip   # all OPFs with one solver

Each example is checked with ``Harmony --validate`` and then run with ``--no-plot`` in a temporary
output folder. A run fails on a non-zero exit code or on a "[WARN] Computation ... failed" line.
``--no-opf`` drops the OPF / power-flow computations and sets ``skip_opf`` on the studies that
would start one, so the rest of the example still runs. Exit code 1 if anything failed.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OPF_TYPES = {"opf", "power_flow"}
OPF_STARTERS = {"stability_assessment", "stability_assesment", "certificate", "eigen_analysis"}


def find_exe() -> Path | None:
    env = os.environ.get("HARMONY_EXE")
    if env:
        return Path(env)
    for rel in ("build/Release/Harmony.exe", "build/Harmony", "build/Release/Harmony", "build/Harmony.exe"):
        if (ROOT / rel).exists():
            return ROOT / rel
    return None


def without_opf(doc: dict) -> dict:
    out = dict(doc)
    comps = []
    for c in doc.get("computations", []):
        kind = str(c.get("type", "")).lower()
        if kind in OPF_TYPES:
            continue
        if kind in OPF_STARTERS:
            c = dict(c, skip_opf=True)
        comps.append(c)
    out["computations"] = comps
    return out


# Harmony writes UTF-8 (e.g. "×" in the OPF tables). With text=True alone Python decodes with the
# locale code page (cp1252 on Windows CI); an undecodable byte kills the reader thread and leaves
# stdout = None (TypeError on "+"). Decode as UTF-8 and replace what does not decode.
TEXT = {"text": True, "encoding": "utf-8", "errors": "replace"}

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", type=Path, default=None, help="Harmony executable (default: HARMONY_EXE or build/)")
    ap.add_argument("--examples", type=Path, default=ROOT / "src" / "examples" / "json")
    ap.add_argument("--no-opf", action="store_true", help="skip OPF computations (build without an OPF solver)")
    ap.add_argument("--opf-solver", default=None, help="OPF solver for every example: gurobi, clarabel, scip, ipopt")
    ap.add_argument("--only", nargs="*", default=None, help="example names (without .json)")
    ap.add_argument("--timeout", type=float, default=900.0, help="seconds per example")
    ap.add_argument("--validate-only", action="store_true")
    args = ap.parse_args()

    exe = args.exe or find_exe()
    if exe is None or not Path(exe).exists():
        print("Harmony executable not found; pass --exe or set HARMONY_EXE", file=sys.stderr)
        return 2
    exe = Path(exe).resolve()

    files = sorted(p for p in args.examples.glob("*.json") if not p.name.endswith(".layout.json"))
    if args.only:
        files = [p for p in files if p.stem in set(args.only)]
    if not files:
        print("no examples found", file=sys.stderr)
        return 2

    failed: list[tuple[str, str]] = []
    work = Path(tempfile.mkdtemp(prefix="harmony_examples_"))
    try:
        for path in files:
            name = path.stem
            v = subprocess.run([str(exe), "--validate", str(path)], cwd=ROOT, capture_output=True, **TEXT)
            if v.returncode != 0:
                failed.append((name, "validate: " + ((v.stdout or "") + (v.stderr or "")).strip().splitlines()[-1][:200]))
                print(f"FAIL  {name:32s} validation")
                continue
            if args.validate_only:
                print(f"ok    {name:32s} valid")
                continue
            run_file = path
            if args.no_opf:
                doc = without_opf(json.loads(path.read_text(encoding="utf-8")))
                if not doc["computations"]:
                    print(f"skip  {name:32s} only OPF computations")
                    continue
                # keep the example folder as working reference for relative data paths
                run_file = path.with_name(f"_ci_{name}.json")
                run_file.write_text(json.dumps(doc), encoding="utf-8")
            out_dir = work / name
            t0 = time.time()
            try:
                r = subprocess.run([str(exe), "--json", str(run_file), "--no-plot", "--output-dir", str(out_dir)]
                                   + (["--opf-solver", args.opf_solver] if args.opf_solver else []),
                                   cwd=ROOT, capture_output=True, timeout=args.timeout, **TEXT)
                log = (r.stdout or "") + (r.stderr or "")
                bad = [ln for ln in log.splitlines() if "[WARN] Computation" in ln and "failed" in ln]
                if r.returncode != 0 or bad:
                    reason = bad[0] if bad else (log.strip().splitlines() or ["no output"])[-1]
                    failed.append((name, f"exit {r.returncode}: {reason[:240]}"))
                    print(f"FAIL  {name:32s} {time.time() - t0:6.1f} s")
                else:
                    print(f"ok    {name:32s} {time.time() - t0:6.1f} s")
            except subprocess.TimeoutExpired:
                failed.append((name, f"timeout after {args.timeout:.0f} s"))
                print(f"FAIL  {name:32s} timeout")
            finally:
                if run_file != path:
                    run_file.unlink(missing_ok=True)
                shutil.rmtree(out_dir, ignore_errors=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)

    print(f"\n{len(files) - len(failed)} of {len(files)} examples passed")
    for name, why in failed:
        print(f"  {name}: {why}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
