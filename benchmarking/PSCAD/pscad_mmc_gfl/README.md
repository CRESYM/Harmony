# Grid-following MMC station: Harmony versus PSCAD (DLIA scan)

One station of the CIGRE B4 DC grid test system (800 MVA, ±200 kV) with averaged arms, grid following, scanned
with DLIA in November 2026 at the valve-side AC terminals and at the DC terminals. The PSCAD files are not
included. `data/c*_Y.csv` hold the scans in the DLIA convention: rows (dc, d, q), columns (dc, d, q); the DC
column was not scanned and is stored as zero. C4 has the AC block only. `data/c1_no3h_Y.csv` is C1 repeated with
the third-harmonic injection of the modulation switched off, at 13 frequencies from 20 to 180 Hz.

Harmony uses the `mmc` component with the values of the PSCAD model and its steady state; nothing is fitted.
The parts of the B4 controller that differ from Harmony's defaults are set in `control_options` and `filters`:

| Setting | Value | CIGRE B4 controller |
|---|---|---|
| `filters.ac_voltage`, `filters.dc_voltage` | second order, ζ 0.7, ω_n 100.5 and 12 566 rad/s | filters on the voltage magnitude and on V_dc |
| `control_options.outer_voltage_base_V` | 179 629 V | outer loops divide by the nominal voltage, not the measured one |
| `control_options.measurement_filter_Hz` | 2000 | second-order filter on the measured AC voltage and current |
| `control_options.modulation_gain` | 1.1134 | gain from the current-controller output to the arm voltage reference |
| `control_options.third_harmonic` | 0.15 | zero-sequence third harmonic in the modulation (`h3Mag`) |
| PLL | kp = 300/V_ac, ki = 200/V_ac | PSCAD's PLL (Gp 300, Gi 200) acts on the angle error, Harmony's on v_q: gains divided by the valve voltage of the case (phase peak) |

| Case | Operating point | Harmony |
|---|---|---|
| `c1` | P control, inverter, P = 0.8 pu, Q = 0 | `harmony/c1.json` |
| `c2` | as C1, P = 0.5 pu | `harmony/c2.json` |
| `c3` | as C1, rectifier, P = −0.8 pu | `harmony/c3.json` |
| `c4` | V_dc control, DC side fed by a current source (0.8 pu); `P_dc` = V_dc·I_dc | `harmony/c4.json` |
| `c5` | as C1, Q = 0.3 pu | `harmony/c5.json` |
| `c6` | as C1, circulating-current suppression off | `harmony/c6.json` |

Harmony's `mmc` admittance Y (dc, d, q) is mapped to the DLIA convention as S·T·Y·T with T = diag(1, 1, −1) and
S = diag(1, −1, −1). For C4 the DC port is eliminated (current source: Kron reduction) and the AC block compared.

## Result (relative matrix error, band means)

C1–C3, C5, C6: the six scanned entries (DC row and AC block). C4: the AC block.

| Case | 0.5–10 Hz | 10–50 Hz | 50–100 Hz | 100–500 Hz | 0.5–2 kHz | Median | Mean | Max |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| c1 | 0.06 % | 0.87 % | 0.99 % | 8.7 % | 0.29 % | 0.42 % | 2.6 % | 41 % (300 Hz) |
| c2 | 0.07 % | 0.62 % | 0.78 % | 5.5 % | 0.27 % | 0.42 % | 1.7 % | 26 % (300 Hz) |
| c3 | 0.10 % | 0.33 % | 0.50 % | 6.1 % | 0.22 % | 0.31 % | 1.8 % | 41 % (300 Hz) |
| c4 | 0.07 % | 0.35 % | 0.47 % | 5.6 % | 0.37 % | 0.40 % | 1.7 % | 24 % (300 Hz) |
| c5 | 0.05 % | 0.63 % | 0.75 % | 8.3 % | 0.28 % | 0.46 % | 2.5 % | 44 % (300 Hz) |
| c6 | 0.21 % | 4.1 % | 4.3 % | 23 % | 0.34 % | 0.66 % | 7.7 % | 96 % (150 Hz) |

The error sits between 100 and 500 Hz, at single frequencies: 300 Hz in all cases and 150 Hz (largest in C6, where
the circulating-current suppression is off). Outside these points the agreement is at the level of the median.

### Third-harmonic injection

The B4 controller subtracts a zero-sequence third harmonic (0.15 of the reference amplitude) in the modulation.
Harmony models it with `control_options.third_harmonic` (off by default, on in these cases). Two checks on C1:
Harmony without and with the option against the scan, and the scan repeated with the injection switched off in
PSCAD (`c1_no3h`, `harmony/c1_no3h.json` = C1 without the option).

| Frequency | PSCAD with injection, Harmony without | PSCAD with injection, Harmony with | Both without (`c1_no3h`) |
|---|---:|---:|---:|
| 20–70 Hz | 0.3–2.2 % | 0.2–1.8 % | 0.2–1.6 % |
| 100 Hz | 2.7 % | 0.6 % | 0.6 % |
| 150 Hz | 33 % | 25 % | 1.2 % |
| 180 Hz | 1.2 % | 0.6 % | 0.5 % |
| 300 Hz | 41 % | 41 % | not scanned |

