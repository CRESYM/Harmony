# CIGRE B4 DCS2 four-terminal DC grid: Harmony vs PSCAD (D1–D4, start-up)

The four-terminal symmetric monopole (±200 kV) of the CIGRE B4 DC grid test system (DCS2, PSCAD knowledge base
article 57) with averaged stations, as in the point-to-point link. The PSCAD files are not included; the mapping
of every station, transformer, AC grid and DC branch is in [`data/d1/setup.json`](data/d1/setup.json), the line
constants input and output files in `data/line_constants`.

| Station | Rating | Control (PSCAD) | Operating point (D1) |
|---|---|---|---|
| B2 | 800 MVA | P–V_dc droop (kd 5 pu) + Q | 380 MW into the converter, V_dc 402.0 kV |
| B3 | 1200 MVA | P–V_dc droop (kd 5 pu) + Q | −768 MW, V_dc 397.9 kV |
| F1 | 800 MVA | P + Q | 500 MW, V_dc 401.3 kV |
| E1 | 200 MVA | V/f, islanded 99 MW load | −99 MW, V_dc 400.2 kV |

DC network (radial): E1 –(cable 200 km)– F1 –(cable 100 km)– B5 –(overhead line 100 km)– B3 –(cable 200 km)– B2.

## Harmony model (`harmony/`)

- **Stations:** `mmc` with the B4 control options of the grid-following benchmark (`../pscad_mmc_gfl`) and each
  station's own arm data, current-controller gains, decoupling reactance and current limit from `setup.json`; the
  outer PIs with PSCAD's limits and back-calculation (`outer_aw_kaw`, `outer_pi_max_A`, `outer_q_pi_max_A`,
  `outer_i_base_A`); PSCAD's ±1.2 pu power-order limit (`p_ref_max_W`) and F1's DC-voltage limiter.
- **P–V_dc droop (B2, B3):** `control_options.dc_droop_W_per_V`: the active-power loop regulates
  P_ref − k (V_dc,ref − V_dc), with V_dc after the dc_voltage filter; k = kd · S_rated / 400 kV (10 000 W/V at B2,
  15 000 W/V at B3), V_dc,ref = 400 kV; P_ref from the operating point (PSCAD: 400 and −800 MW).
- **E1 (V/f, islanded):** `gfm` with both droop gains 0 (fixed 50 Hz), feeding the 99 MW `fixed_load` as a
  constant resistance ($`R = 1.5\,V^2/P = 488.9\ \Omega`$, 3 × 33 MW at 145 kV) behind the transformer (Yd1) and its
  1 % magnetising branch ($`X_m = 100`$ pu). PSCAD's AC-voltage loop (`control_options.island_voltage_loop`, VSCControl1
  idmode 2): voltage magnitude $`0.5\,E_{dc,pu} + PI`$, the PI ($`K_p`$ 1, $`T_i`$ 0.1 s, ±0.5, back-calculation) on
  $`\sqrt{2/3}\,(V_{ref} - V_{rms})`$, $`V_{rms}`$ from a 20 ms meter on the 145 kV side.
- **AC grids:** the PSCAD sources R_s + (R_p ∥ L_p) and the 0.006 + j0.18 pu transformers, referred to the 220 kV
  valve sides; source voltages from the measured valve voltages.
- **DC network:** `cable` (geometry and materials of the `.cli` files, wideband model, `dc_resistance_scale` 0.979
  as PSCAD's DC-corrected cable) and `overhead_line` (tower, bundle and ground wires of `TL100km.tli`, wideband
  model, fit error 4.8 %).

## D1: steady state

Means of the last 0.1 s of a 0.5 s DQsym run from its steady-state start (`harmony/d1_steady.json`) against the
PSCAD snapshot (`data/d1/steady_test.json`):

| Station | $`V_{dc}`$ Harmony / PSCAD (kV) | $`I_{dc}`$ Harmony / PSCAD (kA) | $`P`$ into converter Harmony / PSCAD (MW) |
|---|---|---|---|
| B2 | $`402.02`$ / $`402.00`$ | $`0.943`$ / $`0.944`$ | $`379.8`$ / $`380.0`$ |
| B3 | $`397.92`$ / $`397.90`$ | $`-1.938`$ / $`-1.937`$ | $`-768.8`$ / $`-768.5`$ |
| F1 | $`401.40`$ / $`401.26`$ | $`1.243`$ / $`1.243`$ | $`500.0`$ / $`500.0`$ |
| E1 (V/f) | $`400.33`$ / $`400.18`$ | $`-0.248`$ / $`-0.248`$ | $`-99.30`$ / $`-99.24`$ |

