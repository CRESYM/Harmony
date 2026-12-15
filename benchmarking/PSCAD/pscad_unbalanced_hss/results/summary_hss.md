# Station linearised about its periodic operating point: Harmony vs PSCAD

Errors: relative Frobenius norm against PSCAD, median / max (points).

| Check | Reference and acceptance | Harmony | |
|---|---|---|---|
| Station coupling block D-(f), E2, 15-40 Hz | PSCAD-identified; median 20 %, same sign and trend | median / max 0.095 / 0.139 (18); magnitude ratio 0.96-0.99, phase within 2 deg; D+ 0.154 / 0.205 (18) | met |
| Station negative-sequence impedance at 50 Hz, E2 | 42.9 ohm (PSCAD), within 5 % | 43.1 ohm (+0.5 %); DQsym 44.0 ohm | met |
| Operating point solved with the grid, E2: negative-sequence current and voltage | PSCAD 148.9 A, 6388 V; within 5 % | 148.9 A (-0.0 %), 6420 V (+0.5 %); DQsym 143.6 A, 6312 V | met |
| E2 grid side, 25-38 Hz | PSCAD in operation; at most 2 x DQsym's error (floor 2 %) | periodic 0.009 / 0.014 (13); closed 0.152 / 0.252 (13); DQsym 0.034 / 0.055 (6) | met |
| E2 grid side, elsewhere | PSCAD; not worse than closed | periodic 0.004 / 0.039 (36); closed 0.006 / 0.071 (36) | met |
| D-S1 grid side | PSCAD; not worse than closed | periodic 0.001 / 0.016 (49); closed 0.004 / 0.016 (49) | met |
| D-S3 grid side | PSCAD; not worse than closed | periodic 0.001 / 0.016 (49); closed 0.004 / 0.016 (49) | met |
| E2 grid side with the solved operating point, 25-38 Hz | PSCAD; as with the input from DQsym (0.005) | solved 0.008 / 0.019 (13); from DQsym 0.009 / 0.014 (13) | met |
| D-S1 grid side with the solved operating point | PSCAD; as with the input from DQsym (0.005) | solved 0.001 / 0.016 (49); from DQsym 0.001 / 0.016 (49) | met |
| D-S3 grid side with the solved operating point | PSCAD; as with the input from DQsym (0.005) | solved 0.001 / 0.016 (49); from DQsym 0.001 / 0.016 (49) | met |
| PLL boundary D1 | PSCAD 0.3536-0.4205; within one 3 % gain step | periodic, solved operating point 0.415-0.42; input from DQsym 0.415-0.42 | met |
| PLL boundary D2 | PSCAD 0.4024-0.42; within one 3 % gain step | periodic, solved operating point 0.395-0.4; input from DQsym 0.395-0.4 | met |
| PLL boundary D3 | PSCAD 0.4787-0.5; within one 3 % gain step | periodic, solved operating point 0.495-0.5; input from DQsym 0.495-0.5 | met |
| Balanced grid (transposed line), PLL sweep | verdict independent of the option; count 3 Z (once per band) | 41 gains; boundary 0.3991-0.4227 | met |

## Periodic operating point

Solved with the grid (`periodic_operating_point`) and from the DQsym run; V_neg in % of the valve voltage, currents in A peak.

| Scan | PLL Gp | V_neg: solved / DQsym | I_neg: solved / DQsym input / DQsym | Solved input against DQsym's (relative) | Factor on the source | Iterations: grid / orbit | Run (s) | \|A_m\|, m = 0..4 (relative to m = 0) |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| E2 | 75 | 3.61 / 3.55 | 148.9 / 146.4 / 143.6 | 0.027 | 1.0004 | 3 / 12 | 29.6 | 1.0e+00, 4.7e-02, 2.0e-04, 1.4e-06, 2.0e-08 |
| D-S1 | 75 | 2.95 / 2.89 | 119.1 / 116.6 / 114.8 | 0.032 | 1.0000 | 3 / 11 | 15.5 | 1.0e+00, 3.4e-02, 1.1e-04, 6.4e-07, 7.9e-09 |
| D-S3 | 106 | 3.02 / 2.96 | 122.2 / 119.9 / 117.7 | 0.031 | 1.0000 | 3 / 9 | 15.8 | 1.0e+00, 3.5e-02, 1.2e-04, 7.0e-07, 8.5e-09 |
| D-S2 | 75 | 0.00 / 0.00 | 0.0 / 0.0 / 0.0 | – | 1.0002 | 1 / 8 | 13.3 | 1.0e+00, 2.7e-07, 1.1e-14, 1.2e-17, 3.9e-17 |

