"""AC/DC optimal power flow: Harmony against PowerModelsACDC and PyFlow ACDC.

    python benchmarking/opf_acdc/compare_opf.py          # PYTHONPATH=bindings/python; HARMONY_EXE

Every cases/<case>.m is imported (harmony.importers) and solved by Harmony's OPF with the converter powers free
("vsc_control": false): as the cone relaxation, with the AC power flow at the dispatch ("ac_polish": true) and with the
exact AC OPF after the relaxation ("exact_ac": true). Writes results/harmony_<case>.json, results/<case>_converter_table.json
(the converter rows of the OPF: phase reactor and limits, input of the "harmony" variant of reference/run_powermodelsacdc.jl) and, with the
reference files of data/<case>/ (powermodelsacdc.json, pyflow_acdc.json), results/summary.md. Nothing is fitted.
"""
import csv
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "bindings" / "python"))
from harmony.importers import matpower_to_harmony, read_matpower   # noqa: E402
from harmony.paths import find_executable                           # noqa: E402


def rows(path):
    return list(csv.DictReader(open(path))) if path.exists() else []


def harmony(name, stage, tmp):
    """One run; stage: "" (relaxation), "ac_polish" or "exact_ac"."""
    doc = dict(matpower_to_harmony(read_matpower(HERE / "cases" / f"{name}.m")))
    for c in doc["computations"]:
        c.update({k: False for k in ("plot_result", "plot") if k in c})
        if c["type"] == "opf":
            c["vsc_control"] = False
            c["ac_polish"] = stage == "ac_polish"
            c["exact_ac"] = stage == "exact_ac"
    work = Path(tmp) / f"{name}_{stage}"
    work.mkdir()
    (work / "case.json").write_text(json.dumps(doc))
    r = subprocess.run([str(find_executable()), "--json", "case.json", "--no-plot"], cwd=work, capture_output=True,
                       text=True, errors="replace")
    f = work / "files"
    ex = {k: float(v) for k, v in (x for x in csv.reader(open(f / "opf_exactness.csv")) if len(x) == 2 and x[0] != "quantity")}
    out = {"exit_code": r.returncode, "exactness": ex,
           "gen": [{"bus": g["bus"], "grid": g["grid"], "pg_mw": float(g["pg_mw"]), "qg_mvar": float(g["qg_mvar"])} for g in rows(f / "opf_generators.csv")],
           "load_mw": sum(float(b["pd_mw"]) for b in rows(f / "opf_ac_buses.csv")),
           "converter": [{"id": int(c["opf_converter"]), "p_ac_mw": float(c["ps_mw"]), "q_ac_mvar": float(c["qs_mvar"])} for c in rows(f / "opf_converters.csv")],
           "busdc_vm_pu": [{"id": int(b["bus"]), "vm": float(b["vdc_pu"])} for b in rows(f / "opf_dc_buses.csv")],
           "messages": [ln.strip()[:300] for ln in (r.stdout + r.stderr).splitlines() if "failed" in ln]}
    # converter rows of the OPF table (log): series r, x (pu), voltage limits, current limit (pu of the system base)
    log = r.stdout.splitlines()
    k = next((i for i, ln in enumerate(log) if "=== conv_dc" in ln), None)
    table = []
    while k is not None and k + 1 < len(log) and re.match(r"\[\s*-?\d", log[k + 1].strip()):
        k += 1
        v = [float(x) for x in log[k].strip().strip("[]").split(",")]
        table.append({"dc_bus": int(v[0]), "ac_bus": int(v[1]), "r": v[11], "x": v[12], "basekVac": v[13], "LossA": v[18], "LossB": v[19],
                      "Vmmax": v[14], "Vmmin": v[15], "Imax": v[16],
                      "Pacmax": v[26], "Pacmin": v[27], "Qacmax": v[28], "Qacmin": v[29]})
    return out, table


def ref(name, tool):
    p = HERE / "data" / name / f"{tool}.json"
    return json.load(open(p)) if p.exists() else {}


def val(d, *keys):
    for k in keys:
        d = d.get(k, {}) if isinstance(d, dict) else {}
    return d if isinstance(d, (int, float)) else None


def fmt(x, digits=2):
    return "" if x is None else f"{x:.{digits}f}"


def rel(a, b):
    return "" if a is None or b is None else f"{(a - b) / b:+.1e}"


