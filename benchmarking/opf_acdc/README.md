# AC/DC optimal power flow: Harmony versus PowerModelsACDC and PyFlow ACDC

Harmony's OPF (second-order cone relaxation, solver Clarabel, and the exact AC OPF after it, solver Ipopt) against
two open AC/DC OPF tools on seven MATPOWER / MatACDC cases:

- **PowerModelsACDC** 0.10.2 (KU Leuven; Julia, PowerModels 0.21.7, Ipopt): the exact AC problem (`ACPPowerModel`)
  and the cone relaxations (`SOCBFPowerModel`, `SOCWRPowerModel`);
- **PyFlow ACDC** 0.6.12 (CITCEA-UPC; Python, Pyomo 6.11.0, Ipopt 3.14.19): the exact AC problem.

| Case | AC buses | DC buses | Converters | Source |
|---|---:|---:|---:|---|
| `case9` | 9 | 0 | 0 | MATPOWER |
| `case9_acdc` | 9 | 3 | 3 | MATPOWER `case9` with a three-terminal DC grid |
| `case5_acdc` | 5 | 3 | 3 | PowerModelsACDC test data |
| `case39_acdc` | 39 | 10 | 10 | PowerModelsACDC test data |
| `case24_3zones_acdc` | 50 | 7 | 7 | PowerModelsACDC test data (three AC grids) |
| `case300` | 300 | 0 | 0 | MATPOWER (IEEE 300-bus test case; 411 branches, 69 generators) |
| `case2869pegase` | 2869 | 0 | 0 | MATPOWER (PEGASE, part of the European network; 4582 branches, 510 generators) |

`cases/SOURCES.md` gives the origin and the license of the case files.

## Setup

Harmony: every case is imported with `harmony.importers` and solved by the `opf` computation with

- the default import: branches with r = 0 stay lossless (`lossless_xr=40` would give them R = X/40 for the
  dynamic studies, which adds 0.44 MW of losses and 10.9 $/h on `case9`);
- the default import of a converter station (`station_transformers=True`): the station transformer of the file is
  an element between the AC bus and a converter bus, the filter a capacitor at that bus, the phase reactor the series
  impedance of the MMC, and the converter loss a + b I + c I² that of the file (a and b as OPF data of the MMC, c as
  a resistance of `LossC`/3 per phase); the DC voltage is that of the file (pole to pole), and converter buses and DC buses have
  their own voltage base in the OPF (`case24_3zones_acdc`: the AC grid on 230 kV, converter buses at 138 and 345 kV,
  DC grids at 300 and 600 kV);
- `"vsc_control": false` in the `opf` computation: the converter powers are variables of the OPF, as in the two
  reference tools. With the default (`true`) the converters hold the set points of the file.

Three runs per case: the relaxation, the relaxation with the AC power flow at the dispatch (`"ac_polish": true`) and
the relaxation with the exact AC OPF after it (`"exact_ac": true`).

The import now carries the whole station of the file, so Harmony solves the file itself. What is left between
Harmony's model and the file: the quadratic loss coefficient is taken by the direction of the set point of the file
(`LossCrec` or `LossCinv`, their mean at a set point of zero; PowerModelsACDC uses `LossCinv` for both directions),
and a station without a phase reactor in the file (`case24_3zones_acdc`, `case39_acdc`) keeps the series reactance of
the MMC template (8 ohm), because an MMC has arm inductances; no resistance is added there. The reference tools
therefore solve three versions of each case:

| Version | Converter station | Limits |
|---|---|---|
| `file` | as in the file: transformer, filter, phase reactor, losses a + b I + c I² | as in the file |
| `series` | one series impedance (`rtf + rc`, `xtf + xc`) and the quadratic loss; no filter, `LossA` = `LossB` = 0 | as in the file |
| `harmony` | transformer, filter, `LossA` and `LossB` of the file; phase reactor from the converter rows of Harmony's OPF table (`results/<case>_converter_table.json`), with `LossC`/3 in its resistance, taken by the direction of the set point (where the file has no reactor: the series reactance of the MMC template) | Harmony's, which the import takes from the file: converter current limit `Imax`, converter voltage `Vmmin` to `Vmmax`, P and Q range of the converter, DC branch rating |

The converter bus of the import has the voltage limits of the converter voltage of the file (`Vmmin`, `Vmmax`):
the file has no limit for it, and PowerModelsACDC bounds its filter-bus voltage more widely still. With the limits of
the AC bus on it (0.95 to 1.05 pu in `case24_3zones_acdc`) that case is $`2\times 10^{-5}`$ above PowerModelsACDC.

`case300` has eight negative loads (321.8 MW of injection in total). The import keeps them as `load_pq` elements
(fixed P and Q in the OPF), so Harmony solves the file as it is; PowerModels gives 719725.10 on it, the MATPOWER
optimum.

`case2869pegase` is the large case: 180 negative loads (6497.6 MW of injection) as `load_pq`, 136 branches with
r = 0, 4582 branch ratings, and four generators with a reactive range of ±Inf (PowerModels refuses an infinite
bound, so the reference script replaces it by ±10⁴ pu). Harmony needs about half a minute for the relaxation and
two minutes for the exact stage on it, with a peak memory of 0.24 GB.