E2 solved: negative-sequence impedance 43.1 ohm, positive-sequence 150 Hz voltage 630 V. PSCAD: 148.9 A, 42.9 ohm.

E2: 100 Hz dq current phasor of the orbit against DQsym 0.036 (relative).

## Grid seen from the valve side

| Scan | Band (Hz) | A0 | Y_eff | closed | periodic, order 1 | periodic, order 2 | periodic, solved operating point | DQsym |
|---|---|---|---|---|---|---|---|---|
| E2 | all | 0.051 / 1.355 (49) | 0.038 / 1.130 (49) | 0.009 / 0.252 (49) | 0.005 / 0.039 (49) | 0.005 / 0.041 (49) | 0.004 / 0.039 (49) | 0.015 / 0.055 (12) |
| E2 | 10-50 | 0.745 / 1.355 (22) | 0.163 / 0.517 (22) | 0.070 / 0.252 (22) | 0.006 / 0.014 (22) | 0.006 / 0.014 (22) | 0.006 / 0.019 (22) | 0.015 / 0.055 (10) |
| E2 | 25-38 | 0.890 / 1.355 (13) | 0.276 / 0.517 (13) | 0.152 / 0.252 (13) | 0.009 / 0.014 (13) | 0.009 / 0.014 (13) | 0.008 / 0.019 (13) | 0.034 / 0.055 (6) |
| D-S1 | all | 0.006 / 0.179 (49) | 0.005 / 0.174 (49) | 0.004 / 0.016 (49) | 0.001 / 0.016 (49) | 0.001 / 0.016 (49) | 0.001 / 0.016 (49) | – |
| D-S1 | 10-50 | 0.007 / 0.017 (22) | 0.004 / 0.015 (22) | 0.004 / 0.015 (22) | 0.000 / 0.004 (22) | 0.000 / 0.004 (22) | 0.000 / 0.004 (22) | – |
| D-S1 | 25-38 | 0.007 / 0.017 (13) | 0.004 / 0.015 (13) | 0.004 / 0.015 (13) | 0.000 / 0.004 (13) | 0.000 / 0.004 (13) | 0.000 / 0.004 (13) | – |
| D-S3 | all | 0.006 / 0.179 (49) | 0.005 / 0.173 (49) | 0.004 / 0.016 (49) | 0.001 / 0.016 (49) | 0.001 / 0.016 (49) | 0.001 / 0.016 (49) | – |
| D-S3 | 10-50 | 0.007 / 0.017 (22) | 0.005 / 0.015 (22) | 0.005 / 0.015 (22) | 0.001 / 0.004 (22) | 0.001 / 0.004 (22) | 0.001 / 0.004 (22) | – |
| D-S3 | 25-38 | 0.007 / 0.017 (13) | 0.005 / 0.015 (13) | 0.005 / 0.015 (13) | 0.001 / 0.002 (13) | 0.001 / 0.002 (13) | 0.001 / 0.002 (13) | – |
| D-S2 | all | 0.001 / 0.030 (49) | 0.001 / 0.030 (49) | 0.001 / 0.030 (49) | 0.001 / 0.030 (49) | 0.001 / 0.030 (49) | 0.001 / 0.030 (49) | – |
| D-S2 | 10-50 | 0.001 / 0.002 (22) | 0.001 / 0.002 (22) | 0.001 / 0.002 (22) | 0.001 / 0.002 (22) | 0.001 / 0.002 (22) | 0.001 / 0.002 (22) | – |
| D-S2 | 25-38 | 0.001 / 0.002 (13) | 0.001 / 0.002 (13) | 0.001 / 0.002 (13) | 0.001 / 0.002 (13) | 0.001 / 0.002 (13) | 0.001 / 0.002 (13) | – |

Station in operation (I V^-1 at f), 10-50 Hz: E2 periodic 0.005 / 0.013 (22), `y_matrix` 0.006 / 0.014 (22); D-S1 periodic 0.008 / 0.045 (22), `y_matrix` 0.009 / 0.045 (22); D-S3 periodic 0.005 / 0.043 (22), `y_matrix` 0.006 / 0.043 (22); D-S2 periodic 0.008 / 0.050 (22), `y_matrix` 0.008 / 0.050 (22)

