# Chapter 9 — Examples Catalog

[← Certificates](08-certificates.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Troubleshooting →](10-troubleshooting.md)

---

All examples are declared in `src/examples/Examples.h`. **Run from the terminal** or **HarmonyUI**:

```bash
conda activate harmony

# Graphical launcher (dropdown lists all C++ and JSON examples)
HarmonyUI

# CLI
Harmony --list-cpp
Harmony --cpp <name> [--no-plot] [--verbose]
Harmony --list-json
Harmony --json src/examples/json/<file>.json
```

See [`../running-harmony.md`](../running-harmony.md), [Chapter 12 — HarmonyUI](12-harmony-ui.md), and [Chapter 11](11-command-line.md). Example names drop the `example_` prefix (`example_MMC` → `--cpp mmc`).

In **HarmonyUI**, OPF examples appear in a group at the top of each dropdown. Check **Plot** before **Run** to view charts in the **Plots** tab.

Most plotting examples accept `bool plotting_enabled = true`. Use `--no-plot` in CI or headless environments.

---

## 9.1 Component demonstrations

| Example | `--cpp` name | File |
|---------|--------------|------|
| `example_constructors()` | `constructors` | `example_constructors.cpp` |
| `example_transformer()` | `transformer` | `example_transformer.cpp` |
| `example_generator()` | `generator` | `example_generator.cpp` |
| `example_cable()` | `cable` | `example_cable.cpp` |
| `example_OHL()` | `ohl` | `example_OHL.cpp` |
| `example_MMC()` | `mmc` | `example_MMC.cpp` |
| `example_WT_type_3()` | `wt_type_3` | `example_WT_type_3.cpp` |
| `example_WT4_plant()` | `wt4_plant` | `example_WT4_plant.cpp` |
| `example_WT4_plant_pscad()` | `wt4_plant_pscad` | `example_WT4_plant_pscad.cpp` |
| `example_2LC()` | `2lc` | `example_2LC.cpp` |
| `example_2LC_LCL()` | `2lc_lcl` | `example_2LC_LCL.cpp` |
| `example_PV_plant()` | `pv_plant` | `example_PV_plant.cpp` |
| `example_visuals()` | `visuals` | `example_visuals.cpp` |

---

## 9.2 Solver examples — OPF

