# Station linearised about its periodic operating point: Harmony versus PSCAD

On an unbalanced grid the station's operating point is periodic: the negative-sequence fundamental is a 100 Hz
component of its dq terminal voltage. Linearised about that orbit, the station couples the dq frequency $`f`$ with
$`f \mp 100`$ Hz itself (`y_matrix_hss`: block matrix $`H(f)`$ over the bands $`f + 100k`$ Hz, $`|k| \le K`$), next to
the coupling of the grid (blocks $`A_0`$, $`C_\mp`$). `stability_assessment` with `periodic_linearisation` uses both.
The cases and the PSCAD data are those of [`../pscad_unbalanced`](../pscad_unbalanced) (Cases D and E: CIGRE B4 station
C1, $`-640`$ MW at the valve side, on the 250 km line; E with a series capacitor, phase c bypassed). Nothing is fitted.

```
pscad_unbalanced_hss/
  compare_hss.py   scans, PLL boundaries, timing -> results/metrics_hss.json, summary_hss.md, hss_grid.*, hss_station.*
  results/         dqsym_e2_phasors.json: E2 in DQsym with the phasors at f, |f - 100|, f + 100 Hz (compare_hss.py --dqsym)
```

The functions shared with other scripts are in `bindings/python/harmony/hss.py` (`y_matrix_hss`,
`periodic_operating_point`, `lifted_grid`, `closed_grid`, `series_source_scan`, `device_blocks`, `fit_periodic`).

## Run

```bash
python benchmarking/PSCAD/pscad_unbalanced_hss/compare_hss.py              # PYTHONPATH=bindings/python, HARMONY_EXE; about 80 min
python benchmarking/PSCAD/pscad_unbalanced_hss/compare_hss.py scans        # one section: scans (2 min), boundaries (70 min), timing (10 min)
python benchmarking/PSCAD/pscad_unbalanced_hss/compare_hss.py --dqsym      # also the DQsym scan of E2 (25 runs of 3.5 s at 10 µs)
```

## Model

| Part | Source |
|---|---|
| Periodic input of the station (100 Hz phasor of its terminal voltage), solved | `periodic_operating_point`: the station's harmonic balance against the abc network of its AC area at 50 and 150 Hz with the source, the mean voltage at the station's operating point; no time-domain run |
| Periodic input of the station, from DQsym | DQsym run of the case from its steady state, 0.3 s at 10 µs, least squares over the last 60 ms |
| Periodic orbit of the station | harmonic balance, 17 instants per 10 ms period |
| $`H(f)`$: periodic $`A, B, C, D`$ along the orbit, harmonics to $`\pm 4`$ | `y_matrix_hss`, order $`K = 1`$ and 2 |
| Grid over the same bands | abc admittances of `../pscad_unbalanced/harmony/grid_elements.json` |
| Scan with a series source at $`f`$ (DLIA) | `series_source_scan`: grid voltage $`V_g`$ and station voltage $`V`$ differ at $`f`$, the two are connected on the sidebands; grid side $`-I V_g^{-1}`$, station side $`I V^{-1}`$ |
| PLL boundaries | `stability_assessment`, location system, generalized Nyquist count of the system over the bands; `periodic_input` per gain |

Models compared: $`A_0`$; $`Y_{\mathrm{eff}}`$; closed (the sidebands closed by the station's `y_matrix`; equal to
`periodic_linearisation` without a periodic input); periodic with the input from DQsym (order 1 and 2); periodic
with the solved operating point (order 1); DQsym (time domain).

## Acceptance

Errors: relative Frobenius norm against PSCAD, median / max (points).

