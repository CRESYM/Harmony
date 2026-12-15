# Grid-forming MMC station (CIGRE B4, averaged arms): Harmony vs PSCAD (DLIA)

CIGRE B4 DC grid test system station (800 MVA, ±200 kV), averaged arm model, with a droop grid-forming control built on it in PSCAD (P-f droop, Q-V droop, 20 ms power filters, algebraic virtual impedance), scanned at the valve-side AC terminals and the DC terminals with DLIA (Nov 2026). Harmony: `mmc` with the `gfm` controller; values from PSCAD, nothing fitted.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| g1 | Harmony vs PSCAD (DLIA, 10 µs) | 35 | $`0.03652`$ | $`0.833`$ | 300 Hz |
| g2 | Harmony vs PSCAD (DLIA, 10 µs) | 35 | $`0.02883`$ | $`0.58`$ | 300 Hz |
| g3 | Harmony vs PSCAD (DLIA, 10 µs) | 40 | $`0.03444`$ | $`0.855`$ | 300 Hz |
| g4 | Harmony vs PSCAD (DLIA, 10 µs) | 40 | $`0.08404`$ | $`2.4`$ | 300 Hz |

![g1](overlay_g1.svg)

![g2](overlay_g2.svg)

![g3](overlay_g3.svg)

![g4](overlay_g4.svg)

Harmony runs: g1 0.27 s, g2 0.25 s, g3 0.24 s, g4 0.22 s
