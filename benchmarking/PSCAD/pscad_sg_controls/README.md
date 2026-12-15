# Synchronous machine with controls: Harmony versus PSCAD (DLIA scan)

The machine of [`pscad_sg_motor`](../pscad_sg_motor/README.md) (PSCAD example `sync_motor`, 120 MVA, 13.8 kV, 60 Hz,
Ra = 0.003059 pu from Ta) with exciter, governor and PSS, scanned with DLIA at 20 µs (overnight batch, 17–18 Nov
2026). PSCAD files are not included; `data/*_setup.json` hold the settings as read back from PSCAD, the steady states
and the settling checks.

| Comparison | PSCAD model | Harmony |
|---|---|---|
| `st1a` | motor, Tm = −0.5 pu, `master:excst` ST1A | `exciter: st1a` |
| `st1a_tm02`, `st1a_tm08` | the same at Tm = −0.2 and −0.8 pu, Vref held (Q −34 / +32 MVAr) | same, own operating point |
| `gen_tgov1` | generator, 60 MW, ST1A + TGOV1 (CSMF blocks, Tm = Pm/ω) | `governor: tgov1` |
| `gen_pss` | as `gen_tgov1` + PSS1A (CSMF, on the ST1A voltage error) | `pss: pss1a` |
| `ac1a` | motor, Tm = −0.5 pu, `master:excac` AC1A | `exciter: ac1a` |

Control parameters are Harmony's defaults (ST1A KA 200, TA 0.02, TC 1, TB 10; AC1A as IEEE 421.5; TGOV1 R 0.05, T1 0.5,
T2 3, T3 10; PSS1A Ks 10, Tw 10, 0.15/0.03 twice). PSCAD passes the terminal voltage to the exciter through the
machine's 0.02 s smoothing (`Ts`), then the exciter's own `TR`. Harmony's exciter option `TS` is that machine
smoothing: ST1A cases `TS` 0.02 s and `TR` 0.02 s (two lags in series), AC1A `TR` 0.02 s (PSCAD TR 0, so Ts alone).

## Result (0.5–300 Hz, relative matrix error)

| Comparison | 0.5–1.4 Hz | 1.4–2.1 Hz (swing mode) | 2.1–10 Hz | 10–70 Hz | 70–300 Hz |
|---|---:|---:|---:|---:|---:|
| `st1a` | 1.5 % | 7.4 % | 0.4 % | 0.3 % | 1.3 % |
| `st1a_tm02` | 4.1 % | 5.6 % | 0.5 % | 0.3 % | 1.3 % |
| `st1a_tm08` | 1.4 % | 6.0 % | 0.5 % | 0.3 % | 1.3 % |
| `gen_tgov1` | 1.7 % | 7.1 % | 0.5 % | 0.3 % | 1.3 % |
| `gen_pss` | 2.1 % | 4.9 % | 0.5 % | 0.3 % | 1.3 % |
| `ac1a` | 2.7 % | 12 % | 6.4 % | 0.3 % | 1.3 % |

Above 10 Hz the controls do not matter and the agreement is that of the machine alone. Harmony follows the operating
point (the two other loadings show the same pattern). On the plots the curves overlap: the largest errors sit at
the lightly damped swing mode, where a 1 % shift of the mode frequency gives 5–10 % (≤ 1 dB, Ydq phase −5°); for AC1A
also 6–8 % at 2–5 Hz (≈ 0.7 dB), not explained by KD, KC, saturation, TE, TA. The scans are at 20 µs, where PSCAD's machine interface adds a
time-step-dependent shunt of about $`j\,2.4`$ mS at the fundamental (part J: 0.465 MVAr at 20 µs, 0.115 at 5 µs,
$`\approx 0`$ at $`\Delta t \to 0`$; see `pscad_time_domain`).

Acceptance: 5 % mean and 20 % maximum (all comparisons pass).

![ST1A](results/overlay_st1a.svg)

![ST1A, Tm = -0.2](results/overlay_st1a_tm02.svg)

![ST1A, Tm = -0.8](results/overlay_st1a_tm08.svg)

![TGOV1](results/overlay_gen_tgov1.svg)

![PSS1A](results/overlay_gen_pss.svg)

![AC1A](results/overlay_ac1a.svg)
