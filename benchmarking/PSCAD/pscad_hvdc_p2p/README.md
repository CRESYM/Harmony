# CIGRE B4 point-to-point MMC link: Harmony versus PSCAD

The DCS1 link of the CIGRE B4 DC grid test system (stations Cm-C1 and Cm-A1, 800 MVA, ±200 kV, 200 km cable) with
the averaged stations of [`pscad_mmc_gfl`](../pscad_mmc_gfl/README.md), run in PSCAD in November 2026. C1
controls P (rectifier, 0.8 pu), A1 the DC voltage (404 kV). The PSCAD files are not included. Everything is
referred to the valve side (220 kV). Nothing is fitted.

| Test | PSCAD | Harmony | Compared by |
|---|---|---|---|
| Steady state | cold start to 8 s | power flow and equilibrium of the DQsym start | table below |
| AC scans at C1 and at A1 with the DC link | DLIA, 0.5–2000 Hz, valve side | station and cable admittances, DC port closed | `compose_scan.py` |
| Power step | P reference 0.8 → 0.7 pu at 0.5 s, 800 MW/s | `harmony/link_step.json` (DQsym) | `compare_time.py` |
| Weak grid | C1 grid impedance × 2, P 0.30 → 0.80 pu in steps of 0.05 pu | `harmony/link_limit.json` (DQsym) | `compare_time.py` |
| Start-up | cold start from $`t = 0`$ | `harmony/link_startup.json` (DQsym) | `compare_startup.py` |

## Model

- **Stations:** `mmc` with the B4 control options of the grid-following benchmark (`harmony/c1.json`, `a1.json`).
  A1 uses the DC-voltage controller of case C4 (the same settings in PSCAD: Kp_dc 8, Ti_dc 3.67 ms). In
  `harmony/a1.json` `P_dc` is the power at the DC terminals (627.43 MW; the AC power is 625.85 MW).
- **Cable:** `cable` from the PSCAD geometry and materials (core, sheath, armour; `harmony/cable.json`); in DQsym the
  wideband model (5 poles, fit error 1.9 %), with `dc_resistance_scale` 0.979 in the time-domain cases, the DC
  resistance of PSCAD's DC-corrected cable model (below).
- **AC sides:** the PSCAD sources in their R–R∥L form (R_s in series with R_p ∥ L_p) and the 0.006 + j0.18 pu
  transformers, referred to the 220 kV valve side, at both stations: C1 0.333 Ω, 1000 Ω ∥ 17.5 mH at 145 kV
  (35 mH in the weak-grid case); A1 0.48 Ω, 1000 Ω ∥ 15 mH at 380 kV. Source voltages from the measured valve
  voltages.

## Steady state (0.8 pu)

| Quantity | PSCAD | Harmony |
|---|---:|---:|
| Valve voltage at C1 (kV, phase peak) | 165.42 | 165.42 |
| Valve voltage at A1 (kV, phase peak) | 178.28 | 178.28 |
| P delivered to the AC side at A1 (MW) | 625.79 | 625.80 |
| V_dc at C1 (kV), A1 at 404.00 | 410.75 | 410.74 |
| I_dc (kA) | 1.554 | 1.553 |

## AC scans with the DC link

Scans at the valve side of C1 (P control) and of A1 (DC-voltage control). Relative matrix error over the six
scanned entries (DC row and AC block), band means. The points at 5 Hz and below are measured with a 0.003 pu
injection (copies in `data/lowf`, the 0.03 pu points in `data/amplitude`).

| Scan | Harmony model | 0.5–10 Hz | 10–50 Hz | 50–100 Hz | 100–500 Hz | 0.5–2 kHz | Median | Mean | Max |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| C1 | Link (two stations and cable) | 0.12 % | 0.34 % | 0.46 % | 4.0 % | 0.22 % | 0.39 % | 1.6 % | 41 % |
| C1 | Station with an ideal DC source | 3.8 % | 98 % | 2.3e+02 % | 28 % | 1.2 % | 22 % | 59 % | 3e+02 % |
| A1 | Link (two stations and cable) | 0.14 % | 0.36 % | 0.48 % | 4.0 % | 0.29 % | 0.41 % | 1.6 % | 26 % |
| A1 | Station with an ideal DC source | 91 % | 1.7e+02 % | 2.5e+02 % | 29 % | 2.1 % | 59 % | 93 % | 3.1e+02 % |