The next size, MATPOWER `case9241pegase` (9241 buses, 16049 branches; not in this folder), marks the limit: the
relaxation takes 2 to 3 min and Clarabel ends short of its tolerances (315514.88), and the exact stage needs 11 min
(550 Ipopt iterations, about 1.2 s each on 141 000 variables), so `"time_limit"` has to be raised above its default
of 600 s. Its point is AC-feasible ($`10^{-8}`$ MW and Mvar) at 315947.12, which is $`1.1\times 10^{-4}`$ above the
exact optimum of PowerModels (315913.26, 2 min). Peak memory 0.7 GB. Most of the iterations go into closing the
distance between the relaxed point and an AC point (the relaxed products c_ij, s_ij belong to no single set of
angles); the stage starts from products that fit its starting voltages, which took 15 min down to 11 min on this
case and changes nothing on the smaller ones. The time of the 2869-bus case is that of the solvers (Clarabel 13 s,
Ipopt 36 s of a 52 s run).

    python benchmarking/opf_acdc/compare_opf.py                              # Harmony, converter tables, summary
    julia --project=benchmarking/opf_acdc/reference benchmarking/opf_acdc/reference/run_powermodelsacdc.jl
    python benchmarking/opf_acdc/reference/run_pyflow_acdc.py                # needs pyflow-acdc and ipopt

The reference results are stored in `data/<case>/powermodelsacdc.json` and `data/<case>/pyflow_acdc.json`;
`compare_opf.py` alone reruns Harmony and rewrites `results/summary.md`. The `harmony` version needs the converter
tables, so the order for a full rerun is `compare_opf.py`, the two reference scripts, `compare_opf.py`.
Nothing is fitted.

## Results (generation cost in $/h)

### Same model, same relaxation

Harmony against the cone relaxation (`soc_bfm`) of PowerModelsACDC on the `harmony` version (`case9`: the file).
PowerModels is the reference of the three AC-only cases.

| Case | Harmony | PowerModelsACDC | Relative difference | Largest converter P difference |
|---|---:|---:|---:|---:|
| `case9` | 5296.6661 | 5296.6661 | $`6.8\times 10^{-10}`$ | |
| `case9_acdc` | 5357.7707 | 5357.7705 | $`3.8\times 10^{-8}`$ | 0.0014 MW |
| `case5_acdc` | 183.7632 | 183.7632 | $`9.2\times 10^{-9}`$ | 0.0002 MW |
| `case39_acdc` | 41961.8356 | 41961.8323 | $`7.8\times 10^{-8}`$ | 186.7 MW |
| `case24_3zones_acdc` | 150088.4397 | 150088.4063 | $`2.2\times 10^{-7}`$ | 0.0002 MW |
| `case300` | 718654.3770 | 718654.2909 | $`1.2\times 10^{-7}`$ | |
| `case2869pegase` | 133880.0253 | 133879.0940 | $`7.0\times 10^{-6}`$ | |

On `case2869pegase` the two cone relaxations of PowerModels differ from each other by $`5.3\times 10^{-6}`$ (`soc_wr`
133879.8029), and Clarabel reaches its tolerances there only in its second attempt.

The converter powers are compared at the converter bus (PowerModelsACDC: the power into the phase reactor).
In `case39_acdc` the two solvers return different converter powers at the same cost: the relaxed optimum is not
unique there (ten converters on a meshed DC grid, with the cone relaxation loose on the converter currents).

### Relaxation against the exact problem

Same model (`harmony` version). The relaxation cost is a lower bound; Harmony reports when it is not exact
(loop-closure error of the angles). It can then replace the AC point by an AC power flow at the dispatch
(`"ac_polish": true`), which does not hold the limits, or solve the exact AC OPF from the relaxed point
(`"exact_ac": true`), which does.

| Case | Harmony, relaxation | PowerModelsACDC, exact | Gap | Loop-closure error | Harmony, AC power flow at the dispatch |
|---|---:|---:|---:|---:|---|
| `case9` | 5296.67 | 5296.69 | 0.0004 % | 0.30° | 5296.48, 2 voltage limits exceeded |
| `case9_acdc` | 5357.77 | 5357.85 | 0.0014 % | 0.54° | 5357.63, 2 voltage limits exceeded |
| `case5_acdc` | 183.76 | 194.14 | 5.3 % | 3.72° | 183.35, 1 thermal limit exceeded |
| `case39_acdc` | 41961.84 | 41968.89 | 0.017 % | 2.77° | 41966.15, 1 generator and 9 voltage limits exceeded |
| `case24_3zones_acdc` | 150088.44 | 150159.08 | 0.047 % | 3.37° | 150143.09, 1 generator and 1 voltage limit exceeded |
| `case300` | 718654.38 | 719725.10 | 0.15 % | 14.83° | 719737.69, 1 generator and 12 voltage limits exceeded |
| `case2869pegase` | 133880.03 | 133999.29 | 0.089 % | 12.35° | 133974.40, 5 thermal and 111 voltage limits exceeded |

