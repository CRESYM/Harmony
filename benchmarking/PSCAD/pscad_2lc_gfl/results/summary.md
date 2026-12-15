# Two-level GFL inverter (EPRI generic PV inverter, averaged): Harmony vs PSCAD (DLIA)

EPRI generic PV inverter (PSCAD knowledge base 894) at unit level, switching bridge replaced by an averaged bridge, PV and boost by an ideal 1.4 kV source; scanned with DLIA (19 Nov 2026). Harmony: 2lc with the extras (LCL + damping branch, 120 Hz third-order Butterworth filters, P-f droop, C_f compensation); values from PSCAD, nothing fitted.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| l1 | Harmony vs PSCAD (DLIA, 10 µs; 2.5 µs from 100 Hz) | 31 | $`0.01205`$ | $`0.05746`$ | 55 Hz |
| l2 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.01206`$ | $`0.135`$ | 55 Hz |
| l3 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`7.51\times 10^{-3}`$ | $`0.01736`$ | 58 Hz |
| l5 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`5.10\times 10^{-3}`$ | $`0.01154`$ | 100 Hz |

![l1](overlay_l1.svg)

![l2](overlay_l2.svg)

![l3](overlay_l3.svg)

![l5](overlay_l5.svg)

Harmony runs: l1 0.20 s, l2 0.19 s, l3 0.23 s, l5 0.23 s
