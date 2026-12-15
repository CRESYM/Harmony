# Chapter 6 — Component Reference

[← JSON input](05-json-input.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Analysis workflows →](07-analysis-workflows.md)

---

This chapter summarizes major device types, parameters, and construction patterns. Units are **SI** unless noted. For exact constructor signatures, see source headers under `src/Elements/`.

To **run** studies that use these components, see [`../running-harmony.md`](../running-harmony.md) (`Harmony --cpp …` or `--json …`).

---

## 6.1 Passive elements

### Resistor, inductor, capacitor

```cpp
Resistor("R1", "AC1", pins, { R_per_phase, … });
Inductor("L1", "AC1", pins, { L_per_phase, … });
Capacitor("C1", "AC1", pins, { C_per_phase, … });
```

| Parameter | Unit | Description |
|-----------|------|-------------|
| `pins` | — | Number of phases (1 or 3 typical) |
| `values[i]` | Ω, H, or F | Per-phase element value |

### Generic impedance / admittance

```cpp
Impedance("br1", "AC1", 3, std::complex<double>(R, X));
Impedance("br_dc", "DC1", 2, Rdc);  // DC resistive branch
```

Use for AC series branches and DC links when a single R or R+jX suffices.

A `complex` [R, X] is, per phase, R in series with L = X/ω0 (X > 0) or with C = −1/(ω0X) (X < 0), and R alone for X = 0, in every study: Y(s) = 1/(R + sL) or sC/(1 + sRC). It equals 1/(R + jX) at the network frequency, so the OPF sees R + jX; the frequency scans, the Nyquist count and DQsym see the same R-L or R-C branch. ω0 is `simulation.omega` (default 2π·50). On a DC bus the R-L branch is R (and an R-C branch is open). Before November 2026 the frequency scans used the constant 1/(R + jX) at every frequency.

---

## 6.2 Sources and loads

### AC source

Ideal voltage source with series impedance:

```cpp
AC_source("SRC01", "AC1", 3, V_nominal, Z_series);
// or
AC_source("SRC01", "AC1", 3, 345e3, std::vector<double>{R, X, …});
```

