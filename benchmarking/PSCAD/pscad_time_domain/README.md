# Time domain (DQsym) versus PSCAD: PV, WT4, WT3, 2LC GFL, 2LC GFM and synchronous machine

A step of the active-power reference ($`-0.1`$ pu) and a step of the grid voltage ($`-5\,\%`$) in the PSCAD models of
the device benchmarks (`pscad_pv`, `pscad_wt4`, `pscad_wt3`, `pscad_2lc_gfl`, `pscad_2lc_gfm`,
`pscad_sg_controls`), 12 runs of 22 Nov 2026, against Harmony's DQsym on the same device behind the same grid.
PSCAD files are not included. Other time-domain comparisons are in `pscad_hvdc_p2p`, `pscad_hvdc_grid` (MMC) and
`pscad_lines`.

## Set-up

PSCAD: a cold start to the snapshot of the scan, the event 0.5 s later, 3 s recorded (10 µs; PV 12.5 µs, SG 20 µs;
stored here at 100 µs up to 0.3 s after the event and 1 ms after that, `data/<device>_<pstep|vstep>.csv`, with the
run description in the `.json` next to it). The source time constants were set to 0, so the voltage step is a step.

Harmony (`harmony/<device>_<pstep|vstep>.json`, written by `make_cases.py`): the device of its scan benchmark,
unchanged except where the table says so, behind the grid of the PSCAD model; DQsym with `n_keep` 2, 5 µs, started
in steady state, the event at 0.5 s as a set-point event. Nothing is fitted.

