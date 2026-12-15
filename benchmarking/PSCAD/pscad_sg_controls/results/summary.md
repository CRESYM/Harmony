# Synchronous machine with exciter, governor and PSS: Harmony vs PSCAD (DLIA)

Machine of pscad_sg_motor with controls (PSCAD 5.1 master:excst ST1A, master:excac AC1A, TGOV1 and PSS1A built from CSMF blocks), 20 us, compared up to 300 Hz (PSCAD's time step limits the scan above, see pscad_sg_motor). Largest errors (5-12 %, <= 1 dB) at the lightly damped 1.6 Hz swing mode.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| st1a | Harmony vs PSCAD (DLIA, 20 µs) | 25 | $`0.01798`$ | $`0.09955`$ | 1.6 Hz |
| st1a_tm02 | Harmony vs PSCAD (DLIA, 20 µs) | 25 | $`0.01826`$ | $`0.08836`$ | 1.25 Hz |
| st1a_tm08 | Harmony vs PSCAD (DLIA, 20 µs) | 25 | $`0.0157`$ | $`0.101`$ | 1.75 Hz |
| gen_tgov1 | Harmony vs PSCAD (DLIA, 20 µs) | 28 | $`0.02336`$ | $`0.09117`$ | 1.622 Hz |
| gen_pss | Harmony vs PSCAD (DLIA, 20 µs) | 28 | $`0.01842`$ | $`0.05461`$ | 1.75 Hz |
| ac1a | Harmony vs PSCAD (DLIA, 20 µs) | 25 | $`0.03432`$ | $`0.15`$ | 1.6 Hz |

![st1a](overlay_st1a.svg)

![st1a_tm02](overlay_st1a_tm02.svg)

![st1a_tm08](overlay_st1a_tm08.svg)

![gen_tgov1](overlay_gen_tgov1.svg)

![gen_pss](overlay_gen_pss.svg)

![ac1a](overlay_ac1a.svg)

Harmony runs: st1a 0.27 s, st1a_tm02 0.20 s, st1a_tm08 0.24 s, gen_tgov1 0.32 s, gen_pss 0.24 s, ac1a 0.37 s