def main():
    res = HERE / "results"
    res.mkdir(exist_ok=True)
    cases = sorted(p.stem for p in (HERE / "cases").glob("*.m"))
    t1 = ["| Case | Harmony, relaxation | PowerModelsACDC, same model, relaxation | Difference | Largest converter P difference (MW) | Largest DC voltage difference (pu) |",
          "|---|---:|---:|---:|---:|---:|"]
    t2 = ["| Case | Harmony, relaxation | Harmony, AC power flow at the dispatch | Harmony, exact AC OPF | PowerModelsACDC, same model, exact | Difference of the exact optima | Relaxation gap | Loop-closure error (deg) |",
          "|---|---:|---:|---:|---:|---:|---:|---:|"]
    t3 = ["| Case | PowerModelsACDC, file | PyFlow ACDC, file | PowerModelsACDC, series | PyFlow ACDC, series | PowerModelsACDC, Harmony model | Harmony, exact AC OPF | Harmony against the file |",
          "|---|---:|---:|---:|---:|---:|---:|---:|"]
    with tempfile.TemporaryDirectory() as tmp:
        for name in cases:
            h, table = harmony(name, "", tmp)
            hp, _ = harmony(name, "ac_polish", tmp)
            he, _ = harmony(name, "exact_ac", tmp)
            ex, exp, exe = h["exactness"], hp["exactness"], he["exactness"]
            h["exact_ac"] = {"applied": bool(exe.get("exact_ac_applied")), "cost": exe.get("exact_ac_cost"),
                             "max_p_mismatch_mw": exe.get("exact_ac_max_p_mismatch_mw"),
                             "max_q_mismatch_mvar": exe.get("exact_ac_max_q_mismatch_mvar"),
                             "gen": he["gen"], "converter": he["converter"]}
            h["ac_power_flow"] = {"converged": bool(exp.get("ac_power_flow_converged")), "applied": bool(exp.get("ac_power_flow_applied")),
                                  "cost": exp.get("ac_power_flow_cost"), "thermal_limits_exceeded": exp.get("thermal_limits_exceeded"),
                                  "limit_violations": exp.get("ac_power_flow_limit_violations"),
                                  "voltage_violations": exp.get("ac_power_flow_voltage_violations")}
            with open(res / f"harmony_{name}.json", "w", newline="\n") as fh:
                json.dump(h, fh, indent=1)
            if table:
                with open(res / f"{name}_converter_table.json", "w", newline="\n") as fh:
                    json.dump(table, fh, indent=1)
            pm, pf = ref(name, "powermodelsacdc"), ref(name, "pyflow_acdc")
            same = "harmony" if table else "file"            # an AC-only case has one model
            cost = ex["relaxation_cost"]
            soc, acp = val(pm, f"{same}_soc_bfm", "objective"), val(pm, f"{same}_acp", "objective")
            pc = {c["id"]: c for c in pm.get(f"{same}_soc_bfm", {}).get("converter", [])}
            # Harmony's converter power is at the converter bus (behind the station transformer of the file)
            dp = max((abs(c["p_ac_mw"] - pc[c["id"]].get("p_conv_bus_mw", pc[c["id"]]["p_ac_mw"])) for c in h["converter"] if c["id"] in pc), default=None)
            pv = [b["vm"] for b in pm.get(f"{same}_soc_bfm", {}).get("busdc_vm_pu", [])]
            dv = max((abs(a["vm"] - b) for a, b in zip(h["busdc_vm_pu"], pv)), default=None)
            t1.append(f"| {name} | {cost:.4f} | {fmt(soc, 4)} | {rel(cost, soc)} | {fmt(dp, 4)} | {fmt(dv, 6)} |")
            ap = h["ac_power_flow"]
            polished = f"{ap['cost']:.2f}" if ap["converged"] else "not converged"
            over = [f"{int(ap[k])} {label}" for k, label in (("thermal_limits_exceeded", "thermal"), ("limit_violations", "generator"),
                                                             ("voltage_violations", "voltage")) if ap["converged"] and ap[k]]
            if over:
                polished += f" ({', '.join(over)} limit(s) exceeded)"
            exact = h["exact_ac"]["cost"] if h["exact_ac"]["applied"] else None
            t2.append(f"| {name} | {cost:.2f} | {polished} | {fmt(exact) or 'not solved'} | {fmt(acp)} | {rel(exact, acp)} | {rel(soc, acp)} | "
                      f"{ex['angle_closure_deg']:.2f} |")
            f_acp = val(pm, "file_acp", "objective")
            t3.append(f"| {name} | {fmt(f_acp)} | {fmt(val(pf, 'file', 'objective'))} | {fmt(val(pm, 'series_acp', 'objective'))} | "
                      f"{fmt(val(pf, 'series', 'objective'))} | {fmt(val(pm, 'harmony_acp', 'objective'))} | {fmt(exact) or 'not solved'} | {rel(exact, f_acp)} |")
            print(name, f"{cost:.4f}", soc, acp)
    lines = ["# AC/DC optimal power flow: Harmony against PowerModelsACDC and PyFlow ACDC", "", "Generation cost in $/h.", "",
             "## Same model, same relaxation", ""] + t1 + ["", "## Relaxation against the exact problem (same model)", ""] + t2 + \
            ["", "## Converter station model and limits (exact problem)", ""] + t3
    (res / "summary.md").write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    print("\n".join(lines))


if __name__ == "__main__":
    main()
