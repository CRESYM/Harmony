# Chapter 13 — Scripting Harmony from Other Languages

[← HarmonyUI](12-harmony-ui.md) | [Manual index](README.md) | [Next: Web GUI →](14-web-gui.md)

---

Harmony is a C++ program, but you do not need C++ to use it. Every study can be described in a JSON file and run with the `Harmony` executable, so any language that can **write JSON, start a program and read a CSV file** can drive it. This chapter shows how, and introduces the ready-made bindings for **Python**, **MATLAB / GNU Octave** and **Julia**.

```text
 your script (Python / MATLAB / Julia / R / C# / …)
        │  1. write or edit a JSON case          (schema/harmony-input.schema.json)
        │  2. Harmony --validate case.json       (optional, nothing is simulated)
        │  3. Harmony --json case.json --set R_ohm=12 --no-plot
        ▼
   Harmony.exe ──► <working folder>/files/*.csv
        │
        │  4. read the CSV files                 (f, Y11, …, Ynn as re+1i*(im))
        ▼
 your script: plots, sweeps, optimisation, reports
```

| What | Where |
|------|-------|
| Command-line options for scripting | § 13.2 and [Chapter 11](11-command-line.md) |
| JSON Schema (machine-readable input format) | [`schema/harmony-input.schema.json`](../../schema/harmony-input.schema.json) |
| Component catalogue (types, terminals, templates) | [`schema/harmony-components.json`](../../schema/harmony-components.json) |
| Python package | [`bindings/python`](../../bindings/python) |
| MATLAB / Octave package | [`bindings/matlab`](../../bindings/matlab) |
| Julia package | [`bindings/julia/HarmonyCLI`](../../bindings/julia/HarmonyCLI) |

---

## 13.1 The contract between Harmony and your script

Every binding relies on the same four facts. If you write a binding for another language, these are the only things you need.

1. **Input** is a JSON file in the format of [Chapter 5](05-json-input.md) / [`input-file-format.md`](../input-file-format.md). Unknown keys are rejected.
2. **Running**: `Harmony --json <absolute path> --no-plot` (add `--set` options to change values, § 13.2). Exit code `0` means every computation succeeded.
3. **Output files** are written to the folder **`files/` under the working directory** of the Harmony process. Start Harmony in a fresh folder per run and every CSV in `files/` belongs to that run.
   > The `simulation.output_directory` key is accepted but not yet used by the solvers; the working directory decides where files go.
4. **Frequency-domain CSV** files (`y_matrix`, `stability_assessment`) have one row per frequency and no header:

   ```text
   f, Y11, Y12, …, Y1n, Y21, …, Ynn,
   10,0.1+1i*(0),-0.1+1i*(0),-0.1+1i*(0),0.1+1i*(0),
   ```

   Each entry is written as `re+1i*(im)` (the MATLAB complex syntax). Entries are row-major, so a row with `n²` values is an `n × n` matrix. Frequencies are log-spaced between `start` and `end`.