| Check | Reference and acceptance | Harmony | |
|---|---|---|---|
| Station coupling block $`D_-(f)`$, E2, 15–40 Hz | PSCAD-identified; median 20 %, same sign and trend | 9.5 % / 13.9 % (18); magnitude ratio 0.96–0.99, phase within 2°; $`D_+`$ 15.4 % / 20.5 % | met |
| Station negative-sequence impedance at 50 Hz, E2 | 42.9 Ω (PSCAD), within 5 % | 43.1 Ω (+0.5 %); DQsym 44.0 Ω | met |
| Solved operating point, E2: negative-sequence current and voltage | PSCAD 148.9 A, 6388 V; within 5 % | 148.9 A, 6420 V (+0.5 %); DQsym 143.6 A, 6312 V | met |
| E2 grid side, 25–38 Hz | PSCAD in operation; at most 2 × DQsym's error | periodic 0.9 % / 1.4 % (13); closed 15.2 % / 25.2 %; DQsym 3.4 % / 5.5 % (6) | met |
| E2 grid side, other frequencies | not worse than closed | periodic 0.4 % / 3.9 % (36); closed 0.6 % / 7.1 % | met |
| D-S1 grid side | not worse than closed | periodic 0.1 % / 1.6 % (49); closed 0.4 % / 1.6 % | met |
| D-S3 grid side | not worse than closed | periodic 0.1 % / 1.6 % (49); closed 0.4 % / 1.6 % | met |
| E2 grid side with the solved operating point, 25–38 Hz | as with the input from DQsym (0.005) | 0.8 % / 1.9 % (13) | met |
| D-S1, D-S3 grid side with the solved operating point | as with the input from DQsym | 0.1 % / 1.6 % (49) | met |
| PLL boundary D1 | PSCAD 0.3536–0.4205; within one 3 % gain step | 0.415–0.42 (solved and DQsym input) | met |
| PLL boundary D2 | PSCAD 0.4024–0.42 | 0.395–0.40 (solved and DQsym input) | met |
| PLL boundary D3 | PSCAD 0.4787–0.50 | 0.495–0.50 (solved and DQsym input) | met |
| Balanced grid (transposed line), PLL sweep, 41 gains | verdict independent of the option | boundary 0.3991–0.4227 with the option on (solved, DQsym input) and off | met |

## Periodic operating point

$`V_{neg}`$ in % of the valve voltage, $`I_{neg}`$ in A peak. Solved: `periodic_operating_point`. DQsym input: the
station's harmonic balance at the voltage of the DQsym run.

| Scan | PLL Gp | $`V_{neg}`$: solved / DQsym | $`I_{neg}`$: solved / DQsym input / DQsym | Solved input against DQsym's | Factor on the source | Iterations: grid / orbit | $`\lVert A_m\rVert / \lVert A_0\rVert`$, $`m = 1..4`$ |
|---|---:|---:|---:|---:|---:|---:|---|
| E2 | 75 | 3.61 / 3.55 | 148.9 / 146.4 / 143.6 | 2.7 % | 1.0004 | 3 / 12 | 4.7e-2, 2.0e-4, 1.4e-6, 2.0e-8 |
| D-S1 | 75 | 2.95 / 2.89 | 119.1 / 116.6 / 114.8 | 3.2 % | 1.0000 | 3 / 11 | 3.4e-2, 1.1e-4, 6.4e-7, 7.9e-9 |
| D-S3 | 106 | 3.02 / 2.96 | 122.2 / 119.9 / 117.7 | 3.1 % | 1.0000 | 3 / 9 | 3.5e-2, 1.2e-4, 7.0e-7, 8.5e-9 |
| D-S2 (transposed) | 75 | 0.00 / 0.00 | 0.0 / 0.0 / 0.0 | – | 1.0002 | 1 / 8 | 2.7e-7, 1.1e-14, 1.2e-17, 3.9e-17 |

E2 in PSCAD: 148.9 A (grid-bus value × 400/220), 42.9 Ω. E2 solved: 43.1 Ω; positive-sequence 150 Hz voltage 630 V.
The factor on the source is the complex factor that makes the grid carry the station's mean current at its
operating point (1: the source of the case and the operating point agree).

## Grid seen from the valve side

![Grid side](results/hss_grid.svg)