![D1 PSCAD](results/d1_steady_pscad.svg)

## D3: power step at F1

F1 power reference 500 → 420 MW at 0.5 s through the 800 MW/s rate limit (`harmony/d3_step.json`,
`data/d3/step.csv` at 0.5 ms); the droop stations B2 and B3 take over the change. Difference to PSCAD in 0.5–1.5 s,
both averaged over 20 ms, after removing the steady-state offset, relative to the swing of the PSCAD signal;
maximum (rms):

| Station | $`P`$ | $`V_{dc}`$ | $`I_{dc}`$ |
|---|---:|---:|---:|
| B2 (droop) | $`0.39\,\%`$ ($`0.10\,\%`$) | $`0.25\,\%`$ ($`0.07\,\%`$) | $`0.19\,\%`$ ($`0.07\,\%`$) |
| B3 (droop) | $`0.38\,\%`$ ($`0.10\,\%`$) | $`0.22\,\%`$ ($`0.06\,\%`$) | $`0.18\,\%`$ ($`0.06\,\%`$) |
| F1 (P control) | $`0.33\,\%`$ ($`0.09\,\%`$) | $`0.30\,\%`$ ($`0.12\,\%`$) | $`0.18\,\%`$ ($`0.06\,\%`$) |
| E1 (V/f) | $`1.6\,\%`$ ($`0.38\,\%`$) | $`0.31\,\%`$ ($`0.12\,\%`$) | $`0.35\,\%`$ ($`0.12\,\%`$) |

The droop stations share the change as in PSCAD (B2 +29.5 MW, B3 +49.4 MW into the converter), and V_dc falls by
3.2–4.6 kV at every station with the same undershoot at 0.62 s. E1's power moves by 0.57 MW in both programs (PSCAD
at 0.612 s, Harmony at 0.609 s), its DC current between −251.6 and −244.1 A in PSCAD and −251.4 and −244.3 A in
Harmony.

E1's power channel in PSCAD is the power its controller computes, with the voltage in the PLL frame and the current in
the VCO frame (VSCControl1, idmode 2): the valve-side power rotated by the angle between the two frames, 1.74° in
PSCAD's own D1 snapshot (−98.86 MW and −13.88 Mvar against −99.24 MW and −10.87 Mvar at the valve). `compare.py`
undoes that rotation, so the figure compares valve-side power; the remaining offset is the 0.11 MW of D1.

![D3](results/d3_step.svg)

## D2: AC scan at B3

DLIA scan of B3 on its valve side, PSCAD at 10 µs (`data/d2`; 40 frequencies, 0.003 pu at 5 Hz and below, 0.03 pu
above). `compose_scan.py` takes the 3×3 admittance (dc, d, q) of every station and the admittance of every DC
branch from Harmony, closes the AC sides of B2 and F1 with their grids and transformers and that of E1 with its
transformer and load, forms the DC nodal network and closes the DC port of B3 with it. Error ‖ΔY‖_F/‖Y_PSCAD‖_F
over the six measured entries:

| | 0.5–10 Hz | 10–50 Hz | 50–100 Hz | 100–500 Hz | 500–2000 Hz | Mean | Max |
|---|---:|---:|---:|---:|---:|---:|---:|
| B3 with the DC grid | 0.31 % | 3.0 % | 1.9 % | 2.8 % | 0.28 % | 1.9 % | 20 % (300 Hz) |
| B3 with an ideal DC source | 6.3 % | 123 % | 229 % | 26 % | 1.1 % | 85 % | 271 % |

The DC grid matters below 500 Hz. The largest difference is at 300 Hz, the sixth harmonic, as in the other scans.

![D2](results/d2_scan_B3.svg)

The DC voltages of all four terminals per v_d and v_q at B3 (`data/d2/pscad_Vdc_dt10us.csv`), error
‖ΔH‖_F/‖H_PSCAD‖_F over the eight entries, at the 32 points where PSCAD's two averaging windows agree within 5 % at
every terminal (the other eight, at 0.5–2, 48, 52 and 250–310 Hz, are drawn grey):

