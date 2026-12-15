#!/usr/bin/env python3
"""Stand-in for the Harmony executable used by the binding tests.

Supports --validate and --json with --set / --no-plot. For --json it writes
files/<component_id>.csv for each y_matrix computation (R = parameter R_ohm or 10)
in Harmony's re+1i*(im) format, and records the received arguments.
"""
import json
import sys
from pathlib import Path


def main(argv):
    if "--list-solvers" in argv:
        print("OPF solvers in this build: clarabel scip")
        return 0
    mode, target, sets = None, None, []
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg in ("--json", "--validate"):
            mode, target = arg, argv[i + 1]
            i += 2
            continue
        if arg == "--set":
            sets.append(argv[i + 1])
            i += 2
            continue
        i += 1
    doc = json.loads(Path(target).read_text())
    if mode == "--json":
        # Solver logs on Windows are in the console code page, not UTF-8 (cp1252 0x80, 0xb5).
        sys.stdout.flush()
        sys.stdout.buffer.write(b"solver log: 0.5 \xb5s \x80\n")
        sys.stdout.buffer.flush()
    for expr in sets:
        key, value = expr.split("=", 1)
        if key.startswith("/"):
            node = doc
            parts = key.strip("/").split("/")
            for p in parts[:-1]:
                node = node[int(p)] if isinstance(node, list) else node[p]
            node[parts[-1]] = json.loads(value)
        else:
            doc.setdefault("parameters", {})[key] = float(value)
    if mode == "--validate":
        if "buses" not in doc:
            print("INVALID: missing buses", file=sys.stderr)
            return 1
        print(f"OK: {target}")
        return 0
    Path("files").mkdir(exist_ok=True)
    Path("files/args.json").write_text(json.dumps({"sets": sets}))
    r = doc.get("parameters", {}).get("R_ohm", 10.0)
    fr = doc["simulation"].get("frequency_range", {"start": 1, "end": 100, "points": 3})
    n = fr.get("points", 3)
    for calc in doc.get("computations", []):
        if calc["type"] == "y_matrix":
            cid = calc.get("component_id", "all")
            with open(f"files/{cid}.csv", "w") as fh:
                for k in range(n):
                    f = fr["start"] * (fr["end"] / fr["start"]) ** (k / (n - 1))
                    y = 1.0 / r
                    fh.write(f"{f},{y}+1i*(0),{-y}+1i*(0),{-y}+1i*(0),{y}+1i*(0),\n")
        if calc["type"] == "time_domain" and "csv_file" in calc:
            with open(calc["csv_file"], "w") as fh:
                fh.write("t,state_abc1_a,state_abc1_b,state_abc1_c\n0,1,0,-1\n0.001,0.5,0.5,-1\n")
    print("Simulation finished.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