With the option the difference at 100 Hz goes (C3: 7.1 % → 0.9 %) and halves at 180–250 Hz. At exactly 150 Hz and
300 Hz the differences remain; without the injection in both programs 150 Hz agrees (1.2 %). Over the 13 points of
`c1_no3h` the mean is 0.8 % and the maximum 1.6 % (40 Hz).

### Points at 5 Hz and below

The scans use a 0.03 pu injection; below about 5 Hz that amplitude changes the measured off-diagonal entries
(constant-power behaviour, an effect of the amplitude squared). The points at 5 Hz and below are therefore measured
with 0.003 pu (copies in `data/lowf`; the 0.03 pu points in [`data/amplitude`](data/amplitude/README.md)).
Difference to Harmony at these points (six entries; C4: AC block):

| Case | 0.5 Hz | 1 Hz | 2 Hz | 3 Hz | 5 Hz |
|---|---:|---:|---:|---:|---:|
| c1 | 0.04 % | 0.02 % | 0.02 % | 0.02 % | 0.05 % |
| c2 | 0.08 % | 0.04 % | 0.02 % | 0.03 % | 0.08 % |
| c3 | 0.02 % | 0.02 % | 0.02 % | 0.03 % | 0.04 % |
| c4 | 0.06 % | 0.03 % | 0.04 % | 0.05 % | 0.07 % |
| c5 | 0.05 % | 0.02 % | 0.02 % | 0.03 % | 0.05 % |
| c6 | 0.10 % | 0.08 % | 0.11 % | 0.14 % | 0.25 % |

In C4 (V_dc control) `P_dc` is the power at the DC terminals (V_dc·I_dc = 639.85 MW in PSCAD; the AC power is
638.21 MW).

Run: `python -m harmony benchmark benchmarking/PSCAD/pscad_mmc_gfl` (figures and `results/metrics.json`).

## DC port of C1 (`data/dcport`, `data/dcport150`, `compare_dcport.py`)

C1 as in `c1` on its ideal 400 kV DC source, with 4 kV (pole to pole, 1 %) injected in series in the DC loop at
23 frequencies from 100 Hz to 1.2 kHz, AC side on its own grid; $`Y_{dc,dc} = I_{dc}/V_{dc}`$ and the AC currents per
DC voltage, $`i_d/V_{dc}`$ and $`i_q/V_{dc}`$. Harmony: the 3×3 admittance of `harmony/c1.json` with the AC side closed
by the same grid and transformer. PSCAD's DC port is an inductance from 200 Hz up (19.2 mH pole to pole at 1 kHz,
the arm inductance $`2L_{arm}/3 = 19.3`$ mH).

| | 100–200 Hz | 200–500 Hz | 0.5–1.2 kHz | Mean | Median | Max |
|---|---:|---:|---:|---:|---:|---:|
| $`Y_{dc,dc}`$ | $`15.3\,\%`$ | $`0.8\,\%`$ | $`0.06\,\%`$ | $`1.5\,\%`$ | $`0.06\,\%`$ | $`29\,\%`$ (150 Hz) |
| all three ratios | $`15.2\,\%`$ | $`1.5\,\%`$ | $`0.5\,\%`$ | $`1.9\,\%`$ | $`0.5\,\%`$ | $`29\,\%`$ (150 Hz) |

The 150 Hz point is the exception (100 Hz: $`1.2\,\%`$). A second PSCAD run (140–160 Hz in 1 Hz steps, third harmonic
on and off) shows a feature there in both programs, caused by the third-harmonic injection:

| $`\lvert Y_{on}/Y_{off}\rvert`$ | 147 Hz | 148 Hz | 149 Hz | 151 Hz | 152 Hz | 153 Hz |
|---|---:|---:|---:|---:|---:|---:|
| PSCAD | $`0.945`$ | $`0.937`$ | $`0.947`$ | $`1.068`$ | $`1.066`$ | $`1.054`$ |
| Harmony (admittance) | $`0.930`$ | $`0.904`$ | $`0.881`$ | $`1.125`$ | $`1.082`$ | $`1.059`$ |
| Harmony (DQsym, the same test in the time domain) | $`0.994`$ | $`0.993`$ | $`0.993`$ | $`0.991`$ | $`0.990`$ | $`0.989`$ |

Without the third harmonic Harmony agrees to $`0.4\,\%`$ at every point from 140 to 160 Hz. With it, the admittance
model has the feature about twice as deep as PSCAD and 0.5–1 Hz lower, the time-domain model (DQsym) almost
without it. The point at exactly 150 Hz is not a linear admittance in either program. All B4 cases use
`ccc_h3_on_base` (manual chapter 6).

![DC port](results/overlay_dcport_c1.svg)

## Figures

Written by `python -m harmony benchmark` (phase unwrapped; the lower panel is the relative matrix error).

**C1: P control, inverter, 0.8 pu**

![overlay_c1](results/overlay_c1.svg)

**C2: P control, inverter, 0.5 pu**

![overlay_c2](results/overlay_c2.svg)

**C3: P control, rectifier, 0.8 pu**

![overlay_c3](results/overlay_c3.svg)

**C4: V_dc control, DC current source**

![overlay_c4](results/overlay_c4.svg)

**C5: inverter, 0.8 pu, Q = 0.3 pu**

![overlay_c5](results/overlay_c5.svg)

**C6: as C1, circulating-current suppression off**

![overlay_c6](results/overlay_c6.svg)

**C1 without third-harmonic injection (20–180 Hz)**

![overlay_c1_no3h](results/overlay_c1_no3h.svg)