JSON: `voltage` (peak phase, V) and `values` (series resistance, Ω). Optional `angle` (degrees, default 0) sets the
phase of the source in DQsym: phase a = V sin(ωt + angle), so `"angle": 90` starts phase a at its peak at t = 0
(PSCAD's Ph = 90°). The frequency-domain studies do not depend on it. C++: `src->setAngle(radians)`.

The series resistance is part of the source in every study: the frequency-domain Y is $`1/R`$ per phase, and in
DQsym each phase branch is $`v_1 - v_2 - R\,i = V`$. `values` 0 is an ideal source (the frequency-domain Y then
uses $`10^{-12}\,\Omega`$). An MMC whose AC bus has an ideal source takes its grid voltage from the source; behind a
resistance it measures the bus voltage in the network.

### DC source

Voltage source with series resistance, one value per conductor (`"voltage": [2e5, -2e5]` for a ±200 kV bipole).
JSON: `voltage` (V, number or array) and `resistance` / `values` (Ω). As for the AC source, the resistance is in the
frequency-domain Y and in the DQsym branch ($`v_1 - v_2 - R\,i = V`$); 0 is an ideal source.

Attach OPF limits via `setOPFInfo` (see [Chapter 4](04-building-networks.md)).

### Generator (synchronous machine)

Three-phase synchronous generator as a nonlinear dq plant, with the structure of the PSCAD Master Library *Synchronous Machine*. It replaces the former phasor generator model.

- **Electrical model**, per unit on the machine rating, generator convention: stator flux transients ($`\psi_d`$, $`\psi_q`$), field winding, one d-axis damper, and one or two q-axis dampers (two when `Xq_p` > 0). Rotor speed and angle are states. Saturation and the zero sequence are not modelled.
- **Parameters**: standard data (`Xd`, `Xd_p`, `Xd_pp`, `Xq`, `Xq_p`, `Xq_pp`, `Td0_p`, `Td0_pp`, `Tq0_p`, `Tq0_pp`, `Xl`, `Ra`, `H`, `D`). They are converted to the equivalent circuit with the classical relations (Kundur, Sec. 4.2): $`X' = X_l + L_{ad}\Vert L_{fd}`$, $`X'' = X_l + L_{ad}\Vert L_{fd}\Vert L_{1d}`$, $`T'_{d0} = (L_{ad}+L_{fd})/(\omega_b R_{fd})`$, and the same in the q axis.
- **Controls** (`Sg_controls.h`). The exciter, governor and power system stabiliser are one control class of the machine, as the controllers of the MMC are. Each block is chosen by its `type`; the states follow the machine states in the state vector, and the equilibrium sets them and the references (Vref, Pref) so that the machine holds its operating point.

| Block | `type` | Model | Parameters (default) |
|---|---|---|---|
| `exciter` | `"none"` | constant field voltage | – |
| | `"st1a"` | IEEE 421.5 ST1A (static): transducer, lead-lag, $`K_A/(1+sT_A)`$, Efd limits (non-windup) | `TR` 0.02, `TC` 1, `TB` 10, `KA` 200, `TA` 0.02, `Efd_max` 6, `Efd_min` −5 |
| | (every exciter) | optional `TS`: smoothing of the terminal voltage ahead of `TR` (s, 0 = none), as PSCAD's synchronous machine passes $`V_t`$ through its own `Ts` before the exciter (one more state, the last) | `TS` 0 |
| | `"sexs"` | simplified excitation system (PSS/E SEXS): lead-lag `TC`/`TB` (TA/TB of PSS/E), $`K/(1+sT_E)`$ with K = `KA`, Efd limits; optional `TR` | as st1a, `TE` 0.8 |
| | `"ac1a"` | IEEE 421.5 AC1A (alternator with non-controlled rectifier): transducer, lead-lag, $`K_A/(1+sT_A)`$ with VA limits, VR limits, alternator $`1/(sT_E)`$ with $`V_{FE} = K_D I_{FD} + V_E (K_E + S_E(V_E))`$, saturation through (E1, SE1), (E2, SE2), rectifier regulation $`E_{fd} = V_E F_{EX}(K_C I_{FD}/V_E)`$, rate feedback $`sK_F/(1+sT_F)`$ | IEEE sample: `TR` 0, `TB` 0, `TC` 0, `KA` 400, `TA` 0.02, `VA_max` 14.5, `VA_min` −14.5, `VR_max` 6.03, `VR_min` −5.43, `TE` 0.8, `KE` 1, `KF` 0.03, `TF` 1, `KC` 0.2, `KD` 0.38, `E1` 4.18, `SE1` 0.1, `E2` 3.14, `SE2` 0.03 |
| `governor` | `"none"` | constant mechanical torque | – |
| | `"tgov1"` | steam: droop, valve with limits (non-windup), reheat lead-lag, damping | `R` 0.05, `T1` 0.5, `T2` 3, `T3` 10, `Vmax` 1.1, `Vmin` 0, `Dt` 0 |
| | `"hygov"` | hydro (PSS/E HYGOV): filter `Tf`, permanent droop `R` on the desired gate, temporary droop `r` with reset `Tr`, gate servo `Tg` with rate limit `Velm` and `Gmin`…`Gmax`, water column `Tw` ($`h = (q/g)^2`$, non-minimum phase), turbine $`P_m = A_t h (q - q_{NL}) - D_{turb}\, g\, \Delta\omega`$ | `R` 0.05, `r` 0.5, `Tr` 5, `Tf` 0.05, `Tg` 0.5, `Velm` 0.2, `Gmax` 1, `Gmin` 0, `Tw` 1.25, `At` 1.2, `Dturb` 0.5, `qNL` 0.08 |
| `pss` | `"none"` | – | – |
| | `"pss1a"` | speed input: $`K_s\,\frac{sT_w}{1+sT_w}\,\frac{1+sT_1}{1+sT_2}\,\frac{1+sT_3}{1+sT_4}`$, output limits; adds to the exciter summing junction (needs an exciter) | `Ks` 10, `Tw` 10, `T1` 0.15, `T2` 0.03, `T3` 0.15, `T4` 0.03, `Vs_max` 0.1, `Vs_min` −0.1 |
| | `"pss2b"` | dual input (IEEE 421.5 PSS2B), integral of accelerating power. Speed: washouts `Tw1`, `Tw2`, lag `T6`. Electrical power: washouts `Tw3`, `Tw4`, then $`K_{s2}/(1+sT_7)`$ with $`K_{s2} = T_7/(2H)`$. Their sum (power path times `Ks3`) passes the ramp-tracking filter $`[(1+sT_8)/(1+sT_9)^M]^N`$; less the power path and times `Ks1` it is the speed-equivalent signal, followed by the lead-lags `T1`/`T2`, `T3`/`T4`, `T10`/`T11` and the output limits. A time constant of 0 removes its block (`Tw1`, `Tw3`, `T7` are needed). The power input is the air-gap power. Needs an exciter | `Ks1` 10, `Ks2` 0.2, `Ks3` 1, `Tw1` 2, `Tw2` 2, `Tw3` 2, `Tw4` 0, `T6` 0, `T7` 2, `T8` 0.5, `T9` 0.1, `M` 5, `N` 1, `T1` 0.15, `T2` 0.03, `T3` 0.15, `T4` 0.03, `T10` 0, `T11` 0, `Vs_max` 0.1, `Vs_min` −0.1 |

  Efd and IFD are in the exciter base (1 pu Efd gives rated open-circuit voltage on the air-gap line; at rest IFD = Efd). The PSS lifts the damping of the electromechanical mode of a machine with a fast high-gain exciter on a weak line (test `Generator.Pss1aDampsTheElectromechanicalMode`).
- **Rating**: `S_MVA`; default 1.1 × the largest OPF limit (`Pmax`, `|Qmax|`, `|Qmin|`), else 100 MVA. `opf_info` has no `mBase` (refused with a message).
- **Operating point**: `operating_point` (`P_MW`, `Q_MVAr`, `V_pu`, `angle_deg`). `opf_info` has no `Pg` and no `Qg` (refused with a message). After an OPF the solved P, Q, V and θ are written back to the machine. Field voltage, Vref and Pref follow from the equilibrium.
- **Analyses**: `y_matrix` (dq admittance), `eigen_analysis` (states `psi_d` … `omega_r`, `delta`, then `exc_…`, `gov_…`, `pss_…`), DQsym (current injection with a subtransient Norton conductance), `snapshot_time`, and `stability_assessment` as a device. In the OPF it is a `genAC` row as before (`voltage` = LL RMS set-point → $`V_g`$).

```cpp
SgMachineData m; m.S = 100e6; m.V_ll = 13.8e3; m.f = 50;      // other fields: typical salient-pole data
SgExciterData ex; ex.type = "st1a";
SgGovernorData gov; gov.type = "tgov1";
SgPssData pss; pss.type = "pss1a";                              // optional (default "none")
SgOperatingPoint op; op.P = 80e6; op.Q = 10e6; op.Vm = 13.8e3 * std::sqrt(2.0 / 3.0);
Generator* g = new Generator("G1", "AC1", 13.8e3, m, ex, gov, op, pss);
```

JSON (`src/examples/json/generator.json`, `dqsym_sg_smib.json`):

```json
{ "id": "G1", "type": "generator", "location": "AC1", "pins": 3, "voltage": 13800,
  "machine": { "S_MVA": 100, "V_kV": 13.8, "f_Hz": 50, "Xd": 1.014, "Xd_p": 0.314, "Xd_pp": 0.28,
               "Xq": 0.77, "Xq_pp": 0.375, "Td0_p": 6.55, "Td0_pp": 0.039, "Tq0_pp": 0.071, "H": 3.117 },
  "exciter":  { "type": "st1a", "KA": 200, "TA": 0.02, "TB": 10, "TC": 1 },
  "governor": { "type": "tgov1", "R": 0.05, "T1": 0.5, "T2": 3, "T3": 10 },
  "pss":      { "type": "pss1a", "Ks": 10, "Tw": 10, "T1": 0.15, "T2": 0.03, "T3": 0.15, "T4": 0.03 },
  "operating_point": { "P_MW": 80, "Q_MVAr": 10 },
  "connected_bus": { "bus_id": "bus1", "terminal": 1 } }
```

The legacy C++ constructor `Generator(id, location, 3, V, values)` (used by the OPF examples) builds the same machine with default data at rated voltage `V`; `values` is ignored.

### Load / LoadPQ

```cpp
Load("LOAD1", "AC1", 3, { R, L, C });     // balanced per-phase RLC parameters
LoadPQ("LOAD1", "AC1", 3, { P, Q });      // specified power in W / var
LoadPQ("LDC", "DC1", 2, { P, 0, V0 });    // DC constant-power load between the poles (V0 optional)
```

An AC `LoadPQ` is a demand of the OPF only. On a DC network it is a constant-power load with a circuit model:
small-signal conductance $`-P/V_0^2`$ in the stability studies, Norton model $`g\,v + 2P/V_0`$ in DQsym, with $`V_0`$
from the OPF (see [§7.5](07-analysis-workflows.md#shared-parameters-and-model-representations)).

For the conversion of RLC parameters to fixed OPF demands at the base voltage and nominal frequency, and the W/var-to-MW/Mvar conversion for `LoadPQ`, see [Shared parameters and model representations](07-analysis-workflows.md#shared-parameters-and-model-representations) in §7.5.

---

## 6.3 Transformers

All transformers take a **pin count** (phases per winding) and a **values vector**.

### Real transformer (`Transformer_real`)

Six values: `[R_p, L_p, R_s, L_s, turns_ratio, phase_shift_rad]`

Optional magnetizing branch (paper $`Y_m`$): eight values
`[R_p, L_p, R_s, L_s, R_m, L_m, turns_ratio, phase_shift_rad]`.
`phase_shift_rad` is $`\varphi`$ in $`V_P/V_S = k = a\exp(j\varphi)`$. The ideal stage is power invariant,
$`i_P' = -i_S/k^*`$: $`Y_{11}`$ and $`Y_{22}`$ contain $`|k|^2 = a^2`$, $`Y_{12} = -k/D`$ and $`Y_{21} = -k^*/D`$.

With three pins the shift is made by the windings, as in a phase-shifting transformer: the ideal stage is
$`e_P = a\,M\,e_S`$, $`i_S = -a\,M^T i_P'`$ with the real matrix

$$M = \cos\varphi\, I + \sin\varphi\, K + \frac{1-\cos\varphi}{3}\, J, \qquad
K = \frac{1}{\sqrt3}\begin{bmatrix} 0 & -1 & 1\\ 1 & 0 & -1\\ -1 & 1 & 0 \end{bmatrix},$$

the rotation by $`\varphi`$ about the zero-sequence axis ($`J`$: all ones). $`M`$ is orthogonal, so the stage is
lossless; the positive sequence sees $`a\,e^{j\varphi}`$ (the two-port above), the negative sequence
$`a\,e^{-j\varphi}`$ and the zero sequence $`a`$. The 6 × 6 admittance, $`Y_{12} = -a\,M/D`$ and
$`Y_{21} = Y_{12}^T`$, is reciprocal, and the state-space model and DQsym use the same $`M`$, so a phase shift is
represented in every study; the OPF branch carries it as its angle (below). Before Dec 2026 every phase had the
complex ratio (the same positive sequence, $`+\varphi`$ also for the negative and zero sequence) and there was no
time-domain model. One pin alone keeps the complex ratio and has no time-domain model.

```cpp
Transformer_real("T1", "AC1", 3, { 1.0, 0.04, 1.0, 0.04, 1.0, 0.0 });
```

Topology variants from the Y-Y base via $`T_v`$, $`T_i`$:
`TransformerYY_real`, `TransformerYDelta_real`, `TransformerDeltaY_real`,
`TransformerDeltaDelta_real`.

A star winding is grounded by default. `setFloatingNeutral(primary, secondary)` (JSON `"neutral_primary"`,
`"neutral_secondary"`: `"floating"`) leaves its neutral ungrounded: no zero-sequence current flows in that winding.
The neutral node is Kron-reduced, $`Y \leftarrow Y - (Y u)(u^T Y)/(u^T Y u)`$ with $`u = 1`$ on the winding's pins; when
the other winding is a delta or floats too this equals $`Y \leftarrow P\,Y\,P`$ with $`P = I - \tfrac{1}{3}J`$ on the
floating winding(s). The state-space model applies the same constraint (for Y-Y with one grounded neutral, the
neutral voltage is eliminated and one state removed).

The OPF branch of a three-phase transformer is its positive-sequence two-port, so all winding connections of the
same data give the same series impedance; the phase shift (`phase_shift` and the vector group of a delta winding,
+30° for Y–Δ and −30° for Δ–Y as primary against secondary) is the branch angle (column `angle`, in degrees, with
the ratio at the from side as in MATPOWER) and is repeated in radians as the informational `shift`.
The ratio $`t = \sqrt{\mathrm{Re}(Y_{22}/Y_{11})}`$ enters the OPF as a fixed (not optimized) ratio at the primary
(from) side of the MATPOWER branch model (column `ratio`); with one AC voltage base for both buses this is
the transformer's own two-port without the magnetizing shunt. `opf_info` has no `ratio` and no `angle` (both are
refused with a message): they are those of the windings. A transformer between two voltage levels needs the voltage
base of each level on its buses (bus `opf_info.baseKV` in kV, see [OPF data from the network](07-analysis-workflows.md)):
the series impedance is then in per unit of the secondary base and the column `ratio` is
$`t\,V_{b,\mathrm{secondary}}/V_{b,\mathrm{primary}}`$, 1 at the rated ratio. Warned once per transformer: a per-unit
ratio outside 0.5 to 2, which joins two voltage levels on one voltage base.

### Classic transformer (`Transformer_classic` and variants)

Five values: `[R_p, L_p, R_s, L_s, M]`

The ratio is that of the windings, $`t = \sqrt{L_p/L_s}`$ for equal per-unit resistances: a transformer with ratio t at
the primary, leakage $`L_k`$ and magnetizing inductance $`L_m`$ referred to the secondary is
$`[t^2 R,\; t^2 (L_m + L_k/2),\; R,\; L_m + L_k/2,\; t L_m]`$. The OPF reads t from this two-port.

Topology variants: `TransformerYY`, `TransformerDeltaY`, `TransformerYDelta`, `TransformerDeltaDelta`.

See `src/examples/example_transformer.cpp` for wiring comparisons.

---

## 6.4 Transmission lines

### Overhead line (`Overhead_Line`)

Requires bundle geometry, conductor data, and ground-wire parameters. See `example_OHL.cpp`.

Key inputs: line length in metres (JSON may use `length_km` × 1000), earth `(μ_r, ε_r, ρ)`, conductor organization (flat, vertical, delta, …), `rc` / `Rdc` / `dsag` / `dsb`, optional shunt conductance `gc` (S/m per conductor, default 1e-11), ground-wire count and `mu_g`.

### Cable (`Cable`)

Multi-layer underground/aerial cable with conductors and insulators per layer. See `example_cable.cpp`.

### Transmission line (lumped)

`TransmissionLine` — lumped-parameter line model for simpler cases.

### Pi line

`PiLine` (`pi_line`), a child class of `TransmissionLine` with the same data (R′, L′, G′, C′ per unit length and the length $`l`$): one nominal pi section,

```math
Y_{11} = Y_{22} = \frac{1}{Z} + \frac{Y}{2}, \qquad Y_{12} = Y_{21} = -\frac{1}{Z}, \qquad Z = (R' + sL')\,l, \quad Y = (G' + sC')\,l .
```

The admittance is rational, so every study uses the same model:

| Study | Model |
|---|---|
| OPF | branch r, x and $`b = \omega_0 C' l\, Z_b`$ read from the element (no `b` in `opf_info`) |
| Frequency scans, Nyquist count | $`Y(s)`$ above |
| DQsym, state space | series inductor currents and the end capacitor voltages. A node has one capacitor state: the end capacitances of all pi lines at a bus, a `capacitor` to ground there and the terminal capacitors of plants (PV, WT) are carried by one capacitor with their sum |

A branch given in per unit (r, x, b on $`Z_b`$, as in a MATPOWER case) is a pi line of length 1 with the totals: `"values": [r Zb, x Zb / omega_0, 0, b / (omega_0 Zb), 1]`. The network importers write lines with charging this way. C′ = 0 leaves the series branch only. An out-of-service pi line takes its charging with it. The ladder and wideband keys of the other line types do not apply.

### Lines in the time domain (DQsym)

For DQsym, the three distributed line types (`transmission_line`, `cable`, `overhead_line`) use a lumped T-section ladder built from their own per-unit-length Z′(jω), Y′(jω) at `fit_frequency` (default 50 Hz): series R′d, L′d (half sections at both ends) and shunt G′d, C′d at the inner nodes, with `sections` sections of length d (default automatic: d ≤ λ/10 at 2 kHz). The frequency-domain Y-matrix stays the exact distributed model. Because R′(ω), L′(ω) are frozen, the ladder is accurate near the fit frequency; the wideband model below follows the frequency dependence.


**Wideband model (`cable`, `overhead_line`).** `"line_model": "wideband"` replaces the frozen series branch by a fit of the line's own frequency-dependent $`Z'(j\omega)`$ (skin effect, earth return):

```math
Z'(s) = R_0 + sL_\infty + \sum_{m=1}^{M} \frac{sR_m}{s + p_m}, \qquad p_m > 0,\; R_0, R_m \succeq 0,\; L_\infty \succ 0 .
```

Each term is a resistance $`R_m`$ in parallel with an inductance $`R_m/p_m`$, so the model is passive by construction. The poles are fixed and logarithmically spaced over 0.1 Hz to `wideband_max_frequency` (default 10 kHz; `wideband_poles`, default one per decade, at least 3); the non-negative coefficients come from a non-negative least-squares fit in the modal domain of $`L'`$ at `fit_frequency` (constant real transformation $`T`$, $`R_m = T\,\mathrm{diag}(r_m)\,T^{\mathsf T}`$). Each series branch gets $`M`$ extra state vectors $`w_m`$ (the currents of the inductors), $`\dot w_m = p_m (i - w_m)`$. The shunt branch ($`G'`$, $`C'`$) stays as in the ladder, and the number of sections follows from $`L_\infty`$. The log prints the fit error:

```
[line] cable: wideband series impedance, 5 poles over 0.1 Hz - 5000 Hz, max fit error 2.77 %, 11 sections
```

`dc_resistance_scale` (default 1, range 0.5–2) multiplies $`R_0`$ of the fit, the DC resistance. The fit pins $`R_0`$ to the geometric DC resistance of the conductors; PSCAD's frequency-dependent cable model with DC correction gives a lower one (CIGRE B4 cable: loop resistance 4.347 Ω against 4.441 Ω, ratio 0.979), which the B4 cases set.

**Travelling-wave fronts (`front_damping`).** A lumped ladder overshoots at a steep wavefront (about 25 % of the step, for any number of sections; only the ringing gets faster). With `"front_damping": γ` (wideband model, off by default) the fraction γ of each section's $`L_\infty`$ gets a parallel resistance with its corner at the section cut-off $`\omega_c = 2v/d`$ (one more term $`sR_d/(s+\omega_c)`$, $`R_d = \gamma\omega_c L_\infty`$, with $`L_\infty`$ reduced to $`(1-\gamma)L_\infty`$). The inductance below the cut-off is unchanged; the added resistance grows as $`\gamma L_\infty\omega^2/\omega_c`$, so use it with enough sections (it halves when the sections double). For switching transients: `"front_damping": 0.1` with sections of about 2.5 km for an overhead line. In `pscad_lines` T1 (200 km line energised at the voltage peak) the far-end peak is then 636 kV against PSCAD's 635 kV (757 kV without, 40 sections).

Port admittance against the exact distributed line (examples `cable.json`, `ohl.json`; test `PortStateSpace.WidebandLineFollowsFrequencyDependence`):

| f (Hz) | cable: ladder | cable: wideband | OHL: ladder | OHL: wideband |
|---:|---:|---:|---:|---:|
| 1 | 80 % | 1.4 % | 38 % | 0.1 % |
| 5 | 50 % | 2.7 % | 25 % | 0.1 % |
| 50 | 0.002 % | 2.3 % | 0.002 % | 0.8 % |
| 200 | 32 % | 1.8 % | 5.5 % | 0.5 % |
| 500 | 59 % | 0.9 % | 23 % | 0.6 % |

The ladder is exact only at its fit frequency; the wideband model stays within a few percent over the band. `transmission_line` has constant R′, L′ and always uses the plain ladder. In C++: `LadderLine::setLineModel(true, fmaxHz, poles)`. In the GUI: *line model* in the Properties tab.

---

## 6.5 Switches

```cpp
Switch("SW1", "AC1", pins, parameters);
```

Used primarily in **DQsym** time-domain studies for breaker opening/closing sequences. In the
frequency-domain model (`y_matrix`, stability studies) a closed phase is a resistance of
`Switch::kOnResistance` = 10⁻⁴ Ω between the terminals and an open phase has no admittance; in the OPF a
closed switch is a branch of 10⁻⁴ pu and an open switch is left out. JSON: `"closed": true/false` or
`"state": [true, true, false]` per phase.

---

## 6.6 Modular multilevel converter (MMC)

The most detailed converter model. It has three groups of values: the converter (physical and operating-point values), the control loops, and optional measurement filters. In JSON they are named blocks, like the generator (`machine`, `exciter`, …):

```json
{ "id": "MMC1", "type": "mmc", "location": "AC1_DC1",
  "converter": { "omega_0": 314.159, "P_nom": 1e8, "Q_nom": 0, "theta_nom": 0, "V_ac": 1e5, "P_dc": 1e8,
                 "V_dc": 2.4e5, "L_arm": 0.05, "R_arm": 1.07, "C_arm": 0.01, "N_sm": 400,
                 "L_reactor": 0.06, "R_reactor": 0.535, "t_delay": 1.5e-4 },
  "controllers": { "active_power": { "kp": 6.67e-7, "ki": 3.33e-4, "ref": 1e8 },
                   "energy": { "kp": 120, "ki": 400 },
                   "zcc": { "kp": 19.93, "ki": 4500, "ref": 166.67 },
                   "occ": { "kp": 117.93, "ki": 85000, "ref": [666.67, 0] },
                   "ccc": { "kp": 19.93, "ki": 4500 } },
  "filters": { "dc_voltage": { "zeta": 0.7, "omega_n": 1257 } } }
```

Every value may be a parameter name instead of a number ([`mmc_named_params.json`](../../src/examples/json/mmc_named_params.json)). In C++ the constructor takes the same values as three vectors, `MMC(id, location, converter_params, controller_params[, filter_params])`, packed as described below.

### Converter values (`converter`)

| Index | Name | Quantity | Unit | Description |
|-------|------|----------|------|-------------|
| 0 | `omega_0` | ω | rad/s | Nominal angular frequency (e.g. 2π·50) |
| 1 | `P_nom` | P | W | Active power setpoint (**machine sign**: `>0` = export to AC) |
| 2 | `Q_nom` | Q | var | Reactive power setpoint (same dq convention as dynamics) |
| 3 | `theta_nom` | θ | rad | AC voltage angle |
| 4 | `V_ac` | V_m | V | AC phase-voltage peak magnitude |
| 5 | `P_dc` | P_dc | W | DC power (**machine sign**: `>0` = import from DC; same sign as `P` when lossless). With `dc_voltage` control the operating point takes the DC current from it (I_dc = P_dc/V_dc), so enter the power at the DC terminals (AC power plus losses), not the AC power |
| 6 | `V_dc` | V_dc | V | DC voltage |
| 7 | `L_arm` | L_arm | H | Arm inductance |
| 8 | `R_arm` | R_arm | Ω | Arm resistance |
| 9 | `C_arm` | C_arm | F | Submodule capacitance (one arm stores as C_arm / N; all analyses, DQsym included) |
| 10 | `N_sm` | N | — | Submodule count |
| 11 | `L_reactor` | L_reactor | H | Interface reactor inductance |
| 12 | `R_reactor` | R_reactor | Ω | Interface reactor resistance |
| 13 | `t_delay` | t_delay | s | Control delay (Padé) on the modulation indices, the third harmonic included, in the dq model (`y_matrix`, eigenvalues, HSS); DQsym applies it only with `control_options.dqsym_modulation_delay` |
| 14 | `pade_order` | — | — | Optional Padé order of the delay |

The index is the position in the C++ `converter_params` vector.

### Control loops (`controllers`)

Loops: `pll`, `dc_voltage`, `active_power`, `ac_voltage`, `reactive_power`, `energy`, `zcc`, `occ`, `ccc`, `droop`, `gfm`.

- Each loop is `{ "type": "PI" | "P" (default PI), "kp", "ki", "ref" }`; a P loop has no `ki`. A loop that is absent (or `false`) is off.
- `ref` is a number, or a list for the two-channel loops `occ` and `ccc` (d, q) and for `gfm` (4 values). It defaults to 0.
- `dc_voltage` treats v_dc as the DC port voltage and keeps the submodule energy in the plant states; the outer loop is one PI integrator, `{ "kp", "ki", "ref": V_dc }`.
- `gfm`: `{ "kp": Kdroop_P, "ki": Kdroop_Q, "ref": [Tf_P, Tf_Q, R_virt, L_virt] }`. Switch off `pll`, the outer `active_power` / `reactive_power` / `ac_voltage` / `dc_voltage` loops and `occ` when using GFM (GFM sets the converter voltage directly).
- The references are the loops' own `ref` values; `P_nom`, `Q_nom`, `V_ac`, `V_dc` and `P_dc` seed the equilibrium solve. A `ref` that differs from its operating-point value by more than 0.1 % (of the converter power for `P` and `Q`) gives a `[WARN]` (the equilibrium is solved with the `ref`). After an OPF both are set from the OPF result.
- `occ` and `ccc` work in the control frame (the PLL frame with `pll`). On an axis without an outer loop the `occ` reference is constant in that frame (before Dec 2026 a fixed `occ` reference was turned with the PLL angle, i.e. held in the grid frame).
- `ac_voltage` regulates the measured voltage magnitude $`\lvert v\rvert = \sqrt{v_d^2 + v_q^2}`$ of the voltage after the `ac_voltage_dq` filter (one reference, `V_ac`; in the equilibrium the reactive power is held at `Q_nom`). The `ac_voltage` filter does not act on this loop (see the filters below). `active_power`, `dc_voltage`, `reactive_power` and `ac_voltage` set the `occ` references and need `occ`.
- `droop`: `{ "type": "P", "kp": k, "ref": V_dc,ref }`, the P–$`V_{dc}`$ droop, $`P = P^* + k\,(V_{dc} - V_{dc}^{ref})`$ in machine sign; `kp` in W/V (> 0), `ref` in V (`0` = the operating-point `V_dc`). It is another name for `control_options.dc_droop_W_per_V` and `dc_droop_ref_V` (the same model; no states of its own); giving both with different values is an error. With the `active_power` loop (and `occ`) the droop shifts the reference of that loop, which then regulates the measured power to the law. Without `active_power` it is a direct droop: the law sets the d-axis current reference itself, $`i_d^{ref} = \tfrac23\,P/V_m`$ with the operating-point voltage $`V_m`$, with no power controller in between; this needs `occ` and `pll`, the delivered power follows the law only as far as the terminal voltage stays at $`V_m`$, and the current-reference limits of `control_options` do not act on that axis. Not with `dc_voltage` or `gfm`. The OPF enters a droop station (this controller or the option) as DC droop control (`type_dc` 3, with `droop`, `Pdcset`, `Vdcset` from the law; `opf_info` overrides them); its row is the tangent of the law at $`V_{dc}^{ref}`$, off by $`k\,(V_{dc}-V_{dc}^{ref})^2/(2V_{dc}^{ref})`$ (chapter 7).
- `zcc` without `energy` fixes the DC current; with the active power also fixed (an `active_power` loop without the DC droop, or a fixed `occ` d reference) nothing covers the converter losses and there is no equilibrium. Such a case is accepted, but when its equilibrium solve fails the error says so; add the `energy` loop or free one of the two references (e.g. `dc_voltage` control).
- Without `occ` and `gfm` the MMC has no current control: its AC arm-voltage reference is the constant $`V + Z I`$ of the operating point (grid frame) in the equilibrium, the linearisation and DQsym alike, and the DC insertion index is 1 without `zcc`. Such a station does not deliver `P_nom` and `Q_nom` exactly; Harmony prints a `[WARN]`. (Before Dec 2026 these were three different models.)
- An arm inserts between none and all of its submodules, $`n = \tfrac12(m_\Sigma \mp m_\Delta)`$ in $`[0, 1]`$; with $`V_m`$ the peak phase voltage the AC modulation index is $`m = 2 V_m / V_{dc}`$ (more exactly $`2\lvert v_M\rvert/V_{dc}`$ with the reactor drop). The averaged model solves operating points beyond that, but no converter can hold them: Harmony prints a `[WARN]` once per MMC when the frequency-domain operating point or a DQsym steady-state start needs it, and DQsym clips the insertion indices in every run (chapter 7). Give such a station a higher `V_dc` or a lower valve-side `V_ac` (transformer ratio).

See `example_MMC.cpp` and `example_stability_check.cpp` for tuned sets.

C++ `controller_params` packs the loops in the order above: `0` for a loop that is off; otherwise `1, type (0 PI, 1 P), Kp, [Ki], n_ref, ref_1 … ref_n`. Example, DC-voltage loop: `1, 0, Kp, Ki, 1, Vdc`. A missing trailing `gfm` slot is off.

### Measurement filters (`filters`)

Filters: `ac_voltage_dq`, `ac_voltage`, `active_power`, `reactive_power`, `dc_voltage`; each is `{ "T", "zeta", "omega_n" }` (absent = off; missing values are 0).

- `ac_voltage_dq` is always first order, 1/(sT + 1). It filters the measured $`v_d`$, $`v_q`$ used by the control loops, including the `ac_voltage` loop.
- `ac_voltage` filters a separate voltage magnitude $`\lvert v\rvert`$, used only as the divisor of the outer-loop outputs with `control_options.outer_voltage_base_V` (the $`V_b/\lvert v\rvert`$ factor) and, when that option is 0, as the base voltage of the DC-voltage limiter. It does not act on the `ac_voltage` loop.
- The others are second order, ω_n²/(s² + 2ζω_n s + ω_n²) with `omega_n` in rad/s, or first order 1/(sT + 1) when `omega_n` is 0 and `T` > 0.
- `dc_voltage` filters the DC voltage the controllers read and the per-unit base of the modulation. Without a DC current controller (`zcc`) the DC insertion index is constant (each arm inserts half its capacitor sum). Fix, Nov 2026: the dq model formed it as the unfiltered over the filtered DC voltage, which gave the DC port a negative conductance above about 200 Hz (1 kHz: $`-134^\circ`$ instead of $`-90^\circ`$ for a 2 kHz filter) and undamped DC-network resonances in AC/DC scans; found with a PSCAD DC-port scan (`benchmarking/PSCAD/pscad_mmc_gfl`). DQsym was not affected.

C++ `filter_params`: one slot per filter in the order above, `0` (off) or `1, T, ζ, ω_n`.

### Old cases (numeric vectors)

Harmony no longer reads `converter_params`, `controller_params`, `filter_params` or `plant_params` from JSON; such a case stops with a message. `python tools/convert_named_blocks.py case.json` (or `--all folder`) rewrites a case in the named form with the same model; only the blocks change in the file. In Python, `harmony.named_blocks.to_named(component)` converts one component and `to_vectors(component)` gives the C++ vectors.

### Two-level VSC (`2lc`)

The two-level converter has the block `converter` with `omega_0`, `P_nom`, `Q_nom`, `theta_nom`, `V_ac`, `P_dc`, `V_dc`, `L_reactor`, `R_reactor`, `t_delay` and optional `pade_order` (the C++ vector in this order), and `controllers` as for the MMC without the arm loops (`energy`, `zcc`, `ccc`, `droop`); `gfm` has its own form (extras below). `controllers` is required (at least `occ`); a case without it stops with a message. See `2lc.json` and `example_2LC.cpp`.

The modulation index of the operating point is $`m = 2\lvert v_M\rvert / V_{dc}`$, with $`v_M`$ the peak phase voltage of the converter. The averaged model has no modulation scheme and no limit: it solves operating points with $`m > 1`$ and does not clip the converter voltage in a DQsym run. Harmony prints a `[WARN]` once per converter when the frequency-domain operating point or a DQsym steady-state start needs $`m > 1`$ (the linear range of a sinusoidal reference; up to $`2/\sqrt3 = 1.155`$ the point needs a third harmonic or space-vector modulation, above that no converter holds it). Give such a converter a higher `V_dc` or a lower AC voltage.

**Extras (optional, off when absent).** They model an LCL-filtered inverter such as the EPRI generic PV inverter; `2lc_lcl.json` and `example_2LC_LCL.cpp` use all of them, and `benchmarking/PSCAD/pscad_2lc_gfl` compares them with PSCAD.

| Block | Name | Meaning |
|---|---|---|
| `converter` | `C_f`, `L_f2`, `R_f2` | LCL filter: `C_f` (F) between the reactor (`L_reactor`, `R_reactor` = converter side) and the grid-side inductor `L_f2` (H), `R_f2` (Ω). `C_f` and `L_f2` go together. |
| `converter` | `R_damp`, `L_damp`, `C_damp` | Damping branch from the terminal to ground (star): `C_damp` (F) in series with `R_damp` (Ω) ∥ `L_damp` (H). Any of the three may be 0 (absent); `C_damp` needs `R_damp` or `L_damp`. |
| `controllers` | `frequency_droop` | `{ "type": "P", "kp": k, "ref": Δω₀ }`: P–f droop on the PLL frequency, the active-power loop regulates $`P_{ref} - k(\Delta\omega - \Delta\omega_0)`$; `kp` in W per rad/s. At the operating point ($`\Delta\omega = 0`$) the converter delivers `P_nom`: the OPF and the LCL equilibrium set $`P_{ref} = P_{nom} - k\,\Delta\omega_0`$ (without them give that value as the `active_power` `ref`); a DQsym `P` event is the power at $`\Delta\omega = 0`$. Needs `pll` and `active_power`. |
| `controllers` | `cf_compensation` | `true`: the steady capacitor current $`\omega_0 C_f J v`$ (from the feed-forward voltage) is added to the current references. Needs the LCL. |
| `controllers` | `voltage_droop` | `{ "type": "P", "kp": k, "ref": Q₀ }`: Q–V droop inside the AC-voltage loop, which regulates $`V - k(Q_0 - Q)`$ to its reference (EPRI PLL-based GFM: $`V_{err} = V_{ref} - \lvert V\rvert + (Q_{ref} - Q)/d_v`$, $`k = V_{base}/(S_{base} d_v)`$); `kp` in V per var. Needs `ac_voltage`. |
| `controllers` | `gfm` | `{ "kp": k_f, "ki": k_v, "ref": [type, T_r, tau_f, damping, k2, tau_v] }`: voltage-source grid forming after the EPRI generic model, `type` 1 droop, 2 VSM, 3 dVOC. $`k_f`$ is the P–f droop in rad/s per W and $`k_v`$ the Q–V droop in V per var; $`T_r`$ the lag of the measured P and Q. Droop: $`\dot\theta = k_f(P_{ref}-P_f)`$, $`E = V_{nom} + k_v(Q_{ref}-Q_f)`$. VSM: $`\tau_f\,\dot{\Delta\omega} = -\Delta\omega + k_f(P_{ref}-P_f) + k_d\,\Delta\omega_{PLL}`$ with $`\tau_f = m_f/d_f`$; the `damping` $`k_d`$ needs `pll`, which is then only a frequency sensor. dVOC: $`\dot\theta = k_f(P_{ref}-P_f)/e^2`$, $`\tau_v\dot E = k_v(Q_{ref}-Q_f)/e + k_2(1-e^2)E`$, $`e = E/V_{nom}`$. `ac_voltage` gives the PI (A per V) of the d and q voltage loops, which hold $`(E, 0)`$ at the control point ($`C_f`$ with the LCL); `occ` is the current loop. $`P_{ref}`$, $`Q_{ref}`$ and $`V_{nom}`$ are the operating point; DQsym events `P`, `Q`, `V` change them. The `pll_voltage` filter acts on the $`v_q`$ of the sensor PLL. Not allowed with `active_power`, `reactive_power`, `dc_voltage`, `frequency_droop` or `voltage_droop`. Not yet compared with PSCAD. | off |
| `filters` | `pll_voltage`, `ff_voltage`, `power_meter`, `voltage_meter` | Measurement filters on the PLL $`v_q`$, the feed-forward voltage ($`v_d`$, $`v_q`$), the measured P and Q, and the $`v_d`$ of the `ac_voltage` loop. Each `{ "shape": "low_pass", "T": s }` (first order), `{ "shape": "low_pass", "f": Hz, "zeta": ζ }` (second order) or `{ "shape": "butterworth3", "f": Hz }` (third-order Butterworth). Unity DC gain; they act in the PLL frame. |

With the LCL the controls measure at `C_f`: PLL, feed-forward and voltage loop use $`v_{C_f}`$, P and Q use $`v_{C_f}`$ and the grid-side current, and the current loop uses the reactor current. `P_nom`, `Q_nom`, `V_ac`, `theta_nom` stay the terminal values (power flow); the equilibrium sets the outer-loop references to the measured values at `C_f` (a given `ref` that is not the terminal operating point is then not used, with a `[WARN]`). The ports of Y are the terminal (grid side of `L_f2`, after the damping branch). State order: control states, Padé delay, then $`v_{C_f}`$, $`i_{L_{f2}}`$, $`v_{C_d}`$, $`i_{L_d}`$, the filter states and the reactor current last. The OPF row uses $`R_{\mathrm{reactor}}+R_{f2}`$ and $`L_{\mathrm{reactor}}+L_{f2}`$.

### Control options (JSON `control_options`)

Optional; the defaults reproduce the original model.

| Key | Default | Meaning |
|---|---|---|
| `decoupling_frequency` | `"pll"` | AC current-loop (OCC) and circulating-current (CCC) decoupling at $`\omega_0+\Delta\omega_{\mathrm{PLL}}`$ (`"pll"`, Neptune eq. 61/63) or at $`\omega_0`$ (`"nominal"`) |
| `decoupling_reactance_ohm` | $`\omega_0 L_{eq}`$ | OCC decoupling reactance at $`\omega_0`$, e.g. to include a transformer reactance that the controller compensates |
| `ccc_decoupling` | `true` | $`2\omega L_{arm}`$ term in the CCC |
| `id_ref_max_A`, `iq_ref_max_A` | `0` (none) | limits on the outer-loop current references $`i_d^{\Delta*}`$, $`i_q^{\Delta*}`$; the integrator of a limited axis stops (conditional integration) |
| `i_ref_max_A` | `0` (none) | vector limit on $`\lvert i^{\Delta*}\rvert`$ |
| `i_ref_priority` | `"proportional"` | how `i_ref_max_A` is shared: `"proportional"` scales both references; `"d"` gives d priority, $`\lvert i_d^{\Delta*}\rvert \le I_{max}`$ and $`\lvert i_q^{\Delta*}\rvert \le \sqrt{I_{max}^2 - i_d^{\Delta*2}}`$ (PSCAD VSCControl1 `ILimPriority` 1); a limited axis stops its integrator |
| `freeze_above_A` | `0` (off) | freeze both outer integrators while the requested $`\lvert i^{\Delta*}\rvert`$ exceeds this value (PSCAD VSC control style) |
| `outer_voltage_base_V` | `0` (off) | $`>0`$: the P and Q loop outputs are multiplied by $`V_b/\lvert v\rvert`$, with $`\lvert v\rvert`$ after the `ac_voltage` filter, so $`i_d^{\Delta*}=\mathrm{PI}_P/\lvert v\rvert`$ (CIGRE B4) |
| `measurement_filter_Hz` | `0` (off) | $`>0`$: second-order low-pass on the measured AC voltage and current, applied to the abc signals (written in the rotating frame, 8 extra states); PLL, feed-forward, P, Q, $`\lvert v\rvert`$ and the current feedback use the filtered signals, GFL only |
| `measurement_filter_zeta` | `0.7` | damping of the measurement filter |
| `modulation_gain` | `1` | gain $`K_m`$ from the AC current-controller output (including feed-forward and decoupling) to the arm voltage reference (CIGRE B4) |
| `third_harmonic` | `0` (off) | $`>0`$: zero-sequence third harmonic subtracted from the arm voltage reference, $`-k\,\lvert v^*\rvert\cos 3(\omega t-\varphi)`$ with $`\varphi`$ the angle of the reference (CIGRE B4: 0.15). It changes the third-harmonic arm ripple, not the AC or DC currents. In DQsym it needs $`n_{keep}\ge 4`$ (before Nov 2026 DQsym left it out) |
| `dc_droop_W_per_V` | `0` (off) | $`>0`$: P–$`V_{dc}`$ droop $`k`$ on the active-power loop, which regulates $`P^*-k\,(V_{dc}^{ref}-V_{dc})`$ in machine sign; $`P^*`$ is set so that the operating point is kept. CIGRE B4 DCS2: $`k = k_d\,S_{rated}/V_{dc,base}`$ |
| `dc_droop_ref_V` | `0` | $`V_{dc}^{ref}`$ of the droop; `0` = the operating-point $`V_{dc}`$ |
| `dc_voltage_limiter` | none | object `{ "gain", "low_pu", "high_pu", "S_base_VA", "V_base_V" }`: P station of CIGRE B4 (KVdcLim): `gain` $`\times S_{base}\times`$ (excess of $`V_{dc}/V_{base}`$ beyond `low_pu`…`high_pu`, default 0.95…1.05) is added to the output of the P loop (a power, divided by $`\lvert v\rvert`$ like the PI output), so it acts proportionally and is not integrated |
| `island_voltage_loop` | none | object `{ "kp", "ti_s", "gain", "limit_pu", "meter_T_s", "V_base_V", "Vdc_base_V", "feedforward", "r_ohm", "x_ohm" }`: AC-voltage loop of an islanded grid-forming (V/f) station (CIGRE B4 VSCControl1, idmode 2), needs the `gfm` controller with zero droop gains. Internal voltage $`E = \tfrac{1}{2}V_{dc,base}\,(k_{ff}\,V_{dc}/V_{dc,base} + y)`$ with $`y`$ the output of a PI on $`g\,(V_{ref} - V_m)/V_{base}`$ (`kp`, `ti_s`, output and integral part limited to $`\pm`$`limit_pu`, back-calculation as `PI_AntiWindUp`). $`V_m`$ is the voltage magnitude behind the series impedance `r_ohm` + j`x_ohm` from the converter terminal (the far side of the transformer), after a first-order rms meter `meter_T_s` (default 0.02 s); $`V_{ref}`$ is its operating-point value, so the operating point is unchanged. Two controller states (meter, integral part) replace the P and Q filters of the `gfm` block. A set-point event `V` scales $`E`$ (a start-up ramp). B4 E1: `kp` 1, `ti_s` 0.1, `gain` $`\sqrt{2/3}`$, `limit_pu` 0.5, `feedforward` 0.5, bases 179.63 kV and 400 kV, the transformer 1.452 + j43.56 Ω |
| `p_ref_max_W` | `0` (none) | limit of the P set-point after the droop sum (B4: 1.2 pu) |
| `modulation_max` | `0` (off) | limit on the magnitude of the AC modulation $`2\lvert v_M\rvert/V_{dc,meas}`$ before the arm clamp (B4: 1.5, the hardlimit after $`\lvert v_{1,ref}\rvert/E_{dc}`$); reached only while the measured DC voltage is low (cold start) |
| `occ_pi_max_V` | `0` (off) | limit on the PI part of each AC current-loop output, before feed-forward and decoupling (B4: `vd1max` 1.1 pu of the valve-side peak voltage); without `occ_aw_gain_S` the integrator stops while limited |
| `occ_aw_gain_S` | `0` | with `occ_pi_max_V`: PSCAD's back-calculation (`VSC_MMC_Lib:PI_AntiWindUp`), integrator input $`e + g\,(y - u)`$ with $`y`$ the limited and $`u`$ the unlimited PI part, $`g = K_{aw}/Z_{base}`$ (B4: $`K_{aw}`$ 1, $`Z_{base} = V_{base}/I_{base}`$), and the integral part limited to $`\pm`$`occ_pi_max_V` |
| `outer_aw_kaw` | `0` (off) | back-calculation of the outer loops (P, DC voltage, Q) as PSCAD's `PI_AntiWindUp`: integrator input $`e + K_{aw}(y - u)`$ with $`y`$ the limited and $`u`$ the unlimited output, integral part limited as the output; needs `outer_pi_max_A` and `outer_i_base_A` (and `outer_voltage_base_V` for the power loops). Off, the outer integrators stop while the current limit holds the reference (the earlier behaviour). B4: 1 |
| `outer_pi_max_A` | `0` | with `outer_aw_kaw`: output limit of the P and DC-voltage loops as a current (B4: $`I_{dref,max}`$ 1.1 pu) |
| `outer_q_pi_max_A` | `0` | with `outer_aw_kaw`: output limit of the Q loop as a current (B4: 0.5 pu) |
| `outer_i_base_A` | `0` | with `outer_aw_kaw`: current base of the per-unit error of the DC-voltage loop |
| `pll_dw_max_pu` | `0` (off) | limit on the PLL frequency deviation in pu of the nominal frequency (B4 tvekta: 0.2, i.e. 40–60 Hz); the integrator is not limited |
| `ccc_h3_on_base` | `false` | `true`: the circulating-current output and the third harmonic are normalised with the operating-point DC voltage, only the fundamental with the measured one (PSCAD MMC_PWM: $`n = \tfrac12(1 \mp (V_{ref} + V_z))`$ with $`V_{ref} = \lvert v_{1,ref}\rvert/E_{dc} - \mathrm{Ref}_3`$) |
| `ccc_all_components` | `false` | DQsym. `true`: the proportional gain of the circulating-current control acts on every circulating-current component that is not zero sequence, as a controller on the instantaneous arm currents does (PSCAD CCSC: PI on $`\tfrac12(i_{top}+i_{btm})`$ in the $`2\theta`$ frame; only its integral part is selective to the negative-sequence second harmonic). `false`: on that harmonic only, the component the dq model carries |
| `measurement_step_delay` | `false` | DQsym. `true`: the controller sees the AC voltage one solver step late, the AC current two steps and the DC voltage one step (relative to DQsym's own timing, where the controller sees the voltage and current of the step it acts on), and the measurement filters are integrated with the trapezoidal rule. This reproduces the one-step delays of an EMT program's controls at its time step (PSCAD B4: the PLL takes the filtered valve voltage of its step and acts on the next; the controller current and DC voltage are one step older still). These delays are a property of the EMT program's time step, not of the controller: they vanish as the step gets smaller, and a run with them depends on `dt`. Use the option only to reproduce an EMT run at that program's step, with `dt` set to it; leave it off otherwise. It matters where a fast loop is close to its limit, e.g. a cold start with the PLL held on the voltage angle (PSCAD's DCS1 start-up: A1's Q dip −0.117 pu at 10 µs, −0.033 pu at 2.5 µs) |
| `instantaneous_measurement` | `true` | DQsym. `true`: the controller measures the instantaneous voltage and current in its frame, the fundamental plus the harmonics the run keeps and the negative sequence (a $`2\omega`$ ripple), as a controller on sampled signals does. `false`: the positive-sequence fundamental phasor alone; the current loop then does not see the negative sequence and the station has its arm impedance in the negative sequence (CIGRE B4 station behind an unbalanced grid: 8 Ω instead of 43 Ω at 50 Hz). The 5th and 7th harmonic of saturated arms need `n_keep` $`\ge 7`$ |
| `dqsym_modulation_delay` | `false` | DQsym, MMC with `t_delay` > 0. `true`: the modulation passes through the Padé delay of the dq model (the same states and output, applied to the five modulation indices after the division by the DC voltage; the third harmonic follows the delayed fundamental), sampled at the start of each step; `modulation_max` and the insertion-index clip act on the delayed modulation. `false`: the delay states are integrated but DQsym modulates with the undelayed references, so its loops lack `t_delay` compared with `y_matrix` and the eigenvalues. Without `zcc` the DC modulation stays 1; the extra terms of `ccc_all_components` are not delayed (the dq model has no such terms) |
| `ac_zero_sequence` | `false` | DQsym only. `false`: the zero-sequence part of the arm EMF does not drive the AC network, as with the delta or ungrounded-star valve winding of the converter transformer (CIGRE B4: Yd1) and as in the dq model, whose $`i^{\Delta}`$ has no zero sequence. `true`: it does (valve side grounded through the network). Before Nov 2026 it always did: in networks referred to the valve side with grounded sources, the common-mode third harmonic of the ripple products and of `third_harmonic` drove a zero-sequence current (with `third_harmonic` 0.15 at $`n_{keep}\ge 4`$, 150 MW at A1 of the DCS1 link) |

The limits and freezes act in time-domain runs (DQsym, `time_domain`). The equilibrium solve keeps the integrators active,
and the linearisation (`y_matrix`, eigenvalues) holds the freeze decisions at their operating-point values. A complete mapping of a
PSCAD controller with these options (the CIGRE B4 options are used in
[`benchmarking/PSCAD/pscad_mmc_gfl`](../../benchmarking/PSCAD/pscad_mmc_gfl/README.md)):

```json
"control_options": { "decoupling_frequency": "nominal", "decoupling_reactance_ohm": 45.55, "ccc_decoupling": false,
                     "id_ref_max_A": 1000, "iq_ref_max_A": 333.3, "i_ref_max_A": 1000, "freeze_above_A": 666.66 }
```

For the CIGRE B4 GFL control the additions map as follows: `outer_voltage_base_V` = the AC base voltage (peak phase),
`measurement_filter_Hz` = the measurement-filter corner (2 kHz in B4), `modulation_gain` = $`K_m`$ (with the OCC gains
divided by $`K_m`$ if the PSCAD gains are given after it). A separate filter on the feed-forward voltage (after the PLL) is the
existing `ac_voltage_dq` filter, and a normalised PLL ($`v_q/\lvert v\rvert`$) maps to `kp`, `ki` divided by $`V_{ac}`$.

### Typical workflow

For initialization from OPF, see [Mapping between OPF and converter models](07-analysis-workflows.md#mapping-between-opf-and-converter-models) in §7.5. It describes the equivalent parameters, control-mode selection, reference updates, and unit/sign/frame conversions before the equilibrium and linearization calls below.

```cpp
MMC* mmc = new MMC("MMC1", "AC1_DC1", converter_params, controller_params);
mmc->solveEquilibrium();
mmc->computeABCD();
mmc->checkStability();
mmc->compute_y_parameters(50.0);  // Hz
```

---

## 6.7 Renewable energy sources

| Class | Description | Example |
|-------|-------------|---------|
| `WT3plant` (`wt3_plant`) | Doubly-fed induction generator wind turbine (PSCAD Type 3 average model) | `example_WT3_plant.cpp`, `wt3_plant.json` |
| `WT4plant` (`wt4_plant`) | Type-4 plant with turbine, shaft, PSCAD filter, and PV / MMC loop selection | `example_WT4_plant.cpp`, `wt4_plant.json` |
| `PVplant` (`pv_plant`) | PV inverter plant | `example_PV_plant.cpp`, `pv_plant.json` |
| `Generator` (`generator`) | Synchronous machine (see *Generator* above) | `example_generator.cpp`, `generator.json` |

**Shared grid-side converter.** The 2LC, the PV plant and the type-4 plant use one implementation of the grid-side
converter, `gsc::GridConverterCore` (`src/Elements/Converter/GridConverterCore.h`): PLL, outer loops (P with P–f
droop, DC voltage, Q, AC voltage, Q with the AC-voltage loop added to its reference), current loop (decoupling at
the PLL or the nominal frequency, voltage feed-forward, C_f compensation, PSCAD current and voltage limits,
modulation scaling), Padé delay, and the plant (reactor, C_f with series resistance, L_f2, damping branch at the
terminal, algebraic terminal capacitor). Each device keeps its measurement chain, built from the shared
measurement filters (`gsc::Filter`: low-pass, high-reject, moving average, lead-lag, third-order Butterworth), and
its DC side (PV array and boost; machine, DC link and pitch of the turbine). The turbine's machine-side converter
with `msc_mode` 1 is a second instance of the same core in the rotor frame (frame speed the electrical rotor speed,
PLL and decoupling at the nominal machine frequency, current loop with its own q gains); its outer loops (power,
machine voltage), the terminal capacitor `Cf_m` and the machine stay with the plant. With `msc_mode` 0 the reactor
is lumped with the machine inductances, so there is no converter node and the plant keeps its own current loop.
The 2LC is validated against PSCAD in `benchmarking/PSCAD/pscad_2lc_gfl`, the plants in `pscad_pv` and `pscad_wt4`.

**Named blocks (JSON).** The plants are given like the MMC: `plant` (named values of one unit), `controllers` (loop → `{ "type", "kp", "ki", "ref" }`, absent = off, `"decoupling": true`) and, for `wt4_plant` and `wt3_plant`, `filters`. The C++ constructors take the same values as vectors (`plant_params`, `controller_params`, `filter_params`) in the order of the lists below; a controller slot is packed as for the MMC. The component catalogue (`schema/harmony-components.json`) has a template of each plant. In `wt3_plant` and `wt4_plant` the plant sets the references of most loops from its plant data (per unit, `Pref`, `Qref`, `Vdc`, `Vll_rms`); a non-zero `ref` that differs is not used and gives a `[WARN]`. `Vll_rms` and the input `Pref`, `Qref` are the rating: after a power flow the WT3 transformer keeps its ratios `Vll_rms`/`Vgsc` and `Vll_rms`/`Vstator`, and the WT4 current limit keeps its base `S_rated_VA` (absent: S = hypot(`Pref`, `Qref`)) (a dispatch more than 1 % larger gives a `[WARN]`).

| Plant | `plant` (in order) | `controllers` |
|---|---|---|
| `pv_plant` | `Pref`, `Qref`, `Ns`, `Np`, `n`, `Isc`, `Io`, `Cpv`, `Vdc`, `Lboost`, `Cdc`, `L1`, `R1`, `Cf`, `Rc`, `L2`, `Vll_rms`, `f_Hz`, `theta`, `tau_boost`, `Dmax`, `k_ff`; then either `Rsr`, `Rsh` (series and shunt resistance of the array) or the module data `modules_series`, `modules_parallel`, `cells`, `module_Voc`, `module_Isc`, `module_Vmpp`, `module_Impp`, `ct_isc_pct`, `ct_voc_pct`, `Tnoct_C`, `Gnoct`, `Vocnoct`, `Tcell_C` and optional `G` and `diode_ideality` (PSCAD Source 2; `diode_ideality` is the ideality factor per cell, 1.4 in the PSCAD array, with `Rs` and `Rsh` fitted for it; absent or 0 = searched together with `Rs` and `Rsh`), not both | `pll`, `dc_voltage`, `boost_power`, `boost_voltage`, `reactive_power`, `occ` (ref d, q), `decoupling`; `pll` and `occ` are required, and exactly one of `boost_power`, `boost_voltage` |
| `wt3_plant` | `Pref`, `Qref`, `Vll_rms`, `f_Hz`, `theta`, `Vdc`, `Smachine`, `Vstator`, `Vgsc`, `Rs_pu`, `Rr_pu`, `Rc_pu`, `Xm_pu`, `Xls_pu`, `Xlr_pu`, `Xlc_pu`, `Xrc_pu`, `turns`, `J`, `D`, `speed_pu`, `slip_max`, `Cdc`, `Lgsc`, `Lrsc`, `f_cut`, `radius`, `rho`, `v_wind`, `v_cutin`, `v_cutout`, `pitch_min_deg`, `pitch_max_deg`, `rpm_nom`, `Xl12`, `Xl13`, `Xl23`, `CuL`, `i_max_pu`, `m_max_pu`; optional `Rconv_ohm`, `Imag_pu`, `NLL_pu` (all three or none), then optional `Sconv_VA`, `control_mode`, `Rbrk_ohm`, `Ptorque_base_W`, `Prated_W`, `gsc_only`, `gsc_delay_s` (they need the three before; see the WT3 paragraph below) | `pll_gsc`, `pll_rsc`, `dc_voltage`, `gsc_q`, `gsc` (ref d, q), `active_power`, `reactive_power`, `ac_voltage`, `rsc_d`, `rsc_q`, `pitch`, `decoupling` |
| `wt4_plant` | `Pref`, `Qref`, `Vll_rms`, `f_Hz`, `theta`, `Vdc`, `Rf`, `Lf`, `Rs`, `Ls`, `psi`, `pole_pairs`, `omega_m`, `Cdc`, `k_ff`, `radius`, `rho`, `v_wind`, `v_cutin`, `v_cutout`, `pitch_min_deg`, `pitch_max_deg`, `J`, `B`, `Cf`, `Rdamp`, `Ldamp`, `Cdamp`, `f_meas`, `R_chop`, `V_chop`, `i_max_pu`, `m_max_pu`; twenty-one optional values (table below) | `pll`, `dc_voltage`, `active_power`, `ac_voltage`, `reactive_power`, `machine_voltage`, `occ` (ref d, q), `msc` (ref d, q), `pitch`, `decoupling`; with `msc_mode` 1 also `pll_machine` and `msc_q` |

**WT4 optional plant values.** Up to twenty-one values may follow the 33 required ones (missing or 0 keeps the earlier model; a value before a given one counts as 0):

| Index | Name | Meaning |
|-------|------|---------|
| 33 | `Lq` | q-axis inductance of a salient PMSG (H); `Ls` is then the d-axis inductance. 0: non-salient. |
| 34 | `L_mr` | machine-side converter reactor between the machine terminal and the MSC (H). The machine-voltage loop measures the terminal voltage before it. |
| 35 | `V_msc_max` | voltage limit of the machine-side converter (V peak). 0: `m_max_pu` × grid voltage. |
| 36 | `i_feedback` | current of the grid-side current loop and decoupling: 0 converter current, 1 terminal current including the filter currents (needs a current filter). |
| 37 | `L_ls` | stator leakage inductance (H). With 38–41 it adds damper windings: magnetising L_md = `Ls` − `L_ls`, L_mq = `Lq` − `L_ls`. |
| 38, 39 | `R_kd`, `L_kd` | d-axis damper resistance (Ω) and leakage inductance (H). 0: no d damper. |
| 40, 41 | `R_kq`, `L_kq` | q-axis damper resistance (Ω) and leakage inductance (H). 0: no q damper. |
| 42 | `T_dc_source` | test mode (s): the machine side no longer feeds the DC link; a source of the equilibrium DC power does, i = P/v_dc through a first-order lag T (PSCAD scan W1d). |
| 43 | `msc_mode` | machine-side control. 0: rotor-frame current control (q axis power, d axis machine voltage). 1: as PSCAD `Machin_Side_Ctrl` (below). |
| 44–47 | `Cf_m`, `Rdamp_m`, `Ldamp_m`, `Cdamp_m` | machine-side filter at the machine terminal, as the grid filter (F, Ω, H, F); `msc_mode` 1. |
| 48 | `L_dec_m` | `msc_mode` 1: inductance of the decoupling terms (0: `L_mr`). PSCAD uses the grid-side reactor, 0.335 mH. |
| 49 | `pitch_speed_gain` | weight $`k`$ of the speed error in the pitch loop, error $`= (P/P_{rated} - 1) + k(\omega - 1)`$ (0 or absent: 1; the PSCAD example uses 0.5). $`P_{rated}`$ is the `Pref` of the operating point; a `P` set-point event does not move it. |
| 50 | `P_aero_max_pu` | limit of the aerodynamic power in pu of $`P_{rated}`$ (0 or absent: none; PSCAD example 1.1). |
| 51 | `pitch_rate_deg_s` | rate limit of the pitch angle in °/s (0 or absent: none; PSCAD example 5). The angle then follows the PI output with 1 ms at no more than this rate (one more state). |
| 52 | `R_mr` | `msc_mode` 1: series resistance of the machine-side converter with `L_mr` (Ω; PSCAD `ConvBridge_Avg` Rconv 0.5 mΩ, 4.3 kW at 1 pu). |
| 53 | `S_rated_VA` | rated apparent power (VA): base of the current limit `i_max_pu` at `Vll_rms` and of the over-rating warning after a power flow. 0 or absent: hypot(`Pref`, `Qref`) of the input. |

**WT4 machine side as PSCAD (`msc_mode` 1).** The machine-side converter works in the frame of its own PLL on the machine terminal voltage (controller `pll_machine`: `kp`, `ki` in rad/s per rad of angle error; PSCAD 50, 700). The d axis controls the active power at the grid terminal (`active_power`, measured through `power_meter`); the q axis controls the machine terminal voltage (`machine_voltage`, measured through the filter `machine_voltage_meter`, PSCAD a one-cycle RMS at 30 Hz). The current loops act on the stator current (`machine_current` filter) with `msc` (d) and `msc_q` (q, optional; default the `msc` gains); the converter voltage is the terminal voltage (`machine_voltage`, `machine_voltage_q` filters) minus the loop output, with decoupling ω₀·`L_dec_m`. Needs `L_mr` and `Cf_m`. PSCAD's PMSG reactances Xkd and Xkq are the total damper self-reactances: `L_kd` = (Xkd − Xd + Xls)·L_base and likewise for q.

**WT3 structure and measurement filters (`filters`).** Both converters of the type-3 turbine use the shared converter core (`gsc::GridConverterCore`), as the PV plant and the type-4 turbine: the grid-side converter with its PLL, DC-voltage and Q loops, current loop, limits and reactor; the rotor-side converter as control only (P and Q or AC-voltage loops, current loops, limits), because the rotor circuit belongs to the machine. Optional filters, each `{ "shape", "T", "zeta", "f" }` with the shapes of the table below: `gsc_voltage` (GSC bus voltage: PLL and feed-forward), `gsc_current` (current loop and decoupling), `rotor_current` (rotor current loops), `gsc_reactive_power`, `dc_voltage` (DC-voltage loop), `modulation_dc` (on: both converter voltages are scaled by this measured DC voltage over its nominal value), `rsc_power` (P and Q of the rotor-side loops, at the HV terminal; PSCAD 0.02 s) and `rsc_voltage` (terminal voltage of the AC-voltage loop; PSCAD one-cycle RMS = `moving_average` over 1/f). Without a `filters` block the model keeps its built-in filters: second order at 600 Hz (`gsc_voltage`, `gsc_current`) and 500 Hz (`rotor_current`) with ζ = 1, 0.02 s on the GSC reactive power, 5 ms on the DC voltage. With a `filters` block every filter is as given (absent = the raw signal); `rsc_power` and `rsc_voltage` are off unless given.

**WT3 additions (Nov 2026, off by default).** `Sconv_VA`: converter rating, the per-unit base of both converters (absent or 0 = `slip_max`·`Smachine`; the PSCAD example uses `Smachine`·`slip_max`/(1 − `slip_max`) = 1.0714 MVA). `control_mode` 1: the controls of the MHI example `Type3_Ave_Nov_2018` as documented in `benchmarking/PSCAD/pscad_wt3`: rotor voltage order in per unit of the stator phase peak, slip feed-forward −(V1/TRN)·Δw with Δw = max(ω − 1, 10⁻⁶) and PSCAD's sign on the q part (its rotor-side q flips do not apply to V1q, so the q part acts with the opposite sign of the slip voltage), P reference min(1.2, (ω/`speed_pu`)³) (MPPT), C_p + 0.01, GSC PLL on the unfiltered voltage (`gsc_voltage` then filters the feed-forward only) and the GSC Q loop on the reactive power at the transformer side of the AC filter. With both `reactive_power` and `ac_voltage`, the AC-voltage loop gives the Q reference of the Q loop in per unit of `Pref` (PSCAD cascade V_rms → Q_ref → Q → i_q); until Nov 2026 its output was divided by `Pref`, which made the cascade's voltage loop ineffective (no case used it). PSCAD's PI blocks of this example are $`k_p e + (1/T_i)\int e`$, so `ki` = 1/T_i. With `control_mode` 1 the rotor-side stator-voltage measurement is compensated with `Rs_pu` used as ohms, as in the example. `Ptorque_base_W` (absent or 0 = `Smachine`): the per-unit base of the aerodynamic torque. The PSCAD example passes the torque in per unit of the turbine base (2 MW) to the machine (base 2.5 MVA) without conversion, so its shaft power is 1.25 times the aerodynamic power and its pitch angle 5.84° instead of 1.5°; `Ptorque_base_W` = 2e6 gives Harmony the same operating point of the pitch loop (the speed response to a P or voltage step then agrees). `Rbrk_ohm` (absent = 0): the on-resistance of the stator breaker, in series between the transformer's stator winding and the machine (the example: 1 mΩ); it sets much of the damping of the stator-flux mode near the fundamental in the dq frame. The controls measure the stator voltage at the transformer side of the breaker. `Prated_W` (absent or 0 = `Pref`): the per-unit base of the rotor-side P and Q loops. The loop gains are per unit of the turbine rating; without it the operating-point power `Pref` is the base, which is the same only at rated power. A case at partial load (`benchmarking/PSCAD/pscad_wt3/harmony/t2.json`: 0.92 MW of 2 MW) needs it: with the base 0.92 MW the loop gain is 2.2 times too high and $`Y_{dq}`$ below 5 Hz half its value. `Xrc_pu` is the mutual leakage of the wound rotor and the cage (EMTDC's $`X_{kd12}`$, Canay): since 23 Nov it is part of both rotor self-inductances and of their mutual, as in EMTDC (before: the mutual only; PSCAD T1 100–700 Hz 8.3 % → 1.6 %). `gsc_only` 1: the grid-side converter alone (stator breaker open, rotor-side converter blocked; PSCAD part L, `pscad_wt3/harmony/t1b.json`): the machine carries no current, and the rotor-side controls and the shaft are held. `gsc_delay_s` (absent = 0): a delay of the grid-side voltage order (Padé order 2). PSCAD's averaged bridge has no delay block, but its controlled sources use the controls of the previous solution step; for a comparison with a PSCAD run, set it to the PSCAD time step (the `pscad_wt3` cases: 10 µs, which takes the error at the 450 Hz filter resonance of T1b from 17 % to 5 %).

**WT4 measurement filters (`filters`).** Optional: `pll_voltage`, `ff_voltage_d`, `ff_voltage_q`, `grid_current`, `power_meter`, `voltage_meter`, `dc_voltage`, `modulation_dc`, `machine_voltage`, `machine_current`, `machine_voltage_q`, `machine_voltage_meter` (the last two with `msc_mode` 1); each is `{ "shape", "T", "zeta", "f" }` (absent = off):

| shape | Filter | Values |
|-------|--------|--------|
| `low_pass` (default) | f > 0: ω²/(s² + 2ζωs + ω²), ω = 2πf; f = 0: 1/(1 + sT) | `f` (Hz), `zeta` or `T` |
| `high_reject` | (ωs + ω²)/(s² + 2ζωs + ω²) (PSCAD complex-pole type 4) | `f`, `zeta` |
| `moving_average` | (1 − e^(−sT))/(sT) over the window T (digital RMS meter): trapezoidal sum over a delay line of 48 Padé (2,2) sections, within 0.002 of the exact average up to 300 Hz (96 states) | `T` |
| `lead_lag` | (1 + T_lead s)/(1 + T s) | `T`, `T_lead` |

Each filter acts on one signal path: the PLL voltage, the voltage fed forward on d and q, the current of the current loop and its decoupling, P and Q of the outer loops, \|V\| of the AC-voltage loop, the DC voltage of the DC loop, the DC voltage of the modulation (on: the converter voltage scales with it), the machine terminal voltage and current (with `msc_mode` 1: `machine_voltage` the d feed-forward, `machine_voltage_q` the q feed-forward, `machine_voltage_meter` \|V\| of the machine-voltage loop). A path without a filter uses the instantaneous value; `modulation_dc` off means an ideal modulator. If no filter is on, `f_meas` gives the original first-order filters on the grid voltage and currents and the machine voltage and current (all loops use them). C++ `filter_params`: one slot per filter in this order, `0` (off) or `1, T, ζ (lead-lag: T_lead), f, shape (0–3)`.

`wt4_plant_pscad.json` is the MHI PSCAD type-4 example (structure and values of `Type4_Ave_Nov_2018`, grid and machine side); it matches the PSCAD scans to 4 % from 0.5 Hz to 2 kHz ([`benchmarking/PSCAD/pscad_wt4`](../../benchmarking/PSCAD/pscad_wt4/README.md)).

All inherit from `RES_base` and support OPF hooks for renewable dispatch studies (`example_OPF_PV.cpp`, `example_OPF_WT.cpp`).

**Parks (`units`).** A wind or PV park of N identical units at one terminal is one plant with `"units": N` (C++ `setUnits(N)`). The `plant` block describes one unit. The model runs one unit at P/N, Q/N. Y(s), the injected DQsym current, the Norton conductance and the terminal capacitor are scaled by N, and the OPF capacity is N × the unit rating. This is exact for identical units; the eigenvalues are those of one unit. The generator accepts `units` too.

**Unit transformer (`ideal_transformer`).** A plant or generator whose terminal voltage differs from the voltage of its bus (a 690 V wind turbine on a 345 kV bus) needs `"ideal_transformer": { "grid_voltage": <nominal line-to-line RMS voltage of the bus in V> }` (C++ `setGridVoltage(V)`; the flat key `"grid_voltage"` of earlier versions is still read). Harmony then places an ideal transformer with ratio n = `grid_voltage` / unit nominal voltage between the unit and the bus: the unit model keeps its own voltage level, sees v_bus / n and injects i_unit / n, so Y(s), the Norton conductance and the terminal capacitor are divided by n². Without it (0, the default) the unit is connected directly, and its admittance is n² too large for a higher-voltage bus: the OPF, which works in per unit, does not notice, but the frequency scans, the Nyquist count and the time-domain run are wrong. Leakage reactance and losses of a real unit transformer are added as a separate branch. Set-point events with quantity `V` use the bus-side voltage.

Several plants with a terminal capacitor (PV, WT4) on the same bus are not supported in the time-domain run (the capacitors form a loop); use one plant with `units`, or separate buses.

**Voltage levels the OPF does not see.** The OPF works in per unit, the dynamic model in volts. Harmony prints a `[NOTE]` when building a case if

- an `ac_source` has a `voltage` equal to the nominal line-to-line RMS voltage: `voltage` is the **peak phase** value, so a 345 kV grid is 345000·√(2/3) = 281691 V (345000 would be 1.22 p.u.);
- an MMC has an AC voltage (`converter.V_ac`, peak phase) above V_dc/√3: a real converter cannot modulate it, and the averaged model has no limit.

**Bus shunts.** A shunt at a bus is an element to ground (`resistor`, `capacitor`, `inductor`, or a `load`): the OPF takes its `Gs` + j`Bs` from the element, and the frequency-domain studies and the time-domain run have the same element. `opf_info` of a bus has no `Gs` and no `Bs`; both are refused with a message.

**Line charging.** A line with charging is a `pi_line` (see [Pi line](#pi-line)): the OPF, the frequency-domain studies and the time-domain run have the same shunt capacitance. `opf_info` of a branch has no `b`, and there is no `line_charging` option; both are refused with a message. The count needs a fine grid on a network of pi lines (the line capacitances add many lightly damped resonances). A plant with a terminal capacitor (PV, WT) at a bus with pi lines, and several plants at one bus, share one capacitor state.

---

## 6.8 Location string conventions

| Pattern | Meaning |
|---------|---------|
| `AC1`, `AC2`, … | AC grid area index |
| `DC1`, `DC2`, … | DC grid area index |
| `AC1_DC1` | Converter linking AC area 1 to DC area 1 |
| `gnd` | Ground reference bus |

Consistency between bus locations and element locations is required for correct area decomposition. The area number
is every digit after the prefix (`AC12` is area 12, `AC10_DC2` links AC area 10 to DC area 2); it is the OPF
`grid` / `area` of the buses, branches, sources and converters.

---

## 6.9 Symbolic vs numerical parameters

Many elements store a **symbolic Y-matrix** (SymEngine) internally. At runtime:

- `compute_y_parameters(f_Hz)` substitutes ω = 2πf and returns complex numbers
- `writeFile` sweeps frequency logarithmically
- State-space formation uses MNA stamping from symbolic matrices

[← JSON input](05-json-input.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Analysis workflows →](07-analysis-workflows.md)
