"""Reference solutions with PyFlow ACDC (CITCEA-UPC; Pyomo model, solver Ipopt): the exact AC/DC problem.

    python reference/run_pyflow_acdc.py [case ...]          (from benchmarking/opf_acdc; needs pyflow-acdc, ipopt)

For every cases/<case>.m: data/<case>/pyflow_acdc.json with the generation cost and the solution of
  file     the case as given
  series   the converter station as one series impedance with the quadratic loss only (no filter, LossA = LossB = 0)
PyFlow ACDC reads a MATPOWER .mat file; the .m case is read with harmony.importers.read_matpower and saved as .mat.
"""
import json
import sys
import tempfile
from pathlib import Path

import numpy as np
import scipy.io as sio

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE.parents[1] / "bindings" / "python"))
from harmony.importers import read_matpower                          # noqa: E402

import pyflow_acdc as pyf                                            # noqa: E402
import pyomo                                                         # noqa: E402
import pyomo.environ as pyo                                          # noqa: E402

FIELDS = ("bus", "branch", "gen", "gencost", "busdc", "convdc", "branchdc")


def to_mat(mpc, variant, path):
    d = {k: np.asarray(v, float) for k, v in mpc.items() if k in FIELDS}
    d["baseMVA"] = float(mpc["baseMVA"])
    if "convdc" in d:
        d["dcpol"] = float(mpc.get("dcpol", mpc.get("pol", 2)))
        if variant == "series":
            c = d["convdc"].copy()
            c[:, 13] = 0.0          # filter
            c[:, 22:24] = 0.0       # LossA, LossB
            d["convdc"] = c
    sio.savemat(path, d)


def solve(mpc, variant, tmp):
    mat = Path(tmp) / f"{variant}.mat"
    to_mat(mpc, variant, mat)
    grid, _ = pyf.create_grid_from_mat(str(mat))
    model, _, timing, stats = pyf.optimal_pf(grid, ObjRule={"Energy_cost": 1}, solver="ipopt")
    base = float(grid.S_base)
    out = {"status": str(stats.get("termination_condition")), "solve_time_s": float(timing["solve"]),
           "objective": float(sum(pyo.value(o) for o in model.component_objects(pyo.Objective, active=True))),
           "gen": [{"bus": str(g.name), "pg_mw": float(g.PGen) * base, "qg_mvar": float(g.QGen) * base} for g in grid.Generators],
           "bus_vm_pu": [{"id": str(n.name), "vm": float(n.V)} for n in grid.nodes_AC]}
    conv = getattr(grid, "Converters_ACDC", None) or []
    if conv:
        out["converter"] = [{"id": k + 1, "p_ac_mw": float(c.P_AC) * base, "q_ac_mvar": float(c.Q_AC) * base,
                             "p_dc_mw": float(c.P_DC) * base} for k, c in enumerate(conv)]
        out["busdc_vm_pu"] = [{"id": str(n.name), "vm": float(n.V)} for n in grid.nodes_DC]
    return out


def main():
    cases = sys.argv[1:] or sorted(p.stem for p in (HERE / "cases").glob("*.m"))
    for name in cases:
        mpc = read_matpower(HERE / "cases" / f"{name}.m")
        res = {}
        with tempfile.TemporaryDirectory() as tmp:
            for variant in (("file", "series") if "convdc" in mpc else ("file",)):
                try:
                    res[variant] = solve(mpc, variant, tmp)
                except Exception as e:                                # the reference tool failed on this case
                    res[variant] = {"status": f"error: {str(e)[:300]}"}
                print(name, variant, res[variant]["status"], res[variant].get("objective"))
        res["versions"] = {"pyflow_acdc": getattr(pyf, "__version__", ""), "pyomo": pyomo.version.version}
        (HERE / "data" / name).mkdir(parents=True, exist_ok=True)
        with open(HERE / "data" / name / "pyflow_acdc.json", "w", newline="\n") as fh:
            json.dump(res, fh, indent=1)


if __name__ == "__main__":
    main()
