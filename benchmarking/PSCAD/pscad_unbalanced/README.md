# Unbalanced AC grids: Harmony versus PSCAD

dq admittances of unbalanced passive elements, stability boundaries of an MMC on an untransposed line and behind
a series capacitor with one phase bypassed, and scans of the grid and the station at the station's terminal.
Harmony computes the block Park admittance $`A_0`$ and the effective admittance $`Y_{\mathrm{eff}}`$
(the abc admittance at $`f \mp f_0`$ and $`f \mp 3f_0`$, `apply_park_A0`, `apply_park_Yeff`), the sequence
admittances, $`\tilde Y = Y_{PP} - Y_{PN}Y_{NP}/Y_{NN}`$, $`\varepsilon(\Omega)`$ and the rotated passivity indices
$`\rho_0`$, $`\rho_{\mathrm{eff}}`$. PSCAD 5.1.0 (GFortran 13.2) scans each element with one dq tone per run in the fixed
frame $`\theta = 2\pi 50 t`$, $`x_d + jx_q = \tfrac{2}{3}(x_a + a x_b + a^2 x_c)e^{-j\theta}`$: a current drive (ideal
current source, $`Y = Z^{-1}`$ from the voltage response) and a voltage drive (ideal voltage source), current positive
into the element, 2 s window after 0.5 s settling, 10 µs (Case A also 1 µs). Nothing is fitted.

```
pscad_unbalanced/
  compare_passive.py     Cases A, B, C, C': A0 / Y_eff, passivity, line impedance -> results/*_passive.*, figures
  compare_stability.py   Cases D, E: Nyquist count over the controller gains -> results/*_stability.*
  compare_scans.py       Cases D, E: grid and station seen from the valve side (E1, D-S1..3, E2) -> results/*_scans.*
  dqsym_scan.py          E2 in Harmony's time domain (DQsym) -> results/dqsym_e2.json, summary_dqsym.md
  dqsym_e4.py            E4 (Case E boundary runs) in DQsym -> results/dqsym_e4_*, summary_dqsym_e4.md
  passivity_stability.py D1-D3: boundary with the closed model, passivity indices, eps0 -> results/passivity_*.json,
                         epsilon0.json, summary_passivity_stability.md, "harmony_closed" in metrics_stability.json
  harmony/  passive.json (per-phase R, L, C), lines.json (Case B line, 50/150/250 km),
            d_untransposed.json, d_transposed.json (Case D), e_0p3_yd.json, e_0p4_ynd.json (Case E),
            grid_elements.json (T1 Yd / YNd, line, series capacitors, source R of Cases D, E)
  data/     <case>/pscad_Y_dt10us.csv (f, Ydd, Ydq, Yqd, Yqq), setup.json, check*.csv;
            b<L>/pscad_Z_short.csv (PSCAD harmonic impedance solution); d_*/runs.json, runs_rule11.json,
            steady_test.json; e1_*/ (E1), e3_*/runs.json, e_*/steady_test.json;
            d_scan_*/, e2_scan/ (DLIA: pscad_Y[_offline], pscad_Ygrid, pscad_sideband, scan_state with the phasors);
            line_constants/*.out
  results/
```

## Run

```bash
python benchmarking/PSCAD/pscad_unbalanced/compare_passive.py      # PYTHONPATH=bindings/python, HARMONY_EXE
python benchmarking/PSCAD/pscad_unbalanced/compare_stability.py
python benchmarking/PSCAD/pscad_unbalanced/dqsym_scan.py           # about 25 min; before compare_scans (DQsym in the E2 figures)
python benchmarking/PSCAD/pscad_unbalanced/compare_scans.py
python benchmarking/PSCAD/pscad_unbalanced/dqsym_e4.py             # about 15 min; --compare: from the stored waveforms
python benchmarking/PSCAD/pscad_unbalanced/passivity_stability.py  # about 10 min; after compare_stability.py
```

## Cases

| Case | Element | Drive | dq frequencies |
|---|---|---|---|
| A | per phase series $`R`$–$`L`$–$`C`$ to ground: $`R = 0.05\,\Omega`$, $`L_{a,b,c} = 0.40, 0.60, 1.00`$ mH, $`C_{a,b,c} = 350, 525, 210`$ nF | current (10 µs; 1 µs for $`f \ge 4`$ kHz) | 34 points, 1 Hz–10 kHz |
| A′ | as A | voltage, 1 µs | 12 points |
| C | π-section per phase, $`R = 5\,\Omega`$, $`L = 0.1`$ H, $`C_{sh} = 62.5`$ µF (half per end), phase c $`\times 1.43`$, far end shorted | current and voltage | 39 points, 1–130 Hz |
| C′ | as C with 30 % shunt reactors ($`L_{sr} = 1.081`$ H per end), phase c reactors out, $`C`$ not scaled | current and voltage | as C |
| B | untransposed 400 kV twin-bundle line (concentric tower $`[4, 12, 9, 4]`$ m, two Kron-reduced ground wires, 100 Ω m), 50 / 150 / 250 km, far end shorted; PSCAD frequency-dependent phase model | current; voltage at 250 km | 44 / 84 / 105 points, 1 Hz–2.5 kHz with points at $`\lvert F_k - 50\rvert`$, $`F_k + 50`$ around the abc resonances $`F_k`$ |
| D | CIGRE B4 station C1 (`../pscad_mmc_gfl`, $`-640`$ MW at the valve side, $`Q = 0`$) – Yg/Δ 400/220 kV transformer – 250 km line of Case B – 400 kV source; untransposed and ideally transposed | gain sweeps | — |
| D-S1, D-S2, D-S3 | Case D in operation (untransposed, transposed at PLL Gp 75; untransposed at Gp 106), DLIA at the valve-side terminal | series voltage (0.003 pu to 5 Hz, 0.01 pu 15–45 Hz, else 0.03 pu) | 49 points, 0.5 Hz–2 kHz |
| E1 | Case E grid seen from the valve side, valves disconnected: T1 Y/Δ (star neutral floating, Yd) or Yg/Δ (YNd), series capacitor at the station end of the transposed line, phases a, b $`X_C = k_s X_{L1}`$ ($`k_s`$ 0.3–0.6, 132.6–66.3 µF), phase c bypassed (1 µΩ), source R 0.01 Ω | current and voltage | 55 points, 1 Hz–1 kHz |
| E2 | Case E ($`k_s`$ 0.3, Yd) in operation, DLIA as D-S | as D-S | 49 points |
| E3, E4 | Case E, $`k_s`$ 0.3 Yd and 0.4 YNd: PLL gain sweep; waveforms at the last stable / first unstable gain | gain sweeps | — |

