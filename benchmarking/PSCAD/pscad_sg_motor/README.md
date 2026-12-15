# Synchronous machine: Harmony versus PSCAD (DLIA scan)

This benchmark compares the dq terminal admittance of Harmony's `generator` with a frequency scan of the PSCAD
synchronous machine, measured with the DLIA lock-in scan tool (Noman, TU Delft).

## PSCAD model

PSCAD 5.1.0 Professional, GFortran 13.2, 20 µs time step. Based on the PSCAD example `sync_machines/sync_motor.pscx`
(not redistributed here), with these changes:

- 120 MVA, 13.8 kV, 60 Hz hydro machine, one q-axis damper, no saturation, run as a motor at Tm = −0.5 pu;
- field voltage held constant at 1.11244 pu (the example's PI Q-controller removed), `DIST` off;
- iron-loss resistance `Ri` = 1e5 pu (300 pu in the example);
- DLIA scan block in series between the machine (Dut) and the 13.8 kV, 0.01 Ω source (Grid), FrameDeg = −90
  (terminal voltage on the d axis), 3 % injection, 28 frequencies 0.5–1000 Hz, at time steps 20, 10 and 5 µs. Snapshot at 10 s; 1–3 Hz with
  10–20 s injections (the 1.6 Hz swing mode, ζ ≈ 0.1, must decay first).

`data/setup.json` records the steady state, the settings and the settling checks of every frequency;
`data/pscad_Y.csv` is the measured admittance (current into the machine, S).

## Harmony model

`harmony/sg_motor.json`: the same machine data (they are Harmony's generator defaults), exciter and governor
`none`, operating point from the PSCAD steady state at the scan block (P = −60.119 MW, Q = 0.483 MVAr generated,
V = 0.99683 pu). Harmony uses generator current and $`v_q = -V\sin\theta`$; the comparison therefore applies the
`"dlia"` transform, $`-T\,Y\,T`$ with $`T = \mathrm{diag}(1,-1)`$, used by every DLIA-scanned benchmark.

## Result

28 frequencies 0.5–1000 Hz: 20 µs below 100 Hz, 5 µs from 100 Hz (`data/pscad_Y.csv`); the scans at 20, 10 and
5 µs are in `data/pscad_Y_dt*us.csv`. Second comparison: the same machine as a generator at 60 MW with constant
Tm and Efd (`harmony/sg_gen.json`, `data/sg_gen_Y.csv`, 20 µs, swing mode 1.606 Hz, ζ = 0.128 in PSCAD).

**Armature resistance.** PSCAD's machine is entered with the armature time constant Ta = 0.278 s (Ra field 0).
Its resistance is Ra = X₂/(ω Ta) = 0.003059 pu with X₂ = 2 Xd''Xq''/(Xd''+Xq'').

| Frequency band | Motor | Generator |
|---|---:|---:|
| 0.5–10 Hz (swing mode 1.6 Hz) | 0.7 % | 0.8 % |
| 10–50 Hz | 0.2 % | 0.2 % |
| 50–70 Hz (stator resonance at 60 Hz in dq) | 0.4 % | 0.4 % |
| 70–300 Hz | 0.3 % (5 µs) | 0.9 % (20 µs) |
| 300–1000 Hz | 3.8 % (5 µs) | 10 % (20 µs) |

**Time step (100–1000 Hz).** The error above 300 Hz is PSCAD's time step: at 1 kHz it falls from 19.6 % (20 µs) to
14.6 % (10 µs) and 8.3 % (5 µs), and the phase error from 8° to 0.7°. Extrapolating the 10 and 5 µs scans to a zero
step (2·Y₅ − Y₁₀) leaves 0.6 % at 500 Hz and 4.3 % at 1 kHz. The 20 µs scans are good to about 300 Hz.

![Harmony vs PSCAD](results/overlay_Y.svg)

![Generator](results/overlay_gen.svg)

![Time step](results/overlay_timestep.svg)

## Time domain: swing and field modes

`data/settling.csv` is the PSCAD run of the motor into steady state (1–10 s; P, Q, power angle, speed). It has no
defined disturbance, so it is not overlaid on a simulation; the comparison is on the two slow modes it contains.
`python time_domain.py` takes the modes of Harmony's linear model from the poles of its admittance (machine on the
0.01 Ω source), runs DQsym on `harmony/sg_motor_step.json` (torque step from −59.5 MW to the operating point,
−60.119 MW) and fits both ring-downs (`results/time_domain.json`).

| | Swing mode f | Swing mode τ | ζ | Field mode τ |
|---|---:|---:|---:|---:|
| PSCAD (settling, from Q) | 1.5926 Hz | 0.781 s | 0.127 | 2.49 s |
| Harmony, linear model | 1.5926 Hz | 0.778 s | 0.127 | 2.50 s |
| Harmony, DQsym (from Q) | 1.5919 Hz | 0.769 s | 0.129 | 2.51 s |

With Harmony's two modes fixed and only the amplitudes fitted, the PSCAD traces are reproduced within 0.01 % (P)
and 0.04 % (Q) of their swing, the DQsym traces within 0.08 % and 0.05 %. The PSCAD traces are the machine's own
meters (P settles at −60.49 MW); the operating point of the Harmony case is the one at the scan block.

![Swing and field modes](results/settling_modes.svg)

The four PSCAD signals (P, Q, power angle, speed) against the two modes of Harmony's linear model:

![PSCAD settling](results/settling_pscad.svg)
