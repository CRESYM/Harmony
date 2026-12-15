# Chapter 7 — Analysis Workflows

[← Component reference](06-component-reference.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Certificates →](08-certificates.md)

---

## 7.1 Overview

After building a `Network`, you invoke a **solver** appropriate to the study type. This chapter describes the main workflows and points to example code.

**How to run:** [`../running-harmony.md`](../running-harmony.md). Use **HarmonyUI** for interactive runs with optional embedded plots ([Chapter 12](12-harmony-ui.md)), or the **`Harmony` CLI** for scripts and CI:

```bash
HarmonyUI                             # graphical launcher (build target HarmonyUI)
Harmony --cpp <example_name>          # C++ bundled study
Harmony --json path/to/case.json      # JSON-defined study
Harmony --json case.json --no-plot    # headless / CI
```

In **HarmonyUI**, enable **Plot** on the Launcher tab to see Bode/Nyquist, OPF network, and DQsym charts under **Plots**. JSON plot flags apply only when **Plot** is checked.

---

## 7.2 Y-parameter / frequency sweep

**Goal:** Obtain admittance vs frequency for one element or the whole network interface.

```cpp
element->writeFile(1.0, 1e4, 1000);           // 1 Hz – 10 kHz, 1000 points
element->plotYParameters(1.0, 1e4, 1000);     // interactive Bode plot
```

Output: `./files/<element_id>.csv`

**Examples:** `Harmony --cpp mmc`, `Harmony --cpp transformer`, `Harmony --cpp cable`, `Harmony --cpp ohl`

**JSON:** `"type": "y_matrix"` in computations block.

---

## 7.3 State-space analysis

**Goal:** Linearized A, B, C, D matrices for eigenvalue and input–output analysis.

```cpp
StateSpaceModel model;
model.formState(&network, { outputBus1, outputBus2 });

Eigen::MatrixXd A = model.getA();
Eigen::MatrixXd B = model.getB();
// …
```

Use `SSMMode::DQsym` when preparing matrices for dynamic phasor coupling.

**Examples:** `Harmony --cpp state_space`

**Tests:** `tests/teststatespacemodel.cpp`, `tests/testABCDforming.cpp`

---

## 7.4 DQsym — dynamic phasor time domain

**Goal:** Simulate electromagnetic transients in the dynamic phasor domain with optional breaker switching.

```cpp
DQsym solver;
solver.initialize(&network);

Config cfg;
cfg.dt = 2e-5;
cfg.t_start = 0.0;
cfg.t_end = 0.1;
cfg.f = 50.0;
cfg.outputBuses = { bus1, bus2 };

DQsymResult result = solver.run(cfg);
solver.exportCSV("output.csv");
solver.plot();

// Linearize MMCs at a stored instant (no Newton): packed x,u → computeABCD
solver.analyzeAtTime(cfg.t_end);                    // plots + CSV
solver.analyzeAtTime(0.05, /*plotResults=*/false);  // headless: eigenvalues + TF CSV
```

On the abc plot, **Ctrl+click** a time (or type `t*`) and click **Analyze at t\*** to linearize at that sample. **Continue from t\*** resumes the same DQsym run with the original setpoints. Linearization uses the frozen snapshot (`setEquilibriumState`); it does not re-solve Newton equilibrium.

**Examples:** `Harmony --cpp dqsym_rlc`, `Harmony --cpp dqsym_simple_mmc`, `Harmony --cpp dqsym_mmc_controlled`, `Harmony --cpp dqsym_dsss2`, `Harmony --cpp dqsym_math_operations`

**JSON:** `"type": "dqsym"` or `"time_domain"` in the `computations` block (see [Chapter 5](05-json-input.md)). Optional `"snapshot_time"` (seconds) linearizes every MMC and PV/WT3/WT4 plant at the nearest stored sample after the run (eigenvalue and participation CSV files; DC-side transfer functions for MMCs only) — with `"plot": true` this opens eigenvalue, participation, and Bode/Nyquist tabs; with `--no-plot` it still prints stability/eigenvalues and writes transfer-function CSV. Optional `"frequency_range"` (or the simulation-level range) sets the Bode/Nyquist/CSV sweep.

**Which components take part.** R, L, C, switches, AC/DC sources, MMC and 2LC as before, plus:

| Component | Time-domain model |
|-----------|-------------------|
| `ac_source`, `dc_source` | Voltage source in series with its resistance (`values`; 0 = ideal), per phase or conductor $`v_1 - v_2 - R\,i = V`$, the same resistance as in the frequency-domain Y |
| `admittance`, AC `load_pq` | No time-domain model (a Y-matrix; an OPF demand): a DQsym or `state_space` run stops and names them, instead of leaving them out of the network |
| `load` (series R-L-C) | State-space port model: inductor currents, capacitor voltages |
| Transformers (classic and real, Y/Δ) | Winding currents (+ magnetising current); Δ through the same connection matrices as Y. A phase shift (`phase_shift` ≠ 0, three pins) is the real winding matrix $`M`$ of §6.3 between the phases |
| `pi_line` | Its own circuit: series R-L (inductor currents) and the end capacitors as node states, one capacitor state per bus. The same rational Y(s) as in the frequency domain |
| `transmission_line`, `cable`, `overhead_line` | Lumped T-section ladder: series R′d, L′d (half sections at the ends), shunt G′d, C′d at the inner nodes. R′, L′, G′, C′ are the line's own Z′(jω), Y′(jω) frozen at `fit_frequency` (default 50 Hz); `sections` sets the number of sections (default: section ≤ λ/10 at 2 kHz). Exact at the fit frequency up to the lumping error (~1e-6 with 80 sections); away from it the frozen skin/earth-return effect dominates (e.g. 5 % at 150 Hz for `ohl.json`, 28 % for `cable.json`) |
| `pv_plant`, `wt3_plant`, `wt4_plant` | The plant's nonlinear dq model, integrated inside DQsym, injecting the positive-sequence fundamental current; a Norton conductance is stamped at the terminal |
| `2lc` | Its nonlinear dq model (PLL, outer and current loops, Padé delay, reactor), integrated inside DQsym like the plants and injecting the positive-sequence fundamental current. The Norton conductance is the step admittance of the reactor, $`G_N = \vartheta\,\Delta t/(L+\vartheta\,\Delta t\,R)`$ with $`\vartheta = 0.55`$, so the explicit coupling is the $`\vartheta`$-rule of the reactor (a larger $`G_N`$ acts as a capacitor $`G_N\Delta t`$ at the terminal). When its DC bus has other elements, the DC current $`i_{dc}`$ is drawn from the DC network (zero-sequence, harmonic-0 virtual input) and the measured DC voltage drives the model; its direct response to $`V_{dc}`$ (about $`-P/V_{dc}^2`$ through the modulation and the Padé feed-through) is stamped as a conductance, which keeps the explicit coupling stable on a DC node held only by a load resistance. Alone on its DC bus, the DC voltage is held at its operating point |
| `impedance` with a numeric `complex` [R, X] or `values` | Per phase R in series with $`L = X/\omega_0`$ ($`X > 0`$) or with $`C = -1/(\omega_0 X)`$ ($`X < 0`$, needs $`R > 0`$), the same branch as in the frequency-domain studies ($`\omega_0`$ from `simulation.omega`). An impedance given as a symbolic expression gives an error (use resistor / inductor / capacitor) |
| DC elements (DC `inductor`, `capacitor`, `resistor`, DC cable/OHL ladder, DC sources) and other single-phase states | Each scalar state is carried as three identical phase copies, so it maps to the zero sequence at harmonic 0 (pure DC); outputs are averaged back. Results equal the DC solution (DC RL step to ~1e-3 of the analytic value). Example: `dqsym_dc_line.json` (`Harmony --cpp dqsym_dc_line`) |

Each linear port model reproduces the element's Y(s) exactly (unit tests compare them to ~1e-13). Nodes that reach ground only through inductive branches (line → transformer → R-L load): in the time domain (DQsym, `state_space`) the inductor currents at such a node are constrained exactly (their sum is zero), no shunt is added; the log lists them. The exported `state_space` model carries one artificial eigenvalue at −1000 1/s per constrained node pin (the constraint is held by that decay, not part of the physics). A group of nodes without any path to ground and without a current constraint (a network that floats as a whole) gets a voltage reference instead, its mean voltage is zero (`[SSM] ... their mean voltage is the reference`); a reference carries no current. A current injected into a node that has only inductive branches is an error: the node voltage is not defined by the network. No element is added to the network in any study: the frequency-domain studies (stability, Nyquist count) and their operating point use the network as given.

**Resonances and the step.** The converters and plants are coupled to the network explicitly (one step of delay). At a lightly damped network resonance with $`\omega\,\Delta t > 0.1`$ this changes the damping of the resonance: it can hide an instability or make a stable mode grow slowly. DQsym prints a note with the resonance and the step that resolves it ($`\omega\,\Delta t \le 0.03`$). Example (`benchmarking/nyquist_time_domain`, `run_check.py --studies csh`): `opf_all_components` with a 10 nF shunt capacitor at ACBUS02 has a 4.6 kHz mode that grows at 5 µs (+251 1/s) and at 1 and 0.5 µs (+361 and +366 1/s), as the closed-loop eigenvalue of the dq models (+299 1/s at 4576 Hz) and the count (Z = 2) say; with 1 nF the modes at 14.4 kHz (−492 1/s, $`\omega\,\Delta t = 0.45`$ at 5 µs) and 15.6 kHz decay at all three steps, at 5 µs much more slowly (−37 1/s) than at 1 µs (−268 1/s).

**RES operating point (power flow).** Before the run, Harmony solves a power flow on the DQsym network itself: the plants inject their P, Q set-points (from their parameters, or from an earlier OPF), the network is solved at the fundamental, and each plant moves its operating point (terminal voltage magnitude and angle) there and re-solves its equilibrium. A few outer passes replace the set-point by the plant's actual terminal power (filter losses). The log prints `[DQsym] power flow: <id> |V| = …, angle …, P = …, Q = …`. Set `"res_operating_point": "parameters"` to keep the voltage given in the plant parameters instead.

**Start-up.** By default the network starts from zero (`"initial_state": "zero"`): no current and no voltage in the network, sources switched on at t = 0 (the first sample carries half of the source value, so the switch-on acts at t = 0 to second order in the step), devices at their operating point. An MMC at a bus held by an ideal source reads the source value itself, so its controllers take the full value in that first sample while the network takes half: a difference of one sample. The converter examples (`opf_wt`, `opf_pv`, `point2point_case`, `stability_check`) run from zero at 20 and 50 µs and settle within about a second; for a flat start use the steady state. With RES plants set `"initial_state": "steady_state"`: together with the power-flow operating point the run then starts exactly in steady state (flat P, Q from t = 0). The start power flow uses the network at the exact $`j\omega`$; the steady state of the trapezoidal network step is that of the warped frequency $`(2/\Delta t)\tan(k\omega\Delta t/2)`$ (relative difference about $`(\omega\Delta t)^2/12`$, 3e-6 at 50 Hz and 20 µs).

**Voltage reference (pre-check).** Every AC area that contains a grid-following device (PLL-synchronised MMC, PV, WT) must also contain an element that forms the voltage: an `ac_source`, a `generator`, or a grid-forming MMC. Otherwise the run stops before the first step and names the area and the devices, for example `AC area {ACBUS03, ACBUS04} has grid-following MMC2 but no AC source, generator or grid-forming converter`. Fix it with a Thevenin `ac_source` for the grid, a generator, or grid-forming control. Frequency-domain studies are not affected. A RES plant, generator or 2LC alone at its bus (single-device bench, as in the frequency-domain device studies) runs against an ideal source at its operating-point voltage behind 1 µH, added on its own bus for the run and removed afterwards; the log says so. An MMC always needs a network with a voltage-forming element on its AC side.

**MMCs in a network.** An MMC whose AC bus has no ideal source (an `ac_source` with zero resistance) reads its grid voltage from the network, and one whose DC bus has no DC source reads the DC terminal voltage from the network. Example: `dqsym_p2p_hvdc.json` (two MMCs, 100 km cable).

