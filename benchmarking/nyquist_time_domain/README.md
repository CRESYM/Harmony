# Time-domain check of the exact generalized Nyquist count

Does a system that the count (manual §7.6) calls unstable really leave its operating point in a
DQsym run, and a stable one stay? `run_check.py` does both studies in one Harmony run per case.

Case data: `harmony/pll_x<gain>.json`, the PV cases as `run_check.py` builds them (PLL gains × 1 … × 60); results in
`results/summary.md|json`. The two other studies below are built and run by the same script with
`--studies csh` and `--studies p2p` (results in `results/csh.md|json` and `results/p2p.md|json`); the growth rates
of the DQsym runs come from `harmony.stability.growth_rate`.

## PV plant on a weak grid, PLL gain scan

`dqsym_pv_plant.json` with 5× the line inductance; the PLL gains are multiplied by a factor.
DQsym starts in steady state (3 s); the deviation of the plant power from its start value is recorded.

| PLL gain | Z (Nyquist) | Nyquist verdict | max abs(P − P0), first 0.3 s (MW) | last 0.3 s (MW) | time domain | agree |
|---:|---:|---|---:|---:|---|---|
| ×1 | 0 | stable | 0.0000 | 0.0000 | stays at the operating point | yes |
| ×5 | 0 | stable | 0.0000 | 0.0000 | stays at the operating point | yes |
| ×8 | 0 | stable | 0.0000 | 0.0000 | stays at the operating point | yes |
| ×10 | 2 | unstable | 0.0133 | 5.0295 | leaves the operating point | yes |
| ×12 | 2 | unstable | 9.3073 | 4.9695 | leaves the operating point | yes |
| ×15 | 2 | unstable | 7.1822 | 4.9009 | leaves the operating point | yes |
| ×20 | 2 | unstable | 7.0003 | 4.8214 | leaves the operating point | yes |
| ×60 | 2 | unstable | 5.1847 | 4.6214 | leaves the operating point | yes |

Both methods put the stability boundary between ×8 and ×10 (a complex pole pair, Z = 2). Just past
the boundary (×10) the oscillation is still small in the first 0.3 s (0.013 MW) and reaches 5 MW in the last 0.3 s.

## What the PV check showed

- **Operating point.** With `skip_opf` (or without an OPF) the frequency-domain study linearises at
  the operating point in the device parameters; DQsym uses its own power flow. They must agree for
  a comparison. Example: the same plant with 10× the line inductance has no operating point at all
  (beyond the power-transfer limit, the DQsym power flow does not converge), while the count at the
  parameter operating point says stable. The plant's power-transfer limit here is at about 7.8×.
## MMC point-to-point link: DC-side mode

`dqsym_p2p_hvdc` without energy and circulating-current control, cable as one lumped pi section (rational
system, so the eigenvalues of the closed loop can be computed from the exported device models,
`eigen_analysis` → `<id>_ss_A/B/C/D.csv`).

| case | dq model (closed-loop eigenvalue) | count | DQsym (20 µs) |
|---|---|---|---|
| two MMCs + pi cable, 800 MW | +8.95 1/s at 381.5 Hz | Z = 2 | +7.3 1/s at 381 Hz |
| Vdc-controlled MMC + pi cable + 10 kΩ load | +17.68 1/s at 242.0 Hz | Z = 2 | +17.4 1/s at 241 Hz |

The eigenvalues come from the exported device models closed with the network written in `run_check.py` (AC
Thevenin grids, DC pi section; checked against Harmony's `<area>_Yeq.csv` to 1e-5); the count names the same
pole as its critical mode. The DQsym rate is fitted to the DC voltage up to a deviation of 20 %; the insertion
indices are clipped at 0 and 1 in every run, so the growing mode ends in a limit cycle (pole voltage of DC1,
320 kV): the first case at 382 Hz with 61 kV peak to peak from about 1.3 s, the second at 242 Hz with 159 kV peak
to peak from about 0.7 s. The DC-voltage station of the second case has no PLL.

`mmc_abc_reference.py` is an independent arm-averaged abc model of the second case (six arms, written from
the circuit equations only, no Harmony code): it grows at about +17 1/s at 240 Hz. The example
`dqsym_p2p_hvdc` has arm energy, zero-sequence and circulating-current control, with which both methods call it
stable.

## opf_all_components with a shunt capacitor: count, eigenvalues and DQsym

A capacitor C_sh at ACBUS02 (the MMC1 side) forms a lightly damped resonance with the line and the
transformer (passive damping about 6 1/s). `closed_loop_eigs_opf_all_components.py` builds the closed
loop from the exported dq models of MMC1 and VSC2 and the network written by hand (with the 5 MW DC load at
DCBUS03 as in the example), independent of the count. DQsym: steady-state start without an event, growth of
the resonance at ACBUS02 from 4 ms on.

| C_sh | closed-loop eigenvalue (dq models) | count | DQsym 5 µs | DQsym 1 µs | DQsym 0.5 µs |
|---|---|---|---|---|---|
| 1 nF | **+251 1/s at 14.41 kHz** | Z = 2 (critical mode +251 1/s at 14.41 kHz) | no growth (-13 1/s) | no growth (-58 1/s) | no growth (-84 1/s) |
| 10 nF | **+369 1/s at 4577 Hz** | Z = 2 (critical mode +368 1/s at 4576 Hz) | **grows** (+287 1/s, 4.57 kHz) | **grows** (+399 1/s, 4.57 kHz) | **grows** (+409 1/s, 4.56 kHz) |

At 10 nF the hand-written closed loop and the count agree within 1 1/s, and DQsym grows at all three steps;
its rate at 1 µs and below is about 10 % above the eigenvalue. The rate is fitted to the band power of the
three phase voltages at ACBUS02 around the eigenvalue frequency.

At 1 nF the eigenvalue and the count agree (+251 1/s at 14.41 kHz), but the DQsym runs of 40 ms show no
growth in that band: the fit finds no component near 14.4 kHz (its frequency estimate, 3.7 kHz, lies outside
the band) and the band power decays. At 5 µs the mode is not resolved (omega dt = 0.45); DQsym prints a note
for such resonances. A run of 0.2 s at 1 µs shows no growth either (a mode of +251 1/s would grow by e^50).
Excited by a reactive-power step of 1 Mvar at MMC1, the oscillation at 14 to 16 kHz at ACBUS02 decays, at
-262 1/s with a step of 1 µs and at -104 1/s with 0.5 µs: the time-domain rate depends on the step, and steps
of 0.25 µs and below do not run on this network (a sign-alternating oscillation of the solution grows, with any
C_sh). The two methods do not agree on this case, and the time-domain value is not a converged one.

With 1 pF the same closed loop has an unstable pair at 492 kHz (+433 1/s, count Z = 2 with the same value).
That frequency is far above the range in which the averaged converter models are valid; the case is not part
of `run_check.py`.