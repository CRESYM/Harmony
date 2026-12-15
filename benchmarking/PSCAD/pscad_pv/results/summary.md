# PV plant $`Y_{dq}`$: Harmony vs PSCAD

Averaged PV plant (1.0096 MW, 315 V, 800 V DC) in PSCAD (native array, diode ideality 1.4, + 14-state Fortran plant), multi-tone scan at 120 integer frequencies 1-1000 Hz, five operating points: V1 500 W/m², V2 200 W/m², V3 1000 W/m² and 50 °C, V4/V5 reactive power ±0.3 pu. Harmony evaluates its PV plant at the same frequencies with the same array (diode_ideality 1.4). Both in the MMC frame ($`v_q=-V\sin\theta`$), generator current.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| pv_ydq_v1 | Harmony vs PSCAD | 120 | $`2.13\times 10^{-4}`$ | $`2.47\times 10^{-3}`$ | 197 Hz |
| pv_ydq_v2 | Harmony vs PSCAD | 120 | $`2.36\times 10^{-4}`$ | $`1.49\times 10^{-3}`$ | 1 Hz |
| pv_ydq_v3 | Harmony vs PSCAD | 120 | $`1.91\times 10^{-4}`$ | $`1.04\times 10^{-3}`$ | 51 Hz |
| pv_ydq_v4 | Harmony vs PSCAD | 120 | $`1.97\times 10^{-4}`$ | $`1.10\times 10^{-3}`$ | 51 Hz |
| pv_ydq_v5 | Harmony vs PSCAD | 120 | $`1.98\times 10^{-4}`$ | $`1.10\times 10^{-3}`$ | 51 Hz |

![pv_ydq_v1](overlay_Y_v1.svg)

![pv_ydq_v2](overlay_Y_v2.svg)

![pv_ydq_v3](overlay_Y_v3.svg)

![pv_ydq_v4](overlay_Y_v4.svg)

![pv_ydq_v5](overlay_Y_v5.svg)

Harmony runs: v1 0.39 s, v2 0.30 s, v3 0.38 s, v4 0.29 s, v5 0.25 s