## Passive elements (`compare_passive.py`)

Harmony's abc admittances come from its own components (`y_matrix`): the per-phase R, L, C of `harmony/passive.json`
and the `overhead_line` of `harmony/lines.json`. Harmony's Park maps give the q axis with the opposite sign of the
PSCAD frame, which is the frame of the paper; Harmony's matrices are compared as $`T\,Y\,T`$, $`T = \mathrm{diag}(1, -1)`$.

Three dq models of the same abc admittance (`stability_assessment` / `equivalent_impedance` options):

| Model | Held at the port | Equals (direct tone response) |
|---|---|---|
| $`A_0`$ (`yeff: false`) | sideband voltages zero | voltage drive, $`3\times 10^{-13}`$ |
| $`Y_{\mathrm{eff}}`$ (`yeff: true`, `yeff_zero_sequence: "open"`, default) | sideband currents and zero-sequence current zero: $`\tilde Y_0`$, negative and zero sequence eliminated | current drive, $`3\times 10^{-15}`$ |
| $`Y_{\mathrm{eff}}`$, grounded (`yeff_zero_sequence: "grounded"`) | sideband currents zero, zero-sequence voltage zero: $`\tilde Y = Y_{PP} - Y_{PN}Y_{NP}/Y_{NN}`$ | neither (0.40 at Case A, 10 kHz) |

Relative Frobenius error $`\lVert Y - Y_{\mathrm{PSCAD}}\rVert_F / \lVert Y_{\mathrm{PSCAD}}\rVert_F`$, median / max:

| Case | Drive | Points | $`A_0`$ | $`Y_{\mathrm{eff}}`$ | $`Y_{\mathrm{eff}}`$, grounded |
|---|---|---:|---|---|---|
| A, 10 µs | current | 34 | 0.18 / 28 | $`9.7\times10^{-3}`$ / 0.37 (10 kHz) | 0.075 / 21 |
| A, 1 µs ($`f \ge 4`$ kHz) | current | 18 | 1.7 / 33 | $`1.2\times10^{-3}`$ / $`3.6\times10^{-3}`$ | 0.30 / 33 |
| A′, 1 µs | voltage | 12 | $`3.5\times10^{-3}`$ / 0.13 (8.9 kHz) | 0.57 / 25 | 0.48 / 800 |
| C | current | 39 | 0.032 / 0.17 | $`1.7\times10^{-6}`$ / $`1.7\times10^{-5}`$ | 0.019 / 0.14 |
| C | voltage | 39 | $`1.1\times10^{-6}`$ / $`1.7\times10^{-5}`$ | 0.032 / 0.16 | 0.022 / 0.066 |
| C′ | current | 39 | $`3.2\times10^{-3}`$ / 0.028 | $`4.9\times10^{-6}`$ / $`1.3\times10^{-4}`$ | $`1.7\times10^{-3}`$ / 0.015 |
| C′ | voltage | 39 | $`1.0\times10^{-6}`$ / $`1.8\times10^{-5}`$ | $`3.2\times10^{-3}`$ / 0.028 | $`1.5\times10^{-3}`$ / 0.014 |
| B 50 km | current | 44 | 0.092 / 0.46 | $`1.6\times10^{-3}`$ / 0.016 | 0.086 / 1.1 |
| B 150 km | current | 84 | 0.21 / 1.6 | $`1.9\times10^{-3}`$ / 0.014 | 0.23 / 2.0 |
| B 250 km | current | 105 | 0.13 / 0.81 | $`1.2\times10^{-3}`$ / $`8.6\times10^{-3}`$ | 0.13 / 0.92 |
| B 250 km | voltage | 105 | $`9.7\times10^{-4}`$ / 0.012 | 0.13 / 1.3 | 0.030 / 0.45 |

$`Y_{\mathrm{eff}}`$ to order 3 (`yeff_order` 3, the sideband chain to $`f \mp 6f_0`$; dotted in the figures) equals
order 1 to $`10^{-16}`$–$`4.3\times10^{-15}`$ in every case (`results/summary_passive.md`): for an element that is
time-invariant in abc, the chain beyond the first sideband pair contributes nothing.

