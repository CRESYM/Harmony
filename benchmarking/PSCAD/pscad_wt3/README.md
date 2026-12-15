# Type-3 wind turbine: Harmony versus PSCAD (DLIA scan)

The averaged type-3 (DFIG) turbine of the MHI PSCAD example `Type3_Ave_Nov_2018` (60 Hz, one unit: 2 MW, 2.5 MVA
machine, 33 kV HV terminal of the unit transformer, $`V_{dc}`$ 1.45 kV), scanned with DLIA on 21–22 Nov 2026. PSCAD
files are not included (MHI model). `data/wt3_structure.md` documents the example block by block (ids, values,
per-unit bases, loops, filters, what Harmony cannot express); `data/wt3_params.json` holds the values in Harmony's
names with their PSCAD source; `data/wt3_cases.json` the scan settings.

## T1: full turbine at 11 m/s (`data/t1`)

Changes to the example (`data/t1/build_info.json`): one unit (the 100-unit scaler removed, the park network left
unconnected), a 33 kV source with $`Z = 0.15`$ pu on 2.5 MVA ($`X/R = 10`$) → DLIA → the turbine, the multimeter that
feeds the rotor-side voltage loop moved to the device side, DC chopper and LVRT freeze disabled (not acting in
steady state), 10 µs.

