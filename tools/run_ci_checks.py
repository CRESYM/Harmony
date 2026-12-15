#!/usr/bin/env python3
"""Run the checks of the CI workflows locally, the way the runners do (before a push).

    python tools/run_ci_checks.py              # C++ tests (ctest), Python tests with HARMONY_EXE, every JSON example
    python tools/run_ci_checks.py --no-ctest   # without the C++ tests
    python tools/run_ci_checks.py --gui        # also lint and build the web GUI (npm)

It mirrors .github/actions/run-ctest and .github/actions/run-scripting-tests: the Python tests run with HARMONY_EXE
set, so the tests that start Harmony are not skipped as in a plain `pytest` run. On Windows the conda environment's
Library/bin (the DLLs of Harmony) is put first on PATH when CONDA_PREFIX or --dll-dir is given.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def run(cmd: list[str], env: dict, cwd: Path = ROOT) -> bool:
    print("\n$ " + " ".join(cmd), flush=True)
    return subprocess.run(cmd, cwd=cwd, env=env).returncode == 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-dir", default="build")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--no-ctest", action="store_true")
    ap.add_argument("--gui", action="store_true", help="also run npm run lint and npm run build in gui/")
    ap.add_argument("--dll-dir", help="folder with Harmony's DLLs (Windows; default CONDA_PREFIX/Library/bin)")
    a = ap.parse_args()

    build = ROOT / a.build_dir
    exe = build / a.config / "Harmony.exe" if os.name == "nt" else build / "Harmony"
    if not exe.exists():
        print(f"Harmony not built: {exe}")
        return 2
    env = dict(os.environ, HARMONY_EXE=str(exe), MPLBACKEND="Agg")
    dll = a.dll_dir or (os.path.join(os.environ["CONDA_PREFIX"], "Library", "bin") if os.environ.get("CONDA_PREFIX") else None)
    if os.name == "nt" and dll and os.path.isdir(dll):
        env["PATH"] = dll + os.pathsep + env.get("PATH", "")

    results = []
    if not a.no_ctest:
        results.append(("C++ tests (ctest)", run(["ctest", "--test-dir", str(build), "-C", a.config, "--output-on-failure"], env)))
    results.append(("Python tests (HARMONY_EXE set)", run([sys.executable, "-m", "pytest", "bindings/python/tests", "-q"], env)))
    results.append(("JSON examples (validate and run)", run([sys.executable, "tools/run_examples.py", "--exe", str(exe)], env)))
    if a.gui:
        npm = shutil.which("npm")
        if not npm:
            results.append(("GUI (npm not found)", False))
        else:
            results.append(("GUI lint", run([npm, "run", "lint"], env, ROOT / "gui")))
            results.append(("GUI build", run([npm, "run", "build"], env, ROOT / "gui")))

    print("\n" + "\n".join(f"{'ok  ' if ok else 'FAIL'} {name}" for name, ok in results))
    return 0 if all(ok for _, ok in results) else 1


if __name__ == "__main__":
    sys.exit(main())
