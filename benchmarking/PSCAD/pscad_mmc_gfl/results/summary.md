# Grid-following MMC station (CIGRE B4, averaged arms): Harmony vs PSCAD (DLIA)

CIGRE B4 DC grid test system station (800 MVA, ±200 kV), averaged arm model, grid following, scanned at the valve-side AC terminals and the DC terminals with DLIA (Nov 2026). Harmony: `mmc` with `control_options` for the measurement filter, the outer voltage base, the modulation gain and the third-harmonic injection; values from PSCAD, nothing fitted.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| c1 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.02646`$ | $`0.408`$ | 300 Hz |
| c2 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.0175`$ | $`0.261`$ | 300 Hz |
| c3 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.01768`$ | $`0.409`$ | 300 Hz |
| c4 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.01676`$ | $`0.243`$ | 300 Hz |
| c5 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.02454`$ | $`0.437`$ | 300 Hz |
| c6 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.07726`$ | $`0.963`$ | 150 Hz |
| c1_no3h | Harmony vs PSCAD (DLIA, 10 µs), third harmonic off | 13 | $`8.41\times 10^{-3}`$ | $`0.01624`$ | 40 Hz |

![c1](overlay_c1.svg)

![c2](overlay_c2.svg)

![c3](overlay_c3.svg)

![c4](overlay_c4.svg)

![c5](overlay_c5.svg)

![c6](overlay_c6.svg)

![c1_no3h](overlay_c1_no3h.svg)

Harmony runs: c1 0.42 s, c2 0.51 s, c3 0.45 s, c4 0.39 s, c5 0.66 s, c6 0.44 s, c1_no3h 0.62 s