The DC link changes the AC admittance, at C1 mainly at 10–100 Hz and at A1 from 0.5 Hz up. The maxima are single
points: 300 Hz at C1, 290–300 Hz and 150 Hz at A1 (the 6th and 3rd harmonic in the dq frame, as in the
single-station cases; at A1 the 290 Hz point of the DC row did not settle in PSCAD, window agreement 0.13).

DC voltage per unit of the AC injection (`data/scan_*_Vdc.csv`), relative error of the pair (v_d, v_q):

| Scan | | 0.5–10 Hz | 10–50 Hz | 50–100 Hz | 100–500 Hz | 0.5–2 kHz |
|---|---|---:|---:|---:|---:|---:|
| C1 | Near end | 3.4 % | 0.31 % | 0.28 % | 7.9 % | 6.5 % |
| C1 | Far end | 1.0 % | 0.46 % | 0.88 % | 11 % | 6.5 % |
| A1 | Near end | 0.16 % | 0.33 % | 0.48 % | 12 % | 6.5 % |
| A1 | Far end | 1.4 % | 0.40 % | 0.83 % | 9.1 % | 6.5 % |

The DC voltages at C1 use the 0.03 pu points at 1 and 2 Hz and have no 0.5 Hz point, and at A1 the 0.03 pu points
at 0.5 and 1 Hz: with 0.003 pu PSCAD did not settle there.

![overlay_scan_C1](results/overlay_scan_C1.svg)

![overlay_scan_A1](results/overlay_scan_A1.svg)

## Power step (0.8 → 0.7 pu at C1)

Difference in 0.5–1.0 s relative to the swing of the PSCAD signal (PSCAD ripple averaged over 20 ms): the largest
difference, and the largest after removing the steady-state offset with both averaged; extremes are the largest
excursions from the value before the step (`compare_time.py`, `results/metrics_time.json`):

| Signal | Largest difference | Offset removed, both averaged | Extreme, PSCAD | Extreme, Harmony |
|---|---:|---:|---:|---:|
| $`P`$ at C1 | $`0.9\,\%`$ | $`0.32\,\%`$ | $`0.6975`$ pu at 0.640 s | $`0.6975`$ pu at 0.640 s |
| $`P`$ at A1 | $`0.7\,\%`$ | $`0.34\,\%`$ | $`-0.6725`$ pu at 0.648 s | $`-0.6730`$ pu at 0.648 s |
| $`V_{dc}`$ at C1 | $`1.4\,\%`$ | $`0.83\,\%`$ | $`407.86`$ kV at 0.611 s | $`407.87`$ kV at 0.610 s |
| $`V_{dc}`$ at A1 | $`1.1\,\%`$ | $`0.35\,\%`$ | $`402.37`$ kV at 0.609 s | $`402.37`$ kV at 0.609 s |
| $`I_{dc}`$ at C1 | $`0.6\,\%`$ | $`0.22\,\%`$ | $`1.3493`$ kA at 0.649 s | $`1.3493`$ kA at 0.649 s |

What remains between the curves is the 300 Hz band of the PSCAD signals (0.1 kV peak to peak in V_dc at C1, 0.3 kV
at A1, 0.4 % in P), the sixth harmonic, which the DQsym DC outputs do not contain (they are the harmonic-0 column,
at any `n_keep`).

![step](results/step_overview.svg)

Single signals from `python -m harmony benchmark`: `results/step_*.svg` (0.4–1.0 s; `plot_time_range` in `benchmark.json`).

## Weak grid (C1 grid impedance × 2)

PSCAD holds each level for 3 s; Harmony for 0.45 s. `data/limit.csv` holds the PSCAD windows around each step
(0.1 s before to 0.35 s after) on the Harmony time axis. Both are stable at every level, and both reach the 1.1 pu
current limit at the 0.80 pu level. Means of the last 0.1 s of each level:

| Level (pu) | $`P`$, PSCAD | $`P`$, Harmony | Current, PSCAD | Current, Harmony | $`V_{dc}`$ at C1, PSCAD (kV) | Harmony (kV) |
|---:|---:|---:|---:|---:|---:|---:|
| $`0.30`$ | $`0.3000`$ | $`0.3000`$ | $`0.3089`$ | $`0.3082`$ | $`406.56`$ | $`406.54`$ |
| $`0.40`$ | $`0.4000`$ | $`0.4000`$ | $`0.4192`$ | $`0.4184`$ | $`407.39`$ | $`407.41`$ |
| $`0.50`$ | $`0.5000`$ | $`0.5000`$ | $`0.5372`$ | $`0.5364`$ | $`408.19`$ | $`408.25`$ |
| $`0.60`$ | $`0.6000`$ | $`0.6000`$ | $`0.6683`$ | $`0.6677`$ | $`409.00`$ | $`409.09`$ |
| $`0.70`$ | $`0.7000`$ | $`0.6999`$ | $`0.8261`$ | $`0.8259`$ | $`409.83`$ | $`409.91`$ |
| $`0.75`$ | $`0.7500`$ | $`0.7498`$ | $`0.9291`$ | $`0.9297`$ | $`410.24`$ | $`410.29`$ |
| $`0.80`$ | $`0.7979`$ | $`0.7960`$ | $`1.1005`$ | $`1.1005`$ | $`410.64`$ | $`410.71`$ |

