# Two-level GFL inverter: Harmony versus PSCAD (DLIA scan)

The EPRI generic PV inverter (PSCAD knowledge base article 894, `Generic_GFM_switching`) in grid-following
mode, one aggregated unit (0.25 MVA, 650 V, 60 Hz). For the scan, an averaged bridge replaces the switching bridge
and an ideal 1.4 kV DC source replaces the PV array and boost. Both cases were scanned with DLIA at the 650 V unit
terminal on 19 Nov 2026. The PSCAD files are not included. `data/<case>/setup.json` holds the settings read back
from PSCAD, the steady state, the settling checks and the mapping to Harmony; `data/<case>/pscad_Y_dt*us.csv` holds
the scans per time step. `data/<case>_Y.csv` is the reference: 10 µs below 100 Hz and 2.5 µs from 100 Hz
(L1; L2, L3 and L5 have 10 µs only).

Harmony uses the `2lc` with its optional extras (manual §6, two-level VSC) and the PSCAD values. Nothing is fitted.

- LCL filter: `L_reactor` = Lf1 0.448 mH, `R_reactor` 2.5 mΩ (bridge), `C_f` 20.02 µF, `L_f2` 0.448 mH;
  damping branch at the terminal, `C_damp` 10.01 µF in series with `R_damp` 14.964 Ω ∥ `L_damp` 2.2414 mH.
- Controls measure at C_f: PLL, feed-forward and P/Q use the C_f voltage, P/Q use the grid-side current, and the
  current loop uses the Lf1 current.
- Measurement filters: third-order Butterworth at 120 Hz on the PLL v_q, the feed-forward voltage and P/Q
  (`filters`: `pll_voltage`, `ff_voltage`, `power_meter`, shape `butterworth3`).
- `frequency_droop`: 30 pu P per pu f on the PLL frequency (19 894 W per rad/s); `cf_compensation`: on.
- PLL (20 + 200/s) pu, P/Q loops (0.5 + 20/s) pu, current loop (0.5 + 20/s) pu, 10 µs delay (Padé 2), converted
  to SI in `setup.json` (`mapping.controllers`).
- Terminal operating point from the scan (`P_nom`, `Q_nom`, `V_ac`, d axis on the terminal voltage). The equilibrium
  sets the outer-loop references to the values measured at C_f.

The model output is the 3×3 Y (i_dc, i_d, i_q). The comparison takes the AC block and maps it to the DLIA
convention (current into the device, q leading): `{"select": [1, 2], "diag": [1, -1], "scale": -1}`.

| Case | PSCAD operating point | Harmony |
|---|---|---|
| `l1` | rated P 0.25 MW, Q 0 at C_f (terminal Q −27.8 kvar), V_t 0.93 pu, current 1.08 pu | `harmony/l1.json` (= `src/examples/json/2lc_lcl.json`) |
| `l2` | P 0.5 pu, Q 0 at C_f (terminal Q −4.8 kvar), V_t 0.99 pu | `harmony/l2.json` |
| `l3` | rated P, Q +0.3 pu at C_f (terminal Q +52.3 kvar), V_t 1.03 pu; 0.01 pu injection from 52 Hz (current limit) | `harmony/l3.json` |
| `l5` | as L1, current-loop kp × 2 (1.0 pu instead of 0.5); 0.01 pu injection (current limit) | `harmony/l5.json` (occ kp 1.69 V/A) |

## Result (relative matrix error, band means)

| Case | 0.5–10 Hz | 10–45 Hz | 45–75 Hz | 75–300 Hz | 0.3–2 kHz | Mean | Max |
|---|---:|---:|---:|---:|---:|---:|---:|
| l1 | 0.31 % | 1.1 % | 2.0 % | 0.85 % | 1.6 % | 1.2 % | 5.7 % (55 Hz) |
| l2 | 0.25 % | 0.83 % | 3.7 % | 0.59 % | 0.34 % | 1.2 % | 13.5 % (55 Hz) |
| l3 | 0.32 % | 1.1 % | 1.4 % | 0.64 % | 0.34 % | 0.75 % | 1.7 % (58 Hz) |
| l5 | 0.25 % | 0.73 % | 0.81 % | 0.51 % | 0.28 % | 0.51 % | 1.2 % (100 Hz) |

The maximum is at 55 Hz and 58 Hz, close to the fundamental. There the scan's voltage condition is 13–17 and only
Y_qd departs from its own trend (L2: −0.25 j at 55 Hz between −0.04 j at 52 Hz and −0.14 j at 62 Hz). In L1 the
55 Hz injection also drew 1.18 pu current. The rest of the band agrees to about 1 %.

What each extra contributes (mean error without it, L1 / L2): measurement filters 156 % / 156 % (without them the
LCL resonance near 1.4 kHz is unstable), P–f droop 28 % / 34 % (wrong sign 59 % / 72 %), C_f compensation
1.4 % / 1.4 %.

Run: `python -m harmony benchmark benchmarking/PSCAD/pscad_2lc_gfl` (figures and `results/metrics.json`).

## Figures

Written by `python -m harmony benchmark` (phase unwrapped; the lower panel is the relative matrix error).

**L1: rated P**

![overlay_l1](results/overlay_l1.svg)

**L2: P = 0.5 pu**

![overlay_l2](results/overlay_l2.svg)

**L3: Q = +0.3 pu**

![overlay_l3](results/overlay_l3.svg)

**L5: current-loop kp × 2**

![overlay_l5](results/overlay_l5.svg)
