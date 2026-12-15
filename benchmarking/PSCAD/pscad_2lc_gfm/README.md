# Two-level GFM inverter: Harmony versus PSCAD (DLIA scan)

The EPRI generic PV inverter (PSCAD knowledge base article 894, `Generic_GFM_switching`) in its PLL-based
grid-forming mode (wtype 0, Qflag 1, Vflag 0), one aggregated unit (0.25 MVA, 650 V, 60 Hz). Plant, averaged
bridge, ideal 1.4 kV DC source and the DLIA set-up are those of the GFL cases (`../pscad_2lc_gfl`); the cases are M1 to M4.
The PSCAD files are not included. `data/m1/setup.json` holds the settings read back from PSCAD, the
steady state, the settling checks and the mapping to Harmony; `data/m1/pscad_Y_dt*us.csv` the scans per time step.
`data/m1_Y.csv` is the reference: 10 µs below 100 Hz and 2.5 µs from 100 Hz.

In wtype 0 the EPRI GFM differs from the GFL cases only on the q axis: instead of the Q loop, an AC-voltage PI
(0.5 + 100/s pu) on |V| of the Butterworth-filtered C_f voltage, with the Q–V droop inside the voltage error,
**Verr = Vref − |V| + (Qref − Q)/22.22**. The d axis is the P loop with the P–f droop (30 pu), synchronised by the PLL;
the P/Q limiter is off (Kp_lim = Ki_lim = 0) and the POD too. Harmony: the `2lc` with the GFL extras, `ac_voltage`
instead of `reactive_power`, the `voltage_meter` filter (Butterworth 120 Hz) and `voltage_droop`
(`{ "type": "P", "kp": V_base/(S_base·22.22) = 9.554e-5 V/var, "ref": 0 }`). Nothing is fitted.

| Case | PSCAD operating point | Harmony |
|---|---|---|
| `m1` | rated P 0.25 MW, Q 0 reference, terminal Q +11.4 kvar, V_t 0.984 pu, current 1.02 pu; 0.01 pu injection at 55 and 58 Hz (current limit) | `harmony/m1.json` |
| `m2` | P 0.5 pu, terminal Q +1.6 kvar, V_t 0.998 pu; 10 µs only | `harmony/m2.json` |
| `m3` | as M1, P–f droop × 2 (Fdrp 60); 0.01 pu injection from 55 Hz; 10 µs only | `harmony/m3.json` (`frequency_droop` 39 789 W per rad/s) |
| `m4` | as M1, Q–V droop × 2 (Vdrp 11.11): terminal Q +8.1 kvar, V_t 0.980 pu, current 1.02 pu; 0.01 pu injection from 52 Hz; 10 µs only | `harmony/m4.json` (`voltage_droop` 1.911e-4 V/var) |

## Result (relative matrix error, band means)

| Case | 0.5–10 Hz | 10–45 Hz | 45–75 Hz | 75–300 Hz | 0.3–2 kHz | Mean | Max |
|---|---:|---:|---:|---:|---:|---:|---:|
| m1 | 0.31 % | 1.2 % | 1.4 % | 0.82 % | 1.6 % | 1.1 % | 3.8 % (2 kHz) |
| m2 | 0.28 % | 0.92 % | 1.3 % | 0.54 % | 0.34 % | 0.67 % | 1.5 % (55 Hz) |
| m3 | 0.30 % | 1.1 % | 1.3 % | 0.59 % | 0.34 % | 0.71 % | 1.3 % (70 Hz) |
| m4 | 0.30 % | 1.2 % | 1.4 % | 0.56 % | 0.34 % | 0.75 % | 1.4 % (70 Hz) |

Without the Q–V droop term the mean error is 6.6 % and the maximum 43 % (0.5 Hz): the droop sets the low-frequency
admittance. M4 with the M1 droop gain (not doubled) has 5.3 % mean and 30 % maximum (0.5 Hz), so the doubling is
resolved. Above 1 kHz the remaining 1.5–3.8 % is of the size of the 10 µs / 2.5 µs difference of the scan itself.

Not modelled: the other GFM modes of the EPRI model (wtype 1 droop, 2 VSM, 3 dVOC: voltage-source control with the
d/q voltage loops), the P/Q limiter (off here) and the POD (off here).

Run: `python -m harmony benchmark benchmarking/PSCAD/pscad_2lc_gfm` (figures and `results/metrics.json`).

## Figures

Written by `python -m harmony benchmark` (phase unwrapped; the lower panel is the relative matrix error).

**M1: rated P**

![overlay_m1](results/overlay_m1.svg)

**M2: P = 0.5 pu**

![overlay_m2](results/overlay_m2.svg)

**M3: P–f droop × 2**

![overlay_m3](results/overlay_m3.svg)

**M4: Q–V droop × 2**

![overlay_m4](results/overlay_m4.svg)