The C++ examples `point2point_case` and `stability_check` explicitly use
MISOCP; other bundled OPF examples use the default SOCP model. See
[Model selection: SOCP and MISOCP](07-analysis-workflows.md#model-selection-socp-and-misocp)
for the C++ argument and formulation differences.

| Example | `--cpp` name | File | Description |
|---------|--------------|------|-------------|
| `example_OPF_single_area()` | `opf_single_area` | `example_OPF_single_area.cpp` | Single-area hybrid OPF |
| `example_OPF_double_area()` | `opf_double_area` | `example_OPF_double_area.cpp` | Double-area hybrid OPF |
| `example_OPF_all_components()` | `opf_all_components` | `example_OPF_all_components.cpp` | OPF with every passive element, a 2LC and an MMC, DC hub bus with DC loads |
| `example_OPF_csv()` | `opf_csv` | `example_OPF_csv.cpp` | OPF from CSV data |
| `example_OPF_csv_1()` | `opf_csv_1` | `example_OPF_csv_1.cpp` | Variant CSV OPF |
| `example_point2point_case()` | `point2point_case` | `example_point2point_case.cpp` | Point-to-point HVDC-style case; MISOCP |
| `example_OPF_PV()` | `opf_pv` | `example_OPF_PV.cpp` | OPF with PV plant |
| `example_OPF_WT()` | `opf_wt` | `example_OPF_WT.cpp` | OPF with wind plant |

**Requires:** an OPF solver in the build ([OPF solvers](07-analysis-workflows.md#opf-solvers)), CSV files in `src/data/`.

---

## 9.3 Solver examples — DQsym

| Example | `--cpp` name | File | Description |
|---------|--------------|------|-------------|
| `example_DQsym_math_operations()` | `dqsym_math_operations` | `example_DQsym_math_operations.cpp` | Core math validation |
| `example_DQsym_RLC()` | `dqsym_rlc` | `example_DQsym_RLC.cpp` | Simple RLC circuit |
| `example_DQsym_Simple_MMC()` | `dqsym_simple_mmc` | `example_DQsym_Simple_MMC.cpp` | Simplified MMC |
| `example_DQsym_DSSS2()` | `dqsym_dsss2` | `example_DQsym_DSSS2.cpp` | Switching / DSSS demo |
| `example_DQsym_MMC_controlled()` | *(not in CLI yet)* | `example_DQsym_MMC_controlled.cpp` | MMC with controls |
| `example_DQsym_validation()` | *(header only)* | — | Validation routines |

---

## 9.4 Solver examples — state-space and stability

| Example | `--cpp` name | File | Description |
|---------|--------------|------|-------------|
| `example_state_space()` | `state_space` | `example_state_space.cpp` | Form A,B,C,D for RLC network |
| `example_stability_check()` | `stability_check` | `example_stability_check.cpp` | **Full AC–DC hybrid stability study**; MISOCP initialization |
| `example_dqsym_p2p_hvdc()` | `dqsym_p2p_hvdc` | `example_json_counterparts.cpp` | Point-to-point MMC-HVDC link in DQsym with a power ramp (no Gurobi) |
| `example_dqsym_cable_wideband()` | `dqsym_cable_wideband` | `example_json_counterparts.cpp` | Cable energisation with the wideband line model (`Cable::setLineModel(true, 5000)`) |
| `example_gfl_gfm_share()` | `gfl_gfm_share` | `example_gfl_gfm_share.cpp` | GFL–GFM interaction: maximum share of grid-following generation by a stability scan (no Gurobi) |
| `example_sg_pss_tuning()` | `sg_pss_tuning` | `example_sg_pss_tuning.cpp` | PSS tuning on a single machine infinite bus: scan of the PSS gain for 10 % damping (no Gurobi) |
| `example_admittance_parameters()` | `admittance_parameters` | `example_admittance_parameters.cpp` | Equivalent admittance utilities |

---

## 9.5 How to switch examples

From the **repository root** with `(harmony)` active:

```bash
conda activate harmony

# Windows
build\Release\Harmony.exe --list-cpp
build\Release\Harmony.exe --cpp stability_check
build\Release\Harmony.exe --cpp mmc --no-plot

# Linux / macOS
./build/Harmony --list-cpp
./build/Harmony --cpp stability_check
```

CLI names drop the `example_` prefix (`example_stability_check` → `stability_check`). See [`../running-harmony.md`](../running-harmony.md).

---

## 9.6 JSON examples and their C++ twins

Every JSON case in `src/examples/json/` has a C++ example with the same name that builds the same
network with the same data and computations, so `Harmony --json src/examples/json/<name>.json` and
`Harmony --cpp <name>` write the same result files (checked by the `ExamplePairing` test and, for the
non-OPF cases, file by file). `<name>.layout.json` next to a case is its web-GUI diagram layout.
C++-only demos of APIs without a JSON computation: `dqsym_math_operations`, `dqsym_rlc`, `dqsym_dsss2`,
`dqsym_mmc_controlled`, `mmc_gfm`, `admittance_parameters`, `pv_ydq_compare`, `pll_test`, `visuals`,
`certificate_figures`.

| JSON file | `--cpp` name | Contents |
|-----------|--------------|----------|
| `cable.json` | `cable` | Underground/aerial cable Y-matrix |
| `constructors.json` | `constructors` | Transmission line Y-matrix sweep |
| `dqsym_line_load.json` | `dqsym_line_load` | DQsym time-domain run of a 100 km three-phase line (lumped T-section ladder, automatic sections) feeding an R-L load; the load current ma… |
| `dqsym_cable_wideband.json` | `dqsym_cable_wideband` | DQsym energisation of a 100 km DC cable into 300 Ω with the wideband line model (`"line_model": "wideband"`): frequency-dependent series impedance fitted with a passive real-pole model; fit written to `cable_wideband_fit.csv` (shown as a card in the web GUI) |
| `dqsym_mmc.json` | `dqsym_mmc` | MMC with AC/DC sources, DQsym run to 4 s, waveforms (DQsym_MMC_SigmaDelta.csv) and the MMC linearised at t = 4 s |
| `dqsym_pv_plant.json` | `dqsym_pv_plant` | DQsym time-domain run of the PSCAD-aligned PV plant (nonlinear dq model, current injection) on a 315 V source behind a short R-L line, st… |
| `dqsym_transformer_load.json` | `dqsym_transformer_load` | DQsym time-domain run of AC source -> line inductor -> Y-Y real transformer (a = 2) -> series R-L load |
| `generator.json` | `generator` | Generator Y-parameter sweep |
| `mmc.json` | `mmc` | MMC1 (P control, 100 kV peak phase on 240 kV DC) and MMC2 (Vdc/Q control, 345 kV line-to-line on 640 kV DC); Y(f) of both from 1 Hz to 1 kHz and eigenvalues/participation factors |
| `mmc_named_params.json` | `mmc_named_params` | MMC example (example_MMC.cpp) with named parameters |
| `mmc_unbalanced_rlc.json` | `mmc_unbalanced_rlc` | One MMC with DC source, AC source, and 3-phase R-L-C (phase-c R unbalance) |
| `ohl.json` | `ohl` | Overhead line Y-matrix sweep |
| `opf_ac.json` | `opf_ac` | AC-only OPF on the CSV case SLO9 |
| `opf_csv.json` | `opf_csv` | Hybrid OPF via solve_opf(ac5, mtdc3) from src/data CSV cases |
| `opf_csv_1.json` | `opf_csv_1` | CSV cases ac9ac14 (AC) and mtdc3slack_a (DC), VSC control on |
| `opf_double_area.json` | `opf_double_area` | Two AC areas connected by a DC grid, built from components (JSON equivalent of example_OPF_double_area) |
| `opf_all_components.json` | `opf_all_components` | OPF with every passive element (shunt capacitor; series resistor, inductor and closed switch; open switch left out), an MMC and a 2LC (DC voltage), and a DC hub bus without converter with a constant-power and a resistive DC load |
| `opf_ieee39.json` | `opf_ieee39` | AC-only OPF on the IEEE 39-bus CSV case |
| `opf_ieee39_hvdc.json` | `opf_ieee39_hvdc` | IEEE 39-bus New England system with a 10-terminal HVDC grid (pglib-opf-hvdc case39_10) — solve_opf(ieee39hvdc, ieee39hvdc) from src/data… |
| `opf_ieee9.json` | `opf_ieee9` | AC-only OPF on the IEEE 9-bus CSV case |
| `opf_ieee9_hvdc.json` | `opf_ieee9_hvdc` | IEEE 9-bus (MATPOWER case9) with two point-to-point HVDC links — solve_opf(ieee9, hvdc2ptp) from src/data CSV cases |
| `opf_pv.json` | `opf_pv` | AC/DC OPF with a 690 V PV plant behind a unit transformer (`ideal_transformer`), grid equivalents in both AC areas (JSON equivalent of example_OPF_PV) |
| `opf_rts24_hvdc.json` | `opf_rts24_hvdc` | RTS-24 with an HVDC overlay (CSV cases) |
| `opf_single_area.json` | `opf_single_area` | Single-area AC/DC OPF: five AC buses with generators and loads, a three-terminal DC grid with MMCs (JSON equivalent of example_OPF_single… |
| `opf_slo.json` | `opf_slo` | AC OPF of the SLO 9-bus system built from components (JSON equivalent of example_OPF_SLO) |
| `ieee14_cgmes.json` | `ieee14_cgmes` | IEEE 14-bus network imported from CGMES (`python -m harmony import`; the CGMES files are written by `tools/make_ieee14_cgmes.py`, limits as MATPOWER case14, linear cost 1 per MWh for every unit): AC OPF and system stability (`marginal`: the mode at s = 0 of a network without a source) |
| `ieee118.json` | `ieee118` | IEEE 118-bus network (MATPOWER case118, 54 generators, imported with `python -m harmony import`): AC OPF (\$129468.55/h, the SOCP bound of MATPOWER's \$129660.69/h) and the exact Nyquist count of the whole network (`marginal`; about 3 min on one core, the points run in parallel) |
| `ieee14_hvdc_cgmes.json` | `ieee14_hvdc_cgmes` | The same network with a 30 MW VSC link from bus 2 to bus 5 (250 kV DC and 26.9 Ω, both kept by the import), imported as two MMCs and a DC resistance: AC-DC OPF and system stability |
| `opf_wt.json` | `opf_wt` | AC/DC OPF with a park of two 690 V type-4 wind turbines behind a unit transformer (`units`, `ideal_transformer`), grid equivalents in both AC areas (JSON equivalent of example_OPF_WT) |
| `passives_rlc.json` | `passives_rlc` | RLC passives network derived from example_constructors / basic element demos |
| `point2point_case.json` | `point2point_case` | Point-to-point HVDC link between two AC systems, MISOCP OPF (JSON equivalent of example_point2point_case) |
| `pv_plant.json` | `pv_plant` | PSCAD 5.1 Source 2 datasheet PV array with ideal averaged plant, 315 V, 50 Hz |
| `dqsym_p2p_hvdc.json` | `dqsym_p2p_hvdc` | DQsym run of a point-to-point MMC-HVDC link (800 MW, ±320 kV, 100 km cable; MMC1 P/Q, MMC2 Vdc/Q, PLLs, arm energy and circulating current control): steady-state start at the operating point, then a P ramp 800 → 400 MW (`setpoint_events`) |
| `gfl_gfm_share.json` | `gfl_gfm_share` | GFL–GFM interaction: a synchronous generator (grid forming; ST1A, TGOV1) and a grid-following PV plant (1 MW units, PLL) behind a 0.12 H line supply a 1000 MW island. System cut at 50 % share (network view), then a `stability_scan` of the GFL share 30–95 % (PV units up, machine rating and dispatch down): boundary 75.8 %, where the 1.6 Hz PV–machine mode crosses into the right half-plane (§7.6, *Stability scan*) |
| `sg_pss_tuning.json` | `sg_pss_tuning` | Single machine infinite bus: 100 MVA hydro unit (ST1A without transient gain reduction, HYGOV, PSS1A) at 90 MW behind a 1.0 pu line. Without the PSS the 0.74 Hz mode is unstable (Z = 2, damping −7 %); device cut at Ks = 10 (critical mode 0.62 Hz, 8.9 %), then a `stability_scan` of Ks 0–40 with the criterion damping ≥ 10 %: smallest gain 10.9 |
| `stability_check.json` | `stability_check` | Same network, OPF, and stability plots as the C++ example |
| `state_space.json` | `state_space` | AC source, R and C; network state-space model with bus 1 as output, A..D written to files/state_space_*.csv |
| `transformer.json` | `transformer` | The four real-transformer connections (Y-Y, Y-Δ, Δ-Y, Δ-Δ) with the same data; Y(f) from 10 Hz to 10 kHz (1000 points) |
| `wt3_plant.json` | `wt3_plant` | PSCAD average type-3 turbine, 2 MW, 2.5 MVA, 33 kV, 60 Hz, 11 m/s |
| `wt4_plant.json` | `wt4_plant` | PSCAD type-4 plant, 2.14 MVA, 690 V, 50 Hz, 11 m/s, 1200 V DC |
| `wt4_plant_pscad.json` | `wt4_plant_pscad` | The MHI PSCAD type-4 example (`Type4_Ave_Nov_2018`: 2 MVA, 690 V, 60 Hz, 1.45 kV DC) at 11 m/s, 2 MW, with its control structure and values on both sides: grid side (terminal-current loop, 360/600 Hz high-reject filters, PQ meter, one-cycle RMS meter, DC lead-lag, modulation with the DC voltage) and machine side (`msc_mode` 1: stator-voltage PLL, d axis power, q axis machine voltage, machine-side filter), salient machine with damper windings; matches the PSCAD scans to 4 % (`benchmarking/PSCAD/pscad_wt4`); named blocks `plant`, `controllers`, `filters` |
| `2lc.json` | `2lc` | Two-level VSC, 70 MW / 20 Mvar import, 640 kV DC: PLL, P and Q loops, current loop, 200 µs delay; named blocks `converter`, `controllers` |
| `2lc_lcl.json` | `2lc_lcl` | Two-level VSC with the extras: EPRI generic PV inverter unit (0.25 MVA, 650 V, 60 Hz), LCL filter and damping branch, 120 Hz Butterworth measurement filters, P–f droop, C_f compensation; matches PSCAD in `benchmarking/PSCAD/pscad_2lc_gfl` |

Run with:

```bash
Harmony --json src/examples/json/mmc.json --no-plot
Harmony --json src/examples/json/stability_check.json --no-plot
Harmony --json src/examples/json/dqsym_mmc.json --no-plot
Harmony --json src/examples/json/opf_csv.json --no-plot
Harmony --list-json
```

CSV OPF reads `src/data/` relative to the repo (auto-detected from the working directory). Built-network OPF/stability cases use components in the JSON file.

---

## 9.7 CI coverage

GitHub Actions workflows on Windows, Linux, and macOS:

- **`windows_build_and_test.yml`**, **`linux_build_and_test.yml`**, **`macos_build_and_test.yml`** — build **Harmony**, **HarmonyUI**, and `testharmony`, then run unit tests and bundled C++ examples via `ctest`

HarmonyUI is compile-tested on all three platforms; example tests use the CLI with `--no-plot` (no GUI on headless runners).

---

## 9.8 Suggested example by user goal

| Goal | Start with |
|------|------------|
| Interactive exploration | **HarmonyUI** → pick example → **Run** ([Chapter 12](12-harmony-ui.md)) |
| Learn network assembly | `--cpp constructors`, `--cpp state_space` |
| Understand MMC | `--cpp mmc` |
| Full hybrid stability | `--cpp stability_check` |
| OPF from files | `--cpp opf_csv` |
| Time-domain transients | `--cpp dqsym_rlc` → `--cpp dqsym_simple_mmc` |
| RES integration | `--cpp pv_plant`, `--cpp opf_pv` |
| Lines and cables | `--cpp cable`, `--cpp ohl` |

[← Certificates](08-certificates.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Troubleshooting →](10-troubleshooting.md)
