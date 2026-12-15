# Overhead lines and cables: Harmony vs PSCAD (harmonic impedance solution)

Five overhead lines (O1-O5) and four cables (C1-C4) of the line set, built in PSCAD 5.1 and solved with the harmonic impedance solution (1 Hz to 5 kHz in 1 Hz steps, no curve fit; 20 Nov 2026). Stored references: 209 log-spaced frequencies of that grid. T1: time-domain energisation of O3.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| o1_multiport | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`3.64\times 10^{-7}`$ | $`7.32\times 10^{-6}`$ | 2749 Hz |
| o2_multiport | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`7.64\times 10^{-7}`$ | $`1.37\times 10^{-5}`$ | 5000 Hz |
| o3_multiport | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`9.14\times 10^{-7}`$ | $`1.26\times 10^{-5}`$ | 4860 Hz |
| o4_open | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`6.24\times 10^{-7}`$ | $`8.02\times 10^{-6}`$ | 4336 Hz |
| o4_short | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`6.46\times 10^{-7}`$ | $`1.09\times 10^{-5}`$ | 4096 Hz |
| o5_open | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`6.30\times 10^{-7}`$ | $`8.42\times 10^{-6}`$ | 4336 Hz |
| o5_short | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`6.78\times 10^{-7}`$ | $`1.17\times 10^{-5}`$ | 4214 Hz |
| c1_open | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`1.85\times 10^{-7}`$ | $`4.23\times 10^{-7}`$ | 57 Hz |
| c1_short | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`1.58\times 10^{-5}`$ | $`1.96\times 10^{-4}`$ | 2 Hz |
| c2_multiport | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`3.79\times 10^{-6}`$ | $`9.33\times 10^{-5}`$ | 831 Hz |
| c3_multiport | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`5.34\times 10^{-7}`$ | $`1.74\times 10^{-6}`$ | 1793 Hz |
| c4_open | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`1.38\times 10^{-9}`$ | $`4.17\times 10^{-9}`$ | 4723 Hz |
| c4_short | Harmony vs PSCAD (harmonic impedance solution) | 209 | $`9.05\times 10^{-8}`$ | $`4.54\times 10^{-7}`$ | 1 Hz |

![o1_multiport](o1_multiport.svg)

![o2_multiport](o2_multiport.svg)

![o3_multiport](o3_multiport.svg)

![o4_open](o4_open.svg)

![o4_short](o4_short.svg)

![o5_open](o5_open.svg)

![o5_short](o5_short.svg)

![c1_open](c1_open.svg)

![c1_short](c1_short.svg)

![c2_multiport](c2_multiport.svg)

![c3_multiport](c3_multiport.svg)

![c4_open](c4_open.svg)

![c4_short](c4_short.svg)

![t1_va](t1_va.svg)

![t1_va_front](t1_va_front.svg)

![t1_ia](t1_ia.svg)

Harmony runs: lines 8.26 s, t1 443.10 s
