# PV plant admittance: Harmony and PSCAD

This benchmark compares the dq terminal admittance of a PV plant (1.0096 MW, 315 V line-to-line RMS, 50 Hz,
800 V DC link) at five operating points. Current is positive from the plant towards the grid.

## Model and measurement

The PSCAD project uses the built-in `photovoltaic_source2` component for the PV array. The boost converter, DC
link, inverter, AC filter and controls are represented by a separate 14-state averaged dq model in Fortran. The
study therefore assesses averaged terminal behaviour.

The array comprises 18 modules in series and 300 parallel strings. Each module has 54 cells, with Voc = 32.9 V,
Isc = 8.21 A, Vmpp = 26.3 V and Impp = 7.61 A, and a diode ideality factor of 1.4 per cell
(`data/v0/array_parameters.json`). Power-boost, DC-voltage, reactive-power and current control are enabled,
together with the PLL and dq decoupling. The test uses R1 = 0 and L2 = 0.

Separate d- and q-axis voltage perturbations are applied, each containing 120 integer-frequency tones between 1
and 1000 Hz at 0.02 V per tone. A third run provides the unperturbed baseline. The admittance is extracted from
the last 2 s after subtracting the baseline response (10 s runs, excitation from 6 s, window 8–10 s; step
12.5 µs, output 50 µs).

| Case | G (W/m²) | T_cell (°C) | P_ref (W) | Q_ref (var) | Data |
|---|---:|---:|---:|---:|---|
| V1 | 500 | 25 | 504 801.84 | 0 | `data/v1/` |
| V2 | 200 | 25 | 201 920.736 | 0 | `data/v2/` |
| V3 | 1000 | 50 | 858 163.128 | 0 | `data/v3/` |
| V4 | 1000 | 25 | 1 009 603.68 | +302 881.104 (capacitive) | `data/v4/` |
| V5 | 1000 | 25 | 1 009 603.68 | −302 881.104 (inductive) | `data/v5/` |

Harmony runs the same plant (`harmony/v1.json` … `v5.json`) with the array given by its
module data and `"diode_ideality": 1.4`.

## PV array

`data/v0` holds the I–V curves of the PSCAD array at 1000 W/m² and 25 °C, 1000 W/m² and 50 °C, 500 W/m² and
200 W/m² (25 °C). `compare_panel.py` evaluates Harmony's array at the same voltages:

| Condition | Max $`\lvert\Delta I\rvert/I_{sc}`$, ideality 1.4 | Max $`\lvert\Delta I\rvert/I_{sc}`$, ideality fitted (1.0) | $`P_{mpp}`$ PSCAD | $`P_{mpp}`$ Harmony (1.4 / fitted) |
|---|---:|---:|---:|---:|
| 1000 W/m², 25 °C | $`0.22\,\%`$ | $`3.9\,\%`$ | $`1080.8`$ kW | $`1080.8`$ / $`1080.8`$ kW |
| 1000 W/m², 50 °C | $`0.08\,\%`$ | $`3.3\,\%`$ | $`978.0`$ kW | $`977.9`$ / $`982.8`$ kW |
| 500 W/m², 25 °C | $`0.04\,\%`$ | $`2.7\,\%`$ | $`535.9`$ kW | $`535.8`$ / $`536.1`$ kW |
| 200 W/m², 25 °C | $`0.16\,\%`$ | $`7.1\,\%`$ | $`207.3`$ kW | $`207.3`$ / $`197.7`$ kW |

Harmony uses the ideality factor of the PSCAD array. The PV voltage at the operating point agrees within 0.04 V in
every case, and Harmony reproduces PSCAD's array from the same module data.

![PV array](results/panel_iv.svg)

## Results

The reported error is the relative Frobenius norm of the complex matrix difference,
$`\Vert Y_{\mathrm{Harmony}}-Y_{\mathrm{PSCAD}}\Vert_F/\Vert Y_{\mathrm{PSCAD}}\Vert_F`$.

| Case | Mean | Max | 1–10 Hz | 10–100 Hz | 100–500 Hz | 500–1000 Hz |
|---|---:|---:|---:|---:|---:|---:|
| V1 | $`0.021\,\%`$ | $`0.247\,\%`$ at 197 Hz | $`0.033\,\%`$ | $`0.026\,\%`$ | $`0.015\,\%`$ | $`0.001\,\%`$ |
| V2 | $`0.024\,\%`$ | $`0.149\,\%`$ at 1 Hz | $`0.077\,\%`$ | $`0.028\,\%`$ | $`0.005\,\%`$ | $`0.001\,\%`$ |
| V3 | $`0.019\,\%`$ | $`0.104\,\%`$ at 51 Hz | $`0.026\,\%`$ | $`0.026\,\%`$ | $`0.006\,\%`$ | $`0.002\,\%`$ |
| V4 | $`0.020\,\%`$ | $`0.110\,\%`$ at 51 Hz | $`0.024\,\%`$ | $`0.027\,\%`$ | $`0.009\,\%`$ | $`0.001\,\%`$ |
| V5 | $`0.020\,\%`$ | $`0.110\,\%`$ at 51 Hz | $`0.025\,\%`$ | $`0.027\,\%`$ | $`0.009\,\%`$ | $`0.001\,\%`$ |

All five pass the acceptance (mean 0.5 %, max 1 %). No model parameters were adjusted to match the admittance.

![V1](results/overlay_Y_v1.svg)
![V2](results/overlay_Y_v2.svg)
![V3](results/overlay_Y_v3.svg)
![V4](results/overlay_Y_v4.svg)
![V5](results/overlay_Y_v5.svg)

Magnitude is expressed as `20 log10(|Y| / 1 S)` in dB, and phase in degrees. Generated CSV files contain complex
admittances in siemens.

## Reproducing the comparison

From the repository root, with a built Harmony:

```bash
python -m harmony benchmark benchmarking/PSCAD/pscad_pv     # PYTHONPATH=bindings/python
```

`benchmark.json` runs the production executable on `harmony/v1.json` … `v5.json` at the 120 PSCAD frequencies
and compares them with `data/v*/pscad_Y.csv`. It writes
`results/overlay_Y*.svg|pdf`, `results/metrics.json` and `results/summary.md`. `python compare_panel.py` draws
the array check (`results/panel_iv.svg|pdf`, `results/panel_metrics.json`; set `PV_ARRAY_CURVE` to the built
`tools/pv_array_curve.cpp` to recompute Harmony's curves). No separate compilation of the
PV sources is needed any more.

`data/v<k>/pscad_Y.csv` is extracted from the recorded PSCAD runs (`axis0.npz` baseline, `axis1.npz` d-axis and
`axis2.npz` q-axis excitation) by `python make_reference.py v<k>`, with the window from its `setup.json`.

## Repeating the PSCAD simulations

Open `pscad/HarmonyPV_Plant.pscx` in licensed PSCAD 5.1 with GFortran 13.2.
Keep `pv_plant_averaged.f90` beside the project file. With PSCAD running and
its Python Automation Library installed:

```powershell
python benchmarking/PSCAD/pscad_pv/run_pscad.py           # new data/v<k>/axis*.npz
python benchmarking/PSCAD/pscad_pv/make_reference.py v1   # new data/v1/pscad_Y.csv (each v<k>)
python -m harmony benchmark benchmarking/PSCAD/pscad_pv
```
