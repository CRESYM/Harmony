# MMC station linearised about a periodic operating point (HSS): plan

Branch `hss-station`. New functions only; with `periodic_linearisation` off every existing result is unchanged.

## What the code has (read 28 Nov 2026)

- **State equations.** `MMC::computeStateDerivatives(x, u)` (`MMC_dynamics.cpp`), plain `double` code, u = (V_dc, v_gd,
  v_gq) in the grid frame (mirrored q), y = (3 i_Σz, i_Δd, i_Δq), AC current out of the converter. State order as
  `MMC::stateLabels`: PLL, signal filters, outer loops, energy, zcc, occ, ccc, (GFM), 8 measurement-filter states,
  5 × `pade_order` delay states, the 12 arm states last. The function writes side channels (OCC references,
  anti-windup flags), so it is evaluated through the same guard `computeABCD` uses (`AntiWindupLatch`).
- **Harmonics.** The dq model has each arm quantity at one harmonic (i_Δ, v_CΔ: fundamental; i_Σ, v_CΣ: −2ω0 and DC;
  v_CΔZ: 3ω0). `n_keep` belongs to DQsym only. The frequency-domain model has no negative sequence and none of the
  DQsym options (`instantaneous_measurement`, `measurement_step_delay`, `ccc_all_components`): its controller sees
  the dq signals as they are, i.e. it already "measures instantaneously".
- **`y_matrix`.** `solveEquilibrium` (KINSOL cascade, continuation, homotopy) → `computeABCD`: A, B by central finite
  differences (`computeJacobiansScaled(rhs, x, u)`, a free function that takes any x and u), C fixed, D = 0 →
  `compute_y_parameters(f)` = C (sI − A)^-1 B, 3 × 3 in the order [dc, d, q].
- **Delay and filters** are states of A (Padé, second-order measurement filter, first-order signal filters). No
  frequency-dependent factor is applied outside A, so a harmonic shift of the state equations shifts them as well:
  the lifted model needs no separate e^{−(s + j2kω0)τ}.
- **DQsym steady state.** Positive-sequence power flow, then the balanced dq equilibrium, then the network's linear
  per-harmonic fixed point. There is no harmonic-balance solver. The MMC state history of a DQsym run holds selected
  phasor entries, not the 100 Hz dq orbit; the bus voltages (`signals_file`) are true abc waveforms.
- **Stability.** `compute_general_cut` takes one 3 × 3 device matrix per frequency (`cachedElementY`); the network
  blocks come from `uncachedPortY` (A0, Y_eff, Y_eff to order N). No slot for a lifted device block.

## Design

1. **Periodic input.** u0(t) = (V_dc, v_gd(t), v_gq(t)), period 10 ms: the mean plus the 100 Hz component, i.e. the
   negative-sequence fundamental of the terminal voltage. Given to the station as a phasor (`setPeriodicInput`), from
   (a) a DQsym steady state (valve-bus waveform of `signals_file`, one period), the route used first, or (b) a closed
   loop iteration with the grid (step 6).
2. **Periodic orbit.** x0(t) of ẋ = f(x, u0(t)) by harmonic balance in collocation form: N points over 10 ms (`hss_points`, odd, default 17),
   spectral differentiation, Newton with the block Jacobian from `computeJacobiansScaled` at each point; start from
   the balanced equilibrium plus the first-order ripple (sI − A)^-1 B U_2 at 100 Hz. New `MMC::solvePeriodicOrbit`.
   The control references stay those of the balanced point.
3. **Periodic Jacobians.** A(t_n), B(t_n) at the N points → FFT → A_m, B_m, |m| ≤ 4 (`HSS_M`) in units of 2ω0;
   norms reported. C constant, D = 0.
4. **Harmonic transfer function.** (s + j2kω0) X_k = Σ_m A_{k−m} X_m + B_{k−m} U_m, k = −K…K (`hss_order` K,
   default 1): H(s) = C_L (sI − A_L)^-1 B_L, block (k, l) 3 × 3. New `MMC::compute_y_parameters_hss(f, K)`; JSON
   computation `y_matrix_hss` writes the blocks. Ripple zero ⇒ block (0, 0) = today's `y_matrix`, others zero.
5. **Network side.** `apply_park_Yclosed_order(Y_abc, order, Yd, Dm, Dp)` next to `apply_park_Yeff_order` (same
   indexing), for the grid closed by a device with diagonal blocks Yd(k) and coupling blocks Dm(k), Dp(k). For the
   DLIA scan comparison (two voltages, V and V + E) the form found in Stage A is used in the Python benchmark:
   Y = (1 − X Y_dev^-1)^-1 Y_closed.
6. **Stability** (`periodic_linearisation`, `hss_order` in `stability_assessment`): the lifted nodal matrix of grid
   (blocks A0, C∓ on the harmonics) and station (H blocks, AC ports; the DC port closed by the DC network at each
   harmonic) for one converter with the option per AC area; verdict from the generalized Nyquist count of its
   determinant, and its samples written for the pole fit used in `pscad_unbalanced/passivity_stability.py`.
   The closed-loop operating point: fixed point between step 2 and the grid's response at 100 Hz.

## Order of work and checks