Remaining differences: Case A above 4 kHz at 10 µs and Case A′ near the series resonances (8.9–9.0 kHz) are the
EMTDC trapezoidal discretisation (the scans agree with the discretised analytic admittance to $`3\times10^{-12}`$ and
$`2.6\times10^{-9}`$, `data/a*/check_warped*.csv`); Case B is the frequency-dependent phase model and the 10 µs step
(PSCAD's own harmonic impedance, converted with the same maps, differs from its scans by up to 1.6 %,
`data/b*/check_vs_harmonic.csv`). Harmony's line impedance with the far end shorted against PSCAD's harmonic
impedance solution (1 Hz–2.6 kHz, 1 Hz steps): median $`6.7\times10^{-5}`$ / $`1.4\times10^{-4}`$ / $`1.7\times10^{-4}`$,
max $`1.7\times10^{-3}`$ / $`2.3\times10^{-3}`$ / $`2.0\times10^{-3}`$ at 50 / 150 / 250 km.

Line constants at 50 Hz (per km, 250 km line; Harmony from a 1 km copy, PSCAD `data/line_constants/unb_b250_LINE1.out`):

| | $`R_1`$ [Ω] | $`L_1`$ [mH] | $`C_1`$ [nF] | $`R_0`$ [Ω] | $`L_0`$ [mH] | $`C_0`$ [nF] | $`Z_{NP}`$ [Ω] |
|---|---:|---:|---:|---:|---:|---:|---:|
| Harmony | 0.032538 | 1.018659 | 11.7476 | 0.256545 | 3.000683 | 8.02185 | $`-0.000588 - j0.024886`$ |
| PSCAD | 0.032538 | 1.01866 | 11.748 | 0.25655 | 3.00068 | 8.0220 | $`-0.000588 - j0.024886`$ |

### Rotated passivity (Case C, C′)

$`\rho(\omega) = \lambda_{\min}(Y^H S^H + S Y)`$ with $`S = \begin{bmatrix}0 & -1\\ 1 & 0\end{bmatrix}`$ (eq. 15); the
closed forms (16), (17) (with $`\tilde Y_0`$ for $`Y_{\mathrm{eff}}`$) equal the eigenvalue index to $`10^{-16}`$. First sign
change (dq frequency, Hz):

| | $`\rho_0`$ ($`A_0`$) | $`\rho_{\mathrm{eff}}`$ ($`Y_{\mathrm{eff}}`$) | $`\rho_{\mathrm{eff}}`$, grounded | PSCAD voltage drive | PSCAD current drive |
|---|---:|---:|---:|---:|---:|
| C ($`C_{sh,c} = 1.43\,C_{sh}`$) | 33.82 | 39.26 | 31.06 (also 33.82, 38.15) | 33.82 | 39.26 |
| C′ (phase c reactors out) | 42.44 | 42.82 | 42.44 | 42.45 | 42.74 |

$`f_{TH}`$ (first sign change of the imaginary part above 50 Hz) and $`f_c`$: C 83.8 / 33.8 Hz ($`A_0`$, $`Y_{PP}`$),
89.2 / 39.2 Hz ($`Y_{\mathrm{eff}}`$, $`\tilde Y_0`$), 81.0 / 31.0 Hz (grounded, $`\tilde Y`$); C′ 92.4, 92.8, 92.4 Hz.

![Case C passivity](results/c_passivity.svg)

