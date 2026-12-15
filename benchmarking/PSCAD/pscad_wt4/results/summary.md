# Type-4 wind turbine (MHI Type4_Ave_Nov_2018): Harmony vs PSCAD (DLIA)

Averaged type-4 turbine of the MHI PSCAD example, 60 Hz, 2 MVA, 690 V, scanned with DLIA (18-19 Nov 2026). Harmony uses PSCAD's structure and values (wt4_plant, msc_mode 1); nothing is fitted. W1a (filter alone) is kept as data only.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| w1 | Harmony vs PSCAD (DLIA, 10 µs; 2.5 µs from 100 Hz) | 31 | $`0.02056`$ | $`0.03636`$ | 55 Hz |
| w5 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.02671`$ | $`0.04629`$ | 220 Hz |
| w1e | Harmony vs PSCAD (DLIA, 10 µs; 2.5 µs from 100 Hz) | 31 | $`0.01969`$ | $`0.03295`$ | 58 Hz |
| w3 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.04054`$ | $`0.21`$ | 5 Hz |
| w4 | Harmony vs PSCAD (DLIA, 10 µs) | 31 | $`0.03093`$ | $`0.04646`$ | 220 Hz |
| w1d | Harmony vs PSCAD (DLIA, 10 µs; 2.5 µs from 100 Hz) | 31 | $`0.01968`$ | $`0.032`$ | 70 Hz |
| w1c | Harmony vs PSCAD (DLIA, 10 µs; 2.5 µs from 100 Hz) | 31 | $`0.01853`$ | $`0.03802`$ | 70 Hz |
| w1b | Harmony vs PSCAD (DLIA, 10 µs; 2.5 µs from 100 Hz) | 31 | $`0.01868`$ | $`0.03693`$ | 70 Hz |

![w1](overlay_w1.svg)

![w5](overlay_w5.svg)

![w1e](overlay_w1e.svg)

![w3](overlay_w3.svg)

![w4](overlay_w4.svg)

![w1d](overlay_w1d.svg)

![w1c](overlay_w1c.svg)

![w1b](overlay_w1b.svg)

Harmony runs: w1 13.18 s, w5 17.12 s, w1e 14.68 s, w3 14.58 s, w4 12.39 s, w1d 17.88 s, w1c 3.95 s, w1b 0.80 s
