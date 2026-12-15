# Grid-forming MMC station: Harmony versus PSCAD (DLIA scan)

The CIGRE B4 station of [`pscad_mmc_gfl`](../pscad_mmc_gfl/README.md) (800 MVA, ±200 kV, averaged arms) with a droop
grid-forming control built on it in PSCAD, scanned with DLIA in November 2026 at the valve-side AC terminals and
at the DC terminals. The PSCAD files are not included. `data/g*_Y.csv` hold the scans in the DLIA convention: rows
(dc, d, q), columns (dc, d, q); the DC column was not scanned and is stored as zero.

The control is Harmony's `mmc` `gfm` loop: P and Q through 20 ms first-order filters, P–f droop without other
angle dynamics, Q–V droop on the internal voltage, an algebraic virtual impedance, and the circulating-current
suppression and modulation stage of the grid-following station. Nothing is fitted.

| Setting | Value |
|---|---|
| `controllers.gfm.kp` | −m_p ω0/S_n = −7.854e-9 rad/(s W) (m_p = 0.02) |
| `controllers.gfm.ki` | −n_q V_n/S_n = −1.1227e-5 V/var (n_q = 0.05) |
| `controllers.gfm.ref` | [T_f, T_f, R_v, L_v] = [0.02 s, 0.02 s, 0.605 Ω, 19.26 mH] |
| `controllers.ccc` | as in the grid-following station |
| `filters.dc_voltage` | second order, ζ 0.7, ω_n 12 566 rad/s (modulation) |
| `control_options.third_harmonic` | 0.15 |

| Case | Operating point | Harmony |
|---|---|---|
| `g1` | inverter, P = 0.8 pu | `harmony/g1.json` |
| `g2` | as G1, P = 0.5 pu | `harmony/g2.json` |
| `g3` | as G1, rectifier, P = −0.8 pu | `harmony/g3.json` |
| `g4` | as G1, droop gains doubled (m_p 0.04, n_q 0.10) and virtual reactance doubled (0.20 pu) | `harmony/g4.json` |

Harmony's admittance Y (dc, d, q) is mapped to the DLIA convention as S·T·Y·T with T = diag(1, 1, −1) and
S = diag(1, −1, −1).

## Result (relative matrix error over the six scanned entries, band means)

| Case | 0.5–10 Hz | 10–50 Hz | 50–100 Hz | 100–500 Hz | 0.5–2 kHz | Median | Mean | Max |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| g1 | 0.39 % | 0.72 % | 1.1 % | 9.6 % | 0.065 % | 0.51 % | 3.7 % | 83 % (300 Hz) |
| g2 | 0.33 % | 0.68 % | 1.0 % | 7.4 % | 0.064 % | 0.48 % | 2.9 % | 58 % (300 Hz) |
| g3 | 0.42 % | 0.95 % | 1.5 % | 9.5 % | 0.066 % | 0.69 % | 3.4 % | 86 % (300 Hz) |
| g4 | 0.37 % | 0.71 % | 4.5 % | 24 % | 0.066 % | 0.64 % | 8.4 % | 245 % (300 Hz) |

The error sits at single frequencies between 100 and 500 Hz: 300 Hz in all cases and 150 Hz, as for the
grid-following station (see its README: these are the 6th and 3rd harmonic in the dq frame, where the scan sits
on the converter's own ripple). Outside these points the agreement is at the level of the median. Without the
third-harmonic option the medians are 1.0–1.1 % and the 50–100 Hz band of G3 and G4 is 6 % and 12 %.

Run: `python -m harmony benchmark benchmarking/PSCAD/pscad_mmc_gfm` (figures and `results/metrics.json`).

## Figures

Written by `python -m harmony benchmark` (phase unwrapped; the lower panel is the relative matrix error).

**G1: droop, inverter, 0.8 pu**

![overlay_g1](results/overlay_g1.svg)

**G2: droop, inverter, 0.5 pu**

![overlay_g2](results/overlay_g2.svg)

**G3: droop, rectifier, 0.8 pu**

![overlay_g3](results/overlay_g3.svg)

**G4: droop gains and virtual reactance doubled**

![overlay_g4](results/overlay_g4.svg)