| Device | PSCAD case | Grid in both programs | P step | Voltage step |
|---|---|---|---|---|
| PV | `pscad_pv` base case (1000 W/m², 25 °C), 50 Hz | imposed terminal voltage, 315 V (Harmony: source + 1 nH) | `pref` 1 009 604 → 908 643 W | terminal voltage $`\times 0.95`$ |
| WT4 | `pscad_wt4` W1 (11 m/s, 2 MW) | 690 V source behind $`0.0357\ \Omega \angle 84.29^\circ`$ (0.15 pu on 2 MVA): $`2.371`$ mΩ + ($`1.0696\ \Omega \parallel 94.35`$ µH) | $`P_{ref}`$ 2.0 → 1.8 MW | source $`\times 0.95`$ |
| WT3 | `pscad_wt3` T1 (11 m/s, 2 MW) | 33 kV source behind $`65.34\ \Omega \angle 84.29^\circ`$ (0.15 pu on 2.5 MVA): $`4.3387\ \Omega`$ + ($`1957.2\ \Omega \parallel 0.17265`$ H) | MPPT output $`\times 0.9`$ | source $`\times 0.95`$ |
| 2LC GFL / GFM | `pscad_2lc_gfl` L1, `pscad_2lc_gfm` M1 (one 0.25 MVA unit of 400) | unit transformer 0.025 pu, scaler 0.025 pu, 10 km line, T1 0.08 pu with 1 % magnetising current, 120 kV source behind $`21.6\ \Omega \angle 84.29^\circ`$: $`1.4343\ \Omega`$ + ($`647.0\ \Omega \parallel 57.07`$ mH); in Harmony all referred to the 650 V unit terminal ($`\times 400`$ units) | $`P_{pu}`$ 1.0 → 0.9 | 120 kV source $`\times 0.95`$ |
| SG | `pscad_sg_controls`: `gen_tgov1` (P step), `st1a` motor case (voltage step) | 13.8 kV infinite bus behind $`0.01\ \Omega`$ (Harmony: + 10 nH) | governor reference $`-0.1`$ pu ($`-12`$ MW from the machine's 60.000 MW) | infinite bus $`\times 0.95`$ |

The grid sources are PSCAD's `source3` in the R–R∥L form: a resistance $`R_2`$ in series with $`R_1 \parallel L_1`$,
designed to have the given angle at the fundamental and at the second harmonic (`data/td_sources.md`: the values,
from the documented formula and a closed form, checked against the stored magnitude and angle). `make_cases.py`
computes them with the same closed form; the 2LC source is referred to the unit terminal. The Harmony grid
reproduces the PSCAD operating points: the source voltages that follow from the measured terminal voltage and
current are 1.0000 pu for WT4, WT3 and SG, and the voltage at the 2LC plant's 33 kV point of connection is
0.94039 pu against 0.94038 pu in PSCAD.

Settings of the cases that differ from the scan benchmarks, each taken from the PSCAD model or data:

- **SG**: the machine's operating point and the compared P and Q are the machine's own monitors (`P_gen_MW`,
  `Q_gen_MVAr`); PSCAD's scan point differs from them by $`+0.465`$ MVAr and $`-0.043`$ MW at 20 µs, an error of its
  machine interface that scales with the time step ($`+0.115`$ MVAr at 5 µs). The exciter takes the terminal voltage
  through the machine's `Ts` = 0.02 s and then its `TR` = 0.02 s (exciter option `TS`).
- **WT4**: the PSCAD run is not at rest when the event comes (a lightly damped pitch–speed mode at 0.156 Hz, damping
  ratio 1.71 % in PSCAD, 1.72 % in Harmony, excited by the cold start). Harmony's speed, pitch angle and pitch
  integrator are led to the PSCAD values 0.1 s before the event (first row of `data/wt4_*.csv`) with state events.
  The pitch loop uses PSCAD's fixed power base, `pitch_speed_gain` 0.5, `P_aero_max_pu` 1.1, `pitch_rate_deg_s` 5;
  the losses include the machine-side converter resistance `R_mr` (0.5 mΩ) and the unit breaker in `Rf`.
- **WT3**: `Ptorque_base_W` 2 MW (PSCAD passes the aerodynamic torque in pu of the 2 MW turbine base to the
  2.5 MVA machine); the DC voltage is compared with PSCAD's `Edc_pu` (its `Vdc_kV` channel is lagged).
- **PV**: 1 nH added inductance.

The plant–network coupling of DQsym is `coupling_order` 2 (the default): the network output takes the plant's
response within the same step.

## Result

`compare_td.py` runs the 12 cases (1–2 minutes) and writes the figures, `results/metrics_td.json` and the table.
Both signals are averaged over one cycle of the fundamental before they are compared, over the 3 s after the event:

- **Swing**: the largest excursion of PSCAD from its value before the event.
- **Largest difference** in % of that swing, with the offset before the event included, and **offset removed**
  (the response alone). A signal that hardly moves (swing below 0.2 % of its value, for P and Q of the rating) gets
  the difference in its unit instead.
- **Of rating**: the largest difference of P and Q in % of the device rating.
- **Extreme**: the largest excursion, value and time after the event.

Step: P = P-reference step, V = grid-voltage step.

| Device | Step | Signal | Swing (PSCAD) | Largest difference | Offset removed | Of rating | Extreme, PSCAD | Extreme, Harmony |
|---|---|---|---:|---:|---:|---:|---:|---:|
| PV | P | $`P`$ | $`0.105`$ MW | $`0.0\,\%`$ | $`0.0\,\%`$ | $`0.00\,\%`$ | $`0.9028`$ at 0.029 s | $`0.9028`$ at 0.029 s |
| PV | P | $`Q`$ | $`0`$ MVAr | $`1.10\times 10^{-7}`$ MVAr | $`1.13\times 10^{-7}`$ MVAr | $`0.00\,\%`$ | $`0`$ at 2.990 s | $`-1.10\times 10^{-7}`$ at 0.008 s |
| PV | P | $`V_{rms}`$ | $`0`$ V | $`5.18\times 10^{-4}`$ V | $`3.17\times 10^{-10}`$ V |  | $`315`$ at 0.000 s | $`315`$ at 0.028 s |
| PV | P | $`V_{dc}`$ | $`12.44`$ V | $`0.0\,\%`$ | $`0.0\,\%`$ |  | $`787.4`$ at 0.016 s | $`787.4`$ at 0.016 s |
| PV | P | $`V_{pv}`$ | $`17.32`$ V | $`0.3\,\%`$ | $`0.4\,\%`$ |  | $`530.2`$ at 0.138 s | $`530.2`$ at 0.152 s |
| PV | V | $`P`$ | $`0.00629`$ MW | $`0.1\,\%`$ | $`0.1\,\%`$ | $`0.00\,\%`$ | $`1.002`$ at 0.010 s | $`1.002`$ at 0.010 s |
| PV | V | $`Q`$ | $`0.002007`$ MVAr | $`1.18\times 10^{-7}`$ MVAr | $`1.06\times 10^{-7}`$ MVAr | $`0.00\,\%`$ | $`-0.00206`$ at 0.010 s | $`-0.00206`$ at 0.010 s |
| PV | V | $`V_{rms}`$ | $`15.36`$ V | $`0.0\,\%`$ | $`0.0\,\%`$ |  | $`299.2`$ at 0.010 s | $`299.3`$ at 0.010 s |
| PV | V | $`V_{dc}`$ | $`4.726`$ V | $`0.0\,\%`$ | $`0.0\,\%`$ |  | $`804.7`$ at 0.036 s | $`804.7`$ at 0.036 s |
| PV | V | $`V_{pv}`$ | $`0.01795`$ V | $`0.01764`$ V | $`0.001883`$ V |  | $`512.5`$ at 0.029 s | $`512.5`$ at 0.027 s |
| WT4 | P | $`P`$ | $`0.2861`$ MW | $`0.6\,\%`$ | $`0.7\,\%`$ | $`0.08\,\%`$ | $`1.714`$ at 0.070 s | $`1.715`$ at 0.070 s |
| WT4 | P | $`Q`$ | $`0.01666`$ MVAr | $`3.8\,\%`$ | $`3.8\,\%`$ | $`0.03\,\%`$ | $`-0.06581`$ at 0.091 s | $`-0.03263`$ at 0.027 s |
| WT4 | P | $`V_{rms}`$ | $`7.93\times 10^{-4}`$ kV | $`2.40\times 10^{-5}`$ kV | $`2.50\times 10^{-5}`$ kV |  | $`0.6908`$ at 0.176 s | $`0.6908`$ at 0.175 s |
| WT4 | P | $`V_{dc}`$ | $`0.06379`$ kV | $`1.4\,\%`$ | $`1.4\,\%`$ |  | $`1.386`$ at 0.051 s | $`1.387`$ at 0.051 s |
| WT4 | P | speed | $`0.1259`$ pu | $`0.0\,\%`$ | $`0.0\,\%`$ |  | $`1.13`$ at 3.000 s | $`1.13`$ at 3.000 s |
| WT4 | V | $`P`$ | $`0.04389`$ MW | $`2.2\,\%`$ | $`1.8\,\%`$ | $`0.05\,\%`$ | $`1.954`$ at 0.008 s | $`1.955`$ at 0.008 s |
| WT4 | V | $`Q`$ | $`0.6562`$ MVAr | $`0.3\,\%`$ | $`0.3\,\%`$ | $`0.09\,\%`$ | $`0.6075`$ at 3.000 s | $`0.6075`$ at 3.000 s |
| WT4 | V | $`V_{rms}`$ | $`0.03211`$ kV | $`0.3\,\%`$ | $`0.3\,\%`$ |  | $`0.6572`$ at 0.008 s | $`0.6573`$ at 0.008 s |
| WT4 | V | $`V_{dc}`$ | $`0.02555`$ kV | $`1.9\,\%`$ | $`1.8\,\%`$ |  | $`1.476`$ at 0.017 s | $`1.475`$ at 0.016 s |
| WT4 | V | speed | $`0.007198`$ pu | $`1.0\,\%`$ | $`0.9\,\%`$ |  | $`0.9966`$ at 3.000 s | $`0.9966`$ at 3.000 s |
| WT3 | P | $`P`$ | $`0.3643`$ MW | $`2.3\,\%`$ | $`2.4\,\%`$ | $`0.42\,\%`$ | $`1.628`$ at 0.009 s | $`1.629`$ at 0.009 s |
| WT3 | P | $`Q`$ | $`0.03376`$ MVAr | $`7.0\,\%`$ | $`6.3\,\%`$ | $`0.12\,\%`$ | $`-0.0453`$ at 0.005 s | $`-0.04464`$ at 0.005 s |
| WT3 | P | $`V_{rms}`$ | $`0.1304`$ kV | $`1.7\,\%`$ | $`1.6\,\%`$ |  | $`33.12`$ at 0.013 s | $`33.12`$ at 0.013 s |
| WT3 | P | $`V_{dc}`$ | $`0.02492`$ kV | $`0.5\,\%`$ | $`0.5\,\%`$ |  | $`1.425`$ at 0.010 s | $`1.425`$ at 0.010 s |
| WT3 | P | speed | $`0.001546`$ pu | $`6.06\times 10^{-7}`$ pu | $`6.55\times 10^{-7}`$ pu |  | $`1.202`$ at 0.320 s | $`1.202`$ at 0.320 s |
| WT3 | V | $`P`$ | $`0.1412`$ MW | $`5.9\,\%`$ | $`6.1\,\%`$ | $`0.42\,\%`$ | $`1.86`$ at 0.007 s | $`1.861`$ at 0.007 s |
| WT3 | V | $`Q`$ | $`0.8305`$ MVAr | $`0.3\,\%`$ | $`0.2\,\%`$ | $`0.11\,\%`$ | $`0.7547`$ at 3.000 s | $`0.7536`$ at 2.996 s |
| WT3 | V | $`V_{rms}`$ | $`1.575`$ kV | $`0.1\,\%`$ | $`0.1\,\%`$ |  | $`31.4`$ at 0.012 s | $`31.4`$ at 0.012 s |
| WT3 | V | $`V_{dc}`$ | $`0.01095`$ kV | $`3.1\,\%`$ | $`3.1\,\%`$ |  | $`1.461`$ at 0.023 s | $`1.461`$ at 0.023 s |
| WT3 | V | speed | $`2.66\times 10^{-4}`$ pu | $`2.70\times 10^{-5}`$ pu | $`2.69\times 10^{-5}`$ pu |  | $`1.2`$ at 0.875 s | $`1.2`$ at 0.888 s |
| 2LC GFL | P | $`P`$ | $`0.02481`$ MW | $`0.1\,\%`$ | $`0.1\,\%`$ | $`0.01\,\%`$ | $`0.225`$ at 0.656 s | $`0.225`$ at 0.653 s |
| 2LC GFL | P | $`Q`$ | $`0.006598`$ MVAr | $`1.1\,\%`$ | $`1.0\,\%`$ | $`0.03\,\%`$ | $`-0.02122`$ at 2.995 s | $`-0.02123`$ at 3.000 s |
| 2LC GFL | P | $`V_{rms}`$ | $`0.01149`$ kV | $`1.6\,\%`$ | $`0.6\,\%`$ |  | $`0.6174`$ at 2.996 s | $`0.6172`$ at 1.292 s |
| 2LC GFL | V | $`P`$ | $`0.01458`$ MW | $`0.4\,\%`$ | $`0.4\,\%`$ | $`0.02\,\%`$ | $`0.2353`$ at 0.013 s | $`0.2354`$ at 0.013 s |
| 2LC GFL | V | $`Q`$ | $`0.005584`$ MVAr | $`2.7\,\%`$ | $`2.7\,\%`$ | $`0.06\,\%`$ | $`-0.03311`$ at 3.000 s | $`-0.03308`$ at 2.994 s |
| 2LC GFL | V | $`V_{rms}`$ | $`0.04509`$ kV | $`0.5\,\%`$ | $`0.2\,\%`$ |  | $`0.5604`$ at 3.000 s | $`0.5602`$ at 2.996 s |
| 2LC GFM | P | $`P`$ | $`0.02485`$ MW | $`0.1\,\%`$ | $`0.1\,\%`$ | $`0.01\,\%`$ | $`0.2249`$ at 0.546 s | $`0.2249`$ at 0.541 s |
| 2LC GFM | P | $`Q`$ | $`0.002771`$ MVAr | $`0.8\,\%`$ | $`0.9\,\%`$ | $`0.01\,\%`$ | $`0.008552`$ at 0.475 s | $`0.008552`$ at 0.477 s |
| 2LC GFM | P | $`V_{rms}`$ | $`0.002689`$ kV | $`6.6\,\%`$ | $`1.9\,\%`$ |  | $`0.6424`$ at 0.107 s | $`0.6423`$ at 0.107 s |
| 2LC GFM | V | $`P`$ | $`0.009418`$ MW | $`0.5\,\%`$ | $`0.5\,\%`$ | $`0.02\,\%`$ | $`0.2405`$ at 0.013 s | $`0.2405`$ at 0.013 s |
| 2LC GFM | V | $`Q`$ | $`0.02933`$ MVAr | $`0.4\,\%`$ | $`0.4\,\%`$ | $`0.05\,\%`$ | $`0.04093`$ at 0.329 s | $`0.04092`$ at 0.327 s |
| 2LC GFM | V | $`V_{rms}`$ | $`0.02513`$ kV | $`0.7\,\%`$ | $`0.4\,\%`$ |  | $`0.6142`$ at 0.009 s | $`0.6141`$ at 0.009 s |
| SG | P | $`P`$ | $`5.41`$ MW | $`0.0\,\%`$ | $`0.0\,\%`$ | $`0.00\,\%`$ | $`54.59`$ at 3.000 s | $`54.59`$ at 3.000 s |
| SG | P | $`Q`$ | $`2.072`$ MVAr | $`0.5\,\%`$ | $`0.5\,\%`$ | $`0.01\,\%`$ | $`2.083`$ at 3.000 s | $`2.074`$ at 3.000 s |
| SG | P | $`V_{rms}`$ | $`0.003897`$ kV | $`8.87\times 10^{-5}`$ kV | $`1.09\times 10^{-4}`$ kV |  | $`13.84`$ at 3.000 s | $`13.84`$ at 2.794 s |
| SG | P | speed | $`1.32\times 10^{-4}`$ pu | $`1.18\times 10^{-7}`$ pu | $`1.19\times 10^{-7}`$ pu |  | $`0.9999`$ at 0.283 s | $`0.9999`$ at 0.283 s |
| SG | P | $`E_{fd}`$ | $`0.01484`$ pu | $`0.2\,\%`$ | $`0.0\,\%`$ |  | $`1.134`$ at 3.000 s | $`1.134`$ at 3.000 s |
| SG | V | $`P`$ | $`5.163`$ MW | $`0.4\,\%`$ | $`0.4\,\%`$ | $`0.02\,\%`$ | $`-54.69`$ at 0.000 s | $`-54.69`$ at 0.000 s |
| SG | V | $`Q`$ | $`222`$ MVAr | $`0.2\,\%`$ | $`0.2\,\%`$ | $`0.39\,\%`$ | $`222.2`$ at 3.000 s | $`221.8`$ at 3.000 s |
| SG | V | $`V_{rms}`$ | $`0.6804`$ kV | $`0.0\,\%`$ | $`0.0\,\%`$ |  | $`13.06`$ at 2.922 s | $`13.06`$ at 2.994 s |
| SG | V | speed | $`4.93\times 10^{-4}`$ pu | $`3.06\times 10^{-6}`$ pu | $`3.05\times 10^{-6}`$ pu |  | $`1`$ at 0.351 s | $`1`$ at 0.350 s |
| SG | V | $`E_{fd}`$ | $`3.307`$ pu | $`0.0\,\%`$ | $`0.0\,\%`$ |  | $`4.42`$ at 3.000 s | $`4.418`$ at 3.000 s |

The terminal quantities of every device follow PSCAD within $`0.0`$–$`2.5\,\%`$ of the swing for the signals that the
step moves most (P after the P step; Q and $`V_{rms}`$ after the voltage step). Every P and Q is within $`0.45\,\%`$ of
the rating. The internal signals ($`V_{dc}`$, speed, $`E_{fd}`$) agree within $`5\,\%`$ of their swing.

Figures: an axis spans at least $`0.4\,\%`$ of the rating (P, Q) or of the value (voltages), so that a signal that
does not move is not magnified to its numerical noise. Event instant: PSCAD's events are $`u(t - t_0)`$, so its sample
at $`t_0`$ already has the new value and holds the instantaneous step response (PV after the voltage step: 1.050 MW for
one sample, the filter capacitor discharging through $`r_c`$). Harmony's trapezoidal network takes the source voltage
as a piecewise-linear input: its sample at $`t_0`$ carries half of the jump (PV: 250.7 V between 257.2 and 244.3 V,
1.028 MW), and the step acts at $`t_0`$ to second order in the time step. The sample at $`t_0`$ is left out of both
averages.

![PV](results/pv_overview.svg)

![WT4](results/wt4_overview.svg)

![WT3](results/wt3_overview.svg)

![2LC GFL](results/2lc_gfl_overview.svg)

![2LC GFM](results/2lc_gfm_overview.svg)

![SG](results/sg_overview.svg)

## Remaining differences

- **WT3, P and Q ripple**: PSCAD carries a steady 60.0 Hz component in the dq quantities before and after the event
  ($`\pm 0.014`$ MW, $`\pm 0.013`$ MVAr), a DC component in abc that its 10 s cold start has not let decay. Harmony
  starts in steady state without it. The $`5`$–$`7\,\%`$ of WT3's small swings (Q after the P step: 2 kvar; P after the
  voltage step: 8 kW; $`V_{dc}`$ after the voltage step: 0.5 V; all below $`0.5\,\%`$ of the rating) remain.