| Computation | File(s) written to `files/` |
|-------------|-----------------------------|
| `y_matrix` | `<component id>.csv` (one per component, or only `component_id`) |
| `stability_assessment` with `converter_id` and `location` | `<converter>_<location>.csv` (H or Zeq), `<converter>_<location>_Zin.csv`; `_yeff` is added when `"yeff": true` |
| `stability_assessment` | `harmony_linearization_op.csv` (operating points of the linearised converters) |
| `stability_assessment` (H) | `<stem>_nyquist.json`: exact generalized Nyquist count (P, N, Z, verdict, notes; §7.6); read with `json`, pass to `harmony.stability.stability_margins(H, nyquist=...)`; `harmony.nyquist_count(H, open_loop_rhp=P)` counts from H alone |
| `time_domain` / `dqsym` with `"csv_file"` | the file named in `csv_file`: header `t, state_abc1_a, state_abc1_b, state_abc1_c, …` |
| `time_domain` / `dqsym` with MMCs | `<id>_converter.csv` per MMC: header `t, Vdc, vd, vq, id, iq, idc, P, Q` (SI units; dq quantities in the converter's own frame, P and Q delivered to the AC side, `idc` = 3 × the zero-sequence arm current) |
| `time_domain` / `dqsym` with `signals_file` | the named file: header `t, <bus>_a, <bus>_b, <bus>_c, …` (bus voltages in V, DC buses `<bus>_p, <bus>_n`, element states `<id>_a …` in A or V), one row per stored step |
| `opf` with `"write_txt": true` | OPF text report |
| `opf` | `opf_exactness.csv` (exactness of the relaxation, counts of binding limits), `opf_binding_limits.csv` (binding or exceeded branch limits) |

**OPF in CSV mode** (`"case_name"`) looks for `src/data/` in the working directory or one of its parents. The bindings therefore run in `<repo>/runs/<case>_<timestamp>/` by default. If you pick your own folder outside the repository, OPF CSV cases will not find their data.

---

## 13.2 Command-line options for scripts

These options were added for scripting tools, the web GUI and CI. They work with the existing `--json` mode.

### Check a file without running it: `--validate`

```bash
./build/Harmony --validate my_case.json
# OK: /home/me/cases/my_case.json          (exit code 0)

./build/Harmony --validate broken.json
# INVALID: /home/me/cases/broken.json      (exit code 1)
# ERROR: unknown key 'colour' in component 'R1'.
```

`--validate` runs the same strict checks as `--json` (including parameter names) but builds no network and runs no computation. The converters and plants given by named blocks (`mmc`, `2lc`, `pv_plant`, `wt4_plant`, `wt3_plant`) are built and discarded, so what their constructors reject is reported too: a filter without its frequency, a loop the device does not have, inconsistent extras (`component 'c2lc': 2LC filter 'pll_voltage': butterworth3 needs f > 0.`). It is fast enough to call on every edit.

### Change values without editing the file: `--set`

```bash
# Root named parameter (creates "parameters" if needed). VALUE must be numeric.
./build/Harmony --json passives_rlc.json --set R_ohm=12 --no-plot

# Any field, addressed by a JSON pointer (RFC 6901). VALUE is parsed as JSON.
./build/Harmony --json mmc.json \
    --set /simulation/frequency_range/points=400 \
    --set /components/2/enabled=false \
    --set '/computations/1/csv_file="./files/td.csv"'
```

- `--set` is repeatable and applied **in order, before validation**, so the result is checked exactly like a file on disk.
- Pointer indices are zero-based: `/components/0` is the first component.
- A pointer value that is not valid JSON is stored as a string; strings that should be strings in JSON can be written with quotes as above.
- `--set` works with `--validate` too: `Harmony --validate case.json --set R_ohm=abc` reports the bad value without running anything.

### Time-domain waveforms to CSV: `"csv_file"`

A `time_domain` / `dqsym` computation now accepts `"csv_file"`:

```json
{ "type": "time_domain", "dt": 2e-5, "t_end": 0.1, "output_bus_ids": ["AC1"],
  "csv_file": "./files/dqsym.csv" }
```

The file has a header row (`t`, then `<group>_a`, `_b`, `_c` for each abc output group) and one row per stored time step. Relative paths are relative to the working directory.

---

## 13.3 JSON Schema and component catalogue

[`schema/harmony-input.schema.json`](../../schema/harmony-input.schema.json) is a [JSON Schema](https://json-schema.org) (draft 2020-12) of the input format. It mirrors `src/json/json_validator.cpp`: allowed keys per component type, required fields, computation options. The C++ validator remains the final authority (for example, it also checks that parameter names exist), so use `--validate` before long runs.

Uses:

- **Editor support.** Harmony rejects unknown top-level keys, so do not put `"$schema"` inside a case. Map the schema to your case folders instead, e.g. in VS Code `.vscode/settings.json`:

  ```json
  "json.schemas": [ { "fileMatch": ["src/examples/json/*.json", "cases/*.json"],
                      "url": "./schema/harmony-input.schema.json" } ]
  ```

  You then get completion, hover help and red squiggles for wrong keys while editing.

- **Validation in any language** that has a JSON Schema library (Python `jsonschema`, MATLAB File Exchange validators, Julia `JSONSchema.jl`, C# `NJsonSchema`, JavaScript `ajv`).

[`schema/harmony-components.json`](../../schema/harmony-components.json) is the **component catalogue**: for every component type it lists the category, the terminals (`1`, or `1`/`2` for two-port devices, AC/DC for the MMC), the pin rule, labels for long parameter vectors (e.g. transmission-line `values`), the loops and filters that converters and plants can switch on, and a working **template** taken from the bundled examples. The web GUI and the Python `Case.add_component()` use it. Regenerate it after changing examples or component signatures:

```bash
python tools/generate_component_catalog.py
```

---

## 13.4 Python

### Install

Nothing extra: `environment.yml` installs the package (in editable mode, from `bindings/python`) together with the other dependencies.

```bash
conda env create -f environment.yml     # new environment
conda env update -f environment.yml     # existing "harmony" environment, after pulling this change
conda activate harmony
```

Without conda: `pip install -e bindings/python[schema]` in any Python ≥ 3.9.

The package finds the executable by itself after you build Harmony: it looks at `HARMONY_EXE`, then `PATH`, then `build/Release/Harmony(.exe)`, `build/Harmony` and `build/Debug` in the repository. Set `HARMONY_EXE` only when Harmony is somewhere else:

```bash
# Windows (cmd)
set HARMONY_EXE=D:\other\Harmony.exe
# Linux / macOS
export HARMONY_EXE=$HOME/other/Harmony
```

### Run an existing case, change a parameter, read the result

```python
import harmony
import numpy as np

case = harmony.Case.load("src/examples/json/passives_rlc.json")
run = harmony.run(case, overrides={"R_ohm": 12.0})   # --set R_ohm=12.0
run.check()                                           # raises HarmonyError on failure
print(run.outputs)                                    # {'R1': Path(...), 'L1': ..., 'Zseries': ...}

y = run.result("R1")                                  # FrequencyResponse
print(y.frequency[:3])                                # Hz
print(y.entry(0, 0)[:3])                              # complex Y11 samples
print(y.magnitude_db(0, 0)[:3], y.phase_deg(0, 0)[:3])
```

### Build a case in Python

```python
case = harmony.Case.new("rlc_demo", frequency_range={"start": 10, "end": 1e4, "points": 200})
case.add_bus("B1", pins=3)
case.add_bus("B2", pins=3)
case.set_param("R_ohm", 10.0)
case.add_component("resistor", "R1", values=["R_ohm"])   # a field set to None is removed
case.connect("R1", "B1", terminal=1).connect("R1", "B2", terminal=2)
case.add_component("mmc", "MMC1")                                     # full working MMC template
case.add_computation("y_matrix", component_id="R1")

print(case.validate())          # [] — checked against the JSON Schema
ok, msg = harmony.validate(case) # authoritative check with Harmony --validate
names = harmony.state_names(case) # {'WT4': ['x0 stator current d', ...]}: indices for x<k> set-point events
case.save("cases/rlc_demo.json")
```

### Sweeps

```python
import matplotlib.pyplot as plt

for value, r in harmony.sweep("src/examples/json/passives_rlc.json", "R_ohm", [5, 10, 20]):
    y = r.check().result("R1")
    plt.semilogx(y.frequency, y.magnitude_db(0, 0), label=f"R = {value} Ω")
plt.xlabel("Frequency (Hz)"); plt.ylabel("|Y11| (dB S)"); plt.legend(); plt.show()
```

The parameter may also be a JSON pointer, e.g. `harmony.sweep(case, "/simulation/frequency_range/points", [50, 100, 200])`.

### Reading files from earlier runs

```python
res = harmony.read_result("files/MMC1_AC_Zin.csv")   # FrequencyResponse or TimeSeries
res.values.shape                                     # (n_freq, n, n)
td = harmony.read_result("runs/dqsym/files/dqsym.csv")
td.time, td.signals["state_abc1_a"]
```

### Command line

```bash
python -m harmony validate case.json --set R_ohm=12
python -m harmony run case.json --set R_ohm=12 --workdir runs/r12
python -m harmony read runs/r12/files/R1.csv
python -m harmony gui                 # web GUI, Chapter 14
python -m harmony import case39.m -o case39.json     # MATPOWER .m/.mat -> Harmony JSON
python -m harmony import grid_CGMES.zip -o grid.json # CGMES (needs: pip install pypowsybl)
```

### Importing MATPOWER and CGMES networks

`harmony.importers.import_network(path)` (and `python -m harmony import`) turns a MATPOWER case or a CGMES
model into a Harmony case built from components, with an `opf` computation:

| Source | Harmony |
|---|---|
| bus (Vmax, Vmin) | bus `ACBUS<n>` with `opf_info` |
| bus shunt Gs, Bs | elements from the bus to ground (the OPF and the dynamic studies see the same shunt): `resistor` `SHR<n>` $`V_n^2/G_s`$ for Gs > 0, `capacitor` `SHC<n>` $`B_s/(\omega_0 V_n^2)`$ for Bs > 0, `inductor` `SHL<n>` $`V_n^2/(\omega_0 |B_s|)`$ for Bs < 0. A negative Gs is not represented (warning) |
| gen + gencost | `generator` with `opf_info` (limits, c2, c1, c0; Ref on the slack bus); Pg and Qg are its `operating_point` (`P_MW`, `Q_MVAr`), and the rating `machine.S_MVA` is the larger of mBase and 1.1 × the largest limit. A unit or branch with status 0 in the source gets `"enabled": false` and is in no study; `opf_info` has no `status` |
| Pd + jQd | `load`: series R-L (Q > 0) or R-C (Q < 0) drawing that power at 1 p.u. A negative Pd (a fixed injection) is a `load_pq` with P and Q: the OPF takes it as it is, and it has no circuit model (an R-L-C load would need a negative resistance, an unstable element behind the grid inductance). The dynamic studies do not see it; a warning says so |
| branch | with charging b > 0: `pi_line` `[r Zb, x Zb/omega_0, 0, b/(omega_0 Zb), 1]` (the OPF and the dynamic studies see the same capacitance); without: `impedance` R + jX. `opf_info`: rateA/B/C, angle limits. A negative b on a line, and a b on a branch without series reactance, is not represented (warning) |
| branch with a tap ratio | `transformer_classic` (winding resistances, leakage X, magnetizing reactance 500 p.u.), same `opf_info`. The ratio t is in the windings (primary R and L times t², M times t), so the OPF and the dynamic studies read the same ratio from the element. `transformers="branch"` keeps a series impedance for ratio 1; an off-nominal ratio is always a transformer. The charging b of a transformer branch is two elements to ground, as in the pi model of the MATPOWER branch: $`b/(2t^2)`$ at the from bus (`TRB<k>F_<bus>`) and $`b/2`$ at the to bus (`TRB<k>T_<bus>`), a `capacitor` for b > 0 and an `inductor` for b < 0. A branch with a phase shift is a `transformer_real` (series impedance split over the windings, `turns_ratio` t, `phase_shift` in rad, no magnetizing branch): the same shift in the OPF and in the dynamic studies |
| MatACDC `busdc`, `branchdc`, `convdc` | DC buses `DCBUS<n>` in `DC<grid>`, `impedance` [R] (R = r Z_b / (2 pol) per pole with the pole count `mpc.pol`, or `mpc.dcpol` in the PowerModelsACDC layout), a converter station with the case's P, Q, V_dc (see below the table); the control loops follow the DC control mode (constant power, DC voltage, or DC droop with the columns `droop`, `Pdcset`, `Vdcset`: $`P = P^* + k\,(V_{dc} - V_{ref})`$, $`k = 1/(\lvert droop\rvert\, V_{dc})`$ in MW/kV), and the OPF takes its treatment of the station from them. The station transformer of the file (`rtf`, `xtf`, tap `tm`) is a `transformer_classic` `TRC<n>` from the AC bus to a converter bus `CONVBUS<n>`, the filter `bf` a `capacitor` `FLT<n>` at that bus, and the phase reactor (`rc`, `xc`) with the quadratic loss (`LossC`/3 per phase) the series impedance of the `mmc` (the arm values of the template stay, the reactor takes the rest, and the current-controller gains follow the inductance). The constant and the current-proportional loss of the file, `LossA` (MW) and `LossB` (MW/kA), are OPF data of the `mmc` (`opf_info`): the OPF has the converter loss $`a + b I + c I^2`$ of the file, and the circuit model of the MMC has the quadratic part only. A station without a phase reactor in the file keeps the series reactance of the MMC template (an MMC has arm inductances; 8 ohm, reported as a warning) and gets no resistance beyond `LossC`/3. AC voltage control (`type_ac` 2) is the `ac_voltage` loop with the target `Vtar` of the file, default gains (kp = 0.3, ki = 10 /s in per unit of the station) and a 10 ms `ac_voltage_dq` filter; a warning asks to check the gains and says that the imported machines have no governor (without one, a voltage regulator takes away the frequency support of the voltage-dependent loads, and the stability studies report a slow unstable mode). The limits of the file go to `opf_info`: `Imax`, `Vmmax`, `Vmmin`, the ranges `Pacmin`/`Pacmax` and `Qacmin`/`Qacmax` of the station, and `rateA` of a DC branch. With `station_transformers=False` (the station as one series impedance) the filter, `LossA` and `LossB` are not imported, with a warning |
| MATPOWER `dcline`, CGMES HVDC link | two `mmc` and one DC resistance (from the link losses); a CGMES link keeps its own DC voltage and resistance (from the losses when the source gives none), with a station transformer at each end when that voltage is too low for converters at the AC voltage |

Branches with r = 0 stay lossless, as in the file (reported as a warning): a lossless branch leaves an undamped 50 Hz mode and the stability verdict `marginal`, and the cone relaxation of the OPF can lose reactive power on it (`exact_ac` gives an AC-feasible point). `lossless_xr=40` gives such branches R = X/40. On a large grid Clarabel can fail with lossless branches (the automatic solver order then goes on to Ipopt, which is slower); `lossless_xr=1000` is enough for Clarabel and changes the cost by about 1e-4 (case9: 5296.69 to 5297.12 \$/h). All impedances are referred to one base voltage (`simulation.nominal_voltage`, the highest bus base kV), so the
per-unit data are kept exactly also for multi-voltage cases. Generator set-point voltages are not imported: as in a
MATPOWER OPF, bus voltages are free within [Vmin, Vmax]. CGMES is read with
[pypowsybl](https://pypi.org/project/pypowsybl/) (EQ/SSH/TP/SV in a `.zip` or as `.xml` files); CGMES has no
generator costs, so a linear cost is used. The converters take their arm, energy and control parameters from
the Harmony MMC template (the source formats have none): check ratings and gains. From CGMES only the main AC island is imported (the MATPOWER export of pypowsybl keeps one connected component): an HVDC link to an AC island with no AC line to it is skipped with a warning. LCC links are imported
as MMC links, and DC branch l and c are left out; each is reported as a warning.
Bus voltage limits missing in the source (0 and 0) become 0.9 and 1.1 pu, with a warning.
The result is returned with `.warnings` (printed by the command line).

**Converter stations.** The DC voltage of the source is kept. MatACDC `basekVdc` is the pole voltage, so a DC bus is
at `pol` × `basekVdc` pole to pole (±345 kV is 690 kV; the 2-pin resistance of a DC branch is then the conductor
resistance $`r Z_b`$ of the file for `pol` = 2), and a DC bus at another voltage than the first one has its own
voltage base (`opf_info.baseKV`). The converter sits at the converter-side AC voltage of the file (`basekVac` of
`convdc`) on its converter bus, which has that voltage as its base and the limits of the converter voltage of the
file (`Vmmax`, `Vmmin`; the file has no limit for this bus). The set-points and limits of the station (P, Q, the AC
voltage target, `Pacmax` ... `Qacmin`) are those of the `mmc` at the converter bus; in MatACDC they hold at the AC
bus, on the other side of the transformer. Where the converter-side voltage is too high for the DC voltage (a
modulation index $`2V_m/V_{dc}`$ above 1, that is a DC voltage below 1.633 times the AC voltage) the converter bus is
put at an index of 0.9 (whole kV) and the ratio of the transformer follows; the per-unit data of the file are kept.
A station that needs this and has no transformer in the source (a CGMES HVDC link, a `convdc` row with
`transformer` 0) gets a lossless one with a leakage reactance of `station_transformer_x` = 0.15 pu on the station
power (`PMAX` of a `dcline`, else its transfer, at least the base power). This reactance is an assumption, named in a
warning for each station: it draws reactive power the source model does not have.
`station_transformers=False` gives the model of before: the converter at the AC bus with transformer and reactor in
its series impedance, no filter, and a DC voltage too low for the AC voltage of the case raised to an index of
about 0.9 (10 kV steps) with the DC resistances scaled so the per-unit data are kept.

`tools/json_to_cpp_twin.py` writes the C++ twin of an imported case (buses, loads, generators, impedances, pi lines,
two-winding transformers, MMCs, type-3 wind turbines `wt3_plant`; the OPF if the case has one, the `y_matrix`
computations and the first stability study), for a case that becomes a bundled example. The twin of
`benchmarking/PSCAD/pscad_wt3/harmony/t1.json` gives the same admittance file as the JSON run, digit for digit. `tools/make_ieee14_cgmes.py` writes the CGMES files of the two IEEE 14 examples (needs pypowsybl).

**CGMES caveat.** CGMES cannot express a line between voltage levels of different nominal voltage. Exporters
compensate with negative line charging (pypowsybl's IEEE 14: -150 MVAr on the windings 7-8 and 7-9 of the
three-winding transformer), and the OPF of such a network is infeasible. Model those branches as
transformers in the source.

### API summary

| Function / class | Purpose |
|------------------|---------|
| `Case.new / load / from_json / save / copy` | Create, read and write cases |
| `Case.add_bus, add_component, connect, remove, set_param, add_computation, set_frequency_range` | Edit cases |
| `Case.validate()` | JSON Schema errors (needs `jsonschema`) |
| `harmony.validate(case, overrides)` | `Harmony --validate`, returns `(ok, message)` |
| `harmony.state_names(case)` | `Harmony --state-names`: DQsym plant state names per element, for `x<k>` events |
| `harmony.run(case, overrides, workdir, exe, plot, verbose, timeout)` | Run; returns `RunResult` (`ok`, `returncode`, `stdout`, `stderr`, `workdir`, `outputs`, `result(name)`, `results()`, `check()`) |
| `harmony.sweep(case, parameter, values, workdir, …)` | One run per value → list of `(value, RunResult)` |
| `read_result, read_frequency_csv, read_time_csv` | CSV readers → `FrequencyResponse` / `TimeSeries` |
| `component_types(), component_template(t), component_info(t)` | Component catalogue |
| `harmony.plotting.bode / nyquist / time_series / eigen_map / bars, save` | Publication figures (LaTeX math labels, Computer Modern, IEEE column widths; `.svg/.pdf/.png`) |
| `harmony.plotting.from_payload(dict)`, `render(fig, fmt)` | Same figures from a JSON description (used by the web GUI's paper-style export) |
| `harmony.benchmark.Benchmark.load(folder).execute()` | Run a `benchmark.json` manifest (Harmony vs stored references) |
| `harmony.hss.y_matrix_hss(component, freqs, periodic_input, order)`, `read_hss_csv` | Run and read `y_matrix_hss`: the device over the bands f + 2k f0 (block matrix H), its `y_matrix` and its periodic orbit |
| `harmony.hss.lifted_grid, closed_grid, series_source_scan, device_blocks` | The grid's blocks A0, C∓ over the same bands from its abc admittance; the grid with its sidebands closed by the device (`apply_park_Yclosed_order`); the grid-side and device-side admittance a series-source scan measures |
| `harmony.hss.periodic_operating_point(case, workdir)`, `sequence_phasors` | The `periodic_input` of the converters of a case solved with their grid (`periodic_operating_point`, no time-domain run); the abc phasors at f0 and 3 f0 of a dq signal with a 100 Hz component |
| `harmony.hss.abc_to_dq, fit_periodic, negative_sequence` | Mean and 100 Hz phasor of a time series (a `periodic_input` from a DQsym run) |

Figures in the Harmony style:

```python
from harmony import plotting, read_result
y = read_result("files/PV1.csv")
fig = plotting.bode([("Harmony", y)], names=["dd", "dq", "qd", "qq"], symbol="Y")
plotting.save(fig, "PV1_Y")            # PV1_Y.svg, .pdf, .png (300 dpi)
```

Benchmarks (see `benchmarking/benchmarking.md`): `python -m harmony benchmark benchmarking/PSCAD/pscad_pv`
or `python -m harmony benchmark --all benchmarking`. Set `HARMONY_USETEX=1` to typeset the figure
text with a local LaTeX installation instead of matplotlib's built-in math renderer.

Tests: `python -m pytest bindings/python/tests` (set `HARMONY_EXE` to include the tests against the real executable).

---

## 13.5 MATLAB and GNU Octave

The `+harmony` package needs no toolbox. It works in MATLAB R2019b+ and GNU Octave 7+.

```matlab
addpath('C:\Harmony\bindings\matlab')            % folder that contains +harmony
setenv('HARMONY_EXE', 'C:\Harmony\build\Release\Harmony.exe')   % if not found automatically

casePath = fullfile(harmony.repoRoot(), 'src', 'examples', 'json', 'passives_rlc.json');

[ok, msg] = harmony.validate(casePath);           % Harmony --validate
r = harmony.run(casePath, 'Set', {'R_ohm=12'});   % or 'Set', struct('R_ohm', 12)
assert(r.ok, r.output)
y = harmony.readResult(r.outputs.R1);             % y.f (F×1), y.Y (n×n×F complex)
semilogx(y.f, 20*log10(abs(squeeze(y.Y(1,1,:)))))

runs = harmony.sweep(casePath, 'R_ohm', [5 10 20]);
for k = 1:numel(runs)
    yk = harmony.readResult(runs(k).run.outputs.R1);
    fprintf('R = %g  |Y11(f1)| = %g\n', runs(k).value, abs(yk.Y(1,1,1)));
end
```

| Function | Purpose |
|----------|---------|
| `harmony.run(case, 'Set', …, 'WorkDir', …, 'Exe', …, 'Plot', …, 'Verbose', …)` | Run; returns `ok, status, output, workdir, command, outputs` |
| `harmony.validate(case, 'Set', …)` | `[ok, message]` |
| `harmony.sweep(case, param, values, …)` | Struct array with `value`, `run` |
| `harmony.readResult(csv)` | Frequency (`f`, `Y`) or time (`t`, `signals`) struct |
| `harmony.readCase(json)`, `harmony.writeCase(doc, json)` | Edit cases as structs |
| `harmony.findExe()`, `harmony.repoRoot()`, `harmony.formatOverrides()` | Helpers |

**Editing cases as structs.** `jsondecode` turns `[0.1]` into the scalar `0.1` and a one-element array of objects into a single struct; Harmony needs arrays there. `harmony.writeCase` wraps the known array keys (`values`, `buses`, `connected_buses`, …) back into arrays. For other keys store the value as a cell, e.g. `comp.my_list = {1}`. For a quick parameter change it is simpler to keep the JSON file and use `'Set'`.

A full example is in [`bindings/matlab/examples/demo_harmony.m`](../../bindings/matlab/examples/demo_harmony.m); the tests are in `bindings/matlab/tests/test_harmony.m`.

---

## 13.6 Julia

```julia
using Pkg
Pkg.develop(path = "bindings/julia/HarmonyCLI")   # once
using HarmonyCLI, JSON                             # JSON enables read_case / write_case

ENV["HARMONY_EXE"] = "/home/me/Harmony/build/Harmony"   # if not found automatically
case = joinpath(HarmonyCLI.repo_root(), "src", "examples", "json", "passives_rlc.json")

ok, msg = validate_case(case)
r = run_case(case; set = Dict("R_ohm" => 12))
y = read_result(r.outputs["R1"])                   # y.f, y.Y[i, j, k]
abs.(y.Y[1, 1, :])

for (R, run) in sweep(case, "R_ohm", [5, 10, 20])
    println(R, " => ", abs(read_result(run.outputs["R1"]).Y[1, 1, 1]))
end

doc = read_case(case); doc["parameters"]["R_ohm"] = 33
write_case(doc, "cases/rlc_33.json")
```

Tests: `julia -e 'using Pkg; Pkg.develop(path="bindings/julia/HarmonyCLI"); Pkg.test("HarmonyCLI")'`.

---

## 13.7 Any other language

The recipe is the same everywhere. Example in R:

```r
harmony <- normalizePath("build/Harmony")          # build/Release/Harmony.exe on Windows
case    <- normalizePath("src/examples/json/passives_rlc.json")
work    <- file.path(getwd(), "runs", format(Sys.time(), "%Y%m%d-%H%M%S"))
dir.create(file.path(work, "files"), recursive = TRUE)

old <- setwd(work)                                 # Harmony writes to ./files
status <- system2(harmony, c("--json", shQuote(case), "--no-plot", "--set", "R_ohm=12"))
setwd(old)
stopifnot(status == 0)

raw <- read.csv(file.path(work, "files", "R1.csv"), header = FALSE, colClasses = "character")
parse_c <- function(x) complex(real      = as.numeric(sub("\\+1i\\*\\(.*$", "", x)),
                               imaginary = as.numeric(sub("^.*\\+1i\\*\\((.*)\\)$", "\\1", x)))
f   <- as.numeric(raw[[1]])
y11 <- parse_c(raw[[2]])
```

Checklist for a new binding:

1. Write the case to a file (or keep the user's file) and pass its **absolute** path.
2. Create a fresh working folder with a `files/` subfolder and start Harmony **in that folder**.
3. Pass `--no-plot` so no plot window blocks the process.
4. Use `--set` for parameter changes instead of rewriting JSON.
5. Treat a non-zero exit code as failure and show the last lines of stderr.
6. Parse CSV entries by splitting at `+1i*(` and removing the final `)`.

---

## 13.8 Troubleshooting

| Symptom | Fix |
|---------|-----|
| `Harmony executable not found` | Build the `Harmony` target (it is looked for in `build/Release`, `build`, `build/Debug`), or set `HARMONY_EXE` to its full path. |
| Windows exit code `-1073741515` (`0xC0000135`) | Missing DLLs: start Python/MATLAB/Julia from an activated `harmony` conda prompt, or add the conda `Library\bin` folder to `PATH`. |
| `outputs` is empty | The case has no file-writing computation (`y_matrix`, `stability_assessment` with `converter_id`, `time_domain` with `csv_file`), or the run failed: check `stderr` / `output`. |
| OPF CSV case: `Cannot open file …_bus_ac.csv` | Run inside the repository (default `runs/` folder) so `src/data` is found. |
| `--set parameter 'X' must be numeric` | Root parameters are numbers; use a `/json/pointer` for other fields. |
| Run folders pile up | Delete `runs/` when you no longer need it (it is ignored by git). |

[← HarmonyUI](12-harmony-ui.md) | [Manual index](README.md) | [Next: Web GUI →](14-web-gui.md)