Critical frequency against the increase of the phase-c shunt capacitance (`fc_sweep.py`, `results/fc_sweep.json`;
the paper's Table I and Fig. 4). At $`C_{sh,c} = 1.43\,C_{sh}`$: balanced 89.68 / 39.68 Hz ($`f_{TH}`$ / $`f_c`$),
$`A_0`$ 83.82 / 33.82 Hz, $`Y_{\mathrm{eff}}`$ 89.26 / 39.26 Hz, $`Y_{\mathrm{eff}}`$ grounded 81.06 / 31.06 Hz. Over
0–60 % the $`f_c`$ of $`Y_{\mathrm{eff}}`$ stays between 38.6 and 39.7 Hz; $`A_0`$ falls to 31.8 Hz, the grounded form to 27.2 Hz.

![Critical frequency](results/fc_sweep.svg)

![Case A](results/a_overlay.svg)

![Case A, zoom](results/a_overlay_zoom.svg)

![Case C](results/c_overlay.svg)

![Case C, zoom](results/c_overlay_zoom.svg)

![Case C'](results/cr_overlay.svg)

![Case C', zoom](results/cr_overlay_zoom.svg)

![Case B, 250 km](results/b250_overlay.svg)

![Case B, 250 km, zoom](results/b250_overlay_zoom.svg)

Each case also has a zoom (`*_overlay_zoom`, linear frequency axis): Case A 5–10 kHz, Case B 350–2500 Hz, Cases C and C′ 20–130 Hz. Figures in `results/` as svg, pdf and png (LaTeX text with `HARMONY_USETEX=1`).

## Cases D and E: stability boundaries (`compare_stability.py`)

`harmony/d_untransposed.json`, `harmony/d_transposed.json`: station C1 of `../pscad_mmc_gfl/harmony/c1.json` at the
operating point of the PSCAD steady state (valve side $`-640`$ MW, $`Q = 0`$; valve voltage 170.6 / 170.1 kV peak from
PSCAD's grid-side positive-sequence voltage 312.4 kV peak through the transformer), `transformer_ydelta_real`
400/220 kV with $`0.363 + j10.89\,\Omega`$ at the valve side (checked: ratio 0.550, $`-30°`$, no zero-sequence path) and
the magnetising current of PSCAD's T1 (1 %, open-circuit reactance 100 pu: $`L_m = 99.91`$ pu at the 400 kV side, no-load
loss 0 as $`R_m = 10^5`$ pu), the 250 km `overhead_line` of Case B (`"transposed": true` for the transposed variant), a
400 kV source with $`R_s = 0.01\,\Omega`$, an ideal 400 kV DC source. Case E (`harmony/e_0p3_yd.json`,
`harmony/e_0p4_ynd.json`): the transposed variant with the series capacitor at the station end of the line (phases a, b
132.6 / 99.5 µF, phase c bypassed by 1 µΩ), T1 with the star neutral floating (`"neutral_primary": "floating"`, Yd) or
grounded (YNd), valve voltage from PSCAD's valve-side positive sequence (177.8 / 180.2 kV peak). Verdict: generalized
Nyquist count of the system (`stability_assessment`, `location: system`), with the AC network as block $`A_0`$ and as
$`Y_{\mathrm{eff}}`$. The gains are multiplied as in PSCAD: PLL $`k_p = 300\,k / V_{ac}`$, $`k_i = 200 / V_{ac}`$ with $`V_{ac}`$ the valve voltage of the case (PSCAD's PLL acts on the angle error, Gp $`= 300\,k`$, Gi 200; Harmony's on $`v_q`$ in V), current controller
$`k_p = 29.04\,k\;\Omega`$ ($`K_p = 0.48\,k`$). The Δ winding removes the zero sequence at the station, so the two
zero-sequence options of $`Y_{\mathrm{eff}}`$ give the same result here. PSCAD's verdict: $`i_d`$ envelope after a +0.02 pu
Q step, stable if it decays ($`\sigma < 0`$) and stays below 0.1 pu over the last 0.5 s (`runs_rule11.json` for Case D).

| Sweep | Variant | PSCAD: last stable – first unstable $`k`$ (f) | Harmony $`A_0`$ (critical mode) | Harmony $`Y_{\mathrm{eff}}`$ (critical mode) | Harmony $`Y_{\mathrm{eff}}`$, order 3 |
|---|---|---|---|---|---|
| D-PLL | untransposed | 0.3536 – 0.4205 (29 Hz) | 0.399 – 0.423 (28.6 Hz) | 0.399 – 0.423 (28.6 Hz) | 0.399 – 0.423 |
| D-PLL | transposed | 0.3856 – 0.4205 (29 Hz) | 0.399 – 0.423 (28.6 Hz) | 0.399 – 0.423 (28.6 Hz) | 0.399 – 0.423 |
| D-OCC, PLL Gp 300 | untransposed | 1.4142 – 1.2968, unstable below (5–21 Hz; 34 Hz at 1.4142) | 1.414 – 1.320 (33.2 Hz) | 1.414 – 1.320 (33.2 Hz) | 1.414 – 1.320 |
| D-OCC, PLL Gp 75 | untransposed | 16 – 16.83 (2.18 kHz; 5–7 Hz from 17.7) | 11.3 – 12.3 (≈ 2.2 kHz) | 8.72 – 9.51 (≈ 2.2 kHz) | 8.72 – 9.51 |
| D-OCC, PLL Gp 75 | transposed | 16 – 16.83 (2.06 kHz) | 8.00 – 8.72 (≈ 2.2 kHz) | 8.00 – 8.72 (≈ 2.2 kHz) | 8.00 – 8.72 |
| E-PLL | $`k_s`$ 0.3, Yd | 0.4024 – 0.42 (46 Hz) | 0.399 – 0.423 (46.1 Hz) | 0.336 – 0.356 (45.3 Hz) | 0.336 – 0.356 |
| E-PLL | $`k_s`$ 0.4, YNd | 0.4787 – 0.50 (30 Hz) | 0.474 – 0.502 (29.6 Hz) | 0.399 – 0.423 (45.1 Hz) | 0.399 – 0.423 |

Harmony's grid ($`k`$ steps of 6 % (PLL), 9 % (OCC, Gp 75), 7 % (OCC, Gp 300)) and PSCAD's bisection (ratio ≤ 1.1 in
Case D, ≤ 1.05 in Case E) bound the boundary to the step. Remaining differences: the Case D PLL boundary of PSCAD
(0.35–0.42 untransposed, 0.39–0.42 transposed) overlaps Harmony's (0.399–0.423 for both variants, $`A_0`$ and $`Y_{\mathrm{eff}}`$ alike) and the mode
frequency agrees (28.6 vs 29 Hz). The current-controller boundary at
PLL Gp 300 agrees (1.32–1.41 against 1.30–1.41, 33 vs 34 Hz). At PLL Gp 75 both find the same instability, a 2.1–2.2 kHz
mode of the current loop with the 2 kHz measurement filter: the station alone (`eigen_analysis`) has unstable poles at
1.9–2.3 kHz from $`k \approx 8`$ (4 open-loop right-half-plane poles), which the network stabilises up to $`k = 8`$–12 in
Harmony and up to 16 in PSCAD. Harmony is conservative by a factor 1.4–1.8 in the gain; at these frequencies the
controller sampling delay, the measurement filter, the 10 µs discretisation and the line and transformer models at 2 kHz
differ. (The mode frequency in the table is that of these poles; the margin file's "critical mode" estimate picks a
well-damped 6 Hz mode, $`\zeta \approx 37\,\%`$.) PSCAD shows 5–7 Hz limit cycles from $`k = 17.7`$.

In Case E, $`A_0`$ finds PSCAD's mode (46.1 vs 46 Hz, 29.6 vs 30 Hz) and its bracket contains PSCAD's in both cases; $`Y_{\mathrm{eff}}`$ is
about 16 % low. $`Y_{\mathrm{eff}}`$ takes the sideband currents of the grid as zero, while the station at the terminal
carries them. $`Y_{\mathrm{eff}}`$ to order 3 (`yeff_order` 3) gives the same boundaries as order 1 in every sweep of
Cases D and E (`results/summary_stability.md`). The scans below show what sets the station's share in the sidebands. The PSCAD waveforms at the boundaries
(Case D 20 µs, 17 MB each; Case E 100 µs, 4.6 MB each, `data/e4_*/setup.json`) are not stored here; the Case E runs
are compared with DQsym in [E4](#e4-the-case-e-boundaries-in-the-time-domain-dqsym_e4py).

## Cases D and E: grid and station seen from the valve side (`compare_scans.py`)

Harmony: the elements of `harmony/grid_elements.json` (`y_matrix` of T1, the line, the series capacitor with its bypass,
the source resistance) connected as in PSCAD and reduced to the valve-side terminal; the station is `mmc` alone
(`y_matrix`) at the operating point of the scan (valve voltage, P, Q of `steady_test.json`, the scan's PLL gain), mapped
to the DLIA convention as $`-T\,Y\,T`$ (as `../pscad_mmc_gfl`). All models in PSCAD's frame; the DLIA scans in the frame
$`2\pi 50 t + \mathrm{FrameDeg}`$ (the valve voltage on the d axis), into which Harmony's matrices are rotated.

### E1: the Case E grid alone

The current drive measures $`Y_{\mathrm{eff}}`$ and the voltage drive $`A_0`$ (as Cases A–C). Relative error, median / max
(at Hz):

| $`k_s`$, T1 | $`Y_{\mathrm{eff}}`$ vs current drive | $`A_0`$ vs voltage drive | Peaks of $`\sigma_{\max}(Y)`$ 10–46 Hz, current drive: Harmony / PSCAD | voltage drive: Harmony / PSCAD |
|---|---|---|---|---|
| 0.3, Yd | $`9.5\times10^{-4}`$ / $`6.7\times10^{-3}`$ (1000) | $`9.6\times10^{-4}`$ / $`6.7\times10^{-3}`$ (1000) | 31.5 / 31 | 27.0, 37.1 / 27, 37 |
| 0.4, Yd | $`1.1\times10^{-3}`$ / 0.014 (52) | $`9.9\times10^{-4}`$ / $`6.7\times10^{-3}`$ (1000) | 28.6 / 29 | 23.5, 35.1 / 23, 35 |
| 0.4, YNd | $`2.8\times10^{-3}`$ / 0.016 (39) | $`3.0\times10^{-3}`$ / $`6.7\times10^{-3}`$ (1000) | 27.3, 40.3 / 27, 40 | 23.5, 30.5 / 23, 31 |
| 0.5, Yd | $`1.2\times10^{-3}`$ / 0.014 (52) | $`1.1\times10^{-3}`$ / $`6.6\times10^{-3}`$ (1000) | 26.1 / 26 | 20.4, 33.3 / 20, 33 |
| 0.5, YNd | $`3.2\times10^{-3}`$ / 0.018 (38) | $`3.2\times10^{-3}`$ / $`6.6\times10^{-3}`$ (1000) | 24.7, 39.1 / 25, 39 | 20.5, 28.2 / 20, 28 |
| 0.6, Yd | $`1.4\times10^{-3}`$ / 0.026 (52) | $`1.4\times10^{-3}`$ / $`6.6\times10^{-3}`$ (1000) | 23.8 / 24 | 17.7, 31.7 / 18, 32 |

The PSCAD peaks are on its 1 Hz grid. Each drive measures its own model: the other one is off by a median of 0.27–0.48
and up to 1.6–8.9 at the resonances. The largest errors of the current drive are at 48 and 52 Hz, next to the barely damped series mode of the
capacitors with the magnetising inductance (abc ≈ 1.25 Hz), where PSCAD's window halves differ by 0.2–0.5 %.
Harmony's $`Y_{\mathrm{eff}}`$ to order 3 equals order 1 to $`2.6\times10^{-16}`$–$`1.9\times10^{-15}`$ on these grids
(dotted in the figures).

![E1, k_s 0.3, Yd](results/e1_0p3_yd_overlay.svg)

![E1, k_s 0.4, YNd](results/e1_0p4_ynd_overlay.svg)

### DLIA scans D-S1, D-S2, D-S3, E2: station and grid side

The DLIA block is a series voltage source between the transformer and the station. Station side: $`I\,V^{-1}`$ at the
station terminal (`pscad_Y_offline`, the baseline-subtracted phasors; at D-S3 28 Hz the 0.003 pu point). Grid side:
$`-I\,V_{grid}^{-1}`$ with $`V_{grid} = V + E`$, $`E`$ the injected voltage, recomputed from the stored phasors with
$`E`$ applied one step (10 µs) late, $`E\,e^{-j\omega\Delta t}`$, as EMTDC applies a controlled source (`pscad_Ygrid`
takes the commanded $`E`$; with it the E2 grid side differs from PSCAD's own E1 scan of the same grid by 1.2–15 % at
200–1000 Hz, with the delay by 0.03–0.5 % at 200–700 Hz and 2.5 % at 1 kHz).

At the sidebands $`f \mp 100`$ Hz the grid is connected to the station, so the grid side is neither $`A_0`$ (sideband
voltages zero) nor $`Y_{\mathrm{eff}}`$ (sideband currents zero). Harmony's model of the scan closes the grid's sideband
blocks with the station: $`Y_{grid} = A_0 - C_-\,(A_0(f-100) + Y_{st}(f-100))^{-1} C_+ - C_+\,(A_0(f+100) + Y_{st}(f+100))^{-1} C_-`$
("closed"). Relative error, median / max (at Hz):

| Scan | Station | Grid, closed | Grid, $`A_0`$ | Grid, $`Y_{\mathrm{eff}}`$ |
|---|---|---|---|---|
| D-S1 (untransposed, Gp 75) | $`4.3\times10^{-3}`$ / 0.063 (150) | $`3.6\times10^{-3}`$ / 0.016 (1500) | $`5.8\times10^{-3}`$ / 0.18 (400) | $`4.7\times10^{-3}`$ / 0.17 (310) |
| D-S2 (transposed, Gp 75) | $`4.1\times10^{-3}`$ / 0.063 (150) | $`9.1\times10^{-4}`$ / 0.030 (1000) | same | same |
| D-S3 (untransposed, Gp 106) | $`4.3\times10^{-3}`$ / 0.064 (150) | $`3.7\times10^{-3}`$ / 0.016 (1500) | $`6.2\times10^{-3}`$ / 0.18 (400) | $`5.2\times10^{-3}`$ / 0.17 (310) |
| E2 ($`k_s`$ 0.3, Yd, Gp 75) | $`5.0\times10^{-3}`$ / 0.065 (150) | $`8.8\times10^{-3}`$ / 0.25 (38) | 0.051 / 1.35 (38) | 0.038 / 1.13 (54) |

Station: 0.4–1.3 % at 10–100 Hz (E2 2.8 % at 50–100 Hz); the 150 Hz point (6 %) is the third-harmonic point of `../pscad_mmc_gfl`. Grid: the
transposed line is balanced (no sidebands, the three models coincide). E2 is a system-level check at 15–40 Hz, not a
grid check: there the series resonance couples the grid's sidebands strongly, and the result is set by the station's
behaviour at the sidebands at its unbalanced operating point (valve 3.6 % negative-sequence voltage, 6.2 %
negative-sequence current). The grid itself is checked by E1. Closed by Harmony's time-invariant dq station
(linearised about a balanced operating point), the model is 5–25 % off at 15–40 Hz (0.3–1 % elsewhere); closing it with
PSCAD's own measured station admittance instead gives the same, and the truncation of the sideband chain does not
matter: closed to order 3 (the station's 2×2 on every sideband to $`f \mp 300`$ Hz) the result changes only in the
fourth digit (50–100 Hz band 3.938 → 3.937 %). Harmony's time domain, which keeps the unbalanced operating point, reproduces the band
(below).

![E2, grid side](results/e2_scan_grid.svg)

![E2, station side](results/e2_scan_device.svg)

![D-S1, grid side](results/d_scan_u025_grid.svg)

### E2 in the time domain (`dqsym_scan.py`)

The scan repeated in DQsym: the Case E network with station C1 (`mmc`, arm-averaged, `n_keep` 5), the DLIA block as a
series `ac_source` between the transformer and the station whose voltage is a tone of 0.01 pu (0.03 pu at 70 and
140 Hz) built from ramp events, a d run and a q run per frequency, a run without injection subtracted, phasors by least
squares over 2 s after 1 s, 10 µs. The MMC measures the instantaneous quantity (`instantaneous_measurement`, the
default) and, as PSCAD's B4 controller, has `measurement_step_delay` and `ccc_all_components`: its 50 Hz
negative-sequence impedance at the operating point is 43.7 Ω (PSCAD 42.9 Ω; valve 3.54 % negative-sequence voltage,
5.99 % current; without the two B4 options 36 Ω). With the positive-sequence fundamental phasor alone
(`"instantaneous_measurement": false`) the controller does not see the negative sequence and the station has 8 Ω, the
arm impedance.
Operating point: valve 0.990 pu, $`-641`$ MW. Relative error against the PSCAD scan (DQsym is drawn as diamonds in the two E2 figures above):

| f (dq, Hz) | 15 | 20 | 25 | 28 | 30 | 33 | 36 | 38 | 40 | 45 | 70 | 140 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| grid, DQsym | 0.005 | 0.006 | 0.012 | 0.019 | 0.028 | 0.045 | 0.055 | 0.039 | 0.009 | 0.004 | 0.038 | 0.005 |
| grid, closed (frequency domain) | 0.055 | 0.050 | 0.062 | 0.090 | 0.128 | 0.173 | 0.180 | 0.252 | 0.071 | 0.006 | 0.048 | 0.001 |
| station, DQsym | 0.003 | 0.003 | 0.004 | 0.005 | 0.008 | 0.015 | 0.025 | 0.010 | 0.008 | 0.010 | 0.009 | 0.005 |
| station, frequency domain | 0.004 | 0.004 | 0.005 | 0.006 | 0.006 | 0.009 | 0.013 | 0.011 | 0.007 | 0.003 | 0.010 | 0.004 |

DQsym's network alone (Case E grid, voltage drive) agrees with E1 within 0.1–2.5 % up to 70 Hz (the line parameters are
frozen at 50 Hz in the ladder). The grid and the station are each reproduced by Harmony's frequency-domain models; the
E2 grid side at 15–40 Hz needs the station linearised about its unbalanced operating point, which the frequency-domain
`mmc` does not have and DQsym has.

### E4: the Case E boundaries in the time domain (`dqsym_e4.py`)

PSCAD's runs at the Case E boundaries (`data/e4_*/setup.json`: from the snapshot, PLL $`G_p = 300k`$, $`Q_{ref}`$
$`+0.02`$ pu (16 MVAr into the station) at 4 s, 3 s recorded) repeated in DQsym with the network and station of the E2
scan, 10 µs, from the steady state, the step 2 s after the start. Both records are judged by PSCAD's rule 1.1 on $`i_d`$
(the steady 50–300 Hz lines removed; envelope = peak-to-peak in 50 ms windows; $`\sigma`$ = slope of its logarithm from
0.1 s after the step; stable if $`\sigma < 0`$ and the envelope over the last 0.5 s < 0.1 pu), with $`i_d`$ taken from
the abc waveforms in the frame of the valve voltage for both programs (on PSCAD's records within 0.013 1/s of PSCAD's
own PLL-frame $`\sigma`$, same verdicts). `results/summary_dqsym_e4.md`:

| Candidate | $`k`$ | PSCAD $`\sigma`$ (1/s), mode | DQsym $`\sigma`$ (1/s), mode |
|---|---:|---|---|
| $`k_s`$ 0.3, Yd | 0.4024 | $`-0.17`$, 46 Hz (stable) | $`+0.08`$, 46 Hz (unstable) |
| | 0.42 | $`+0.31`$, 46 Hz (unstable) | $`+0.49`$, 46 Hz (unstable) |
| $`k_s`$ 0.4, YNd | 0.4787 | $`-0.53`$, 30 Hz (stable) | $`-0.87`$, 30 Hz (stable) |
| | 0.50 | $`+0.58`$, 30 Hz (unstable) | $`+0.26`$, 30 Hz (unstable) |

DQsym at further gains ($`\sigma`$ in 1/s): $`k_s`$ 0.3 Yd: 0.36 $`-0.89`$, 0.38 $`-0.46`$, 0.39 $`-0.23`$, 0.41
$`+0.26`$; $`k_s`$ 0.4 YNd: 0.45 $`-2.27`$, 0.47 $`-1.35`$, 0.49 $`-0.28`$, 0.51 $`+0.85`$. Boundaries:

| Candidate | PSCAD | DQsym | Harmony $`A_0`$ (frequency domain) |
|---|---|---|---|
| $`k_s`$ 0.3, Yd | 0.4024 – 0.42 (46 Hz) | 0.39 – 0.4024 (46 Hz) | 0.399 – 0.423 (46.1 Hz) |
| $`k_s`$ 0.4, YNd | 0.4787 – 0.50 (30 Hz) | 0.49 – 0.50 (30 Hz) | 0.474 – 0.502 (29.6 Hz) |

The Q step (16.0 MVAr in both), the 100 Hz ripple of the unbalanced operating point (122 against 123 MVAr peak-to-peak
before the step at $`k_s`$ 0.3, $`k = 0.4024`$) and the mode frequencies agree. With $`\sigma = 0`$ interpolated, DQsym's
boundary is 0.399 ($`k_s`$ 0.3) and 0.495 ($`k_s`$ 0.4) against PSCAD's 0.408 and 0.489: 2 % below and 1 % above; the
frequency-domain $`A_0`$ brackets contain both. Near the boundary $`\sigma`$ changes in DQsym by about 24 1/s per unit of
$`k`$ at $`k_s`$ 0.3 and 54 at $`k_s`$ 0.4, so the differences of $`+0.25`$ and $`-0.34`$ 1/s in $`\sigma`$ at PSCAD's
last stable gains are 0.010 and 0.006 in $`k`$. The DQsym waveforms (3.3 MB each) are written to `results/dqsym_e4/` and not
stored here.

![E4, k_s 0.3, Yd](results/dqsym_e4_0p3_yd.svg)

![E4, k_s 0.4, YNd](results/dqsym_e4_0p4_ynd.svg)

## D1–D3: boundary with the closed model, passivity indices, $`\varepsilon_0`$ (`passivity_stability.py`)

D1 = Case D on the untransposed line, D2 = Case E $`k_s`$ 0.3 Yd, D3 = Case E $`k_s`$ 0.4 YNd (PLL sweeps, $`G_p = 300k`$).
In Python from Harmony's element admittances, with the grid as $`A_0`$, as $`Y_{\mathrm{eff}}`$ and as the closed model
$`Y_{cl} = A_0 - C_-(A_0(f-100) + Y_{st}(f-100))^{-1}C_+ - C_+(A_0(f+100) + Y_{st}(f+100))^{-1}C_-`$ with the station
$`Y_{st}`$ of that gain (load convention, PSCAD's frame).

**Boundary.** The closed-loop poles are the zeros of $`\det(Y_{st} + Y_{grid})`$, from a rational (AAA) fit of its samples
on $`j2\pi f`$, 15–60 Hz in 0.1 Hz steps; unstable if a pole has $`\sigma > 0`$. Gains: the grid of `compare_stability.py`
up to $`k = 0.8`$ (`results/metrics_stability.json`, key `harmony_closed`; `results/summary_passivity_stability.md`):

| | PSCAD | $`A_0`$ | $`Y_{\mathrm{eff}}`$ | closed | $`k`$ at $`\sigma = 0`$: $`A_0`$ / $`Y_{\mathrm{eff}}`$ / closed | mode (Hz) |
|---|---|---|---|---|---|---|
| D1 | 0.3536 – 0.4205 | 0.399 – 0.423 | 0.399 – 0.423 | 0.399 – 0.423 | 0.421 / 0.418 / 0.422 | 28.6 |
| D2 | 0.4024 – 0.42 | 0.399 – 0.423 | 0.336 – 0.356 | 0.399 – 0.423 | 0.407 / 0.339 / 0.401 | 46.1 / 45.3 / 45.7 |
| D3 | 0.4787 – 0.50 | 0.502 – 0.532 | 0.356 – 0.377 | 0.474 – 0.502 | 0.505 / 0.361 / 0.498 | 29.9 / 45.2 / 29.8 |

The pole verdicts equal the generalized Nyquist count of `compare_stability.py` at all 25 gains of D1 and D2 ($`A_0`$ and
$`Y_{\mathrm{eff}}`$). In D3 they differ at three gains where the critical pole has $`|\sigma| < 0.8`$ 1/s: $`A_0`$ at 0.5024
(count unstable, pole $`\sigma = -0.13`$ 1/s) and $`Y_{\mathrm{eff}}`$ at 0.3767 and 0.3991 (count stable, poles $`+0.32`$
and $`+0.77`$ 1/s at 45 Hz); the damping of the critical mode in the margin file of the same C++ runs has the sign of the
poles ($`\zeta = +0.0008`$, $`-0.0011`$, $`-0.0027`$). In the closed model a mode at $`f`$ also appears at $`100 - f`$ with
the same $`\sigma`$ (45.7 and 54.3 Hz in D2). With $`Y_{\mathrm{eff}}`$, D3 loses stability through a 45 Hz mode that
$`A_0`$ and the closed model do not have near the axis (their nearest poles between 39 and 51 Hz have $`\sigma \approx -6`$
and $`-5`$ 1/s at $`k = 0.42`$); the 30 Hz mode of PSCAD crosses at 0.50 with $`Y_{\mathrm{eff}}`$ as well.

**Passivity indices.** Ordinary $`\nu(Y) = \lambda_{\min}(Y + Y^H)`$ and rotated $`\rho(Y) = \lambda_{\min}(Y^H S^H + S Y)`$
(eq. 15), both without the factor 1/2 of the certificate toolbox's $`\lambda_{\min}(\mathrm{Her}\,Y)`$; for the grid model,
for the station, and their sum (the index of $`Y_{grid} + Y_{st}`$ is stored as `of_sum`). $`f_{rot}`$: the frequency up to
which the summed rotated index stays $`\ge 0`$ (from 1 Hz); $`f_{ord}`$: the frequency above which the summed ordinary index
stays $`\ge 0`$ (to 100 Hz); $`\Delta f = f_{rot} - f_{ord}`$, the overlap of the two certified bands (negative: a gap).
`results/passivity_margin.json` has $`f_{ord}`$, $`f_{rot}`$, $`\Delta f`$ against $`k`$ for the three grid models and the
gain where $`\Delta f`$ changes sign; `results/passivity_curves.json` the index curves at the gains of the scans ($`k`$ 0.25
and 0.353 in D1, 0.25 in D2) on 1–100 Hz. Closed model:

| | $`k = 0.2`$: $`f_{ord}`$ / $`f_{rot}`$ / $`\Delta f`$ (Hz) | $`k = 0.3991`$ | $`k = 0.7962`$ | $`\Delta f = 0`$ at $`k`$ |
|---|---|---|---|---|
| D1 | 43.0 / 29.4 / $`-13.6`$ | 49.1 / 28.0 / $`-21.1`$ | 61.3 / 28.1 / $`-33.2`$ | none in 0.2–0.8 |
| D2 | 41.5 / 30.6 / $`-10.9`$ | 55.1 / 29.2 / $`-25.9`$ | 60.5 / 29.3 / $`-31.3`$ | none in 0.2–0.8 |
| D3 | 21.4 / 27.3 / $`+5.9`$ | 48.0 / 27.3 / $`-20.7`$ | 60.5 / 27.4 / $`-33.1`$ | 0.203 |

**$`\varepsilon_0`$** $`= \sqrt{|Y_{PP} - \tilde Y_0| / |Y_{PP}|}`$ of the grid at the valve port (zero sequence open), at the abc
frequencies $`50 \mp f_m`$ of the critical mode at the first unstable gain (`results/epsilon0.json`): D1 0.053 / 0.055
(21.4 and 78.6 Hz), D2 0.57 / 0.018 (4 and 96 Hz), D3 1.02–1.05 / 0.036 (20 and 80 Hz).

The curves of the scan figures as numbers: `results/<scan>_models.json` (`e2_scan`, `d_scan_u025`, `d_scan_t025`,
`d_scan_u0354`): $`A_0`$, $`Y_{\mathrm{eff}}`$, closed (order 1 and 3) and the station on the frequency grid of the figures, the
PSCAD points and, for E2, the DQsym points.
