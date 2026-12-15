"""Network of a CSV-backed OPF case (src/data/<case>_*.csv) as OPF-style tables, for the web GUI.

A case whose OPF reads MATPOWER/MatACDC CSV files has no buses or components in its JSON; the GUI draws its
network from these tables before the run, with the same view as the OPF solution (flows zero, voltages and
powers at their set-points). The column layouts are those of Harmony's OPF reader
(src/Solver/OPF/Powerflow_network_params.cpp):

  <case>_bus_ac.csv     bus_i, type, Pd, Qd, Gs, Bs, area, Vm, Va, baseKV, zone, Vmax, Vmin[, grid]
  <case>_branch_ac.csv  fbus, tbus, r, x, b, rateA, rateB, rateC, ratio, angle, status, angmin, angmax[, grid]
  <case>_gen_ac.csv     bus, Pg, Qg, Qmax, Qmin, Vg, mBase, status, Pmax, Pmin, ... [, grid] (last column)
  <case>_res_ac.csv     bus, Presmax, Sresmax, ... [, grid] (last column)
  <case>_bus_dc.csv     bus_i, type, Pd, Qd, Gs, Bs, area, Vm, Va, baseKV, zone, Vmax, Vmin
  <case>_branch_dc.csv  fbus, tbus, r, ...
  <case>_conv_dc.csv    busdc_i, busac_i, gridac, type_dc, type_ac, P_g, Q_g, Vtar, ...
"""
from __future__ import annotations

import csv
from pathlib import Path


def _rows(path: Path) -> list[list[float]]:
    if not path.is_file():
        return []
    out = []
    with path.open(newline="", encoding="utf-8") as fh:
        for row in csv.reader(fh):
            vals = [c.strip() for c in row if c.strip() != ""]
            if not vals:
                continue
            try:
                out.append([float(v) for v in vals])
            except ValueError:
                continue   # a header line or text
    return out


def _table(name: str, columns: dict) -> dict:
    return {"name": name, "kind": name, "columns": columns}


def _num(v: float):
    return int(v) if float(v).is_integer() else v


def csv_case_tables(data_dir: Path, ac_case: str | None, dc_case: str | None) -> dict:
    """OPF-style tables (opf_ac_buses, opf_ac_branches, opf_generators, opf_dc_buses, opf_dc_branches,
    opf_converters) of the CSV case files in @p data_dir. Missing files give no table."""
    tables: dict[str, dict] = {}
    if ac_case:
        bus = _rows(data_dir / f"{ac_case}_bus_ac.csv")
        br = _rows(data_dir / f"{ac_case}_branch_ac.csv")
        gen = _rows(data_dir / f"{ac_case}_gen_ac.csv")
        res = _rows(data_dir / f"{ac_case}_res_ac.csv")
        grid_of = lambda r, n: _num(r[n]) if len(r) > n else 1   # optional grid column
        if gen:
            cols = {k: [] for k in ("grid", "bus", "pg_mw", "qg_mvar", "pmax_mw", "pmin_mw", "qmax_mvar", "qmin_mvar")}
            for r in gen:
                if len(r) > 7 and r[7] <= 0:   # out of service
                    continue
                cols["grid"].append(_num(r[-1]) if len(r) > 21 else 1)
                cols["bus"].append(_num(r[0]))
                cols["pg_mw"].append(r[1]); cols["qg_mvar"].append(r[2])
                cols["pmax_mw"].append(r[8] if len(r) > 8 else 0.0); cols["pmin_mw"].append(r[9] if len(r) > 9 else 0.0)
                cols["qmax_mvar"].append(r[3]); cols["qmin_mvar"].append(r[4])
            tables["opf_generators"] = _table("opf_generators", cols)
        if bus:
            gsum: dict[tuple, list[float]] = {}
            g = tables.get("opf_generators", {}).get("columns")
            if g:
                for i, b in enumerate(g["bus"]):
                    s = gsum.setdefault((g["grid"][i], b), [0.0, 0.0])
                    s[0] += g["pg_mw"][i]; s[1] += g["qg_mvar"][i]
            rsum: dict[tuple, float] = {}
            for r in res:
                key = (_num(r[-1]) if len(r) > 3 else 1, _num(r[0]))
                rsum[key] = rsum.get(key, 0.0) + (r[1] if len(r) > 1 else 0.0)
            cols = {k: [] for k in ("grid", "bus", "vm_pu", "va_deg", "pd_mw", "qd_mvar", "pg_mw", "qg_mvar",
                                    "vmin_pu", "vmax_pu", "has_res", "pres_mw", "qres_mvar")}
            for r in bus:
                key = (grid_of(r, 13), _num(r[0]))
                pg, qg = gsum.get(key, [0.0, 0.0])
                cols["grid"].append(key[0]); cols["bus"].append(key[1])
                cols["vm_pu"].append(r[7]); cols["va_deg"].append(r[8])
                cols["pd_mw"].append(r[2]); cols["qd_mvar"].append(r[3])
                cols["pg_mw"].append(pg); cols["qg_mvar"].append(qg)
                cols["vmax_pu"].append(r[11]); cols["vmin_pu"].append(r[12])
                cols["has_res"].append(1 if key in rsum else 0)
                cols["pres_mw"].append(rsum.get(key, 0.0)); cols["qres_mvar"].append(0.0)
            tables["opf_ac_buses"] = _table("opf_ac_buses", cols)
        if br:
            cols = {k: [] for k in ("grid", "from", "to", "p_mw", "q_mvar", "s_mva", "r_pu", "x_pu")}
            for r in br:
                if len(r) > 10 and r[10] <= 0:   # out of service
                    continue
                cols["grid"].append(grid_of(r, 13)); cols["from"].append(_num(r[0])); cols["to"].append(_num(r[1]))
                cols["p_mw"].append(0.0); cols["q_mvar"].append(0.0); cols["s_mva"].append(0.0)
                cols["r_pu"].append(r[2]); cols["x_pu"].append(r[3])
            tables["opf_ac_branches"] = _table("opf_ac_branches", cols)
    if dc_case:
        bus = _rows(data_dir / f"{dc_case}_bus_dc.csv")
        br = _rows(data_dir / f"{dc_case}_branch_dc.csv")
        conv = _rows(data_dir / f"{dc_case}_conv_dc.csv")
        if bus:
            cols = {k: [] for k in ("bus", "vdc_pu", "vmin_pu", "vmax_pu")}
            for r in bus:
                cols["bus"].append(_num(r[0])); cols["vdc_pu"].append(r[7])
                cols["vmax_pu"].append(r[11]); cols["vmin_pu"].append(r[12])
            tables["opf_dc_buses"] = _table("opf_dc_buses", cols)
        if br:
            cols = {k: [] for k in ("from", "to", "p_mw", "r_pu")}
            for r in br:
                if len(r) > 10 and r[10] <= 0:
                    continue
                cols["from"].append(_num(r[0])); cols["to"].append(_num(r[1]))
                cols["p_mw"].append(0.0); cols["r_pu"].append(r[2])
            tables["opf_dc_branches"] = _table("opf_dc_branches", cols)
        if conv:
            cols = {k: [] for k in ("dc_bus", "ac_bus", "grid", "ps_mw", "qs_mvar")}
            for r in conv:
                cols["dc_bus"].append(_num(r[0])); cols["ac_bus"].append(_num(r[1])); cols["grid"].append(_num(r[2]))
                cols["ps_mw"].append(r[5]); cols["qs_mvar"].append(r[6])
            tables["opf_converters"] = _table("opf_converters", cols)
    return tables
