# Overhead lines and cables: Harmony versus PSCAD

The nine line and cable layouts (`harmony/*.json`),
built in PSCAD 5.1 (20 Nov 2026) and solved with PSCAD's harmonic impedance solution (`master:phasorimp`,
phase impedances, 1 Hz to 5 kHz in 1 Hz steps, no curve fit). The PSCAD files are not included;
`data/<case>/setup.json` holds the parameters as set in PSCAD, the termination and the conventions.

| Case | Harmony id | Layout | Length | Termination in PSCAD |
|---|---|---|---:|---|
| O1 | `ohl_flat3` | 3 phases flat, 2 ground wires (eliminated) | 50 km | multiport (both ends) |
| O2 | `ohl_flat3_nogw` | 3 phases flat, no ground wire | 50 km | multiport |
| O3 | `ohl_flat3_200km` | as O1 | 200 km | multiport; T1 below |
| O4 | `ohl_vert6` | double circuit, vertical, 2 ground wires | 50 km | far end open / short |
| O5 | `ohl_flat2` | 2 poles, 2-conductor bundles, 2 ground wires | 50 km | open / short |
| C1 | `cable_ug_single` | 1 underground coaxial cable | 100 km | open / short |
| C2 | `cable_ug_bipolar` | 2 underground cables | 100 km | multiport |
| C3 | `cable_ug_3ph` | 3 underground cables, flat | 50 km | multiport |
| C4 | `cable_aerial` | 1 aerial cable | 100 km | open / short |

Harmony: `harmony/lines.json` holds all nine as `overhead_line` / `cable` components with a `y_matrix` sweep
each. The comparison is on the impedance seen by PSCAD: multiport Z = Y⁻¹ (2n × 2n); far end short
Z = Y₁₁⁻¹; far end open Z = (Y₁₁ − Y₁₂ Y₂₂⁻¹ Y₂₁)⁻¹ (benchmark transform `"kron"`, then `"invert"`).
The overhead lines use `"gc": 1e-38` (S/m), PSCAD's shunt conductance; Harmony's default is 1e-11 S/m.
With the default, an open line differs by up to 22–25 % at 1 Hz, where the shunt admittance is tiny.
Nothing is fitted.

## Frequency domain (relative matrix error ‖ΔZ‖_F / ‖Z_PSCAD‖_F)

On the 209 log-spaced frequencies of the PSCAD grid that the benchmark stores (`data/<case>/pscad_Z_<termination>.csv`;
`results/summary.md`):

| Case | Termination | Mean | Max (at) |
|---|---|---:|---:|
| O1 | multiport | $`3.6\times 10^{-7}`$ | $`7.3\times 10^{-6}`$ (2749 Hz) |
| O2 | multiport | $`7.6\times 10^{-7}`$ | $`1.4\times 10^{-5}`$ (5000 Hz) |
| O3 | multiport | $`9.1\times 10^{-7}`$ | $`1.3\times 10^{-5}`$ (4860 Hz) |
| O4 | open / short | $`6.2 / 6.5\times 10^{-7}`$ | $`0.80 / 1.1\times 10^{-5}`$ |
| O5 | open / short | $`6.3 / 6.8\times 10^{-7}`$ | $`0.84 / 1.2\times 10^{-5}`$ |
| C1 | open / short | $`1.9\times 10^{-7}`$ / $`1.6\times 10^{-5}`$ | $`4.2\times 10^{-7}`$ / $`2.0\times 10^{-4}`$ (2 Hz) |
| C2 | multiport | $`3.8\times 10^{-6}`$ | $`9.3\times 10^{-5}`$ (831 Hz) |
| C3 | multiport | $`5.3\times 10^{-7}`$ | $`1.7\times 10^{-6}`$ |
| C4 | open / short | $`1.4\times 10^{-9}`$ / $`9.0\times 10^{-8}`$ | $`4.2\times 10^{-9}`$ / $`4.5\times 10^{-7}`$ (1 Hz) |

The benchmark checks them against 1 % mean / 3 % max; all pass. PSCAD and Harmony evaluate the same closed-form
line constants (Deri complex-depth earth return for the overhead lines and the aerial cable, Wedepohl-Wilcox for
the buried cables), so the remaining differences are numerical; they are largest at the sharp resonances of the
open or shorted line, where |Z| changes by orders of magnitude within a few hertz, and at the jump of C2's
coupling term in the PSCAD data (below).

## T1: energisation of O3 (time domain)