| | 0.5–10 Hz | 10–50 Hz | 50–100 Hz | 100–500 Hz | 500–2000 Hz |
|---|---:|---:|---:|---:|---:|
| Mean | 2.8 % | 4.6 % | 3.7 % | 15 % | 6.3 % |
| Median | 1.5 % | 4.5 % | 3.4 % | 1.6 % | 5.6 % |

Above 100 Hz the differences are at 300 Hz (sixth harmonic) and at 150 Hz (85 %). The 150 Hz point cannot be
represented by this composition: it closes the DC port at the scan frequency only, while near 150 Hz the third
harmonic of the stations also produces the mirror frequency $`300 - f`$, which in PSCAD sees the DC network.

![D2 DC voltages](results/d2_vdc_B3.svg)

## Start-up from $`t = 0`$

The PSCAD cold run of DCS2 (10 s at 10 µs, `data/startup/dcs2_startup.csv`: V_dc, I_dc, P, Q of the four stations
at 0.2 ms up to 0.3 s and 2 ms up to 3 s; the sequence in `../pscad_hvdc_p2p/data/startup/startup_sequence.md`)
against `harmony/d1_startup.json` (`compare_startup.py`), DQsym at 10 µs from `"initial_state": "zero"` with the
cold-start options of manual chapter 7:

- `"mmc_start_ramp": 0.05`, `"mmc_precharge_voltage_V": 4e5`, `"mmc_pll_release": 0.05`;
- `V` events on the three AC sources (0.05 s), with PSCAD's phase angles and the transformer's shift (`"angle"`
  −28.41° at B2 and B3, −25° at F1), and on E1's V/f voltage (`"from": 0`, 0.1 s ramp);
- `P` events from 0 with PSCAD's ramps (800 MW/s: B2 0.5 s, F1 0.625 s, B3 1.0 s); the $`V_{dc}`$ references of B2
  and B3 from 0 through a 10 ms lag;
- PSCAD's re-blocks at 20 ms (all stations) and 40 ms (F1) as `block_reset` events;
- E1's load closed at 1.0 s by a timed breaker (`"switch_events"`), as PSCAD's CBE1;
- `n_keep` 7, `ccc_all_components` at all stations, `measurement_step_delay` at B2, B3 and F1; all stations measure
  the instantaneous quantity (`instantaneous_measurement`, the default; manual chapter 6).

![DCS2 start-up](results/startup_overview.svg)

Energisation (0–0.2 s), peaks:

| Signal | Peak, PSCAD | Peak, Harmony |
|---|---:|---:|
| $`V_{dc}`$ at B2 (kV) | $`506.1`$ at 50 ms | $`505.0`$ at 50 ms |
| $`V_{dc}`$ at B3 (kV) | $`489.0`$ at 50 ms | $`488.3`$ at 50 ms |
| $`V_{dc}`$ at F1 (kV) | $`504.0`$ at 60 ms | $`505.0`$ at 60 ms |
| $`V_{dc}`$ at E1 (kV) | $`505.1`$ at 65 ms | $`507.9`$ at 61 ms |
| $`P`$ at B2 (pu) | $`0.72`$ at 51 ms | $`0.72`$ at 51 ms |
| $`P`$ at B3 (pu) | $`0.73`$ at 52 ms | $`0.72`$ at 52 ms |
| $`P`$ at F1 (pu) | $`-0.89`$ at 83 ms | $`-0.89`$ at 83 ms |

