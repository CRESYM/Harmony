# Two-level GFM inverter (EPRI generic PV inverter, PLL-based GFM, averaged): Harmony vs PSCAD (DLIA)

EPRI generic PV inverter (PSCAD knowledge base 894), GFM mode wtype 0 (PLL-based: P-f droop on the P loop, AC-voltage loop with the Q-V droop), unit level, averaged bridge, ideal 1.4 kV source; scanned with DLIA (20 Nov 2026). Harmony: 2lc with the extras and the voltage_droop; values from PSCAD, nothing fitted.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| m1 | Harmony vs PSCAD (DLIA, 10 µs; 2.5 µs from 100 Hz) | 31 | $`0.01077`$ | $`0.0376`$ | 2000 Hz |
| m2 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`6.67\times 10^{-3}`$ | $`0.0153`$ | 55 Hz |
| m3 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`7.10\times 10^{-3}`$ | $`0.01328`$ | 70 Hz |
| m4 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`7.48\times 10^{-3}`$ | $`0.01434`$ | 70 Hz |

![m1](overlay_m1.svg)

![m2](overlay_m2.svg)

![m3](overlay_m3.svg)

![m4](overlay_m4.svg)

Harmony runs: m1 0.41 s, m2 0.19 s, m3 0.22 s, m4 0.29 s