![limit](results/limit_overview.svg)

Single signals from `python -m harmony benchmark`: `results/limit_*.svg`.

## Cable DC resistance

| | Loop resistance |
|---|---:|
| Geometry, $`2\rho l/A`$ of the core | $`4.437\ \Omega`$ |
| PSCAD fit ($`Y_c`$, $`H`$ at $`s=0`$; `B2B3200km.clo`, `F1E1200km.clo`) | $`4.437\ \Omega`$ |
| PSCAD time domain with DC correction (the link and DCS2 models; `data/cable_dc`) | $`4.347\ \Omega`$ |
| PSCAD time domain without DC correction (`data/cable_dc`) | $`4.441\ \Omega`$ |
| Harmony wideband fit (5 poles from 0.1 Hz) | $`4.41\ \Omega`$ |
| Harmony with `dc_resistance_scale` 0.979 (time-domain cases) | $`4.32\ \Omega`$ |

## Start-up from $`t = 0`$

`data/startup/startup_sequence.md` documents how the PSCAD link starts. There is no staged start-up (the pre-charge
sequence of the original example was removed when the arms were averaged); the stored start is a cold start:

| At $`t = 0`$ | Value |
|---|---|
| stations | de-blocked (thresholds 0.0 s), AC breakers closed, no pre-insertion resistor |
| arm capacitor sums | $`400`$ kV per arm (initial value of the integrators) |
| AC sources and arm voltages | ramp up from 0 over 0.05 s |
| cable | uncharged; both stations charge it through their arms |
| controllers | all PI states 0; the $`V_{dc}`$ reference rises from 0 through a 10 ms lag; PLL released at 0.05 s |
| P reference of C1 | ramps from 0 at 800 MW/s (0.8 pu at 0.8 s) |

PSCAD's start-up is not converged in its time step at 10 µs: A1's Q dip after the PLL release is $`-0.117`$ pu at
10 µs, $`-0.043`$ at 5 µs and $`-0.033`$ at 2.5 µs (`data/startup_dt/`, 0–0.2 s at 10 µs sampling, the compared channels and the PLL angles, with
`run_summary.md`). The energisation is therefore compared with PSCAD at 2.5 µs, and the ramp after 0.2 s with the
10 µs run (`data/startup/p2p_startup.csv`, 10 s), where the two steps agree. Harmony runs `harmony/link_startup.json`:
DQsym at 5 µs from `"initial_state": "zero"` with the cold-start options (manual chapter 7):

- `"mmc_start_ramp": 0.05`, `"mmc_precharge_voltage_V": 4e5`, `"mmc_pll_release": 0.05`;
- the AC sources ramp with `V` events (0.05 s), with PSCAD's phase angles and the transformer's shift (`"angle"`
  −25° at C1, −28.41° at A1); the $`V_{dc}`$ reference of A1 rises from 0 through a 10 ms lag; the P reference of C1
  with a `P` event (0.8 s);
- C1's DC-voltage limiter (`"dc_voltage_limiter"`, $`K_{VdcLim}`$ 14) and the P limit `"p_ref_max_W"`;
- PSCAD's re-blocks at 20 ms (both stations) and 40 ms (C1) as `block_reset` events;
- the limits of VSCControl1: current 1.1 pu with d priority, modulation magnitude 1.5, current-loop PI ±1.1 pu with
  back-calculation, PLL 40–60 Hz, the outer PIs with their limits and back-calculation;
- `n_keep` 7 and the control options `ccc_all_components` and `instantaneous_measurement` (manual chapter 6).