- **WT3 speed after the voltage step**: the dip is 12 % smaller in Harmony; the pitch angle changes by $`-0.215^\circ`$
  against PSCAD's $`-0.243^\circ`$.
- **2LC GFM, $`V_{rms}`$ after the P step** ($`6.6\,\%`$ of a 2.7 V swing, $`1.9\,\%`$ without the offset): 0.12 V of
  offset. The referred network is approximate in two places: the magnetising branch of T1 sits in the middle of its
  leakage and the collector line's shunt capacitance is left out (0.02 % of the unit).
- **WT4, Q after the P step** ($`3.8\,\%`$ of a 17 kvar swing, $`0.03\,\%`$ of the rating): the first 30 ms.
- **PV**: offsets of $`0.5`$ mV on 315 V after the P step and $`0.016`$ V on the array voltage of 512 V (PSCAD's array
  voltage moves in steps of that size).

## What the runs cover

DQsym advances each device with its full nonlinear dq model (the same equations the scans linearize), so every
control loop of the scan benchmarks is in the time-domain run. The two steps move these loops:

| Device | Loops and elements exercised (all agree) | Not exercised here, or not in the Harmony model |
|---|---|---|
| PV | PLL, DC-voltage loop, boost power loop with the array curve, Q loop, current loop | – |
| WT4 | grid side: PLL, DC voltage, Q and voltage support (Q rises to 0.61 MVAr), current loop; machine side: P loop, machine voltage, current loops; pitch loop with rate limit and power limit; shaft; the 0.156 Hz pitch–speed mode | current limit (not reached); protection and fault-ride-through logic (not triggered by a 5 % step) |
| WT3 | rotor side: P loop on the MPPT reference, $`V_{rms} \to Q_{ref} \to Q \to i_q`$ cascade (Q rises to 0.75 MVAr), rotor current loops, slip feed-forward; grid side: PLL, DC voltage, Q, current; pitch, shaft; stator-flux transient | current limits (not reached); crowbar, chopper, start-up sequencer (not in the Harmony model; not acting here) |
| 2LC GFL | PLL, P loop with P–f droop, Q loop, current loop with $`C_f`$ compensation, LCL filter with damping | current limit (1.08 pu of 1.2 before the step; not reached) |
| 2LC GFM | PLL-based GFM: P loop, AC-voltage loop with Q–V droop, current loop | current limit |
| SG | machine with dampers, ST1A exciter ($`E_{fd}`$ 1.11 → 4.42 pu), TGOV1 governor, swing | exciter limits (VRMAX 6: not reached) |

## Run

    python benchmarking/PSCAD/pscad_time_domain/make_cases.py        # only to rebuild harmony/*.json
    python benchmarking/PSCAD/pscad_time_domain/compare_td.py        # PYTHONPATH=bindings/python; --runs DIR reuses results

`compare_td.py --devices wt3 sg` compares a subset.