Difference over 0–0.2 s (Harmony interpolated to PSCAD's samples; P through the 16 Hz filter):

| Station | $`V_{dc}`$ RMS | $`V_{dc}`$ largest | $`P`$ RMS |
|---|---:|---:|---:|
| B2 | $`0.71`$ kV | $`7.0`$ kV | $`0.004`$ pu |
| B3 | $`0.67`$ kV | $`4.6`$ kV | $`0.004`$ pu |
| F1 | $`0.83`$ kV | $`4.5`$ kV | $`0.010`$ pu |
| E1 | $`1.4`$ kV | $`5.4`$ kV | – |

During the P ramps and E1's load closing (0.3–1.3 s):

| Signal | Swing (PSCAD) | Largest difference |
|---|---:|---:|
| $`V_{dc}`$ at B2 (kV) | $`17.8`$ | $`0.20`$ |
| $`V_{dc}`$ at B3 (kV) | $`19.4`$ | $`0.28`$ |
| $`V_{dc}`$ at F1 (kV) | $`21.3`$ | $`0.85`$ |
| $`V_{dc}`$ at E1 (kV) | $`24.9`$ | $`2.5`$ |
| $`P`$ at B2 (pu) | $`0.338`$ | $`0.0011`$ |
| $`P`$ at B3 (pu) | $`0.418`$ | $`0.0017`$ |
| $`P`$ at F1 (pu) | $`0.354`$ | $`0.0004`$ |
| $`P`$ at E1 (pu) | $`0.51`$ | $`0.007`$ |

After all events (1.3–2.5 s):

| Signal | PSCAD | Harmony | Largest difference |
|---|---:|---:|---:|
| $`V_{dc}`$ at B2 (kV) | $`402.1`$ | $`402.0`$ | $`0.06`$ kV |
| $`V_{dc}`$ at B3 (kV) | $`397.9`$ | $`397.9`$ | $`0.15`$ kV |
| $`V_{dc}`$ at F1 (kV) | $`401.3`$ | $`401.4`$ | $`0.24`$ kV |
| $`V_{dc}`$ at E1 (kV) | $`400.1`$ | $`400.3`$ | $`0.32`$ kV |
| $`P`$ at B2 (pu) | $`0.4743`$ | $`0.4747`$ | $`0.0006`$ pu |
| $`P`$ at B3 (pu) | $`-0.6399`$ | $`-0.6407`$ | $`0.0009`$ pu |
| $`P`$ at F1 (pu) | $`0.6250`$ | $`0.6250`$ | $`0.00003`$ pu |
| $`P`$ at E1 (pu) | $`-0.4957`$ | $`-0.4960`$ | $`0.0003`$ pu |

PSCAD's DCS2 start-up depends little on its time step: its runs at 10 µs and 2.5 µs (part R, not in the repository)
differ by 1.1–1.6 kV RMS in $`V_{dc}`$ over 0–0.2 s. The comparison therefore stays at 10 µs, with
`measurement_step_delay`, which reproduces the one-step delays of PSCAD's controls at that step.

Remaining difference: E1's DC-voltage peak, 2.8 kV high and 4.6 ms early.

## D4: droop gain of B3

PSCAD raises the B3 droop gain ×1, 2, 4, 8, 16 (3 s per level) and lowers it ×1, 1/2, …, 1/16
(`data/d4/limit.json`, `limit_up.csv`, `limit_down.csv` at 1 ms from 7.5 s). Harmony does the same in DQsym
(`harmony/d4_gain_x*.json`): from its steady-state start at ×1 the gain is raised level by level with the set-point
event `"quantity": "dc_droop"` (0.5 s, then every 0.8 s), so each level starts from the state the previous one
left. The figure shows each run from 0.1 s before its last switch.

| Gain | PSCAD | Harmony (DQsym) |
|---|---|---|
| ×1 | stable | stable |
| ×2 | stable, $`V_{dc}`$ at B3 +0.82 kV after the switch | stable, +0.82 kV |
| ×4 | stable, +0.56 kV | stable, +0.57 kV |
| ×8 | stable, +0.33 kV, ringing at 52 Hz | stable, +0.34 kV, ringing at 52 Hz |
| ×16 | unstable, 52 Hz, 13.2 kV peak to peak | unstable, 52.0 Hz, 13.6 kV peak to peak |

The amplitude of the limit cycle at ×16 is set by the ±1.2 pu limit of the power order after the droop. PSCAD's
300 Hz ripple on $`V_{dc}`$ is not in the phasor model.

![D4](results/d4_limit.svg)

PSCAD alone: [`results/d4_up_pscad.svg`](results/d4_up_pscad.svg),
[`results/d4_up_x16_zoom_pscad.svg`](results/d4_up_x16_zoom_pscad.svg),
[`results/d4_down_pscad.svg`](results/d4_down_pscad.svg), [`results/d3_step_pscad.svg`](results/d3_step_pscad.svg).

## Run

    python benchmarking/PSCAD/pscad_hvdc_grid/compare.py         (D1, D3, D4: runs the 7 DQsym cases in harmony/,
                                                                 2–5 minutes each; --runs DIR reuses results)
    python benchmarking/PSCAD/pscad_hvdc_grid/compose_scan.py    (D2, about a minute)
    python benchmarking/PSCAD/pscad_hvdc_grid/compare_startup.py (cold start, about 15 minutes; --runs DIR reuses results)