- *Steady-state start* (`"initial_state": "steady_state"`): a power flow on the DQsym network gives each MMC its bus voltage and angle. P-controlled MMCs are PQ buses; an MMC that controls the DC voltage takes the balance of its DC grid with the converter losses; the first step then solves the DC side, and the start is repeated with the DC line losses and the solved DC terminal voltages (so the AC sources and generators start without a power mismatch); synchronous machines are PV buses with one reference machine per AC island that has no source. The power flow starts from the no-load voltages, so it finds the normal (high-voltage) solution also behind a weak grid. Each MMC then starts at that operating point: controller integrators and modulation from the dq-model equilibrium, the arm quantities at that equilibrium (fundamental of the capacitor-voltage difference, second-harmonic circulating current and capacitor-voltage sum, third-harmonic ripple; without them the run started with a transient of about 0.15 s; `HARMONY_DQ_NO_RIPPLE_START=1` restores the earlier start), submodules charged (mean sum capacitor voltage per arm from the equilibrium, about $`V_{dc}`$), DC lines charged, P-controlled MMCs at their DC current. The controllers first act on the solved network state, with the inner-loop integrators aligned so the start is bumpless. `opf_single_area` and `opf_double_area` start this way.
- *Results per converter.* Every run writes `<id>_converter.csv` for each MMC (`t, Vdc, vd, vq, id, iq, idc, P, Q`), used e.g. by `benchmarking/PSCAD/pscad_hvdc_p2p`.
- *Named signals.* `"signals_file": "name.csv"` writes chosen signals under their names, row by row during the run (as output channels in an EMT program): the voltages of `"signal_bus_ids"` (default: `output_bus_ids`; three-phase bus `<id>_a, _b, _c`, DC bus `<id>_p, _n`) and the states of `"signal_element_ids"` (inductor current, capacitor voltage, the sections of a line or cable: `<id>_a, _b, _c`, or `<id>_s1_a …` when the element has several state groups; one column per state for a DC or single-phase element; a three-phase element connected to the ground bus keeps its three columns). The rows follow `output_step`.
- *Memory.* `"store_history": false` keeps no network history in memory (the `state_abc` groups of `csv_file` and the plot, and the phasor states for continuing from t\*); the converter, plant and signal files and `snapshot_time` work as before. The point-to-point link (948 network states) at 20 000 stored points needs 3.8 GB with the history and 0.4 GB without; the signal file is identical.
- *Zero start*: an MMC without a DC source at its bus still starts with charged submodules and a charged DC side (the averaged model has no diodes); the AC side starts from zero. Use set-point ramps for a realistic start-up.
- *Voltage feed-forward.* The bus voltage depends on the converters' internal voltages through the inductive divider, and the internal voltages contain the measured bus voltage. This algebraic loop is solved in every step, $`V = V_a + D\,E(V)`$, as in the continuous-time dq model, so weak grids need no filter. $`D`$ is the one-step response of the bus voltage to the internal voltage, measured on the network model (a converter node that reaches the grid only through inductances has no algebraic divider in the state-space model, but its voltage still follows $`E`$ within one step with the gain $`L_g/(L_g+L_{mmc})`$). $`E(V)`$ is the real controller response (PLL, power loops), and the equation is solved by Newton iterations; with a weak grid $`D`$ is close to 1 and any simplification of $`E(V)`$ is amplified by $`1/(1-D)`$. `"measurement_filter_hz"` (default 0) > 0 instead filters the measured AC and DC voltages (second order, critically damped; 1000 Hz in the DQsym Simulink P2P example) and steps the loop explicitly — closer to a real control, less stable on weak grids.
- *Harmonics.* The MMC is an arm-averaged model over the kept harmonics. The circulating current (negative sequence at $`2\omega`$) and its control need `n_keep` ≥ 3; the third-harmonic ripple term and the third-harmonic injection (`control_options.third_harmonic`) need `n_keep` ≥ 4. The zero-sequence part of the arm EMF does not drive the AC network unless `control_options.ac_zero_sequence` is set (delta or ungrounded-star valve winding). A grid-forming MMC (`gfm`) sets the modulation from its internal voltage $`E\angle\theta`$; with both droop gains 0 it is a V/f source for an islanded AC side. The arm capacitance is $`C_{arm}/N`$, as in the dq model. An MMC without energy and circulating-current control has a weakly damped DC-side mode (arm inductors against the cable capacitance) that can be unstable; the frequency-domain count and DQsym agree on it (`benchmarking/nyquist_time_domain`).
- *Frame.* The dq model of the MMC is written in the mirrored frame ($`E = V + (R - j\omega L) I`$, $`Q = 1.5(v_d i_q - v_q i_d)`$): its dq pairs are the complex conjugates of the DQsym phasors. $`Q > 0`$ is reactive power injected into the grid.
- *Step and stored results.* With MMCs the integration step is at most 50 µs: a larger `dt` is divided into sub-steps and the results keep the requested step. `"output_step"` (s) stores the results at a coarser step than `dt`; without it a run stores at most 200 000 points (a 150 s run of `opf_double_area` at 50 µs then needs about 150 MB). A grid much weaker than the converter (voltage feed-forward loop gain, grid inductance against the converter's series inductance times the proportional control paths, above about 0.95) needs a smaller step: the run chooses the sub-steps itself. Above 0.99 the run stops with that reason: at 1 the converter has no robust operating point (any measurement delay makes it unstable), although the continuous-time count still reports no right-half-plane pole. A run whose converter states diverge within the first cycle is repeated with half the step, up to three times.
- *Start samples.* At a steady-state start the first measured AC and DC terminal voltages are the solved start values (the first probe sample has no partner to average with and was off by about 2 kV on the DC side, which a fast DC-voltage controller amplified).
- *Controller gains.* The controllers are stepped explicitly with the network step. A loop whose continuous-time bandwidth exceeds about $`1/\Delta t`$ diverges. Typical case: a DC-voltage controller of 2 A/V on a resistive DC grid has a bandwidth of about 16 kHz; 0.2 A/V (`opf_single_area`) and 0.02 A/V (`opf_double_area`) run at 50 µs.

**Set-point events.** `"setpoint_events"` moves references of MMCs, RES plants, generators and sources during the run, as a step or a linear ramp:

```json
"setpoint_events": [
  { "component": "MMC1", "quantity": "P",   "time": 1.0, "value": 400e6, "ramp": 0.2 },
  { "component": "MMC1", "quantity": "Q",   "time": 1.5, "value": 100e6 },
  { "component": "MMC2", "quantity": "Vdc", "time": 2.0, "value": 620e3, "ramp": 0.1 }
]
```

An event at time $`t_0`$ acts in the step from $`t_0`$: the controllers have the new value, as an EMT program's $`u(t - t_0)`$ (an event within half a step of $`t_k`$ counts as at $`t_k`$). A step of a source voltage (`V` of an AC or DC source) enters the trapezoidal network model as a sample: the sample at the event carries the part $`1/2 - (t_0 - t_k)/\Delta t`$ of the jump (1/2 for an event on the step grid) and the next sample the full value, so the step acts at $`t_0`$ to second order in $`\Delta t`$ (the whole jump in one sample would act half a step early). `ramp` is the duration in seconds (0 or absent = step); `tau` (s) gives a first-order lag instead of a ramp; `from`
sets the start value (default: the reference at the event), and without `value` the target is that reference, so
`{ "quantity": "Vdc", "time": 0, "from": 0, "tau": 0.01 }` lets a reference rise from zero to its operating value as
the PSCAD B4 controllers do at a cold start. In C++: `Config::setpointEvents`. In the GUI: *set-point events* in the time-domain computation. A reference the device does not have stops the run with a message.

| Device | `quantity` | Meaning |
|---|---|---|
| MMC | `P` (W), `Q` (var), `Vdc` (V), `V` (V peak, phase), `dc_droop` (W/V), `block_reset` | reference of the matching controller; `Vdc` on a droop station without a DC-voltage loop: the droop reference; `dc_droop` on such a station: its P–$`V_{dc}`$ droop gain (`dc_droop_W_per_V`); `V` on a grid-forming station: its internal voltage $`E`$ (`{ "from": 0, "ramp": 0.1 }` = the B4 V/f ramp); `block_reset` (no `value`, DQsym): one blocked step of a PSCAD B4 station, every PI integrator to zero and the capacitor sums of all six arms to the pre-charge voltage (`mmc_precharge_voltage_V`, else $`V_{dc}`$), arm currents unchanged |
| PV plant, WT4 plant | `P` (W), `Q` (var) | park values (all units). PV with the boost in voltage control: the array voltage that gives `P`. WT4: the pitch loop keeps the power of the operating point as its base, so after a `P` step the rotor accelerates until the speed term of the pitch error balances it |
| WT3 plant | `Q` (var), `P` (W) | park values. `P` scales the P reference of the rotor-side loop by `P`/`Pref` (with `control_mode` 1 the MPPT output, which keeps following the speed) |
| AC source | `V` (same unit as its `voltage`) | source voltage, e.g. a grid-voltage step |
| DC source | `V` (same unit as its `voltage`) | voltage of the first conductor; the other conductors keep their ratio to it (a ±200 kV source stays symmetric). A DC-voltage step, or a sine built from short ramps to test the DC port of a station in the time domain |
| Generator | `P` (W), `V` (V peak, phase) | mechanical power, through the governor reference (`tgov1`: power reference; `hygov`: speed reference, moved by $`R/A_t`$ of the step; mechanical torque without a governor); exciter reference (field voltage without an exciter) |
| 2LC | `P` (W), `Q` (var), `V` (V peak, phase) | reference of the matching outer loop (`active_power`, `reactive_power`, `ac_voltage`); with an LCL filter measured at `C_f` |
| PV, WT4, WT3 plant | `x<k>` (unit of that state) | state $`k`$ of the plant, the column `x<k>` of `<id>_states.csv`: the state is set to `value` (with `ramp`: led there linearly, the model's own derivative of that state overridden during the ramp). The names of the states: `Harmony --state-names <case.json>` (JSON, e.g. WT4 `x6 rotor speed (rad/s)`), `harmony.state_names(case)` in Python, *states…* in the GUI's event editor |

**Timed breakers.** `"switch_events": [{ "component": "E1_load", "time": 1.0, "closed": true }]` opens (`false`) or
closes (`true`, default) an `impedance` given by a numeric value (`complex` or `values`) at a time; a `resistor`,
`inductor` or `capacitor` cannot be switched (the run stops with a message): model the breaker as an `impedance`. The
element starts in the opposite state; open is $`R = 10^6\,|Z|`$ in series with the same L (or C). At the switching
instant the network model is formed again and discretised (A, B and the bilinear C, D), the physical states are carried
over and the bus-voltage probes are rebuilt; the inductor current of an opened R-L impedance is set to zero (the breaker
interrupts it; an R-C impedance keeps its capacitor voltage). The keys `switch_count` (default 1),
`switch_on_resistance`, `switch_off_resistance` and `switch_types` (default 0 = inactive) belong to the nonlinear switch
mechanism of the DSSS step, which no JSON element is connected to: they have no effect on a JSON run; use
`switch_events`.

**Plant–network coupling.** The nonlinear plants (PV, WT3, WT4, generator) are advanced with the network through a
Norton equivalent. The network's bilinear (Tustin) form is $`w_{k+1} = A_d w_k + B_d u_k`$, $`y_{k+1} = C_d w_{k+1} + D_d u_{k+1}`$.
`"coupling_order": 2` (default) gives the output the plant's source of the same step: the terminal voltage
$`V`$ and the plant's response $`J(V)`$ over the step are solved together by a short iteration on trial plant steps
($`V = V_0 + Z\,(J(V) - J_{\mathrm{old}})`$, $`Z`$ from $`D_d`$), and the state is advanced with that source in the next
step. `"coupling_order": 1` hands the network the source of the last plant step, a one-step delay in the
plant–network loop that damps fast plant–network transients in proportion to the step: the WT3 stator-flux ripple
50 ms after a voltage step is 0.044, 0.213 and 0.284 MW at 100, 20 and 2 µs with order 1, and 0.285, 0.293 and
0.2935 MW at 100, 20 and 5 µs with order 2. The 2LC still uses order 1.

**Cold start of MMC stations.** `"mmc_start_ramp": T` (s, default 0 = off) with `"initial_state": "zero"` starts the
MMCs as an averaged EMT model with ramped arm sources does: the arm voltages (AC and DC modulation) rise linearly from
zero over `T`, only the submodule capacitors are charged and the DC network starts uncharged and at rest (no current
in any branch at $`t = 0`$; the DC measurement starts at 0). `"mmc_precharge_voltage_V"` sets the capacitor sum per arm
(default the station's `V_dc`; PSCAD B4: 400 kV). Combine it with `V` events on the AC sources (their ramp), `P`
events from 0 on every power-controlled or droop station (`"from": 0`: a droop station's reference otherwise starts at
its operating point) and `Vdc` events from 0 with a 10 ms lag, e.g.
`benchmarking/PSCAD/pscad_hvdc_p2p/harmony/link_startup.json` and `pscad_hvdc_grid/harmony/d1_startup.json`. In every
DQsym run (cold start with or without the ramp, steady-state start) the six insertion indices are limited to the range
0…1 as an EMT model clips each arm: where the peak (with the third harmonic) reaches the limit, the indices
$`n = \tfrac12(m_\Sigma \mp m_\Delta)`$ are rebuilt over one period from the harmonics, clipped, and projected back on
the kept harmonics. A saturated arm then no longer follows the circulating-current control, as in an EMT model, and a
growing oscillation ends in a limit cycle instead of a non-finite state. An operating point that already needs more
($`2\lvert v_M\rvert/V_{dc}`$ above $`\min(m_\Sigma, 2 - m_\Sigma)`$, about $`\lvert m\rvert > 1`$) is not one a
converter can hold; Harmony prints a `[WARN]` once per MMC (frequency-domain operating point or DQsym steady-state
start), and the case data should be changed (higher `V_dc`, or a lower valve-side `V_ac` through the transformer
ratio). For a cold start compared with an EMT run, also give the AC sources their
phase angles (`"angle"`, with the transformer's phase shift: the ramp and the events come at fixed times, so the
phase decides which arm is saturated when), and see the `control_options` `ccc_all_components`,
`measurement_step_delay` and `instantaneous_measurement` (chapter 6). A cold start with a weak grid and a PLL near its
limit can depend on the EMT program's time step: compare with an EMT run that is converged in its step (DCS1: PSCAD at
2.5 µs, DQsym at 5 µs without `measurement_step_delay`), or use `measurement_step_delay` at the EMT run's own step. The ramp scales the arm voltages
only: the capacitors exchange the full $`n\,i_{arm}`$, as with PSCAD's controlled arm sources, whose ramp-up time acts on
the source output while the capacitor integrators take $`n\,i_{arm}`$. The `control_options` `dc_voltage_limiter` (PSCAD KVdcLim), `p_ref_max_W`,
`i_ref_max_A` with `"i_ref_priority": "d"`, `modulation_max`, `occ_pi_max_V` with `occ_aw_gain_S` and `pll_dw_max_pu`
(chapter 6) add the B4 limits.
`"mmc_pll_release": T` sets each PLL angle to the angle of the filtered measured voltage every step until `T` (PSCAD
tvekta TREL; the voltage after the second-order measurement filter, `measurement_filter_Hz`). At a cold start the
terminal voltage is set by the converter as much as by the grid while the grid ramps, and a PLL left to itself starts
near 180° off; the B4 cases use `0.05`. As in tvekta, the PLL integrator is not held during the snap: it integrates the
angle error between the measured angle and the predicted one (θ + ωΔt of the previous step, error in (−3π/2, π/2]),
with $`K_i = G_i/V_{base}`$ and `outer_voltage_base_V` as $`V_{base}`$; without that base it stays at zero. (Until Nov 2026 the snap took the unfiltered voltage, which was unstable.) The
B4 stations of PSCAD re-block for a few steps at 20 ms and, the P stations, at 40 ms of the cold start; `block_reset`
events repeat that. A grid-forming station takes its internal voltage from its operating point, which is solved once
at such a start.

**Starting off the equilibrium.** `"initial_state": "steady_state"` starts every plant at its equilibrium. A measured run that has not settled (a slow, lightly damped mode still decaying) is reproduced by leading the states of that mode to their measured values with `x<k>` events before the event of interest, e.g. the speed, pitch integrator and pitch angle of the WT4 0.1 s before the step in `benchmarking/PSCAD/pscad_time_domain` (`x6`, `x7`, `x242`, a 0.3 s ramp so that the electrical states follow without a jump). Run the case once to read the state indices and equilibrium values from `<id>_states.csv`. Off unless used; an index beyond the plant's state count stops the run.

**RES output.** Each plant writes `<id>_injection.csv` with the terminal voltage and current phasors (peak, positive sequence) and P, Q, and `<id>_states.csv` with its packed dq state and input at each stored step (`t, x0 … x(n−1), u0 …`, in the element's own layout: e.g. PV `x3` = $`V_{dc}`$; WT3 with the PSCAD filters `x26` = speed (pu), `x27` = $`V_{dc}`$; generator `x5` = speed (pu); `benchmarking/PSCAD/pscad_time_domain/compare_td.py` lists the ones it uses). Until Nov 2026 a plant with 12 or more states also got a `<id>_converter.csv`, written with the MMC's column layout and therefore wrong; that file is now written for MMCs only.

**Examples:** `dqsym_transformer_load.json`, `dqsym_pv_plant.json`, `dqsym_line_load.json`, `dqsym_dc_line.json`.

**Snapshot of RES plants.** With `"snapshot_time"` each PV/WT plant is linearized at its stored dq state and input at t\* (not at its Newton equilibrium) and writes `<id>_eig.csv` / `<id>_participation.csv`; in steady state this equals `eigen_analysis`. In the web GUI: click t\* on a time plot, then **Linearize at t\***.

**Frequency.** The `frequency` of the DQsym computation must equal the rated frequency of every RES plant (their dq frames rotate at it); a mismatch stops the run with an error. (The WT3 example is a 60 Hz plant.) Without `frequency` the run uses the simulation `omega`, otherwise the rated frequency of the plants and machines when they all agree (a 60 Hz case runs at 60 Hz), otherwise 50 Hz.

> Note (Nov 2026): a discretisation bug (half-step feed-through term dropped) gave an O(dt) amplitude error in all DQsym runs (≈ dt·R/2L; 0.6–2.4 % at 20 µs in the test cases). It is fixed; DQsym waveforms now match the phasor solution. Results of earlier DQsym runs (and MMC snapshots taken from them) change accordingly.

---

## 7.5 Optimal power flow (OPF)

**Goal:** Compute AC–DC dispatch, voltages, and converter setpoints for a given case.

### Model selection: SOCP and MISOCP

Harmony supports the original second-order cone programming (SOCP) model and
an enhanced mixed-integer SOCP (MISOCP) model. The final C++ argument `MISOCP`
defaults to `false` in both `solve_opf` and `make_OPF`; `make_OPF` passes it to
`solve_opf`.

| Argument | Model | Objective and converter-current constraints |
|----------|-------|--------------------------------------------|
| Omitted, `false`, or `0` | Original SOCP | Generation cost only; original quadratic current-square relaxation |
| `true` or `1` | Enhanced MISOCP | Generation cost plus weighted converter-station losses; four equal current intervals with binary selectors and quadratic lower/secant upper bounds |

The MISOCP model (MISOCP-b in the reported comparisons) includes both converter
internal losses and AC-interface active losses in the station-loss term. The
current implementation uses weights of 1 for generation cost (in \$/h) and 10
for station losses (in MW). These weights are implementation settings, not
additional arguments of the model-selection interface. The converter-specific
changes have no effect on an AC-only case without converters.

For a prepared CSV case, omit the final argument to use SOCP, or enable MISOCP
explicitly:

```cpp
PowerFlow pf;
pf.solve_opf("mtdc3", "ac5", nullptr, true, false, false, true); // SOCP
pf.solve_opf("mtdc3", "ac5", nullptr, true, false, false, true,
             /*MISOCP=*/true); // MISOCP
```

For an existing component-built network and its `global_params`, the equivalent
alternatives are:

```cpp
pf.make_OPF(&net, global_params, false, false, false, true); // SOCP
pf.make_OPF(&net, global_params, false, false, false, true,
            true, /*MISOCP=*/true); // MISOCP
```

Select one call for the desired model. The C++ examples `example_stability_check`
and `example_point2point_case` explicitly enable MISOCP to obtain converter
operating points for subsequent initialization and stability analysis. Other
bundled OPF examples retain the default SOCP model. In JSON the model is chosen with
`"misocp": true` on the `opf` computation. The MISOCP needs `gurobi`, `clarabel` or `scip`
(see [OPF solvers](#opf-solvers)).

The enhanced model tightens the converter current-square relaxation and can
improve operating-point consistency, at the cost of additional binary variables.
It remains a relaxed formulation: a successful solve does not guarantee nonlinear
feasibility, successful converter initialization, or system stability. See
[Mapping between OPF and MMC converter models](#mapping-between-opf-and-converter-models)
for the subsequent initialization workflow and its checks.

### CSV case files

Harmony's CSV workflow follows the same preparation convention as
[CRESYM/ACDC_OPF `Prepare_Data`](https://github.com/CRESYM/ACDC_OPF/tree/main/Prepare_Data):
start from one or more MATPOWER case structures, normalize their bus numbering,
append an AC-grid identifier when cases are combined, and write each numeric
matrix to a separate headerless CSV file. The reference implementation is useful
when preparing a new Harmony case:

- [`mpc_sorted.m`](https://github.com/CRESYM/ACDC_OPF/blob/main/Prepare_Data/mpc_sorted.m)
  renumbers the buses of one MATPOWER case and updates the branch and generator
  bus references.
- [`mpc_merged.m`](https://github.com/CRESYM/ACDC_OPF/blob/main/Prepare_Data/mpc_merged.m)
  combines multiple AC cases that use the same `baseMVA` and appends a `grid`
  column to the AC matrices.
- [`save_csv.m`](https://github.com/CRESYM/ACDC_OPF/blob/main/Prepare_Data/save_csv.m)
  writes `baseMVA`, `bus`, `branch`, `gen`, and `gencost` to separate CSV files.

Harmony ships prepared cases under `src/data/`. All files belonging to one AC
or DC case use a common prefix:

```
<case>_bus_ac.csv
<case>_branch_ac.csv
<case>_gen_ac.csv
<case>_gencost_ac.csv
<case>_res_ac.csv
<case>_baseMVA_ac.csv

<case>_bus_dc.csv
<case>_branch_dc.csv
<case>_conv_dc.csv
<case>_baseMW_dc.csv
<case>_pol_dc.csv
```

#### Bundled cases

| Prefix | Contents | Origin |
|---|---|---|
| `ac5` | 5 AC buses, no branch ratings (`rateA` 0) | PJM/Stagg 5-bus |
| `SLO9` | 9 AC buses, 400 kV | Slovenian 9-bus |
| `ieee9` | 9 AC buses, 345 kV | MATPOWER `case9` (WSCC 3-machine) |
| `ieee39` | 39 AC buses | MATPOWER `case39` (New England) |
| `ac9ac14`, `ac14ac57`, `ac57ac118` | merged multi-grid AC cases | MATPOWER cases merged pairwise |
| `mtdc3`, `mtdc3slack_a` | 3 DC buses, 3 converters | MatACDC 3-terminal MTDC |
| `hvdc2ptp` | 4 DC buses, 2 point-to-point links, 4 converters | Built for Harmony; pair with the `ieee9` AC case |
| `ieee39hvdc` | 39 AC buses + 10 DC buses, 12 DC branches | pglib-opf-hvdc `case39_10_he` |
| `rts24hvdc` | 3 AC grids (50 buses) joined only by DC + 7 DC buses | pglib-opf-hvdc `case24_7_jb` |

The pglib files are OPF benchmarks with free converter powers; their control columns are placeholders and had no
AC/DC solution when held (`vsc_control` true). The bundled data therefore differ from the converted files in
these columns: in `ieee39hvdc` converter 1 controls the DC voltage (`type_dc` 2) and the others hold DC powers that
balance (P_g = -100, 45, 100, -10, -100, 95, 95, -20, -5 MW for converters 2 to 10, Q_g = 0; in the file every
converter had P_g = -60 MW and no converter controlled the DC voltage); in `rts24hvdc` converter 3, which is alone
with one generator in a two-bus grid, controls the AC voltage (`type_ac` 2) instead of injecting 130 Mvar. With free
converters the results are unchanged (relaxation \$137844.78 and \$150001.23). With the set-points held the
relaxation gives \$137913.22 and \$153790.56, and the exact AC OPF \$138079.89 and \$153862.08.

#### Importing a MATPOWER or MatACDC case

`tools/matpower_to_harmony.py` converts `.m` case files into this CSV layout,
including MatACDC's `dcbus` / `dcconv` / `dcbranch` matrices:

```bash
python tools/matpower_to_harmony.py convert case39.m --prefix ieee39 --ac-only
python tools/matpower_to_harmony.py convert case39_10_he.m --prefix ieee39hvdc
python tools/matpower_to_harmony.py convert case24_7_jb.m --prefix rts24hvdc --grid-from-island
python tools/matpower_to_harmony.py extract-grid ac9ac14 --grid 1 --prefix ieee9
```

Use `--grid-from-island` when a case holds several electrically separate AC
systems that are tied together only by HVDC; each island becomes its own Harmony
AC grid. The converter renumbers buses to `1..N` per grid, accepts DC buses with
no or several converters, and requires a slack bus in every AC grid.

Source cases are available from
[MATPOWER](https://github.com/MATPOWER/matpower/tree/master/data),
[MatACDC](https://www.esat.kuleuven.be/electa/teaching/matacdc), and
[pglib-opf-hvdc](https://github.com/power-grid-lib/pglib-opf-hvdc).

#### AC file 

The AC matrices are the standard MATPOWER matrices with one final `grid` column.
The `grid` value is `1` for a single AC grid and `1, 2, ...` for merged grids.

`<case>_baseMVA_ac.csv` contains one positive scalar: the common AC power base
in MVA.

`<case>_bus_ac.csv` has 14 columns:

| # | Field | Meaning / unit |
|---:|---|---|
| 1 | `BUS_I` | Local bus number |
| 2 | `BUS_TYPE` | 1 PQ, 2 PV, 3 reference/swing, 4 isolated |
| 3–4 | `PD`, `QD` | Demand [MW, Mvar] |
| 5–6 | `GS`, `BS` | Shunt conductance/susceptance at 1 pu [MW, Mvar] |
| 7 | `BUS_AREA` | MATPOWER area number |
| 8–9 | `VM`, `VA` | Initial voltage magnitude [pu] and angle [degree] |
| 10 | `BASE_KV` | Nominal line-to-line voltage [kV] |
| 11 | `ZONE` | Loss-zone number |
| 12–13 | `VMAX`, `VMIN` | Voltage limits [pu] |
| 14 | `grid` | Harmony AC-grid identifier |

`<case>_branch_ac.csv` has 14 columns:

| # | Field | Meaning / unit |
|---:|---|---|
| 1–2 | `F_BUS`, `T_BUS` | From/to local bus numbers |
| 3–5 | `BR_R`, `BR_X`, `BR_B` | Series R/X and total charging B [pu] |
| 6–8 | `RATE_A`, `RATE_B`, `RATE_C` | Long/short/emergency ratings [MVA]; zero means unrestricted |
| 9 | `TAP` | Off-nominal tap ratio; zero means 1.0 |
| 10 | `SHIFT` | Transformer phase shift [degree] |
| 11 | `BR_STATUS` | 1 in service, 0 out of service |
| 12–13 | `ANGMIN`, `ANGMAX` | Branch angle-difference limits [degree] |
| 14 | `grid` | Harmony AC-grid identifier |

`<case>_gen_ac.csv` has the 21 MATPOWER generator columns followed by `grid`
(22 columns total):

```text
GEN_BUS, PG, QG, QMAX, QMIN, VG, MBASE, GEN_STATUS, PMAX, PMIN,
PC1, PC2, QC1MIN, QC1MAX, QC2MIN, QC2MAX,
RAMP_AGC, RAMP_10, RAMP_30, RAMP_Q, APF, grid
```

`VG` is the generator voltage setpoint [pu]. `PG/QG` are starting values;
`PMIN/PMAX`, `QMIN/QMAX`, bus voltage limits, and network constraints determine
the feasible dispatch.

`<case>_gencost_ac.csv` normally has eight columns for the polynomial model used
by Harmony:

```text
MODEL, STARTUP, SHUTDOWN, NCOST, C2, C1, C0, grid
```

Use `MODEL=2` and `NCOST=3` for the quadratic cost
`C2*PG^2 + C1*PG + C0`. Keep generator-cost rows aligned with generator rows
within each grid.

`<case>_res_ac.csv` uses Harmony's 12-column renewable-source extension:

```text
BUS, PRESMAX, SRESMAX, MODEL, STARTUP, SHUTDOWN, NCOST,
C2, C1, C0, VM, grid
```

`PRESMAX` and `SRESMAX` are in MW/MVA and `VM` is the voltage target [pu]. This
matrix is not part of the basic MATPOWER case, so it must be prepared separately
when renewable generation is modeled.

#### Merging several AC grids

The ACDC_OPF preparation utilities implement the following procedure:

1. Load each MATPOWER case (`case9`, `case14`, etc.).
2. Verify that all cases use the same `baseMVA`; convert them to a common base
   before merging if they do not.
3. For each case, sort its original bus IDs and map them to `1..N`.
4. Apply that mapping consistently to `BUS_I`, `F_BUS`, `T_BUS`, and `GEN_BUS`
   (and to `BUS` in the RES table, if present).
5. Append the grid identifier to every AC row: `1` for the first case, `2` for
   the second, and so on.
6. Concatenate like matrices vertically and write one AC CSV set.

Bus IDs are therefore **local to an AC grid**. The pair `(grid, BUS_I)` is the
unique identifier in a merged case. Do not renumber only the bus table without
updating branches, generators, converters, and RES references.

MATLAB example, matching the reference repository:

```matlab
addpath('Prepare_Data');
addpath('Prepare_Data/Matpower_Cases');

merged_ac = mpc_merged('case9', 'case14');
save_csv(merged_ac, 'path/to/Harmony/src/data');
% Enter a prefix such as ac9ac14 when prompted.
```

After export, create or copy the corresponding `<prefix>_res_ac.csv` because
the reference `save_csv.m` writes the five basic AC files but does not create
the RES extension.

#### DC and converter files

DC data are prepared as a separate case. `<case>_baseMW_dc.csv` contains the DC
power base and `<case>_pol_dc.csv` contains the pole factor. The remaining files
are numeric, headerless matrices:

```text
bus_dc (13):
BUSDC_I, BUS_TYPE, PD, QD, GS, BS, AREA, VM, VA, BASE_KV, ZONE, VMAX, VMIN

branch_dc (13):
F_BUSDC, T_BUSDC, R, X, B, RATE_A, RATE_B, RATE_C,
TAP, SHIFT, STATUS, ANGMIN, ANGMAX

conv_dc (26):
BUSDC_I, BUSAC_I, GRIDAC, TYPE_DC, TYPE_AC, P_G, Q_G, VTAR,
RTF, XTF, BF, RC, XC, BASE_KVAC, VMMAX, VMMIN, IMAX, STATUS,
LOSS_A, LOSS_B, LOSS_CREC, LOSS_CINV, DROOP, PDCSET, VDCSET, DVDCSET
```

`BUSAC_I` is interpreted together with `GRIDAC`; both must match an AC bus in
the selected AC CSV case. Converter control-type codes and signs must be kept
consistent with the ACDC_OPF case from which the data are taken. In particular,
do not independently reverse `P_G`, `PDCSET`, or branch orientations during CSV
conversion.

**Power sign conventions (MatACDC OPF vs MMC dynamics):**

| Quantity | MatACDC / OPF CSV | MMC `Pac`/`Pdc` / Y-matrix |
|---|---|---|
| Inverter | `P_G > 0` ⇒ `ps,pn ≤ 0` (network injections) | `Pac,Pdc > 0` (AC export / DC import) |
| Rectifier | `P_G < 0` ⇒ `ps,pn ≥ 0` | `Pac,Pdc < 0` |

For component-built cases, see [Mapping between OPF and converter models](#mapping-between-opf-and-converter-models) below for the equivalent impedance, loss defaults, control settings, and conversion back to MMC operating quantities.

Each converter row injects at its DC bus `BUSDC_I`; a DC bus may have no
converter or several. `make_OPF` sorts converter rows (and `conv_point`) by
`BUSDC_I`.

`TYPE_DC` selects the DC-side control: `1` constant power (`P_G`), `2` constant
DC voltage (`VDCSET`, else the `Vm` of the DC bus), anything else power-voltage
droop (`DROOP`, `PDCSET`, `VDCSET`): `-P_cv = PDCSET - (Ṽ - VDCSET)/DROOP` (MW, pu),
with `P_cv` the converter's injection into the DC bus. The model has only `u = V²` of the DC bus, so
`Ṽ = (u + VDCSET²)/(2 VDCSET)` is the tangent of `V` at the droop reference (`VDCSET ≤ 0`: at 1 pu, the row
used before, identical for `VDCSET = 1`). The row is exact at `V = VDCSET`; elsewhere `Ṽ` exceeds `V` by
`(V - VDCSET)²/(2 VDCSET)`. `TYPE_AC` selects `1` constant reactive
power (`Q_G`) or AC voltage control (`VTAR`, the AC voltage target). With
`vsc_control` only a constant-power converter has a fixed direction (sign of
`P_G`); a DC-voltage or droop converter runs in the direction the optimum needs.
The sign of `P_G` also selects `LossCinv` (`P_G ≥ 0`) or `LossCrec`; a warning is
printed when a converter runs the other way.

### Run a prepared CSV case

CSV mode calls `solve_opf` directly. A null data pointer tells Harmony to load
the matrices from `src/data/` using the supplied prefixes:

```cpp
PowerFlow pf;
pf.solve_opf(/*dc_name=*/"mtdc3",
             /*ac_name=*/"ac5",
             /*dataOPF=*/nullptr,
             /*vscControl=*/true,
             /*writeTxt=*/false,
             /*plotResult=*/false,
             /*print_info=*/true);
```

For an AC-only case, pass an empty DC prefix:

```cpp
pf.solve_opf("", "SLO9", nullptr, false, false, false, true);
```

Do not combine this pattern with `make_OPF(&network, ...)`: `make_OPF` is the
other input path, which constructs fresh OPF matrices from Harmony `Network`
components and their `OPFInfo`. See `example_OPF_SLO.cpp` for a component-built
counterpart to the CSV-loaded SLO9 case.

**Examples:** `Harmony --cpp opf_ac` (CSV-loaded SLO9),
`Harmony --cpp opf_slo` (the same case built from components),
`Harmony --cpp opf_csv`, `Harmony --cpp opf_csv_1`,
`Harmony --cpp point2point_case`, `Harmony --cpp opf_pv`, and
`Harmony --cpp opf_wt`.

IEEE benchmark cases: `Harmony --cpp opf_ieee9`, `opf_ieee9_hvdc`
(9-bus AC grid plus two point-to-point HVDC links), `opf_ieee39`,
`opf_ieee39_hvdc`, and `opf_rts24_hvdc`. The AC-only solves reproduce the
published MATPOWER optima to within the second-order-cone relaxation gap
(\$5296.67 against 5296.69 for `case9`, \$41854.65 against 41864.18 for `case39`).

The relaxation is not exact in general on meshed grids or with lossless branches:
the cost is then a lower bound and the reported voltages and angles are not an AC
power-flow solution. Every solve measures this at the reported point (angle
loop-closure error over all branches, AC power-flow mismatch, cone gap, converter
loss residual), prints it, writes it to `opf_exactness.csv` and prints a `[WARN]`
line above 0.1 deg or 1e-3 pu. The option `"ac_polish": true` of the `opf` computation
(`PowerFlow::setAcPolish(true)` in C++; off by default) runs a Newton AC power flow at
the OPF dispatch afterwards (generator buses keep the OPF voltage and P, the reference
bus takes the balance) and reports that point when it converges. A generator bus that
would leave the reactive range of its units becomes a PQ bus at that limit, so the
generators stay inside their Q limits and the voltage of that bus is free; a bus whose
units have a fixed Q (`Qmin = Qmax`) therefore ends as a PQ bus with that Q. The number of
such buses is printed and written to `opf_exactness.csv` (`ac_power_flow_q_limit_buses`).
That point is a consistent AC power flow, not an optimum: it may leave voltage and branch
thermal limits, and the generator limits at the reference bus, which takes the balance
(counted and warned), and its cost is neither a lower nor an upper bound.
Branch flows include taps, phase shifts and line charging.

**Exact AC OPF.** The option `"exact_ac": true` of the `opf` computation
(`PowerFlow::setExactAc(true)` in C++; off by default) solves the exact problem after the
relaxation and reports its solution. The model is the same (variables, limits, controls,
objective) with the equations that the cones relax, in rectangular voltages `V = e + j f`:
`c_ii = e_i² + f_i²`, `c_ij = e_i e_j + f_i f_j`, `s_ij = e_i f_j - f_i e_j` for the AC buses and
for the converter node behind transformer and reactor; `l_c v_c² = p_c² + q_c²` and `l_c = I_c²`
for the converter current, so the converter loss is `a + b I + c I²`; `u_i = V_i²` and
`z_ij p_ij = u_i - V_i V_j` for the DC grid. Ipopt solves it as a nonlinear program, started at
the relaxed point. The result is an AC-feasible point inside all limits (a local optimum): its
cost is an upper bound and the relaxation cost a lower bound on the global optimum of the model,
so the printed gap bounds the distance to it. The run prints both costs, the gap and the AC
power-flow mismatch at the point (computed from the bus admittance matrix, outside the
optimization model), and writes them to `opf_exactness.csv` (`exact_ac_*`). The DC droop row
keeps its tangent form in both models. When Ipopt finds no AC-feasible point, the relaxed point
is reported with a `[WARN]` line; with a fixed dispatch or fixed converter set-points the exact
equations may have no solution where the relaxation has one (it can lose power on a branch).
The exact stage needs Ipopt in the build, is not available with `misocp`, and replaces
`ac_polish` when both are set.

| Case | Relaxation | Exact AC OPF | Gap | Reference |
|------|-----------:|-------------:|----:|-----------|
| `ieee9` | 5296.67 | 5296.69 | 0.0004 % | MATPOWER 5296.69 |
| `ieee39` | 41854.65 | 41864.18 | 0.023 % | MATPOWER 41864.18 |
| `ieee9` + `hvdc2ptp` | 5488.35 | 5489.76 | 0.026 % | |

**Branch limits.** A branch with `rateA` > 0 (MVA) is limited to |S| ≤ `rateA` at both
ends, on the flows of its own pi model; `rateA` = 0 means no limit (MATPOWER). A branch
built from components has no limit unless its `opf_info` gives `rateA` (or the older
`rateAC`). Angle-difference limits `angmin` ≤ θ_from − θ_to ≤ `angmax` (degrees) are
enforced where a bound is non-zero and inside ±360 deg (bounds at or beyond ±90 deg are
left out with a `[WARN]`). Binding thermal limits are listed after the branch table,
counted in a `[NOTE]` line and written to `opf_binding_limits.csv` (grid, branch, buses,
|S| at both ends, `rateA`); `opf_exactness.csv` has the counts.

An AC source (`ac_source`) is a generator at its terminal bus; its internal EMF
V_int = V_t + Z I (Z the source impedance `Zsrc`, I the source current) and the power
at the EMF are printed after the solve, and the angles passed to the devices are
referred to that EMF when the source terminal is the reference bus.

**JSON:** `"type": "opf"` with `"case_name"` in `computations`.

**Requirements:** one OPF solver in the build; see [OPF solvers](#opf-solvers).

<a id="opf-solvers"></a>

### OPF solvers

The OPF model is solved by one of four solvers. A build has those whose library CMake found
(`Harmony --list-solvers` prints them); none of them is required.

| Solver | Licence | Method | MISOCP | In the build when |
|--------|---------|--------|--------|-------------------|
| `gurobi` | commercial (free academic) | barrier, branch and bound | yes | always; used when Gurobi is installed (loaded at run time) |
| `clarabel` | Apache 2.0 | interior point for the cone program | yes, by a branch and bound in Harmony | Rust (`cargo`) is installed; CMake fetches and builds Clarabel |
| `scip` | Apache 2.0 | branch and bound on linear outer approximations | yes | the conda package `scip` is installed |
| `ipopt` | EPL 2.0 | interior point for the model as a nonlinear program | no | the conda package `ipopt` is installed |

`environment.yml` installs `scip`, `ipopt` and `rust`, so a fresh environment gives the three open solvers.

**Gurobi at run time.** Harmony is not linked to Gurobi: it loads the Gurobi library when it starts an OPF,
so the same build (and the released binaries) runs with or without Gurobi. Install Gurobi and its licence;
Harmony finds the library through `GUROBI_HOME` (set by the installer), the usual installation folders, or
`HARMONY_GUROBI_LIBRARY=<full path of the library>` (see [Troubleshooting](10-troubleshooting.md)).
`Harmony --list-solvers` prints the library and version it found.

**Choosing the solver.** In this order:

1. `"solver"` of the computation (`opf`, and `stability_assessment` / `certificate` / `eigen_analysis` for the OPF they run first);
2. `"opf_solver"` in the `simulation` block (the **OPF solver** list on the Run tab of the web GUI);
3. `--opf-solver <name>` on the command line (JSON and `--cpp`), `opf_solver=` of `harmony.run` in Python;
4. the environment variable `HARMONY_OPF_SOLVER`;
5. automatic: the first usable one of `clarabel`, `ipopt`, `gurobi`, `scip` (with integer variables `clarabel`, `gurobi`, `scip`). A Gurobi without a licence is passed over, and a solver that ends without a solution (Ipopt is a local solver) hands the model to the next one.

```json
"simulation": { "opf_solver": "clarabel" },
"computations": [ { "type": "opf", "solver": "scip" } ]
```

In C++: `pf.setSolver("clarabel");` before `solve_opf` or `make_OPF`; `pf.solverUsed()` afterwards.
The log line `[OPF] solver: <name> (...)` names the solver of every solve. A name that is not in the
build, or `ipopt` for a MISOCP, ends the OPF with an error that lists the available solvers.

**Time limit.** Each solver stops after 600 s. `"time_limit": <seconds>` in the `opf` computation (and in
`stability_assessment` / `certificate` / `eigen_analysis`, for the OPF they run first) changes it;
`pf.setTimeLimit(seconds)` in C++.

**Solver log.** The iteration log of the solver is printed with `"print_info": true`, together with the tables of
the case. On a large network those tables are very long (gigabytes at some thousand buses); the environment variable
`HARMONY_OPF_SOLVER_LOG` (any value) prints the solver log alone.

**Agreement.** On the bundled OPF cases Clarabel, SCIP and Ipopt give the same cost to about 1e-6
relative (for example \$5296.67 for `opf_ieee9`, \$41854.65 for `opf_ieee39`, \$5488.35 for
`opf_ieee9_hvdc`, \$689.89 for the MISOCP of `point2point_case`). All JSON examples with an OPF give the same
costs (to 1e-7) and the same stability verdicts with Ipopt and with Clarabel. Gurobi 12.0.2 agrees to 1e-5 on
the examples, with one exception: on `opf_single_area` the point it reports optimal is 0.065 % below
the optimum (\$204065.74 against \$204198.81) and misses the power equations by 0.72 MW, so it is not taken
(next paragraph). On `opf_ieee39_hvdc` its barrier ends with numerical trouble on the full model; Harmony then
solves the model without its copied variables, which gives the cost of the other solvers.

**Acceptance of a returned point.** A point of any solver is a solution only when it satisfies the model: every
row to 1e-4 of its largest term, and the linear equations (power balances and flow definitions) to 0.1 MW.
The second test is in megawatts because a flow row over a short line has admittances of 1e4 pu and more, so a
point can pass the first test with megawatts missing. Measured on the bundled OPF cases and a 415-bus network:
Clarabel at most 0.002 MW; Gurobi at most 0.05 MW where its cost agrees, 0.72 MW on `opf_single_area` and
61 MW on the 415-bus peak case (AC losses 56 MW too high). A point that fails ends the solve with
`point rejected: ...`; with the automatic choice the model goes to the next solver.

**A Gurobi point is taken only when Gurobi reports it optimal.** When the barrier stops short of its
tolerances ("sub-optimal termination"), Harmony solves again with other settings, as after numerical trouble,
and ends without a solution if none of them reaches an optimum: such points passed the acceptance test of
Harmony and were up to 3.5 % below the optimum on a 415-bus case. With the automatic choice the model then
goes to the next solver. The points that Gurobi reports optimal on that case (with and without branch limits,
up to 0.05 % low) miss the power equations by 0.8 to 453 MW and are not taken either: Gurobi gives no solution of
the 415-bus cases.

Solve times (the log line `[OPF] <solver>: optimal in ... s`: translation of the model and the solver;
median of five runs, 11 December 2026):

| Case | Clarabel | Ipopt | SCIP |
|------|---------:|------:|-----:|
| `opf_slo` | 0.004 s | 0.035 s (13 iterations) | 0.056 s |
| `opf_double_area` | 0.005 s | 0.046 s (22 iterations) | 0.082 s |
| `opf_wt` (converter case) | 0.004 s | 0.024 s (14 iterations) | 0.077 s |
| `opf_pv` (converter case) | 0.002 s | 0.032 s (22 iterations) | 0.064 s |
| `ieee118` (2 875 variables, 186 branch limits) | 0.066 s | 0.22 s (27 iterations) | 59 s |

On the small cases Clarabel is 6 to 19 times faster than Ipopt and 15 to 38 times faster than SCIP; on `ieee118`
it is 3 times faster than Ipopt. On a 415-bus transmission case with 811 branch limits and branch impedances
down to 1e-5 pu Clarabel needs 1 to 3 s, Ipopt 53 to 198 s, and SCIP does not prove its point optimal within
600 s. Ipopt is mature and widely used; SCIP proves
optimality by branch and bound on linear outer approximations and becomes slow on large networks. Clarabel is
the first solver of the automatic choice; Ipopt takes no integer variables, so a MISOCP goes to Gurobi, Clarabel or SCIP.

**Checking a model outside Harmony.** With the environment variable `HARMONY_OPF_WRITE_LP=<file>` the
model of each solve is also written in LP format (read by Gurobi, SCIP, CPLEX and others), and the
log gives the objective of Harmony's solution in the same form.

<a id="mapping-between-opf-and-converter-models"></a>

### Mapping between OPF and MMC converter models

For a network built from Harmony components, `PowerFlow::make_OPF` constructs
the steady-state OPF representation from the shared `Network` and its element
parameters. After a successful solve, it converts the converter terminal
quantities and updates the associated MMC objects. The MMC models then determine
their internal converter and controller states before small-signal analysis.

This automatic MMC update belongs to the component-built `make_OPF` workflow.
Calling `solve_opf` directly with CSV case files supplies an OPF case; it does
not by itself create or initialize corresponding dynamic MMC objects.

#### How each component enters the OPF

`make_OPF` takes every element of the network into the OPF tables (`busAC`, `branchAC`, `genAC`,
`busDC`, `branchDC`, `convDC`). Elements that carry no current at the power-flow frequency, or that
the three-phase OPF cannot hold, are left out with a `[make_OPF]` note; nothing is dropped silently.

| Component | AC network | DC network |
|---|---|---|
| `ac_source`, `generator` | generator (`genAC`) | — |
| `dc_source` | — | fixes its DC bus voltage (pole to pole, per unit of `dc_nominal_voltage`) and takes any power; the bus limits are widened to include it |
| `load`, `load_pq` | demand `Pd`, `Qd` at the bus | `load`: R from each pin to ground as in its circuit model, so a two-pin bus takes $`V^2/(2R)`$ (`Gs`); with a capacitor no current; `load_pq`: demand `Pd`; its circuit model is a constant-power load at the DC voltage of its bus (see below) |
| `impedance`, `admittance`, `resistor`, `inductor`, `capacitor`, `switch` | between two buses a branch r + jx; with one terminal grounded a shunt `Gs` + j`Bs` | branch r; shunt `Gs`; inductor = short circuit, capacitor = open. With two pins (one conductor per pole) the loop: a branch 2R, a shunt (R from each pole to ground) $`V^2/(2R)`$; unequal poles: the series branch $`R_+ + R_-`$, the shunt the mean pole conductance (`resistor`, `load`). Unequal AC phases: the positive-sequence value |
| closed `switch`, ideal `ac_source` (Z = 0), any branch below 10⁻⁶ pu | branch of 10⁻⁴ pu (the conic solvers fail on 1/z of 10¹⁰) | the same |
| open `switch` | left out | left out |
| `transmission_line`, `pi_line`, `overhead_line`, `cable`, transformers | branch (r, x and the charging b from the element's own shunt admittance) | `cable`, `overhead_line`, `transmission_line`, `pi_line`: branch with the loop resistance of both poles (series R at 1 Hz) |
| `mmc`, `2lc` | converter (`convDC`) | converter |
| PV, WT3, WT4 plants | generator at its bus, up to its available power | — |

Single-phase elements (`pins` 1) are not part of the three-phase OPF, and the ground node is not an OPF
bus. Without `nominal_voltage`, `dc_nominal_voltage` or `nominal_power` in `"simulation"` the OPF takes its
bases from the network and prints a `[NOTE]`: the AC voltage of the first AC source (else generator, else
converter), the DC voltage of the first DC source (else converter), and as power the largest converter
set-point or the AC load at the base voltage. A 200 V laboratory case (`dqsym_mmc`) is otherwise at
0.001 pu of 345 kV and infeasible.

**Voltage levels.** A bus can have its own voltage base: `opf_info.baseKV` (kV; AC line to line, DC pole to pole).
Every per-unit value at that bus is then on it: `Vmax` and `Vmin`, the impedances of the elements at the bus, a
generator set-point, the converter voltage and current limits (`Vmmax`, `Vmmin`, `Imax`), the DC voltage target, and
the voltages of the result tables. Powers and ratings stay in MW, Mvar and MVA. A transformer joins two AC levels:
its series impedance is in per unit of the base of its secondary bus and its ratio in per unit of the two bases
(1 at the rated ratio). Any other element between two buses of different bases is refused with a message. This is
how a converter sits behind its station transformer at the converter-side voltage, and how two DC grids of
different voltages are in one case (a converter joins an AC and a DC base). Without `baseKV` on any bus there is one
AC base (`nominal_voltage`) and one DC base (`dc_nominal_voltage`), as before. A DC bus may have no converter
(a cable junction, a DC load, a DC source) or several: each converter has its own DC power, and the
DC power balance of a bus holds the sum of its converters, the branch flows, `Pd` and `Gs V²`; a bus
with a DC voltage source has no balance constraint. With `include_dc` false the DC network and the
converters are left out. After a successful OPF every converter (MMC or 2LC) gets the
solved AC voltage and angle, P, Q, DC voltage and DC power, and its outer-loop references follow
them before the equilibrium is solved. `opf_all_components` shows all of these in one case.

#### Shared parameters and model representations

**Loads.** A series RLC `Load` retains its impedance characteristics in the
frequency-domain model. `Load::computePowerFlow()` uses the same parameters to
calculate fixed three-phase active and reactive demands at the AC base voltage
and nominal angular frequency. For a balanced load,

```math
P_{\mathrm{load}}=
\frac{3V_{\mathrm{ph},b}^{2}R}{R^{2}+X^{2}},
\qquad
Q_{\mathrm{load}}=
\frac{3V_{\mathrm{ph},b}^{2}X}{R^{2}+X^{2}},
\qquad
V_{\mathrm{ph},b}=\frac{V_{b,\mathrm{LL,rms}}}{\sqrt{3}}.
```

Here, $`V_{b,\mathrm{LL,rms}}`$ is `ACbaseKV * 1e3` in volts, and
$`X=\omega_0L-1/(\omega_0C)`$ when the corresponding elements are present.
In the implementation, `C == 0` omits the capacitive term and `L == 0` omits
the inductive term. The resulting W/var demands are divided by $`10^6`$ for
storage as MW/Mvar in the OPF data. These representations match the load powers
at the reference voltage and frequency; the fixed OPF demand does not reproduce
the RLC load's voltage and frequency dependence away from those conditions.

**DC network: poles and loop.** A two-pin DC bus is the pole pair (+, −). The OPF works with the pole-to-pole
voltage (per unit of `dc_nominal_voltage`) and the loop current (MatACDC `pol` = 1), as the circuit models do:
every two-pin branch has the resistance of both conductors (2R for a resistor or impedance of R per pin), so
the OPF voltage drop and losses are those of DQsym.

**Constant-power DC load.** On a DC network `load_pq` is also a circuit model: the load sits between the poles
(one pin: to ground) and takes P at its operating voltage $`V_0`$. The frequency-domain studies see its small-signal
conductance $`g = \mathrm{d}I/\mathrm{d}V = -P/V_0^2`$ (negative incremental conductance), DQsym the Norton model
$`i = g\,v + 2P/V_0`$, which takes P at $`V_0`$ and follows the constant-power curve to first order around it.
$`V_0`$ is the OPF voltage of its bus after an `opf` computation; before, the optional third value of `values`
($`[P, Q, V_0]`$), else `simulation.dc_nominal_voltage`, else the DC voltage of a converter on the same DC network
(the run prints which). Fed only through inductances, a constant-power load is unstable, as in a real DC grid: it
needs a DC capacitor (or a converter) at its bus. The AC `load_pq` is a demand of the OPF only (no circuit model).

For a directly specified `LoadPQ`, `LoadPQ::computePowerFlow()` stores the given
P and Q after converting W/var to MW/Mvar. See
[Sources and loads](06-component-reference.md#62-sources-and-loads) for the
component constructors.

**Converter impedance and losses.** When the OPF converter row is generated
from an MMC object, `MMC::computePowerFlow()` uses

```math
R_{\mathrm{eq}}=\frac{R_{\mathrm{arm}}}{2}+R_{\mathrm{reactor}},
\qquad
L_{\mathrm{eq}}=\frac{L_{\mathrm{arm}}}{2}+L_{\mathrm{reactor}},
```

```math
r_{\mathrm{eq}}=\frac{R_{\mathrm{eq}}}{Z_{b,\mathrm{ac}}},
\qquad
x_{\mathrm{eq}}=\frac{\omega_0L_{\mathrm{eq}}}{Z_{b,\mathrm{ac}}}.
```

The OPF fields `rc` and `xc` are therefore per-unit quantities on `ACZbase`.
This mapping retains the equivalent series impedance and its resistive losses.
A 2LC uses its reactor, $`R_{\mathrm{eq}}=R_{\mathrm{reactor}}`$ and
$`L_{\mathrm{eq}}=L_{\mathrm{reactor}}`$ (plus $`R_{f2}`$, $`L_{f2}`$ with an LCL filter), with the same defaults and the same control-mode rules below.
Unless explicitly supplied through `setOPFInfo`, `bf`, `rtf`, `xtf`, `LossA`,
`LossB`, `LossCrec`, and `LossCinv` are set to zero. This avoids adding a filter,
transformer, or empirical loss term without a corresponding specification in
the selected MMC model. Explicit `rc` and `xc` settings also override the
equivalent-impedance defaults.

CSV converter cases are a separate input path and may specify additional
interface elements and empirical internal losses of the form
$`p_{\mathrm{loss}}=a+bI+cI^2`$, where $`I`$ is the converter current magnitude and
$`a`$, $`b`$, and $`c`$ are the constant, linear, and quadratic loss coefficients
(MatACDC units: `LossA` MW, `LossB` MW/kA, `LossCrec`/`LossCinv` MW/kA², per unit with
$`I_b=S_b/(\sqrt{3}\,\mathrm{basekVac})`$). In the cone model the current is bounded
from below by $`l_c/I_{\max}`$ and $`|S_c|/V_{\max}`$, so the linear term may be
slightly under-estimated; the residual is reported.
Those data must be matched to the intended dynamic converter model when its
initialization is required; they are not automatically equivalent to the
defaults derived from an MMC object.

#### Control modes and reference updates

The MMC retains its selected controllers and their parameters.
`MMC::computePowerFlow()` takes the OPF control types from the enabled
controllers, so the OPF treats a station as its control loops do:

| Enabled controller | Inferred OPF setting | Steady-state control |
|---|---|---|
| `active_power` | `type_dc = 1` | Scheduled DC-side active power |
| `dc_voltage` | `type_dc = 2` | DC voltage |
| `droop` controller or `control_options.dc_droop_W_per_V` (with `active_power`) | `type_dc = 3` | DC power-voltage droop, with `droop`, `Pdcset`, `Vdcset` from the law |
| `ac_voltage` | `type_ac = 2` | AC voltage magnitude |
| `reactive_power` | `type_ac = 1` | Reactive power |

For type inference, the DC-side check order is the droop, `active_power`, then
`dc_voltage`; the AC-side order is `ac_voltage`, then `reactive_power`.
`opf_info` has no `type_dc`, `type_ac`, `droop`, `Pdcset`, `Vdcset` or `Vtar` (refused with a message): a
different OPF treatment needs the corresponding loop on the converter. A droop station (law $`P = P^* + k\,(V_{dc} - V_{dc}^{ref})`$, $`k`$ in
W/V, machine sign) gets `Pdcset` $`= P^*/10^6`$ MW, `Vdcset` $`= V_{dc}^{ref}/(10^3\,`$`DCbaseKV`$`)`$ pu and
`droop` $`= -10^3/(k\,`$`DCbaseKV`$`)`$ pu/MW (negative: the row is written for the injection into the DC bus);
The row is the tangent of the law at $`V_{dc}^{ref}`$ (see the
converter data above): the OPF power differs from the law by $`k\,(V_{dc} - V_{dc}^{ref})^2/(2V_{dc}^{ref})`$ W,
e.g. 7.5 MW for $`k = 15000`$ W/V at 400 kV and a deviation of 5 % (2.5 % of the droop's power shift). The MMC
then takes the OPF point and sets $`P^*`$ so that it holds it, so the stability study is consistent with the
dispatch. When `vscControl` is enabled, the OPF
adds the corresponding steady-state control constraints. When it is disabled,
the OPF can choose new converter setpoints within the remaining constraints.

**Converter current limit.** The limit of a station (`Imax`) comes from its own rating, so the result does not
depend on `nominal_power`: (1) `opf_info` `Imax` (pu of the system base, as in a MatACDC case); else (2) the
converter's own current limit, `control_options.i_ref_max_A` (peak phase current); else (3) 1.2 × the nominal
apparent power $`\sqrt{P_{nom}^2 + Q_{nom}^2}`$ of the station, where a station whose power is no set-point (DC
voltage or droop control) takes at least the sum of $`|P_{nom}|`$ of the other stations of its DC grid, whose
balance it carries; else (4), with all these powers zero, 1.2 pu of the system base. The CSV cases have their own
`IMAX` column.

**Converter power and voltage limits, DC branch ratings.** A station's `opf_info` can give the range of the power
the converter takes from the AC side at its AC terminal (behind transformer and reactor), `Pacmin` ≤ P ≤ `Pacmax` (MW)
and `Qacmin` ≤ Q ≤ `Qacmax` (Mvar; a pair with max > min is a limit; the convention of PowerModelsACDC),
and the limits of its converter voltage, `Vmmax` and `Vmmin` (pu, defaults 1.1 and 0.9). `m_max` > 0 limits the
AC modulation index of the station, $`m = 2 |v_M| / V_{dc} \le m_{max}`$ ($`|v_M|`$ the peak phase voltage at the
converter node, $`V_{dc}`$ the pole-to-pole voltage): one linear row in the squared voltages of the model,
$`v_c^2 \le (m_{max} V_{dc,base} / (2 \sqrt{2/3}\, V_{ac,base}))^2 u_{dc}`$. Without `m_max` the OPF has no such
limit; the converter warns after the solve when its operating point is over-modulated. A DC branch with
`opf_info` `rateA` > 0 (MW) is limited to |P| ≤ `rateA` at both ends; parallel branches between two DC buses
share the flow by their conductance, and the pair is limited by the branch that reaches its rating first. With
fixed converter set-points (`vsc_control` true) a set-point outside these limits makes the OPF infeasible. The
MatACDC importer writes these limits where the file gives them; the DC branch ratings of the CSV cases are not
used.
The type-1 OPF active-power constraint acts on the DC port; it is not a direct
constraint fixing the MMC's AC-side active-power reference.

After OPF, `update_MMC()` updates references from the converted terminal
quantities:

| Enabled controller | Updated reference |
|---|---|
| `dc_voltage` | $`V_{\mathrm{dc}}`$; takes priority over `active_power` |
| `active_power` | $`P_{\mathrm{ac}}`$, when `dc_voltage` is absent |
| `reactive_power` | $`Q_{\mathrm{ac}}`$; takes priority over `ac_voltage` |
| `ac_voltage` | $`(V_d,V_q)`$, when `reactive_power` is absent |
| `occ` | $`(I_d,I_q)`$ calculated from terminal voltage and power |

These reference-update priorities differ from the type-inference order when
both controllers in a pair are enabled. The selected OPF types and controller
configuration should therefore be considered together. Other enabled internal
loops receive the references calculated by `update_MMC()` for the new operating
point. The controller structure and gains are retained.

#### Units, power signs, and reference frames

The OPF uses per-unit quantities, while the MMC operating-point interface uses
V, W, var, and radians. With $`S_b=10^6\thinspace B_{\mathrm{dc}}`$ ($`B_{\mathrm{dc}}`$ = `baseMW_dc`) as the physical
power base used for the converter/DC OPF quantities, `make_OPF` converts

```math
P_{\mathrm{ac}}=-S_b p_s^{\mathrm{VSC}},
\qquad
Q_{\mathrm{ac}}=-S_b q_s^{\mathrm{VSC}},
\qquad
P_{\mathrm{dc}}=-S_b p_j^{\mathrm{DC}}.
```

Here, $`s`$ is the converter PCC and $`j`$ is its associated DC bus. The minus signs
map the OPF port convention to the MMC machine convention: positive
$`P_{\mathrm{ac}}`$ denotes export to the AC network and positive
$`P_{\mathrm{dc}}`$ denotes import from the DC network. The reactive-power sign
follows the dq equations below.

The AC voltage is converted from line-to-line RMS to phase-voltage peak:

```math
V_m=\sqrt{\frac{2}{3}}\thinspace V_{b,\mathrm{LL,rms}}v_s^{\mathrm{VSC}},
\qquad
V_{\mathrm{dc}}=V_{b,\mathrm{dc}}v_j^{\mathrm{DC}}.
```

The voltage bases are `ACbaseKV * 1e3` and `DCbaseKV * 1e3` in volts, or those of the converter's own AC and DC
bus where these have one (`opf_info.baseKV`).
The implementation takes the square root of the optimized squared-voltage
variables before scaling them. The recovered PCC angle is passed in **radians**.
In `update_MMC()`, the grid-frame voltage components are

```math
V_d=V_m\cos\theta_s^{\mathrm{VSC}},
\qquad
V_q=-V_m\sin\theta_s^{\mathrm{VSC}}.
```

The power and current conventions satisfy

```math
P_{\mathrm{ac}}=\frac{3}{2}(V_dI_d+V_qI_q),
\qquad
Q_{\mathrm{ac}}=\frac{3}{2}(V_qI_d-V_dI_q),
```

which give the current references

```math
I_d=\frac{2}{3}\frac{V_dP_{\mathrm{ac}}+V_qQ_{\mathrm{ac}}}{V_d^2+V_q^2},
\qquad
I_q=\frac{2}{3}\frac{V_qP_{\mathrm{ac}}-V_dQ_{\mathrm{ac}}}{V_d^2+V_q^2}.
```

For PLL-based control, the nonlinear model retains electrical states in the
grid frame and rotates the voltage and current copies used by the controllers
into the converter frame. For the terminal voltage, the implemented rotation is

```math
\begin{bmatrix}
V_d^{\mathrm{ctrl}} \\
V_q^{\mathrm{ctrl}}
\end{bmatrix}
=
\begin{bmatrix}
\cos\theta_c & -\sin\theta_c \\
\sin\theta_c & \cos\theta_c
\end{bmatrix}
\begin{bmatrix}
V_d \\
V_q
\end{bmatrix}.
```

where $`\theta_c`$ is the controller angle state. This transformation is part of
the nonlinear state-derivative function and is included in its linearization.

#### Equilibrium initialization and linearization

The OPF supplies terminal operating quantities, not the internal MMC and
controller states. After the conversions above, the component-built workflow
uses the following sequence (arguments are physical quantities):

```cpp
mmc->update_MMC(Vm_V, theta_rad, Pac_W, Qac_Var, Vdc_V, Pdc_W);
mmc->solveEquilibrium();
mmc->computeABCD();
```

`solveEquilibrium()` solves the nonlinear steady-state equations for the
converter and enabled controllers. `computeABCD()` obtains the small-signal
matrices at that state. Both use `MMC::computeStateDerivatives()`; the MMC
controller updates during DQsym simulation also call this function. Thus the
controller equations and their frame transformations are shared between these
calculations. For linearization at a stored DQsym sample instead of a solved
steady state, see [§7.4](#74-dqsym--dynamic-phasor-time-domain).

The resulting converter model can be used for
[stability assessment](#76-stability-assessment) and
[converter eigenvalue analysis](#77-eigenvalues-and-participation-converters).
OPF success alone does not establish a feasible nonlinear converter equilibrium
or system stability. `make_OPF` skips MMC updates after an unsuccessful OPF
solve and reports exceptions from equilibrium calculation or linearization.
These checks are not an automatic nonlinear feasibility-restoration procedure.

**Implementation references:**
[load mapping](../../src/Elements/Load/Load.cpp),
[PQ load mapping](../../src/Elements/Load/Load_PQ.cpp),
[MMC-to-OPF mapping](../../src/Elements/Converter/MMC.h),
[OPF control constraints](../../src/Solver/OPF/Powerflow_solver.cpp),
[OPF-to-MMC mapping](../../src/Solver/OPF/Powerflow_network_params.cpp), and
[MMC references, equilibrium, and linearization](../../src/Elements/Converter/MMC.cpp).

---

## 7.6 Stability assessment

**Goal:** Impedance-based stability analysis at converter interfaces in a hybrid AC–DC system.

When using an OPF operating point, first follow the [OPF-to-converter mapping](#mapping-between-opf-and-converter-models) in §7.5, including terminal-unit conversions, controller-reference updates, and equilibrium initialization.

The C++ examples `example_stability_check` and `example_point2point_case`
use MISOCP for their OPF initialization step; see
[Model selection: SOCP and MISOCP](#model-selection-socp-and-misocp)
for the enabling argument and model differences.

### Workflow

```cpp
Network net;
// … build network with converters at ACx_DCy locations …

PowerFlow pf;
// … optional: OPF for operating point …

net.add_areas();

StabilityEstimate stability;
stability.add_areas(&net);
stability.print_summary();

// Transfer function at converter terminal
stability.compute_transfer_function("MMC2", "DC", 1000.0);

// Frequency sweep plots
stability.bodeplotTF("MMC2", "DC", 0.1, 10000, 1000);
stability.nyquistplotTF("MMC2", "DC", 10, 2000, 500);
stability.writeFileTF("MMC2", "DC", 10, 2000, 500);
```

**Run:** `Harmony --cpp stability_check`

### Cuts

A cut tears one or more device ports from their buses. Harmony returns the device-side admittance $`Y_n`$ and the network-side admittance $`Y_{eq}`$ at the cut. Their ratio $`H = Y_n Y_{eq}^{-1}`$ and $`Z_{in} = (Y_n + Y_{eq})^{-1}`$ are written for each frequency.

| Cut | JSON | C++ (`writeFilesTFandZin(id, location, …)`) | H size |
|---|---|---|---|
| One port of a device | `"converter_id": "MMC1", "location": "AC"` (or `"DC"`) | `("MMC1", "AC")` | 2×2 (AC, dq) / 1×1 (DC) |
| A device at all its ports | `"location": "device"` | `("MMC1", "device")` | 3×3 for an MMC, 2×2 for PV / WT / SG |
| Several ports at once | `"cuts": [{"device": "MMC1", "port": "ALL"}, {"device": "MMC2", "port": "AC"}], "name": "link"` | `setCuts({...}); (name, "cuts")` | sum of the port sizes |
| The whole system | `"location": "system"` (optional `"name"`) | `("system", "system")` | every device port |

How H is computed: every passive AC and DC area becomes a multi-port admittance over its device buses. Every device stamps its full admittance in **load convention** (current into the device):
- converters: $`\begin{bmatrix} Y_{dc} & B \\ -A & -Y_{dq}\end{bmatrix}`$ (the AC block of the converter model is in generator convention);
- PV, WT and synchronous generators: $`-Y_{dq}`$.

The torn system splits into a device side and a network side, and each side is reduced to its cut ports by a Schur complement. This is exact for meshed AC/DC grids with any number of devices. In every cut the closed loop is $`\det(I + H) = 0`$, so $`-1`$ is the critical point.

For a single device in a radial system the DC cut equals the earlier eqs. (12)–(14). The AC cut has the opposite sign of the earlier formula, which used the generator-convention $`Y_{dq}`$ directly. Check: for a synchronous machine on an infinite bus, the 1.35 Hz electromechanical mode now appears in $`\det(I + H)`$.

If the device side and the network side are still connected after the cut (for example two MMCs in one AC area that share a DC grid), a single-port cut does not split the system. The run then stops and names the ports. Use `"device"`, `"system"`, or add the other ports to `"cuts"`. The port order of H is written to `<stem>_ports.txt` and printed in the log. Converters may be located as `"AC1_DC1"` or `"AC1"`; their areas come from the connected buses.

The OPF examples (`opf_single_area`, `opf_double_area`, `opf_pv`, `opf_wt`, `opf_slo`, `point2point_case`) end with device and system cuts in both the JSON file and the C++ twin.

### Exact generalized Nyquist count

Every H/Zin study (not `"quantity": "zeq"`) also writes `<stem>_nyquist.json` and prints one line:

```
[stability_assessment] system: generalized Nyquist count N = 0 (det(I+H): 0), open-loop RHP poles P = 0 -> closed-loop RHP poles Z = 0: stable
```

- **What is counted.** The closed-loop nodal matrix of the whole system factorises as $`\det Y_{\mathrm{tot}} = \det Y_{rr,\mathrm{dev}}\,\det Y_{rr,\mathrm{net}}\,\det(Y_n + Y_{eq})`$, where the first two factors are the internal blocks eliminated by the Schur reductions. Its zeros are the closed-loop poles. Its poles are the poles of the device stamps: the eigenvalues of each device driven by ideal terminal voltages, plus stable passive-network poles. So $`Z = P - N`$, where $`N`$ is the number of counter-clockwise encirclements of the origin by $`\det Y_{\mathrm{tot}}(j\omega)`$ over the full Nyquist contour, and $`P`$ is the number of device eigenvalues with $`\mathrm{Re}>0`$ (from each device's state matrix at the linearisation point) of the devices whose stamps enter the determinant: those connected to the cut. A device in an electrically separate part of the network (another island, without a cut port) is in neither side of the cut, so its RHP poles are left out of $`P`$ (`open_loop_rhp_poles`; `open_loop_rhp_poles_all_devices` keeps the total, `devices_in_count` lists the devices).
- **Why not only $`\det(I+H)`$?** That count also needs the open-loop poles of $`H = Y_n Y_{eq}^{-1}`$, which include the zeros of $`\det Y_{eq}`$. Those zeros are the modes of the network side with the cut port open. For a grid-following park they lie in the right half plane (nothing forms the park voltage), so a clean $`\det(I+H)`$ plot can hide an unstable interconnection. Both counts are written; the verdict uses the nodal one.
- **Contour.** Negative frequencies follow by symmetry ($`D(-j\omega)=\overline{D(j\omega)}`$). Near $`0`$ and $`\infty`$, $`D \sim c\,s^m`$: the slopes come from $`|D|`$ at the grid ends, the phases are snapped to $`\arg c`$, and indentations around poles or zeros at $`s=0`$ are included. $`N = (a_\infty - a_0)/\pi`$.
- **Grid.** The count uses its own grid, independent of the plot range: 1 mHz to 1 MHz at 40 points per decade, extended by decades (up to 6 at the low end, 12 at the high end) until $`|D|`$ follows an integer power of $`f`$ and the phase sits at a multiple of 90° at both ends. The last corner of $`D`$ can lie far above the physics of the models: on the CIGRE DC grid the damping branches $`335\ \Omega`$ + 1 µH (an `impedance` with `"complex": [335, 3.14e-4]`) put it where 1 µH meets the largest resistance of the network. Intervals where the phase moves by more than 30° are refined by bisection until the turn is resolved (lightly damped cable resonances need very fine steps). Two resonances inside one interval turn the phase by 360°, which a phase step cannot show; an interval is therefore also refined when the slope of $`\log|D|`$ over $`\log f`$ changes across it by more than $`0.5\,r_0/r`$, where $`r = \Delta f/f`$ is the relative width of the interval and $`r_0`$ that of the initial grid (so 0.5 on the initial grid). A pair of resonances hidden in an interval changes the slope by about $`4/r`$; a resolved, lightly damped resonance of width $`\sigma`$ changes it by $`r\,(f/\sigma)^2`$ between neighbours. The growing threshold stops the refinement of a resolved resonance at $`\Delta f \approx 0.2\,\sigma`$ and still catches a hidden pair by a factor of about 100. (With a fixed 0.5 the test halved every resolved cluster of lightly damped modes far below its width: the dq-shifted R-L branch and loop modes at $`-\sigma \pm j\omega_0`$ around the network frequency and the coincident modes of identical machines; `ieee118` needed 37 600 points, now about 2 000.) Above 30 000 grid points only the phase test refines, with the note *large network: the magnitude-slope refinement stopped at ... points*; the verdict stands. Each point solves the full nodal matrix (sparse LU of the passive network; $`\det(I+H)`$ as $`\det(Y_n+Y_{eq})/\det(Y_{eq})`$), about 5 ms for the 118-bus network. The points of the initial grid, of its extensions and of every refinement pass are independent and are evaluated in parallel on all cores (at most 16; the environment variable `HARMONY_THREADS` sets the number, `HARMONY_THREADS=1` runs sequentially). The result does not depend on the number of threads: the intervals to refine are chosen on the grid of the previous pass, as before. The count of `ieee118` takes about 10 s on two cores. The curve is written to `<name>_nyquist_grid.csv` (frequency, unwrapped phase, $`\log_{10}|D|`$).
- **Rational models.** The contour can only be closed for a real-rational $`D`$. Distributed lines are not (transcendental, infinitely many resonances): in the count they enter with their lumped port model, the same as in the time domain (the line ladder or wideband model). The plotted $`H(j\omega)`$ keeps the distributed model. An `impedance` with a numeric $`R + jX`$ is $`R`$ in series with $`L = X/\omega_0`$ (or $`C`$) in every study (Nov 2026; before, the plotted $`H`$ used the constant $`1/(R + jX)`$).
- **Undamped modes.** A half-turn of the phase that stays between two points however close they are is a zero of $`D`$ on the imaginary axis. It is reported with its frequency and the verdict is `marginal` (or `unstable` if other encirclements already give $`Z>0`$). A clockwise half-turn counts its pole pair in $`Z`$ (`closed_loop_rhp_poles`); `closed_loop_open_rhp_poles` and the summary (`Z = 0 (+ mode on the imaginary axis), marginal`) give the poles in the open right half-plane without them. If that number is negative the count is inconsistent and the verdict is `undetermined`. A *pole* of $`D`$ on the axis ($`|D|`$ grows at the turn instead of falling, e.g. a lossless inductor in the dq frame at $`\pm j\omega_0`$) is an undamped open-loop branch, not a closed-loop mode: the contour passes it on the right, the note names it (*pole of the determinant on the imaginary axis*) and it does not make the verdict `marginal`.
- **Mode at the origin.** A zero of $`D`$ at $`s = 0`$ (slope $`+1`$ of $`\log|D|`$ at the low end) is reported as `closed-loop mode at s = 0 (marginal)`. The operating point is accurate to about $`10^{-8}`$, so a mode that lies exactly at the origin, such as the common rotor angle of an islanded area of synchronous machines, can appear in $`D`$ as a real root $`a`$ of either sign next to it; for machines without governor and damping $`|a|`$ is $`10^{-6}`$ to $`10^{-5}`$ 1/s. A single real root with $`|a| < 10^{-4}`$ 1/s (a time constant above 2.8 h) is therefore taken as the mode at the origin: the count is made on $`D\,s/(s-a)`$, the note gives $`a`$, `root_moved_to_origin` in `<area>_nyquist.json` holds it, and the verdict is `marginal`. The root is read from the low end of the grid, where the phase follows $`-\arctan(\omega/a)`$ and $`|D|`$ the matching corner, both within 10 %; the grid file keeps the determinant of the model. A pole of $`D`$ near the origin is not changed.
- **Verdict.** `stable` ($`Z=0`$), `unstable` ($`Z>0`$), `marginal` (a zero of $`D`$ at $`s=0`$ or on the imaginary axis), or `undetermined` with a note. A device with nothing connected at its terminals (no network, source or load on the cut) gets `undetermined` with that note: the count would describe the open-circuited device, not a system. A note is given when the ends do not settle (for example a model that is not real-rational at very low frequency; the note gives the grid and the end slopes), when the phase is still under-resolved, when $`Z<0`$ (inconsistent), or when a linear solve of the count met a non-finite matrix (it is replaced by $`10^{-12} I`$; the study also prints one `[WARN]`).

**Operating point.** The devices are linearized at the operating point of the OPF when the case has one. With `"skip_opf": true` and no generators they use their own parameters (`"operating_point": "parameters"`), which need not be a consistent point of the network. `"operating_point": "power_flow"` (stability assessment, certificate, eigen analysis; the default with `"skip_opf": true` when the network has generators, since machines without a dispatch have no parameter point) instead solves the start power flow of the time-domain solver (device P, Q set-points, sources and generators as voltage sources, converter and DC line losses) and linearizes there: no OPF and no time-domain run, and the same point a DQsym run with `"initial_state": "steady_state"` starts from. Example: `opf_single_area` is stable at this point (as its DQsym run shows), while the parameter point gives two right-half-plane poles. After an OPF on a network with generators, the studies re-solve the point with this power flow at the OPF dispatch: the OPF solves its own model of the network, so its point is not an operating point of the dynamic network (`"operating_point": "opf"` keeps it as it is). Generators with `Pg` in `opf_info` are dispatched at that value (`opf_double_area` stores its OPF dispatch); the reference machine (`Ref`) of each island without a source takes the balance. The time-domain and the frequency-domain network have the same elements, so the power-flow point is an operating point of both. The mode at $`s = 0`$ of an islanded machine area (the common rotor angle) is found at the origin within the accuracy of that point (see *Mode at the origin* above). The OPF that a study runs by itself (no `opf` step before it) takes the study's own `vsc_control` (default `true`, as an explicit `opf` step); a case whose `opf` step sets `"vsc_control": false` therefore gives a different point if the study runs without that step, as in a stability scan (only the study is run there; set `vsc_control` in the study). The study prints the operating point it uses and writes it to `<stem>_nyquist.json` (`operating_point`: `source`, `vsc_control`, `failed`, `note`; `null` where the caller does not record it).

In the web GUI and `harmony.stability.stability_margins(..., nyquist=...)` the exact count decides the verdict badge. The margins row shows *RHP poles Z (P, N)*. `harmony.stability.nyquist_count(H)` does the same count from an H file alone. It assumes $`P = 0`$ unless given, and on a short grid it reports `undetermined`.

### Characteristic loci, margins and the critical mode

Every H study (Nov 2026) also writes `<stem>_loci.csv` and `<stem>_margins.json` and prints one line:

```
[stability_assessment] system: characteristic loci: closest approach to -1 |1+lambda| = 0.6401 at 1.19 Hz; mode shape: SLO_GEN04 60.4% SLO_GEN03 14.5% ...; critical mode 1.247 Hz, damping ratio 11.9% -> system_loci.csv, system_margins.json
```

- **Characteristic loci.** The eigenvalues $`\lambda_i(j\omega)`$ of $`H(j\omega)`$ on the frequency range of the study, joined across frequency (each locus takes the nearest free eigenvalue). $`\det(I+H) = \prod_i (1+\lambda_i)`$, so the loci encircle $`-1`$ as often as $`\det(I+H)`$ encircles the origin. Each locus is the loop gain of one interaction pattern of the cut ports.
- **Closest approach.** $`\min_i |1+\lambda_i(j\omega)|`$ over frequency, taken among the dips *inside* the range: a minimum at an end of the range is usually the tail of a mode outside it, such as the mode at $`s = 0`$ of an island with a synchronous machine (the common rotor angle), and hid an unstable 2 Hz pair in `gfl_gfm_share`. Gain margin ($`1/|{\rm Re}\,\lambda|`$ at the worst crossing of the negative real axis) and phase margin (worst over the crossings of $`|\lambda| = 1`$) as for a SISO loop.
- **Mode shape.** At the closest approach, the right and left eigenvectors $`v`$, $`w`$ of the critical eigenvalue give the participation $`p_j = |w_j v_j| / |w^T v|`$ of port $`j`$, summed per device (label before the `:` in `<stem>_ports.txt`) and normalised to 1. It answers *which devices take part* in the critical interaction.
- **Critical mode.** The closed-loop pole $`s_p = \sigma + j\omega_p`$ near the closest approach: $`\det(I+H)`$ is analytic, so a local Padé [2/1] fit of its samples on $`j\omega`$ around the closest approach is continued into the complex plane and its zero next to the axis is taken; the window follows the zero until it converges (up to 8 steps, fit residual below 1 %). Reported as frequency and damping ratio $`\zeta = -\sigma/|s_p|`$ (negative: unstable). It is given only for a dip inside the range with $`|1+\lambda| < 1`$. For lightly damped and weakly unstable modes it is accurate to well below 1 % (test `LociAndCriticalModeOfKnownLoop`; against eigenvalues of the closed loop, 381.1 Hz, $`\zeta`$ −1.536 % vs −1.528 %); for strongly damped ones ($`\zeta`$ above about 30 %) it is a rough estimate (about 17 % off at $`\zeta`$ = 33–47 %), since the zero lies far from the axis, and two close modes are fitted as one (140.4 Hz, 11.2 % for a pair of eigenvalues at 129.3/129.6 Hz with 6–7 %). The exact count stays the verdict. If the count gives $`Z > 0`$, the critical mode is the least damped *unstable* mode of the list below (`critical_mode_basis`). If no estimate of an unstable mode passes the 1 % fit limit, the least damped unstable estimate with a fit residual below 5 % is named instead, flagged as rough (`critical_mode_basis`: *unstable mode, rough estimate (fit residual … %)*, an explanation in `critical_mode_note`, *rough* in the console line); its frequency and damping are indicative only. Example: the CIGRE DC grid with the B3 droop gain ×16 (default range), whose unstable B3 mode next to the dq network poles at 50 Hz fits only to 2–4 %. Only when there is no such estimate either (the unstable pair lies outside the range or away from a dip, or is a real pole) is no critical mode named; `critical_mode_note` then says why, instead of naming a stable mode.
- **All dips.** The closest approach is not necessarily the least damped mode (a 131 Hz mode below 1.5 % damping while the closest approach was a better damped 38 Hz mode). A mode is therefore also estimated at every local minimum of $`|1+\lambda_i|`$ below 1 of every locus inside the range (the 10 deepest; estimates within 5 % of each other in $`s`$ count as one zero, the less damped is kept): `modes` in `<stem>_margins.json` (rough estimates with `"rough": true` and their `fit_residual`), and the least damped of the estimates within the 1 % fit limit as `least_damped_mode_*` (rough ones never enter it, nor the scan's `damping` criterion). Only modes that move $`\det(I+H)`$ appear: a device-internal mode that the cut hardly changes (its zero and pole cancel, $`|1+\lambda| \approx 1`$ everywhere) has no dip and is not in the list. The console line adds *least damped mode …* when it differs from the critical mode.

`<stem>_margins.json`: `min_distance`, `min_distance_frequency_hz`, `critical_locus`, `gain_margin`, `phase_margin_deg`, `crossings_left_of_minus_one`, `critical_mode_frequency_hz`, `critical_mode_real_part` (1/s), `critical_mode_damping_ratio`, `critical_mode_basis`, `critical_mode_device`, `critical_mode_note`, `least_damped_mode_frequency_hz`, `least_damped_mode_real_part`, `least_damped_mode_damping_ratio`, `least_damped_mode_device`, `modes` (per dip: `frequency_hz`, `real_part`, `damping_ratio`, `distance`, `distance_frequency_hz`, `locus`, `device`, `participation`, `rough`, `fit_residual`; `null` where the estimate failed), `mode_shape` (device, participation; at the closest approach). `<stem>_loci.csv`: frequency, min |1+λ|, then Re/Im of every locus.

**Network view.** With more than one dq port H has too many entries to plot one by one. The plots of such a cut (`"plot": true`, HarmonyUI §12, web GUI §14) show instead: the loci around $`-1`$ with the critical locus in red, the mode shape, $`\min|1+\lambda|`$ over frequency and the phase of the determinant the exact count was taken on.

**How H is formed for the whole system** (`"location": "system"`): every active device (converter, PV or WT plant, generator) is torn at its terminals. The device side $`Y_n`$ is block diagonal with each device's $`C(sI-A)^{-1}B + D`$ at its linearisation point; the network side $`Y_{eq}`$ is the passive network (lines, transformers, loads, filters) reduced to the device buses by sparse LU; $`H = Y_n Y_{eq}^{-1}`$. With every dynamic element on the device side and a passive network, the closed-loop poles are exactly the zeros of $`\det(Y_n + Y_{eq})`$, whichever device would be called the source. A single-device cut is the same construction with one device torn: all others are folded into $`Y_{eq}`$, which can then have RHP poles (the exact count accounts for them).

### Stability scan (boundary search)

`"type": "stability_scan"` runs a stability study at every value of one scan variable and bisects the boundary between acceptable and unacceptable values. Typical uses: the maximum share of grid-following generation, the minimum short-circuit ratio, the largest PLL bandwidth or droop gain.

```json
{ "type": "stability_scan", "name": "gfl_share", "plot": true,
  "variable": { "name": "GFL share", "unit": "%", "start": 30, "end": 95, "points": 8 },
  "set": [ { "target": "/components/5/units", "start": 300, "end": 950, "integer": true },
           { "target": "/components/0/machine/S_MVA", "start": 1450, "end": 150 },
           { "target": "/components/0/operating_point/P_MW", "start": 700, "end": 50 } ],
  "criterion": "stable", "bisect_steps": 4,
  "study": { "location": "system", "operating_point": "power_flow",
             "frequency_range": { "start": 0.1, "end": 2000, "points": 300 } } }
```

- **variable**: `start`, `end`, `points` (equally spaced) or `values` (a list); `name` and `unit` label the plots.
- **set**: what the variable moves. `target` is a JSON pointer into the case (`/components/5/units`) or a root parameter name (as `--set NAME=VALUE`, §11.4). The value is linear in the variable from `start` (at the first value) to `end` (at the last), or follows a list `values` aligned with `variable.values`; `"integer": true` rounds it (unit counts). Several targets move together, e.g. GFL units up and the synchronous machine rating and dispatch down.
- **study**: a `stability_assessment` (any cut; `"location": "system"` for the whole network). At every value the case is copied, the targets are set, the network is built anew and the study runs with its usual operating point: the OPF that the study runs itself when the network has one (with the study's `vsc_control`, default `true`; the other computations of the case, e.g. an `opf` step with `"vsc_control": false`, are not run), else the power flow (`"operating_point": "power_flow"`). A value whose power flow does not converge, or whose study records a failed operating point (`operating_point.failed` in `<stem>_nyquist.json`), is reported as *not evaluated* (no operating point) and does not count as unstable.
- **criterion**: `"stable"` (default: $`Z = 0`$ in the exact count; a mode at $`s = 0`$, marginal, counts as stable), `"min_distance"` ($`Z = 0`$ and closest approach $`\ge`$ `threshold`) or `"damping"` ($`Z = 0`$ and the least damped mode of all dips of the loci, `least_damped_mode_*`, damped by at least `threshold` %; not only the critical mode).
- **bisection**: between the first acceptable/unacceptable pair of neighbouring grid values, `bisect_steps` times (default 6).
- **Output** in the output folder: `<name>_scan.csv` (one row per value: x, evaluated, acceptable, Z, verdict, min |1+λ| and its frequency, critical-mode frequency and damping, dominant device and its participation, bisection flag, message, then the least damped mode: frequency, damping, device), `<name>_scan.json` (settings, points, `boundary`, `boundary_unacceptable`, summary) and every study in `<name>_scan/point_<k>/` with its console output in `log.txt`. Console: one line per value and the boundary.
- **C++**: `runStabilityScan(settings, run)` (`Solver/Stability_Estimate/Stability_scan.h`), where `run(x)` builds the network for `x`, runs the study (e.g. `runExampleStability`) and returns the file stem; see `example_gfl_gfm_share.cpp`.

Example `gfl_gfm_share` (§9): a synchronous machine and a grid-following PV plant behind a 0.12 H line supply a 1000 MW island. The damping of the critical 1.6 Hz mode falls from 64 % at 67 % GFL share to 4.6 % at 75.8 %, and the pair crosses into the right half-plane at 76.4 % ($`Z = 2`$): maximum GFL share 75.8 %. The mode shape names the PV plant (about 65 %) and the machine.

Example `sg_pss_tuning`: the PSS gain of a hydro unit on a weak line, criterion damping ≥ 10 %. Without the PSS the 0.74 Hz mode is unstable (Z = 2, ζ = −7.4 %); ζ rises with Ks and reaches 10 % at Ks = 10.9. The damping estimate of the study agrees with the eigenvalue of the linearized machine closed with the line (test `CriticalModeOfTheCutMatchesTheSmibEigenvalue`).

---

## 7.7 Eigenvalues and participation (converters)

For a linearized converter at an operating point:

```cpp
mmc->solveEquilibrium();
mmc->computeABCD();
mmc->checkStability();
mmc->printEigenvalues();
mmc->plotEigenvalues();
mmc->plotParticipationFactors();
```

**Run:** `Harmony --cpp mmc`

**JSON:** `{ "type": "eigen_analysis" }` (optional `"component_id"`) writes `<id>_eig.csv` (mode, real, imag, frequency, damping ratio, dominant state and its participation) and `<id>_participation.csv` (states × modes) for every MMC/2LC/RES model. The web GUI shows them as an eigenvalue map with damping lines; click a mode for its participation factors. For converters it also writes the linearized model `<id>_ss_A.csv`, `_B`, `_C`, `_D` (MMC: inputs $`V_{dc}`$, $`v_{gd}`$, $`v_{gq}`$; outputs $`i_{dc} = 3 i_{\Sigma z}`$, $`i_d`$, $`i_q`$), e.g. to build a closed-loop eigenvalue check in a script.

---

## 7.8 Equivalent impedance (advanced)

`StabilityEstimate` also provides:

- `compute_equivalent_admittance_parameters_num` — numerical Y at a SubNetwork port
- `compute_closing_impedance` — impedance with other ports shorted

**JSON:** `{ "type": "equivalent_impedance", "location": "AC1", "frequency_range": {...} }` writes `<area>_Yeq.csv` and `<area>_Zeq.csv` for every AC/DC area (or the one named by `location`); `park_per_component` and `yeff` select the dq treatment as in `stability_assessment`. With `yeff`, `yeff_zero_sequence` (`"open"`, default, or `"grounded"`) sets the zero sequence at the ports and `yeff_order` (default 1) the number of sideband pairs $`\omega \mp 2k\omega_o`$, $`k = 1 \dots N`$, eliminated by the recursive Schur complement (both also in `stability_assessment`). For a passive grid (abc admittance linear and time-invariant) the bands beyond the first cancel exactly in that Schur complement (so do Y at $`\omega \mp 3\omega_o`$): every `yeff_order` gives the order-1 result. `yeff_zero_sequence` does not act on the plain block A0 (`yeff` false), which keeps the abc admittance as it is (zero-sequence voltage at the ports held at zero), nor on the per-component stamps.

**Periodic linearisation** (`stability_assessment` with `"periodic_linearisation": true`, `hss_order` 1 or 2, `hss_points`, `periodic_input`, `periodic_operating_point`; keys in `docs/input-file-format.md`): an `mmc`, `two_level_converter` or plant is linearised about its periodic operating point (harmonic balance) and stamped with its sidebands $`\omega + 2k\omega_o`$, closed by the blocks A0, C∓ of its AC area and by its DC area. Band 0 of every AC area is then the block A0 of the assembled abc admittance whatever `park_per_component` says, and every band, band 0 included, follows `yeff_zero_sequence` (open by default), so that the device sees one grid. `y_matrix_hss` writes the device's harmonic transfer function alone. A harmonic balance that stops above a relative step of 1e-6 prints `[WARN] [solvePeriodicOrbit]`; above 1e-3 it is an error. Benchmark: `benchmarking/PSCAD/pscad_unbalanced_hss`.

**Run:** `Harmony --cpp admittance_parameters`

---

## 7.9 Recommended study sequences

### Harmonic stability screening

1. Build network with converters and grid equivalents
2. Run OPF for operating point (optional but recommended)
3. `add_areas()` → `StabilityEstimate`
4. Bode/Nyquist at each converter interface
5. Compare peaks against criteria

### Converter control tuning

1. Single MMC in isolation (`Harmony --cpp mmc`)
2. Tune the controllers (JSON `controllers`, C++ `controller_params`), re-run `computeABCD` and eigenvalue plots
3. Integrate into full network stability check

### Time-domain validation

1. Match steady state from OPF or equilibrium solve
2. Configure DQsym with appropriate `dt` and output buses
3. Apply breaker function if modeling switching events

---

## 7.10 Device certificates

Decentralized **passivity / phase / geometric** screens on top of `Y(jω)` and `H = Y Z_eq`:

| Workflow | Purpose |
|----------|---------|
| Device gate | Local allow/block before interconnect |
| PnP library | Catalog of gate results (JSON/CSV) |
| Operating region | (P,Q) / post-OPF setpoint check |
| GFM droop tune | Search droops to restore certificates |
| Local vs system | Local Y vs system `Her(I+H)` |

**Run:** `Harmony --cpp certificate_figures`

**JSON:** `{ "type": "certificate", "frequency_range": {...}, "system_check": true }` runs the device gate for each converter/RES (`<id>_certificate.csv`, `certificates.json`) and, with `system_check`, the system test Her(I+H) at the converter cut. The device Y is taken in load convention (converter AC rows and plant/generator Y negated); a device with open-loop RHP poles is blocked, and the system test passes only if no device has one; both hold only on `frequency_range` (a `[WARN]` names the band). Thresholds: `phase_limit_deg`, `passivity_eps`, `shift_delta`, `gain_limit`, `sector_alpha`, `sector_beta`; `require_*` flags select which checks must pass. The web GUI shows a pass/block badge per device.

Full API, metrics, and test filters: [Chapter 8 — Certificates](08-certificates.md).

---

See [`../running-harmony.md`](../running-harmony.md) for CLI usage. Docs map: [`../README.md`](../README.md).

[← Component reference](06-component-reference.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Certificates →](08-certificates.md)