In `case5_acdc` a 100 MVA branch limit binds; the relaxation satisfies it in the relaxed variables only, and the AC
power flow at that dispatch exceeds it. The cone relaxations of PowerModelsACDC have the same gap on this case
(183.76 against 194.14).

### Exact AC OPF

Harmony's exact AC OPF after the relaxation against the exact problem (`acp`) of PowerModelsACDC, same model. The
largest power-flow mismatch of Harmony's point is below $`10^{-8}`$ MW and Mvar in every case.

| Case | Harmony, exact AC OPF | PowerModelsACDC, exact | Relative difference |
|---|---:|---:|---:|
| `case9` | 5296.69 | 5296.69 | $`3.3\times 10^{-10}`$ |
| `case9_acdc` | 5357.85 | 5357.85 | $`3.8\times 10^{-8}`$ |
| `case5_acdc` | 194.14 | 194.14 | $`6.1\times 10^{-8}`$ |
| `case39_acdc` | 41968.90 | 41968.89 | $`7.4\times 10^{-8}`$ |
| `case24_3zones_acdc` | 150159.11 | 150159.08 | $`2.3\times 10^{-7}`$ |
| `case300` | 719725.19 | 719725.10 | $`1.2\times 10^{-7}`$ |
| `case2869pegase` | 133999.29 | 133999.29 | $`2.7\times 10^{-8}`$ |

Ipopt ends the PowerModelsACDC run of `case39_acdc` with a numerical error at the value shown.

`case5_acdc` was 0.05 $/h above PowerModelsACDC before (187.26 against 187.21, with the station as one series
impedance and the quadratic loss only). The cause was the bound $`w_{ij} \ge 0`$ on the loss of
a DC branch, which the exact stage had kept: there $`w_{ij} = (V_i - V_j)^2 / z_{ij}`$, so the bound is a wall for the
interior-point method at $`V_i = V_j`$, and the flow of DC branch 1-3 could not change the direction it has in the
relaxed point (the solve ended with zero flow on it). The exact stage now leaves this bound out.

### Converter station model and limits

Exact AC problem of the reference tools and of Harmony; last column: Harmony's exact AC OPF against PowerModelsACDC
on the file as given.

| Case | PowerModelsACDC, `file` | PyFlow ACDC, `file` | PowerModelsACDC, `series` | PyFlow ACDC, `series` | PowerModelsACDC, `harmony` | Harmony, exact AC OPF | Harmony against the file |
|---|---:|---:|---:|---:|---:|---:|---:|
| `case9` | 5296.69 | 5296.69 | | | | 5296.69 | $`3.3\times 10^{-10}`$ |
| `case9_acdc` | 5358.06 | 5353.67 | 5272.88 | 5272.03 | 5357.85 | 5357.85 | $`-4.0\times 10^{-5}`$ |
| `case5_acdc` | 194.14 | 194.00 | 187.21 | 187.54 | 194.14 | 194.14 | $`1.1\times 10^{-7}`$ |
| `case39_acdc` | 41968.88 | 42000.21 | 41804.21 | 41848.50 | 41968.89 | 41968.90 | $`3.9\times 10^{-7}`$ |
| `case24_3zones_acdc` | 150228.15 | 150154.53 | 149559.42 | 149589.41 | 150159.08 | 150159.11 | $`-4.6\times 10^{-4}`$ |
| `case300` | 719725.10 | 719725.10 | | | | 719725.19 | $`1.2\times 10^{-7}`$ |
| `case2869pegase` | 133999.29 | 133999.25 | | | | 133999.29 | $`2.7\times 10^{-8}`$ |

- Ipopt ends the `file` run of `case39_acdc` in PowerModelsACDC with a numerical error at the value shown.
- The two reference tools differ from each other by up to 0.17 % on the same data.
- `file` to `series` (0.4 to 3.6 %): the constant and the current-proportional converter loss and the filter. The
  import had this model before the station of the file was imported in full.
- Harmony against the file: equal on `case5_acdc` and `case39_acdc` (their stations have the same loss coefficient
  in both directions). On `case9_acdc` and `case24_3zones_acdc` the file has different coefficients for rectifier
  and inverter operation; Harmony takes the one of the direction of the set point, PowerModelsACDC the inverter one
  for both, which is the larger. In `case24_3zones_acdc`, whose stations have no phase reactor, Harmony also has the
  series reactance of the MMC template (8 ohm) at the converter. PyFlow ACDC is at 150154.53 on that file,
  $`3\times 10^{-5}`$ from Harmony.
- The limits are the same: the import carries the converter and DC branch limits of the file (in
  `case24_3zones_acdc` 200 MW per converter and 100 MW per DC branch, both binding).

## Found with this benchmark

- The importer read the pole count of the DC grid only under its MatACDC name `mpc.pol`. The PowerModelsACDC layout
  names it `mpc.dcpol`; such files were imported as monopolar, with twice the DC resistance. Both names are read now.