An ideal 400 kV (line-to-line rms), 50 Hz source (R = 1 µΩ) closed at the phase-a peak onto the 200 km line O3,
far end open, 1 µs time step, 60 ms. PSCAD uses its frequency-dependent phase model; Harmony DQsym the
`"line_model": "wideband"` ladder (5-pole series fit, max fit error 1.8 %, 80 sections, `"front_damping": 0.1`) with
`ac_source` `"angle": 90` (phase a = V sin(ωt + 90°), the same instant as PSCAD's Ph = 90°).
The reference keeps every 10th PSCAD sample (`data/T1/t1_waveforms_10us.csv`); Harmony stores 10 µs (`output_step`).

| | Far-end voltage (a, b, c) | Sending-end current (a, b, c) |
|---|---:|---:|
| 50 Hz steady state (fit 40–60 ms): amplitude, phase | within 0.02 %, 0.02° | within 0.4 %, 0.5° |
| rms difference 20–60 ms | 2.4, 1.5, 1.9 % | 6.4, 5.3, 6.5 % |
| rms difference 0–5 ms | 6.8, 7.9, 4.5 % | 9.8, 10.5, 10.2 % |
| peak | 636, 463, 508 kV (PSCAD 635, 462, 543 kV) | |
| low-pass about 2 kHz (Gaussian, σ = 0.1 ms), 0–55 ms | 2.0, 1.4, 1.4 %; peak a 634 vs 634 kV | 3.4–3.6 % |

`front_damping` removes the overshoot of the lumped ladder at each wavefront: without it the phase-a peak is 757 kV
with 40 sections and 734 kV with 80 (the overshoot does not shrink with more sections, it only gets narrower). It
adds a little damping below the ladder cut-off (20–60 ms: 2.4 % against 2.1 % without, 80 sections), which falls as
the sections get shorter. The phase-c peak is a narrow spike in PSCAD (543 kV) that the ladder does not reproduce
(508 kV); after the 2 kHz low-pass both give 490–492 kV. The travelling-wave times and the 50 Hz steady state agree.

## Figures

Written by `python -m harmony benchmark`. Frequency domain: Z against PSCAD's harmonic impedance solution (phase unwrapped). Time domain: T1, with `t1_va_front` showing the first wavefronts (0–6 ms).

**O1 (3 conductors): Z, both ends**

![o1_multiport](results/o1_multiport.svg)

**O2 (3 conductors): Z, both ends**

![o2_multiport](results/o2_multiport.svg)

**O3 (3 conductors): Z, both ends**

![o3_multiport](results/o3_multiport.svg)

**O4 (6 conductors): Z, far end open**

![o4_open](results/o4_open.svg)

**O4 (6 conductors): Z, far end shorted**

![o4_short](results/o4_short.svg)

**O5 (2 conductors): Z, far end open**

![o5_open](results/o5_open.svg)

**O5 (2 conductors): Z, far end shorted**

![o5_short](results/o5_short.svg)

**C1 (1 conductor): Z, far end open**

![c1_open](results/c1_open.svg)

**C1 (1 conductor): Z, far end shorted**

![c1_short](results/c1_short.svg)

**Coupling between the cables (Z₁₂) in C2 and C3.** Above about 1 kHz the two curves of Z₁₂ differ. Z₁₂ is the
coupling between the cores of two separate cables; there it is 10⁻⁵ to 10⁻¹² of Z₁₁ and does not enter the matrix
error. The difference starts at a jump in the PSCAD data: on the 1 Hz grid, |Z₁₂| of C2 rises by a factor of 38
between 829 and 830 Hz, and that of C3 by 1.6 between 911 and 912 Hz, while Z₁₁ is smooth. Below the jump the two
tools agree within 1 % in this entry; Harmony's curve has no step (largest change per hertz 1.5 %). The cause inside
PSCAD's harmonic impedance solution is not known.

**C2 (2 conductors): Z, both ends**

![c2_multiport](results/c2_multiport.svg)

**C3 (3 conductors): Z, both ends**

![c3_multiport](results/c3_multiport.svg)

**C4 (1 conductor): Z, far end open**

![c4_open](results/c4_open.svg)

**C4 (1 conductor): Z, far end shorted**

![c4_short](results/c4_short.svg)

**T1: energisation of O3 (200 km), ia**

![t1_ia](results/t1_ia.svg)

**T1: energisation of O3 (200 km), va**

![t1_va](results/t1_va.svg)

**T1: energisation of O3 (200 km), va, first wavefronts**

![t1_va_front](results/t1_va_front.svg)