A1's Q dip after the PLL release is $`-0.023`$, $`-0.024`$ and $`-0.024`$ pu at 76–77 ms at 10, 5 and 2.5 µs. Before the release
the PLL angle is set to the angle of the measured voltage every step, as in PSCAD (tvekta): the terminal voltage of
each station turns at several kHz until its re-block, in PSCAD as well (its PLL angle: 6–10 kHz, depending on the
step). P and Q are therefore taken from Harmony's output every 10 µs before the 16 Hz filter; A1's Q at 33 ms is
then $`-0.011`$, $`-0.010`$, $`-0.011`$ and $`-0.011`$ pu at 10, 5, 2.5 and 1.25 µs (PSCAD at 2.5 µs: $`-0.012`$).

![startup](results/startup_overview.svg)

Energisation (0–0.2 s), against PSCAD at 2.5 µs:

| Signal | PSCAD | Harmony |
|---|---:|---:|
| $`V_{dc}`$ at A1, peak (kV) | $`414.0`$ at 51 ms | $`416.2`$ at 51 ms |
| $`V_{dc}`$ at C1, peak (kV) | $`427.5`$ at 58 ms | $`429.5`$ at 58 ms |
| $`I_{dc}`$ at C1, peak (kA) | $`-1.40`$ at 41 ms | $`-1.44`$ at 41 ms |
| $`P`$ at C1, peak (pu) | $`0.476`$ at 52 ms | $`0.466`$ at 52 ms |
| $`P`$ at A1, peak (pu) | $`0.430`$ at 43 ms | $`0.431`$ at 42 ms |
| $`Q`$ at A1, dip (pu) | $`-0.033`$ at 74 ms | $`-0.024`$ at 77 ms |

Difference over 0–0.2 s (Harmony interpolated to PSCAD's samples; P and Q through the 16 Hz filter):

| Station | $`V_{dc}`$ RMS | $`V_{dc}`$ largest | $`P`$ RMS | $`Q`$ RMS |
|---|---:|---:|---:|---:|
| A1 | $`1.01`$ kV | $`5.4`$ kV | $`0.009`$ pu | $`0.009`$ pu |
| C1 | $`1.51`$ kV | $`6.7`$ kV | $`0.010`$ pu | – |

PSCAD's own 10 µs and 2.5 µs runs differ by $`0.034`$ pu RMS in Q at A1 and $`2.9`$ kV RMS in $`V_{dc}`$ at A1.

Ramp and settling (0.2–2 s), against PSCAD at 10 µs, largest difference in % of the swing of the PSCAD signal in
that window:

| Signal | Swing (PSCAD) | Largest difference | In % of the swing | Final, PSCAD | Final, Harmony |
|---|---:|---:|---:|---:|---:|
| $`V_{dc}`$ at A1 (kV) | $`3.05`$ | $`0.180`$ | $`5.9\,\%`$ | $`404.0`$ | $`404.0`$ |
| $`V_{dc}`$ at C1 (kV) | $`5.13`$ | $`0.269`$ | $`5.2\,\%`$ | $`410.9`$ | $`410.7`$ |
| $`I_{dc}`$ at C1 (kA) | $`1.18`$ | $`0.0047`$ | $`0.4\,\%`$ | $`1.553`$ | $`1.554`$ |
| $`P`$ at C1 (pu) | $`0.629`$ | $`0.0007`$ | $`0.1\,\%`$ | $`0.800`$ | $`0.800`$ |
| $`P`$ at A1 (pu) | $`0.585`$ | $`0.0016`$ | $`0.3\,\%`$ | $`-0.782`$ | $`-0.783`$ |
| $`Q`$ at A1 (pu) | $`0.0048`$ | $`0.0016`$ | $`33\,\%`$ | $`0.0000`$ | $`0.0000`$ |

Q at A1 is near zero after 0.2 s (swing 0.005 pu), so its percentage there is not meaningful.

Harmony's exported `id`, `iq` are in the network frame, PSCAD's in the PLL frame: compare them in the frame of the
voltage, or compare P and Q.

The four-terminal grid: `../pscad_hvdc_grid`.

## Run

    python -m harmony benchmark benchmarking/PSCAD/pscad_hvdc_p2p     (time domain, about 12 minutes)
    python benchmarking/PSCAD/pscad_hvdc_p2p/compose_scan.py          (scan, a few seconds)
    python benchmarking/PSCAD/pscad_hvdc_p2p/compare_startup.py       (cold start at 5 µs, about 12 minutes)
    python benchmarking/PSCAD/pscad_hvdc_p2p/compare_startup.py --dt-study   (A1's Q dip and Q at 33 ms at 10, 5, 2.5, 1.25 µs)
    python benchmarking/PSCAD/pscad_hvdc_p2p/compare_time.py          (overview figures and the time-domain tables;
                                                                      --runs DIR reuses DIR/link_step, DIR/link_limit)