| Scan | Band (Hz) | $`A_0`$ | $`Y_{\mathrm{eff}}`$ | closed | periodic, order 1 | periodic, order 2 | periodic, solved operating point | DQsym |
|---|---|---|---|---|---|---|---|---|
| E2 | all | 0.051 / 1.355 (49) | 0.038 / 1.130 | 0.009 / 0.252 | 0.005 / 0.039 | 0.005 / 0.041 | 0.004 / 0.039 | 0.015 / 0.055 (12) |
| E2 | 10–50 | 0.745 / 1.355 (22) | 0.163 / 0.517 | 0.070 / 0.252 | 0.006 / 0.014 | 0.006 / 0.014 | 0.006 / 0.019 | 0.015 / 0.055 (10) |
| E2 | 25–38 | 0.890 / 1.355 (13) | 0.276 / 0.517 | 0.152 / 0.252 | 0.009 / 0.014 | 0.009 / 0.014 | 0.008 / 0.019 | 0.034 / 0.055 (6) |
| D-S1 | all | 0.006 / 0.179 (49) | 0.005 / 0.174 | 0.004 / 0.016 | 0.001 / 0.016 | 0.001 / 0.016 | 0.001 / 0.016 | – |
| D-S1 | 10–50 | 0.007 / 0.017 (22) | 0.004 / 0.015 | 0.004 / 0.015 | 0.000 / 0.004 | 0.000 / 0.004 | 0.000 / 0.004 | – |

The remaining rows (D-S3, D-S2, the per-frequency table of E2, the station in operation) are in
[`results/summary_hss.md`](results/summary_hss.md). With the ripple set to zero the lifted model equals the closed
model of `../pscad_unbalanced/compare_scans.py` to 2e-8; on the transposed line (D-S2) the periodic and the closed
model agree to 9e-16.

## Station coupling block (E2)

![Station](results/hss_station.svg)

$`D_\mp(f)`$: station current at $`f \mp 100`$ Hz per terminal voltage at $`f`$, block $`(\mp 1, 0)`$ of $`H`$ in the
scan convention ($`-T H T`$, $`T = \mathrm{diag}(1, -1)`$, PSCAD's time reference). Reference: the block identified
from the scan's phasors, $`D_\mp = (I(f \mp 100) - Y_{st}(f \mp 100)V(f \mp 100))V(f)^{-1}`$, from PSCAD and from
DQsym. $`D_+`$ against PSCAD: the phase difference goes from 0° at 24 Hz to +6.4° at 36–38 Hz.

## PLL-gain boundaries

Last stable – first unstable $`k`$ (PLL Gp $`= 300k`$), gain step 0.005.

| Case | $`A_0`$ | closed | periodic, order 1 | periodic, order 2 | periodic, solved operating point | PSCAD (rule 1.1) | $`V_{neg}`$ at PSCAD's first unstable gain: DQsym / solved (V) |
|---|---|---|---|---|---|---|---:|
| D1 | 0.415–0.42 | 0.415–0.42 | 0.415–0.42 | 0.415–0.42 | 0.415–0.42 | 0.3536–0.4205 | 5131 / 5226 |
| D2 | 0.405–0.41 | 0.40–0.405 | 0.395–0.40 | 0.395–0.40 | 0.395–0.40 | 0.4024–0.42 | 6552 / 6655 |
| D3 | 0.495–0.50 | 0.495–0.50 | 0.495–0.50 | 0.495–0.50 | 0.495–0.50 | 0.4787–0.50 | 8414 / 8628 |

The count of the system over the bands has an unstable pole pair once per band (6 at order 1, 10 at order 2, where the
count without the option has 2).

## Time

Station of E2 alone, wall time of the executable.

| | per frequency point (ms) | once per run (s) |
|---|---:|---:|
| `y_matrix` | 0.06 | 0.10 (equilibrium, linearisation) |
| `y_matrix_hss`, order 1 | 1.16 | 0.44 (periodic orbit, periodic Jacobians) |
| `y_matrix_hss`, order 2 | 7.83 | 0.36 |

`stability_assessment` of D2: $`A_0`$ 6.6 s, closed 20.1 s, periodic order 1 18.7 s, order 2 41.6 s, order 1 with
the solved operating point 17.9 s. DQsym: the operating-point run 5.1 s; one scan run (3.5 s at 10 µs; a scan point
needs two and the shared run without injection) 53 s.

## Limits

- The solved operating point keeps the mean terminal voltage of the station's operating point, takes the sources of
  the area as balanced, and has the 100 Hz dq component only (the negative sequence at 150 Hz is not part of it).
- One device with the option per AC area and per DC area.
- The critical-mode damping of `<stem>_margins.json` follows the loci of the reduced loop and does not track the
  46 Hz mode of D2 with the option on; the verdict of the count is used.