Ripple zero: the lifted model against the closed model of `compare_scans.py`, max over the points: E2 2.0e-10, D-S1 1.8e-08, D-S3 1.8e-08, D-S2 0.0e+00. D-S2 (transposed line): periodic against closed 9.4e-16.

## E2 per frequency

| f (dq, Hz) | closed | closed + identified D | periodic, order 1 | order 2 | DQsym | D-: error / ratio / phase (deg) | D+: error / ratio / phase (deg) | D- vs DQsym-identified |
|---:|---:|---:|---:|---:|---:|---|---|---:|
| 10 | 0.007 | 0.001 | 0.001 | 0.001 | – | 0.151 / 0.97 / -3.3 | 0.209 / 1.02 / -1.3 | – |
| 15 | 0.055 | 0.001 | 0.003 | 0.003 | 0.005 | 0.120 / 0.96 / -2.3 | 0.205 / 1.05 / -0.6 | 0.095 |
| 20 | 0.050 | 0.001 | 0.004 | 0.004 | 0.006 | 0.101 / 0.97 / -1.9 | 0.199 / 1.08 / -0.3 | 0.093 |
| 22 | 0.049 | 0.001 | 0.004 | 0.004 | – | 0.099 / 0.97 / -2.0 | 0.190 / 1.08 / -0.1 | – |
| 24 | 0.055 | 0.001 | 0.004 | 0.004 | – | 0.098 / 0.97 / -2.1 | 0.177 / 1.08 / +0.3 | – |
| 25 | 0.062 | 0.001 | 0.005 | 0.005 | 0.012 | 0.102 / 0.96 / -2.3 | 0.170 / 1.07 / +0.6 | 0.109 |
| 26 | 0.068 | 0.001 | 0.005 | 0.005 | – | 0.098 / 0.96 / -1.9 | 0.161 / 1.07 / +1.0 | – |
| 27 | 0.068 | 0.009 | 0.006 | 0.006 | – | 0.091 / 0.98 / -0.1 | 0.157 / 1.07 / +1.6 | – |
| 28 | 0.090 | 0.001 | 0.005 | 0.005 | 0.019 | 0.095 / 0.98 / -2.1 | 0.146 / 1.06 / +2.1 | 0.122 |
| 29 | 0.110 | 0.005 | 0.010 | 0.010 | – | 0.094 / 0.99 / -2.3 | 0.140 / 1.05 / +2.5 | – |
| 30 | 0.128 | 0.001 | 0.007 | 0.007 | 0.028 | 0.088 / 0.98 / -1.5 | 0.140 / 1.05 / +3.4 | 0.120 |
| 31 | 0.152 | 0.003 | 0.010 | 0.010 | – | 0.082 / 0.98 / -0.6 | 0.140 / 1.04 / +3.9 | – |
| 32 | 0.167 | 0.001 | 0.009 | 0.009 | – | 0.082 / 0.98 / -1.1 | 0.139 / 1.04 / +4.7 | – |
| 33 | 0.173 | 0.002 | 0.010 | 0.010 | 0.045 | 0.080 / 0.99 / -1.1 | 0.141 / 1.03 / +5.3 | 0.140 |
| 34 | 0.169 | 0.003 | 0.009 | 0.009 | – | 0.079 / 0.98 / -0.9 | 0.143 / 1.02 / +5.8 | – |
| 35 | 0.170 | 0.001 | 0.010 | 0.010 | – | 0.084 / 0.98 / -1.2 | 0.147 / 1.01 / +6.2 | – |
| 36 | 0.180 | 0.005 | 0.011 | 0.011 | 0.055 | 0.086 / 0.98 / -0.8 | 0.150 / 0.99 / +6.4 | 0.164 |
| 38 | 0.252 | 0.008 | 0.014 | 0.014 | 0.039 | 0.106 / 0.98 / -0.5 | 0.165 / 0.96 / +6.4 | 0.121 |
| 40 | 0.071 | 0.003 | 0.005 | 0.005 | 0.009 | 0.139 / 0.96 / +0.4 | 0.184 / 0.93 / +5.9 | 0.130 |
| 45 | 0.006 | 0.002 | 0.003 | 0.003 | 0.004 | 0.249 / 0.93 / +4.5 | 0.216 / 0.90 / +1.5 | 0.257 |
| 46 | 0.005 | 0.002 | 0.004 | 0.004 | – | 0.378 / 0.85 / +6.7 | 0.324 / 0.94 / -9.9 | – |
| 48 | 0.009 | 0.008 | 0.008 | 0.008 | – | 0.327 / 0.93 / +8.5 | 0.268 / 0.93 / -4.2 | – |
| 52 | 0.034 | 0.032 | 0.032 | 0.032 | – | 0.296 / 1.05 / +4.6 | 0.358 / 0.88 / -3.3 | – |
| 54 | 0.039 | 0.019 | 0.039 | 0.041 | – | 0.526 / 1.14 / -7.6 | 0.341 / 0.91 / -4.1 | – |
| 56 | 0.036 | 0.016 | 0.020 | 0.020 | – | 0.273 / 0.82 / -3.3 | 0.310 / 0.94 / -1.8 | – |
| 70 | 0.048 | 0.001 | 0.004 | 0.004 | 0.038 | 0.336 / 0.97 / -4.5 | 0.267 / 0.95 / -5.0 | 0.397 |
| 100 | 0.002 | – | 0.002 | 0.002 | – | – | – | – |
| 140 | 0.001 | 0.001 | 0.001 | 0.001 | 0.005 | 0.368 / 1.02 / -3.9 | 0.171 / 1.02 / -1.4 | 0.184 |
| 150 | 0.001 | 0.001 | 0.001 | 0.001 | – | 0.785 / 0.67 / -19.2 | 0.408 / 1.19 / -9.6 | – |
| 160 | 0.001 | 0.001 | 0.001 | 0.001 | – | 0.771 / 0.68 / +11.8 | 0.150 / 1.02 / -0.6 | – |

