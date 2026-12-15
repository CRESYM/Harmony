# Synchronous machine $Y_{dq}$: Harmony vs PSCAD (DLIA)

PSCAD 5.1 example sync_motor (120 MVA, 13.8 kV, 60 Hz, one q-axis damper) as motor at Tm = -0.5 pu with constant field voltage, iron loss off; DLIA lock-in scan at 28 frequencies 0.5-1000 Hz (20 us below 100 Hz, 5 us from 100 Hz) (frame 2*pi*60*t - 90 deg, current into the machine). Ra = 0.003059 pu from the PSCAD armature time constant. Second comparison: the same machine as a generator (60 MW). Harmony: generator with exciter and governor none at the PSCAD operating point. Harmony uses generator current and v_q = -V sin(theta), so the comparison uses the "dlia" transform: -T Y T with T = diag(1, -1).

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| sg_motor_ydq | Harmony vs PSCAD (DLIA) | 28 | $`9.52\times 10^{-3}`$ | $`0.08258`$ | 1000 Hz |
| sg_gen_ydq | Harmony vs PSCAD (DLIA) | 31 | $`0.0183`$ | $`0.196`$ | 1000 Hz |
| sg_motor_timestep | Harmony vs PSCAD 5 µs | 7 | $`0.02302`$ | $`0.08258`$ | 1000 Hz |

![sg_motor_ydq](overlay_Y.svg)

![sg_gen_ydq](overlay_gen.svg)

![sg_motor_timestep](overlay_timestep.svg)

Harmony runs: harmony 0.25 s, harmony_gen 0.25 s