| Step | Check |
|---|---|
| 2, 3 (station alone, u0 from DQsym / PSCAD's `steady_test.json`) | negative-sequence current of E2 within 5 %; 50 Hz negative-sequence impedance against 42.9 Ω |
| 4 | ripple zero: block (0, 0) = `y_matrix` to 1e-10, couplings zero; D₋(f) against Stage A (PSCAD, DQsym) |
| 5 | `Yd = 0, D = 0` = `apply_park_Yeff_order`; `Yd` large → A0 |
| 6 | E2 grid side, D-S1, D-S3, PLL boundaries D1–D3 (benchmark `pscad_unbalanced_hss`) |

## Open points

- Whether the dq arm model, with each arm quantity at one harmonic, carries a 6 % negative-sequence current well
  enough; the first check of step 2 answers it. If not, the arm states need the additional harmonics DQsym keeps.
- The closed-loop operating point without DQsym needs the grid's Thevenin source in the lifted frame, which the
  stability code (passive admittances only) does not have; route (a) of step 1 is used until then. (Done:
  `periodic_operating_point`, below.)
- The Nyquist count for poles with |σ| < 1 1/s differed from the pole fit at three gains of Case E (28 Nov); the
  lifted determinant is therefore also judged by the pole fit.
- GUI: a checkbox and the order (schema, component catalogue, `RunTab.jsx`), after step 6.

## Implemented (29 Nov 2026)

- **Shared code.** `src/Elements/Dynamic_device_hss.cpp`: periodic orbit (harmonic balance, odd number of points,
  equilibrated Newton with backtracking; a zero eigenvalue of A, a direction the device alone leaves free, keeps its
  equilibrium mean), periodic A, B, C, D, harmonic transfer function, open-loop pole count of the lifted model. A
  device supplies its inputs, state equations, linearisation rule and port conventions: `mmc` (`MMC_hss.cpp`),
  `two_level_converter` (`TwoLC`), the plants (`RES_base`: PV, WT3, WT4).
- **JSON.** `y_matrix_hss` (any of these devices) and `stability_assessment` with `periodic_linearisation`,
  `hss_order` (1 or 2), `hss_points`, `periodic_input` per device; all off by default. GUI: checkbox and order in the
  stability card (`periodic_input` is JSON only).
- **Network side.** `park_lifted_grid`, `apply_park_Yclosed_order(Y_abc, order, H_dev)` (the device given as its
  lifted matrix, which holds Yd(k) and the coupling blocks). In the cut the device stamp is the lifted grid + device
  reduced onto band 0; det of the eliminated sidebands enters the Nyquist count, so the count is that of the lifted
  system and P is the lifted pole count.
- **Operating point with the grid** (`periodic_operating_point`, `StabilityEstimate::solvePeriodicOperatingPoint`):
  the 100 Hz phasors of v_d, v_q (and, for a converter, of v_dc) of a device without a `periodic_input` entry. In the dq frame the
  grid at the converter's bus is i0 = G00 v0 + Re{G01 U} + Re{S0 e}, I = 2 G10 v0 + G11 U + S1 e (mean and 100 Hz
  phasor; G from the abc admittance at w0 and 3 w0 with the kernels of `park_lifted_grid`; S the current of the
  area's `ac_source` elements at the bus, ports at zero voltage, zero sequence as in the cut). The converter's mean
  and 100 Hz current come from its harmonic balance (`periodicPortCurrent`, hook `hssOutput`: MMC, 2LC, the plants); the DC area closes
  the 100 Hz DC current, Y_dc(2 w0) U_dc + I_dc = 0. The mean voltage v0 is the converter's operating point; the
  complex factor e on the sources is the unknown that makes the grid carry the mean current, so the sources' data
  need not match the operating point and the phase reference is free. Fixed-point iteration, first Jacobian from
  `y_matrix` at 2 w0, Broyden updates; three iterations in the cases of the benchmark. Output
  `<id>_hss_operating_point.json`.
- **Limits.** The device must be the only one of its AC area and of its DC area. Without `periodic_input` and
  without `periodic_operating_point` the option is the closed model (sidebands closed by the device's own
  admittance). `periodic_operating_point`: the sources of the area are balanced `ac_source` elements; the negative
  sequence at 3 w0 (a 200 Hz dq component) is not part of it. The critical-mode damping of `<stem>_margins.json` follows the loci of H and does not track the
  46 Hz mode with the option on; the verdict of the count is used. 2LC and plants: checked by the unit tests (ripple
  zero = `y_matrix`, symmetry, independence of the number of points), not against a time-domain run; the WT4 test
  plant converges at 0.5 % ripple and not at 3 %.
- **Benchmark** `benchmarking/PSCAD/pscad_unbalanced_hss` (`compare_hss.py`, README, `results/summary_hss.md`); the
  functions it shares are in `bindings/python/harmony/hss.py` (tests `bindings/python/tests/test_hss.py`). Periodic
  input from a DQsym run of each case (0.3 s, the last 60 ms). Station alone, E2: negative-sequence current 146.4 A
  (DQsym 143.5, PSCAD 148.9), negative-sequence impedance 43.1 ohm (PSCAD 42.9); D- against PSCAD at 15-40 Hz 9.4 %
  median, D+ 15.3 %. E2 grid side at 25-38 Hz against PSCAD: periodic 0.9 % median, 1.4 % max (closed 15.2 %, 25.2 %;
  DQsym 3.4 %, 5.5 %); D-S1, D-S3: 0.1 % median (closed 0.4 %). PLL boundaries (step 0.005; A0 / closed / periodic
  order 1 / order 2 / PSCAD): D1 0.415-0.42 for all / 0.3536-0.4205; D2 0.405-0.41 / 0.40-0.405 / 0.395-0.40 /
  0.395-0.40 / 0.4024-0.42; D3 0.495-0.50 for all / 0.4787-0.50. Transposed line: the verdict at 41 gains is the one
  without the option; the count has each unstable pole once per band.
- **Open.** D+ phase against PSCAD goes from 0 to +6 deg over 24-38 Hz (2 deg against DQsym): a delay or filter
  difference at 124-138 Hz. The E2 grid side shows no residual in that band (1.4 % at most).
