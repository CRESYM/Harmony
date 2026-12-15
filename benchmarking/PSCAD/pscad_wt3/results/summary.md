# Type-3 wind turbine (MHI Type3_Ave_Nov_2018): Harmony vs PSCAD (DLIA)

Averaged type-3 (DFIG) turbine of the MHI PSCAD example, 60 Hz, one unit (2 MW, 2.5 MVA machine), scanned with DLIA at the 33 kV HV terminal of the unit transformer (21-22 Nov 2026): T1 at 11 m/s (2 MW, speed 1.2 pu) and T2 at 7.28 m/s (0.92 MW, speed 0.93 pu, sub-synchronous), and T1b, the grid-side converter alone (PSCAD part L, gsc_only). Harmony: the wt3_plant example; nothing fitted.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| t1 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`9.21\times 10^{-3}`$ | $`0.03721`$ | 500 Hz |
| t2 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.01576`$ | $`0.09508`$ | 55 Hz |
| t1b | Harmony vs PSCAD (DLIA, 10 µs) | 18 | $`0.03273`$ | $`0.08798`$ | 50 Hz |

![t1](overlay_t1.svg)

![t2](overlay_t2.svg)

![t1b](overlay_t1b.svg)

Harmony runs: t1 2.01 s, t2 2.54 s, t1b 0.39 s