## PLL-gain boundaries

Last stable - first unstable k (PLL Gp = 300 k), gain step 0.005; generalized Nyquist count.

| Case | A0 | closed | periodic, order 1 | periodic, order 2 | periodic, solved operating point | PSCAD (rule 1.1) | V_neg at PSCAD's first unstable gain: DQsym / solved (V) |
|---|---|---|---|---|---|---|---:|
| D1 | 0.415-0.42 | 0.415-0.42 | 0.415-0.42 | 0.415-0.42 | 0.415-0.42 | 0.3536-0.4205 | 5131 / 5226 |
| D2 | 0.405-0.41 | 0.4-0.405 | 0.395-0.4 | 0.395-0.4 | 0.395-0.4 | 0.4024-0.42 | 6552 / 6655 |
| D3 | 0.495-0.5 | 0.495-0.5 | 0.495-0.5 | 0.495-0.5 | 0.495-0.5 | 0.4787-0.5 | 8414 / 8628 |

Transposed line (V_neg 0.0 V from DQsym, at most 0.0 V solved), 41 gains from 0.2 to 2: boundary A0 0.3991-0.4227; closed 0.3991-0.4227; hss 0.3991-0.4227; hss_op 0.3991-0.4227.

## Time

Station of E2 alone, wall time of the executable; per point from runs with 40 and 840 frequencies.

| | per frequency point (ms) | once per run (s) |
|---|---:|---:|
| `y_matrix` | 0.06 | 0.10 (equilibrium, linearisation) |
| `y_matrix_hss`, order 1 | 1.16 | 0.44 (periodic orbit, periodic Jacobians) |
| `y_matrix_hss`, order 2 | 7.83 | 0.36 (periodic orbit, periodic Jacobians) |

`stability_assessment` of D2 (one run): A0 6.6 s, closed 20.1 s, periodic order 1 18.7 s, order 2 41.6 s, order 1 with the operating point solved 17.9 s.

DQsym: the operating-point run (0.3 s at 10 us) 5.1 s; one scan run 53 s (3.5 s at 10 us (one axis of one frequency; a point needs two and the shared run without injection)).

## Sources

- From DQsym: the 100 Hz phasor of the station-terminal voltage of each case and gain (the periodic input of the columns `periodic, order 1` and `order 2`); the second set of identified coupling blocks (`results/dqsym_e2_phasors.json`).
- By harmonic balance in the frequency-domain model: the station's periodic orbit, its periodic A, B, C, D and the harmonic transfer function; the grid's blocks from the abc admittances; with `periodic_operating_point` also the periodic input (the columns `solved operating point`: no time-domain run).
- From PSCAD: the references only.
