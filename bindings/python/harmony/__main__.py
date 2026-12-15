"""``python -m harmony`` — small command-line front end for the Python bindings.

    python -m harmony validate case.json [--set R_ohm=12]
    python -m harmony run case.json [--set R_ohm=12] [--workdir runs/a]
    python -m harmony read files/R1.csv
    python -m harmony gui [--port 8765]
    python -m harmony benchmark benchmarking/PSCAD/pscad_pv [--only pv_ydq] [--keep]
    python -m harmony benchmark --all benchmarking
"""
from __future__ import annotations

import argparse
import sys

from . import read_result, run, validate


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="python -m harmony")
    sub = parser.add_subparsers(dest="command", required=True)

    p_val = sub.add_parser("validate", help="check a case with Harmony --validate")
    p_val.add_argument("case")
    p_val.add_argument("--set", action="append", default=[], dest="overrides")
    p_val.add_argument("--exe")

    p_run = sub.add_parser("run", help="run a case and list its outputs")
    p_run.add_argument("case")
    p_run.add_argument("--set", action="append", default=[], dest="overrides")
    p_run.add_argument("--workdir")
    p_run.add_argument("--exe")
    p_run.add_argument("--opf-solver", choices=["auto", "gurobi", "clarabel", "scip", "ipopt"],
                       help="OPF solver of this run where the case names none")

    p_read = sub.add_parser("read", help="summarise a Harmony result CSV")
    p_read.add_argument("csv")

    p_gui = sub.add_parser("gui", help="start the Harmony web GUI server")
    p_gui.add_argument("--port", type=int, default=8765)
    p_gui.add_argument("--host", default="127.0.0.1")
    p_gui.add_argument("--exe")
    p_gui.add_argument("--no-browser", action="store_true")

    p_imp = sub.add_parser("import", help="convert a MATPOWER (.m/.mat) or CGMES (.zip/.xml) network to a Harmony case")
    p_imp.add_argument("network")
    p_imp.add_argument("-o", "--output", help="output JSON (default: <network>.json next to the input)")
    p_imp.add_argument("--title")
    p_imp.add_argument("--frequency", type=float, default=50.0)

    p_bench = sub.add_parser("benchmark", help="run benchmark.json manifest(s): Harmony vs references, figures, metrics")
    p_bench.add_argument("folders", nargs="*", help="folders containing benchmark.json")
    p_bench.add_argument("--all", metavar="ROOT", help="run every manifest below ROOT and write ROOT/results.md")
    p_bench.add_argument("--only", action="append", help="run only these comparisons")
    p_bench.add_argument("--keep", action="store_true", help="keep the Harmony work folders (.work/)")
    p_bench.add_argument("--exe")

    args = parser.parse_args(argv)
    if args.command == "benchmark":
        from .benchmark import Benchmark, PrivateDataMissing, run_all
        from .paths import find_executable
        exe = find_executable(args.exe) if args.exe else None
        if args.all:
            reports = run_all(args.all, exe=exe, keep=args.keep)
        else:
            try:
                reports = {f: Benchmark.load(f, exe=exe, keep=args.keep).execute(args.only) for f in args.folders}
            except PrivateDataMissing as e:
                print(e)
                return 2
        failed = [f"{k}/{n}" for k, r in reports.items() for n, m in r["comparisons"].items()
                  if "error" in m or m.get("passed") is False]
        if failed:
            print("failed or outside acceptance: " + ", ".join(failed))
        return 1 if failed else 0
    if args.command == "validate":
        ok, message = validate(args.case, overrides=args.overrides, exe=args.exe)
        print(message)
        return 0 if ok else 1
    if args.command == "run":
        result = run(args.case, overrides=args.overrides, workdir=args.workdir, exe=args.exe,
                     opf_solver=args.opf_solver)
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        print(f"\nexit code {result.returncode} in {result.seconds:.1f} s, workdir {result.workdir}")
        for name, path in result.outputs.items():
            print(f"  {name}: {path}")
        return result.returncode
    if args.command == "read":
        res = read_result(args.csv)
        if hasattr(res, "frequency"):
            print(f"{res.name}: {len(res.frequency)} frequencies "
                  f"{res.frequency[0]:g}-{res.frequency[-1]:g} Hz, {res.size}x{res.size} matrix")
        else:
            print(f"{res.name}: {len(res.time)} samples, signals: {', '.join(res.signals)}")
        return 0
    if args.command == "import":
        import json as _json
        from pathlib import Path as _Path

        from .importers import import_network

        res = import_network(args.network, title=args.title, frequency=args.frequency)
        out = _Path(args.output) if args.output else _Path(args.network).with_suffix(".json")
        out.write_text(_json.dumps(dict(res), indent=1) + "\n", encoding="utf-8")
        for w in res.warnings:
            print("warning:", w)
        print(f"wrote {out} ({len(res['buses'])} buses, {len(res['components'])} components)")
        return 0
    if args.command == "gui":
        from .server import serve

        serve(host=args.host, port=args.port, exe=args.exe, open_browser=not args.no_browser)
        return 0
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
