"""PV array check: PSCAD photovoltaic_source2 panel curves (data/v0/panel_*.csv) against Harmony's PV array.

Harmony's curves are evaluated at the PSCAD voltages by tools/pv_array_curve.cpp, once with the diode ideality
factor of the PSCAD array (1.4, plant value diode_ideality) and once with the factor fitted to the datasheet
(diode_ideality absent; the fit chooses 1.0). With PV_ARRAY_CURVE set to the built driver the curves are
recomputed; otherwise the stored results/panel/harmony_*.csv are used.
Writes results/panel_iv.svg|pdf and results/panel_metrics.json.

    python benchmarking/PSCAD/pscad_pv/compare_panel.py      # PYTHONPATH=bindings/python
"""
import json
import os
import subprocess
from pathlib import Path

import numpy as np

from harmony import plotting

BASE = Path(__file__).resolve().parent
CASES = [("G1000_T25", 1000, 25), ("G1000_T50", 1000, 50), ("G500_T25", 500, 25), ("G200_T25", 200, 25)]
VARIANTS = [("ideality1.4", "1.4", "Harmony, diode ideality 1.4 (as PSCAD)"),
            ("fitted", "0", "Harmony, ideality fitted to the datasheet (1.0)")]
exe = os.environ.get("PV_ARRAY_CURVE")
out = BASE / "results" / "panel"
out.mkdir(parents=True, exist_ok=True)


def read(p):
    d = np.genfromtxt(p, delimiter=",", skip_header=1)
    return d[1:, 0], d[1:, 1]          # first PSCAD row (V = 0, I = 0) is the start of the sweep, not a point


metrics = {}
plt = plotting._plt()
with plotting.style():
    fig, ax = plt.subplots(2, 4, figsize=(14, 6.4), sharex="col")
    for j, (name, G, T) in enumerate(CASES):
        src = BASE / "data" / "v0" / f"panel_{name}.csv"
        V, Ip = read(src)
        Isc = Ip[0]
        a_i, a_p = ax[0, j], ax[1, j]
        a_i.plot(V, Ip / 1e3, **{**plotting.series_style(1), "linewidth": 2.4}, label="PSCAD", zorder=2)
        a_p.plot(V, V * Ip / 1e6, **{**plotting.series_style(1), "linewidth": 2.4}, zorder=2)
        metrics[name] = {"G_W_m2": G, "T_cell_C": T, "PSCAD_Pmpp_kW": float(np.max(V * Ip) / 1e3),
                         "PSCAD_Vmpp_V": float(V[np.argmax(V * Ip)])}
        for k, (tag, n, label) in enumerate(VARIANTS):
            f = out / f"harmony_{name}_{tag}.csv"
            if exe:
                subprocess.run([exe, str(G), str(T), str(src), str(f), n], check=True, capture_output=True)
            Vh, Ih = read(f)
            e = np.abs(Ih - Ip)
            metrics[name][tag] = {"max_abs_diff_A": float(np.nanmax(e)), "max_abs_diff_pct_Isc": float(100 * np.nanmax(e) / Isc),
                                  "Pmpp_kW": float(np.nanmax(Vh * Ih) / 1e3), "Vmpp_V": float(Vh[np.nanargmax(Vh * Ih)])}
            st = {**plotting.series_style(0 if k == 0 else 2), "linewidth": 1.2}
            if k == 1:
                st["linestyle"] = "--"
            a_i.plot(Vh, Ih / 1e3, **st, label=label, zorder=3)
            a_p.plot(Vh, Vh * Ih / 1e6, **st, zorder=3)
        a_i.set_title(f"{G} W/m$^2$, {T} $^\\circ$C")
        a_p.set_xlabel("$V$ (V)")
        for a in (a_i, a_p):
            a.grid(True, alpha=0.4)
    ax[0, 0].set_ylabel("$I$ (kA)")
    ax[1, 0].set_ylabel("$P$ (MW)")
    h, lb = ax[0, 0].get_legend_handles_labels()
    fig.legend(h, lb, loc="lower center", ncol=3, frameon=False)
    fig.suptitle("PV array (18 $\\times$ 300 modules, 54 cells), PSCAD Source 2 model: Harmony vs PSCAD")
    fig.tight_layout(rect=(0, 0.05, 1, 1))
    plotting.save(fig, BASE / "results" / "panel_iv", ("svg", "pdf"))
json.dump(metrics, open(BASE / "results" / "panel_metrics.json", "w"), indent=1)
for name, m in metrics.items():
    print(name, {t: round(m[t]["max_abs_diff_pct_Isc"], 3) for t, _, _ in VARIANTS}, "Pmpp PSCAD %.1f kW, Harmony %.1f / %.1f kW"
          % (m["PSCAD_Pmpp_kW"], m["ideality1.4"]["Pmpp_kW"], m["fitted"]["Pmpp_kW"]))