| Quantity | PSCAD steady state (`scan_state_dt10us.json`) |
|---|---:|
| $`P`$, $`Q`$ at the HV terminal | $`2.000`$ MW, $`-0.0792`$ MVAr |
| $`V_t`$ | $`1.000`$ pu |
| speed, pitch | $`1.200`$ pu, $`5.84^\circ`$ |
| $`V_{dc}`$ | $`1.000`$ pu ($`1.45`$ kV) |
| GSC current $`i_d`$, $`i_q`$ | $`-0.045`$, $`0.381`$ pu (the $`i_q`$ cancels the AC filter's Q) |
| rotor current $`i_{dr}`$, $`i_{qr}`$ | $`-0.088`$, $`0.210`$ pu |
| drift over 1 s before the scan | $`\le 2.7\times 10^{-9}`$ pu |
| operating-point voltage angle in the DLIA frame | $`-90.0^\circ`$ |

31 frequencies, all settled (window agreement $`\le 3\times 10^{-5}`$). Amplitude 0.003 pu at 5 Hz and below,
0.03 pu above, 0.01 pu at 45–100 Hz (converter current above 1.1 pu at 0.03 pu); 300, 500, 700 and 1500 Hz were
repeated with doubled windows by the jump rule and agree with the first runs to $`10^{-5}`$.

## Harmony model (`harmony/t1.json`)

All values from `data/wt3_params.json` and `data/wt3_structure.md`, nothing fitted:

| Item | PSCAD | Harmony |
|---|---|---|
| converter rating (per-unit base of both converters) | $`S_{machine}\,s_{max}/(1-s_{max}) = 1.0714`$ MVA | `Sconv_VA` (default $`s_{max} S_{machine}`$ = 0.75 MVA) |
| DC capacitor, rotor reactor, rotor–cage mutual | $`7500\,\mu\mathrm{F}`$, none, $`X_{kd12} = 0.02`$ pu | `Cdc` 0.0075, `Lrsc` 0, `Xrc_pu` 0.02 |
| converter $`R`$, magnetising branch | $`0.5\,\mathrm{m}\Omega`$; $`I_m`$ 2 %, NLL 0.002 | `Rconv_ohm`, `Imag_pu`, `NLL_pu` |
| stator breaker (between the transformer's stator winding and the machine) | `breaker3` RON $`= 1\,\mathrm{m}\Omega`$ | `Rbrk_ohm` 0.001 (default 0) |
| aerodynamic torque | in per unit of the turbine base $`P_{base} = 2`$ MW, passed to the machine (base 2.5 MVA) unconverted: shaft power $`= 1.25 \times`$ aerodynamic power, pitch $`5.84^\circ`$ | `Ptorque_base_W` 2e6 (default `Smachine`, the physical base, which gives $`1.54^\circ`$) |
| rotor-side stator-voltage measurement | at the transformer side of the breaker, compensated with $`R_{st} = 0.0054`$ used as ohms | `control_mode` 1 |
| per-unit base of the rotor-side P and Q loops | turbine rating $`P_{base} = 2`$ MW at every operating point | `Prated_W` 2e6 (default: the operating-point `Pref`) |
| PI blocks | $`k_p e + (1/T_i)\int e`$ | `ki` $`= 1/T_i`$ (structure §6) |
| rotor side, Q path | cascade $`V_{rms}\to Q_{ref}\to Q\to i_q`$ | `ac_voltage` (0.5, 20) and `reactive_power` (2, 20) together |
| rotor side, P | P at the HV terminal, MPPT $`P_{ref} = \min(1.2,\,0.5787\,\omega^3)`$ | `active_power` (2, 50), `control_mode` 1 |
| rotor current loops | (2, 40), (2, 100), 500 Hz $`\zeta = 1`$ filter, no cross-coupling | `rsc_d`, `rsc_q`, `rotor_current` |
| rotor voltage order | per unit of the stator phase peak 0.7348 kV, slip feed-forward $`-(V_1/\mathrm{TRN})\Delta\omega`$ | `control_mode` 1 |
| P, Q and $`V_{rms}`$ measurement | 0.02 s lags; one-cycle RMS | filters `rsc_power` (0.02 s), `rsc_voltage` (moving average 1/60 s) |
| grid side | PLL (500, 2000) on the raw voltage, DC (2, 100) on raw $`E_{cap}`$, Q (1, 10) incl. the filter Q, current (2, 100), 600 Hz $`\zeta=1`$ on $`i`$ and on the feed-forward, $`\omega L`$ = 0.1629 pu | `control_mode` 1, filters `gsc_voltage`, `gsc_current`, `gsc_reactive_power` 0.02 s, no `dc_voltage` filter |
| both bridges | $`v = m\cdot 0.5\,E_{cap}/(1+0.002s)`$, $`m`$ by the constant $`V_{dc}`$ | `modulation_dc` 0.002 s |
| pitch | PI (400, 1000) on speed, $`C_p + 0.01`$ | `pitch`, `control_mode` 1 |

The new values (`Sconv_VA`, `control_mode`, `Rbrk_ohm`, `Ptorque_base_W`, `Prated_W`, filters `rsc_power` and `rsc_voltage`) are additions, off
by default; the manual (chapter 6) describes them.

**Slip feed-forward.** PSCAD's rotor side works with the $`d`$ axis anti-parallel to the stator voltage and flips the
sign of the measured $`q`$ current and of the $`q`$ voltage order, but not of $`V_{1q}`$ in the slip feed-forward: its
feed-forward is $`-(\Delta\omega/\mathrm{TRN})(V_{1d},\,-V_{1q})`$. Harmony models it the same way (`control_mode` 1).
The rotor circuits' mutual leakage ($`X_{kd12}`$, `Xrc_pu`) is in both rotor self-inductances and their mutual, as in
EMTDC. The grid-side bridge has PSCAD's one-step interface delay (`gsc_delay_s` 1e-5).

## Result (relative matrix error, band means)

| Case | 0.5–3 Hz | 3–20 Hz | 20–100 Hz | 100–700 Hz | 0.7–2 kHz | Mean | Median | Max |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `t1` | $`0.04\,\%`$ | $`0.24\,\%`$ | $`0.69\,\%`$ | $`1.6\,\%`$ | $`1.6\,\%`$ | $`0.92\,\%`$ | $`0.68\,\%`$ | $`3.7\,\%`$ (500 Hz) |

Acceptance (5 % mean, 10 % maximum) is met. Up to 20 Hz the error is $`0.0`$–$`1.7\,\%`$ and from 1.5 kHz
$`0.4`$–$`0.6\,\%`$; the stator-flux mode near 58 Hz is $`1.3`$–$`5\,\%`$.

![T1](results/overlay_t1.svg)

Not reproduced: the stator neutral through 1 kΩ and the grounded Y-Y-Y transformer (zero sequence only), the
start-up sequencer, crowbar, chopper and converter diodes (not acting at the operating point). The C++ twin of
`harmony/t1.json` from `tools/json_to_cpp_twin.py` gives the same admittance as the JSON run.

## T2: sub-synchronous speed, 7.28 m/s (`data/t2`, `harmony/t2.json`)

Speed $`0.9275`$ pu (slip $`+0.07`$), $`0.9235`$ MW, $`-0.066`$ MVAr at the HV terminal, pitch $`0^\circ`$, MPPT below its
limit (`data/t2/setup.json`, `steady_test.json`). `harmony/t2.json` is `t1.json` with the operating point of that
snapshot (`Pref`, `Qref`, `v_wind`, `speed_pu`).

| Case | 0.5–3 Hz | 3–20 Hz | 20–100 Hz | 100–700 Hz | 0.7–2 kHz | Mean | Median | Max |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `t1` (11 m/s, 2 MW, 1.2 pu) | $`0.04\,\%`$ | $`0.24\,\%`$ | $`0.69\,\%`$ | $`1.6\,\%`$ | $`1.6\,\%`$ | $`0.92\,\%`$ | $`0.68\,\%`$ | $`3.7\,\%`$ (500 Hz) |
| `t2` (7.28 m/s, 0.92 MW, 0.93 pu) | $`0.10\,\%`$ | $`0.27\,\%`$ | $`3.0\,\%`$ | $`1.3\,\%`$ | $`1.5\,\%`$ | $`1.6\,\%`$ | $`0.61\,\%`$ | $`9.5\,\%`$ (55 Hz) |

The largest differences of T2 are at the stator-flux mode, 48–58 Hz (PSCAD's 48, 55 and 58 Hz points are marked
not settled). In Harmony's equilibrium the pitch sits on its $`0^\circ`$ stop and the speed is $`0.92722`$ pu: at
$`0.9275`$ pu the wind is short of the shaft power at $`0^\circ`$.

![T2](results/overlay_t2.svg)

## T1a: the passive part alone (`data/t1a`, `compare_t1a.py`)

PSCAD scan of the unit transformer with the grid-side filter, the converter reactor removed and the stator winding
open (9 points, 1 Hz to 2 kHz). `compare_t1a.py` computes the same network from the plant values of
`harmony/t1.json` exactly as the Harmony plant builds it (HV winding, star point with the magnetising branch, GSC
winding, AC filter; $`C_uL/3`$ per winding) and writes `results/overlay_t1a.svg|pdf` and `results/metrics_t1a.json`.

| | Mean | Max |
|---|---:|---:|
| Harmony's passive network against PSCAD | $`0.076\,\%`$ | $`0.34\,\%`$ (1 kHz) |

At 100–500 Hz the agreement is $`0.002`$–$`0.02\,\%`$.

![T1a](results/overlay_t1a.svg)

## T1b: the grid-side converter alone (`data/t1b`)

T1 with the rotor-side converter blocked for the whole run (its de-block delay set to 1e6 s), which also keeps the
stator breaker open; the grid-side converter de-blocks at 0.4 s as in T1 and holds $`V_{dc}`$ = 1.45 kV with its reactor
(0.192 mH), the AC filter and its loops (18 points, 50 Hz–2 kHz, 10 µs, all settled; a resonance near 450 Hz and a dip near 600 Hz). Operating point: −0.0097 MW, −0.050 MVAr at the HV terminal, GSC
$`i_q`$ = 0.379 pu (it absorbs the filter's Q), modulation index 0.727. `offline_gsc.md` lists the path from the
current controller to the bridge: no sampling or delay block, decoupling with the 600 Hz-filtered signals
($`\omega L`$ = 0.1629 pu), the modulation divided by the constant 1.45 kV and the bridge multiplied by $`E_{cap}`$ through
a 2 ms lag (Harmony: `modulation_dc` T 0.002 s), `Rconv` 0.5 mΩ plus a 5 mΩ bridge breaker that carries no loss. The
only delay is EMTDC's interface: the bridge's controlled sources use the controls of the previous solution step.

`harmony/t1b.json` is `t1.json` with the new plant option `gsc_only` 1 (stator open, rotor-side converter blocked:
the machine carries no current, the rotor-side controls and the shaft are held) at PSCAD's operating point.

![T1b](results/overlay_t1b.svg)

| Harmony | 50–100 Hz | 100–700 Hz | 0.7–2 kHz | Mean | Median | Max |
|---|---:|---:|---:|---:|---:|---:|
| `gsc_only`, `gsc_delay_s` 10 µs (PSCAD's time step) | $`8.2\,\%`$ | $`3.3\,\%`$ | $`0.7\,\%`$ | $`3.3\,\%`$ | $`2.6\,\%`$ | $`8.8\,\%`$ (50 Hz) |

Below 100 Hz the difference is at the magnetising branch near the fundamental, whose position in PSCAD's
transformer decides these points.

## Shaft and machine side (`data/shaft`)

A single mass inside the machine (J = 2H = 6 s on 2.5 MVA, D = 1e-4 pu on the absolute speed, no shaft stiffness,
no gearbox), the aerodynamic torque in pu of 2 MW read on the machine base (Harmony `Ptorque_base_W` 2e6), pitch PI
Kp 400, ki = 1/Ti = 1000; fitted from the run: J = 6.0006 s. Harmony's speed after the P step agrees to 4e-6 pu at the
peak (+1.548e-3 against +1.544e-3 pu at 0.32 s). After the voltage step Harmony's speed dip is smaller (see
`../pscad_time_domain`).

## Run

    python -m harmony benchmark benchmarking/PSCAD/pscad_wt3      # PYTHONPATH=bindings/python
    python benchmarking/PSCAD/pscad_wt3/compare_t1a.py            # T1a, the passive part
