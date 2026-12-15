# JSON Input File Format

Harmony can build a `Network` from a JSON simulation file using the main executable.

## Usage

Build Harmony from the repository root (see [`installation.md`](installation.md) or [User Manual Chapter 2](manual/02-getting-started.md)). Then run from the **repository root**:

```bash
conda activate harmony

# Windows
build\Release\Harmony.exe --json path/to/simulation.json
build\Release\Harmony.exe --json example.json --verbose
build\Release\Harmony.exe --list-json

# Linux / macOS
./build/Harmony --json path/to/simulation.json
./build/Harmony --json example.json --verbose
```

Full run instructions: [**Running Harmony**](running-harmony.md). By default Harmony searches `src/examples`, `src/examples/json`, `src/json`, `examples`, and `.`. Override with the `HARMONY_JSON_PATH` environment variable or `--json-path`; append with `--search-path`. CLI details: [User Manual Chapter 11](manual/11-command-line.md).

Check a file without running it with `--validate`, and change values without editing the file with `--set NAME=VALUE` (root parameter; a name not used in the case is an error) or `--set /json/pointer=VALUE` (any field):

```bash
./build/Harmony --validate my_case.json
./build/Harmony --json passives_rlc.json --set R_ohm=12 --no-plot
```

**Machine-readable schema:** [`../schema/harmony-input.schema.json`](../schema/harmony-input.schema.json) (JSON Schema draft 2020-12) describes this format for editors and scripting tools; it is the one list of the keys of every object: `Harmony --validate` takes its allowed keys from it (embedded at build time), the Python package and the web GUI validate against it; [`../schema/harmony-components.json`](../schema/harmony-components.json) lists every component type with terminals and a working template. Scripting guide: [User Manual Chapter 13](manual/13-scripting.md).

## Top-level structure

| Section | Required | Description |
|---------|----------|-------------|
| `simulation` | yes | Metadata and default analysis settings |
| `buses` | yes | Electrical nodes |
| `components` | yes | Devices connected to buses |
| `computations` | no | Post-build analysis steps |
| `parameters` | no | Named numeric constants referenced from components |

See [`src/examples/example.json`](../src/examples/example.json) for a working minimal case. See [`src/examples/json/mmc_named_params.json`](../src/examples/json/mmc_named_params.json) for named MMC/ controller parameters.

## Named parameters (Type A)

Define reusable numbers once at the top of the file:

```json
"parameters": {
  "omega_0": 314.159,
  "V_dc": 240000.0,
  "zcc_kp": 19.93,
  "zcc_ki": 4500.0
}
```

Reference them anywhere a **numeric array** or scalar is accepted — passives `"values"`, the values of the converter and plant blocks (`converter`, `plant`, `controllers`, `filters`), RES `"parameters"`, transformer object fields, `voltage`, etc.:

```json
"values": ["R_ohm"],
"converter": { "omega_0": "omega_0", "P_nom": "P_nom", ... },
"controllers": { "active_power": { "kp": "pac_kp", "ki": "pac_ki", "ref": "pac_ref" },
                 "occ": { "kp": "occ_kp", "ki": "occ_ki", "ref": ["occ_ref_d", "occ_ref_q"] } }
```

MMC and 2LC controllers are named loops: `pll`, `dc_voltage`, `active_power`, `ac_voltage`, `reactive_power`, `energy`, `zcc`, `occ`, `ccc`, `droop`, `gfm`. Each is `{ "type": "PI" | "P", "kp", "ki", "ref" }`; a loop that is absent is off. The MMC `droop` is `{ "type": "P", "kp": W/V, "ref": V_dc,ref in V }`, another name for `control_options.dc_droop_W_per_V` / `dc_droop_ref_V` (needs `active_power`); the OPF enters such a station as `type_dc` 3 (droop, see Manual §7). See [`mmc_named_params.json`](../src/examples/json/mmc_named_params.json) and Manual §6.6 (DC-voltage loop, GFM, filters). Cases with the old numeric vectors (`converter_params`, `plant_params`, `controller_params`, `filter_params`) are rejected; `python tools/convert_named_blocks.py case.json` converts them.

Rules:

- Parameter names are strings; array entries are either a **number** or a **parameter name**.
- Unknown names are rejected at validation.
- Optional per-component overrides: `"local_parameters": { "R_val": 99.0 }` (merged over root `parameters` for that component only).
- RES components keep the field name `"parameters"` for the plant vector; root definitions use the top-level `"parameters"` object (different JSON levels, no conflict).

Literal numbers still work — existing JSON files are unchanged.

## Frequency-dependent passives

Expression fields (`y_expr`, `y_exprs`, `z_expr`) were removed in November 2026; the validator rejects them.
Use the component types instead, with numbers or parameter names in `values`:

| Need | Use |
|------|-----|
| $`R`$, $`L`$ or $`C`$ between two buses | `resistor`, `inductor`, `capacitor` (`values`: per phase) |
| series $`R + sL + 1/(sC)`$ to ground | `load` with `values: [R, L, C]` (`0` = element absent) |
| $`R + jX`$ at the network frequency, as $`R + L`$ ($`L = X/\omega_0`$) or $`R + C`$ in every study (manual 06) | `impedance` with `complex: [R, X]` |
| constant admittance | `admittance` with `values` |

See [`src/examples/json/passives_rlc.json`](../src/examples/json/passives_rlc.json) (named parameters `R_ohm`, `L_H`, `C_F`).

Controller and plant vectors (MMC, RES) are numeric arrays and name references as well.

## `simulation` object

| Field | Type | Description |
|-------|------|-------------|
| `title` | string | Simulation name |
| `description` | string | Free-text description |
| `output_directory` | string | Directory for all CSV/plot output (default: `./files`). The CLI flag `--output-dir <dir>` overrides it |
| `csv_precision` | integer 1–17 | Significant digits of numbers in frequency-domain result CSVs (default 6). `python -m harmony benchmark` uses 15. Time-domain CSVs are always written with 17 |
| `opf_solver` | `"auto"`, `"gurobi"`, `"clarabel"`, `"scip"`, `"ipopt"` | Solver of every OPF of the case, also the OPF before a stability study (default `auto`: `--opf-solver`, else `HARMONY_OPF_SOLVER`, else the first usable solver of the build). See [OPF solvers](manual/07-analysis-workflows.md#opf-solvers) |
| `frequency_range` | object | Default sweep: `{start, end, points}` (logarithmic grid, 0 < start < end, points ≥ 2), `{frequencies: [...]}` (Hz, finite and non-zero; negative values are allowed), or `{start, end, step}`, where `step` only sets the number of points, (end − start)/step + 1, of the same logarithmic grid |
| `nominal_power` | number | Base MVA for OPF (default 100) |
| `nominal_voltage` | number | Base kV for OPF (default 345) |
| `dc_nominal_voltage` | number | DC base kV for hybrid OPF |
| `omega` | number | Network angular frequency $`\omega_0`$ (rad/s), > 0. Default: the rated frequency of the plants, machines, two-level converters and MMCs (`omega_0`) when they all agree (a 60 Hz case), otherwise $`2\pi\cdot 50`$ with a `[WARN]`; a network-wide frequency-domain study (`stability_assessment`, `certificate`, `equivalent_impedance`) then fails until `omega` is given. Used for the dq transformation of every element, $`Y(\omega \mp \omega_0)`$, for numeric impedances ($`L = X/\omega_0`$), the OPF and the default frequency of a time-domain run |

## `buses` array

Each bus entry:

```json
{
  "id": "bus1",
  "location": "AC1",
  "pins": 3,
  "enabled": true
}
```

- `location` — grid area label (`AC1`, `DC1`, …) used by stability area detection
- `pins` — number of phases / conductors (integer ≥ 1)
- `enabled: false` skips the bus
- `opf_info` — optional OPF data of the bus: `Vmax`, `Vmin` (p.u.), `baseKV` (the voltage base of the bus in kV where it differs from `simulation.nominal_voltage`, or `dc_nominal_voltage` for a DC bus: `Vmax`, `Vmin` and the per-unit data of the elements at the bus are on it; only a transformer joins AC buses of different bases). A bus shunt is not OPF data: connect a `resistor`, `capacitor` or `inductor` from the bus to ground, which the OPF (as `Gs`, `Bs`) and the dynamic studies both use; `Gs` and `Bs` in `opf_info` are refused with a message
- `id` — unique among the enabled buses

## `components` array

Common fields for all components:

| Field | Required | Description |
|-------|----------|-------------|
| `id` | yes | Unique designator (a duplicate among the enabled components is an error) |
| `type` | yes | See supported types below |
| `location` | yes* | Area tag (`AC1`, `AC1_DC1` for converters, …) |
| `pins` | yes* | Phase/conductor count; must match connected bus `pins` when required |
| `values` | usually | Numeric array or object (transformers) |
| `connected_bus` | * | Single `{bus_id, terminal}` connection |
| `connected_buses` | * | Array of connections (two-terminal devices) |
| `enabled` | no | Default `true`. `false` leaves the component out of every study, the OPF included; `opf_info` has no `status` (refused with a message) |

At least one connection form is required for the component to be wired into the network; every `bus_id` must name an enabled bus.

\* **`pins` not used in JSON** for types whose C++ model fixes the pin count internally: `overhead_line` (1), `mmc` (3 AC / 2 DC), `2lc`, `wt3_plant`, `wt4_plant`, `pv_plant` (3). **`cable`**: optional (`pins` defaults to `1`). **`location`**: optional for `overhead_line` (defaults to `AC1`).

For all other types, `pins` on the component must match the connected bus pin count.

### Supported component types

| `type` | Notes |
|--------|-------|
| `load` | `values`: per-phase R, L, C values (Manual §6) |
| `load_pq` | `values`: `[P, Q, …]` |
| `ac_source`, `generator` | Requires `voltage` + `values` (`ac_source`); optional `angle` (degrees, DQsym phase: phase a = V sin(ωt + angle)) and `opf_info` for built-network OPF. Generator: optional `machine`, `exciter` (`type` none / st1a / sexs / ac1a), `governor` (none / tgov1 / hygov), `pss` (none / pss1a), `operating_point`, `units` (Manual §6) |
| `resistor`, `inductor`, `capacitor` | `values`: per-phase parameters |
| `transformer_real`, `transformer_yy_real`, `transformer_ydelta_real`, `transformer_deltay_real`, `transformer_deltadelta_real` | `values`: `{R_primary, L_primary, R_secondary, L_secondary, turns_ratio, phase_shift}`; optional `R_magnetizing`, `L_magnetizing` (magnetising branch between the windings); optional `neutral_primary`, `neutral_secondary`: `"grounded"` (default) or `"floating"` for a star winding (no zero-sequence current in that winding). OPF: the ratio enters as a fixed ratio at the primary side (MATPOWER `ratio`, one AC voltage base); the phase shift enters as the branch angle (MATPOWER `angle`, in degrees); a ratio outside 0.5 to 2 is warned; `opf_info` `ratio`/`angle` override |
| `transformer_classic`, `transformer_yy`, `transformer_deltay`, … | `values`: `{R_primary, L_primary, R_secondary, L_secondary, M}`. `opf_info` of a transformer has no `ratio` and no `angle`: the OPF takes both from the windings (refused with a message) |
| `dc_source` | `voltage` (number or array); optional `resistance` / `values` |
| `impedance`, `admittance` | Numeric `values` array |
| `switch` | `state` (bool array) or `closed` (bool) |
| `transmission_line` | `values`: `[R, L, G, C, length]` |
| `pi_line` | `values`: `[R, L, G, C, length]`, as `transmission_line`: one nominal pi section (series $`(R + sL)\,l`$, $`(G + sC)\,l/2`$ at each end) in every study. A branch from per-unit data r, x, b: $`[r Z_b,\; x Z_b/\omega_0,\; 0,\; b/(\omega_0 Z_b),\; 1]`$. `opf_info` has no `b`: the OPF takes the charging from the element |
| `cable` | `cable_type`, `length`, `earth`, `conductors`, `insulators`, `positions`; optional `pins` (default 1) |
| `overhead_line` | `length` (m) or `length_km` (×1000), `earth`, `conductor`, `groundwire` — no `pins`. Conductor: `organization` (`flat` 2/3/6, `vertical` 3/6, `delta` 3/6, `concentric` 3/6, `offset` 3 conductors, or `absolute` with `positions` `[[x, y], …]` in m, bundle centres before sag), `number_bundles`, `geometry` `[Δxbc, ybc, …]`, `rc`, `Rdc`, `dsag`, `dsb`, optional `gc` (shunt conductance, S/m, default 1e-11). Groundwire: `count`, `geometry` `[Rgdc, rg, dgsag, Δyg, Δxg]`, `mu_g` |

Lines (`transmission_line`, `cable`, `overhead_line`) also accept two optional keys for the time-domain (DQsym) model, a lumped T-section ladder: `sections` (number of sections; default automatic, each section at most a tenth of the wavelength at 2 kHz) and `fit_frequency` (Hz, default 50) at which the frequency-dependent R′, L′, G′, C′ are frozen. The frequency-domain Y-matrix is unchanged (exact distributed model). A `pi_line` is one lumped section in every study and takes none of these keys.
| `mmc` | `converter`; optional `controllers`, `filters` — no `pins` (Manual §6.6) |
| `2lc` | `converter`, `controllers` (required); optional `filters` — no `pins` |
| `wt4_plant` | `plant`, `controllers`; optional `filters` — no `pins` (Manual §6.7) |
| `pv_plant`, `wt3_plant` | `plant`, `controllers` — no `pins` (Manual §6.7) |

Unknown keys are rejected (strict validation at load time).

## `computations` array

Each entry has a `type` field (case-insensitive); an unknown type is a validation error.

| Type | Description |
|------|-------------|
| `print_connections` | Print bus–element wiring |
| `network_summary` | Print AC/DC area summary |
| `y_matrix` (`y_matrx`) | Frequency sweep to CSV. Optional `component_id` (must name an enabled component), `frequency_range`, `"plot": true` for Bode GUI. A passive element is written in its own frame (abc / pin admittance, a DC element unreduced) whatever ran before; a device (`mmc`, `2lc`, plant, `generator`) in its dq frame |
| `y_matrix_hss` | A device (`mmc`, `two_level_converter`, a plant) linearised about a periodic operating point: the harmonic transfer function over the bands f + 2k f0, \|k\| ≤ `hss_order` (0–2, default 1). `periodic_input`: `{"vd": [re, im], "vq": [re, im]}`, the 100 Hz component of the terminal voltage, v = v0 + Re{V e^(j 2 ω0 t)}, in V peak at the device's bus in the dq frame of `y_matrix`; `hss_points` (odd, default 17) instants per period of the harmonic balance. Optional `component_id`, `frequency_range`. Writes `<id>_hss.csv` (f, then the blocks (k, l) row by row, each p × p as re, im; p = 3 for a converter, 2 for a plant) and `<id>_hss_orbit.json` (mean, 100 Hz and 200 Hz phasors of every state). With no `periodic_input`, block (0, 0) is `y_matrix` and the other blocks are zero |
| `stability_assessment` | `StabilityEstimate` after `add_areas`. The cut: `converter_id` (a component) with `location` (`AC`, `DC`, `device`), `"location": "system"`, or `cuts`; anything else is an error. Optional: `frequency_range`, `"plot": true`, `"plot_type": "bode"` or `"nyquist"`. Writes H, Zin, the exact count (`<stem>_nyquist.json`), the characteristic loci (`<stem>_loci.csv`) and margins with mode shape and critical mode (`<stem>_margins.json`). `"periodic_linearisation": true` (default false; with `"yeff": false`): every `mmc`, `two_level_converter` and plant is linearised about its periodic operating point and stamped with its sidebands f ± 2k f0, k = 1…`hss_order` (1 or 2), closed by the grid's blocks A0, C∓ of its AC area and by its DC area. Band 0 of every AC area is then the block A0 of the assembled abc admittance (`park_per_component` is not used), and all bands follow `yeff_zero_sequence` (`"open"`, default: no zero-sequence current at the device bus; `"grounded"`); `hss_points` (odd, default 17) as for `y_matrix_hss`; `periodic_input`: `{"<id>": {"vd": [re, im], "vq": [re, im]}}` per device as for `y_matrix_hss`, in the frame of the grid's Park transform (the device's angle is then the angle of its terminal voltage in that frame). A device without an entry has no ripple: its sidebands are closed by its own admittance. `"periodic_operating_point": true` (default false): the 100 Hz terminal voltage of every device (`mmc`, `two_level_converter`, a plant) without a `periodic_input` entry is solved with its grid instead: the device's harmonic balance against the abc network of its AC area at f0 and 3 f0 with its `ac_source` elements, and for a converter against its DC area at 2 f0 (the 100 Hz DC voltage; as an input it is `"vdc": [re, im]` of `periodic_input`). The mean terminal voltage stays the device's operating point; one complex factor on the sources of the area makes the grid carry the mean current (1 when the sources and the operating point agree). Writes `<id>_hss_operating_point.json` (`periodic_input`, the 100 Hz and mean currents, `source_scale`, `V_neg`, `I_neg`, `iterations`, `residual`). The device must be the only one of its AC area and of its DC area |
| `stability_scan` | Stability boundary scan: `variable` ({`name`, `unit`, `start`, `end`, `points`} or `values`), `set` (list of {`target`: JSON pointer or parameter name, `start`, `end` or `values`, optional `integer`}), `study` (a stability_assessment), optional `criterion` (`"stable"`, `"min_distance"`, `"damping"`), `threshold`, `bisect_steps` (6), `name`, `plot`. Writes `<name>_scan.csv`, `<name>_scan.json` and `<name>_scan/point_<k>/` (Manual §7.6) |
| `power_flow` / `opf` | **CSV mode:** `"case_name"` (AC prefix) + optional `"dc_case_name"` → calls `solve_opf` like `example_OPF_csv` (network components ignored). **Built-network mode:** omit `case_name` → `make_OPF` on JSON components (like `stability_check`). Optional `"plot_result": true`, `"misocp": true` (built network; needs `gurobi`, `clarabel` or `scip`), `"solver"` (overrides `simulation.opf_solver` for this computation; also accepted on `stability_assessment`, `certificate` and `eigen_analysis` for the OPF they run first), `"ac_polish": true` (an AC power flow at the OPF dispatch with the generators kept inside their Q limits; a consistent point, not an optimum: it may leave voltage and thermal limits), `"exact_ac": true` (the exact AC OPF after the relaxation, solved by Ipopt from the relaxed point: an AC-feasible point inside all limits, with the gap to the relaxation as a bound on the distance to the global optimum). Branch limits: `opf_info` `rateA` > 0 (MVA) at both ends (0 or absent = no limit), `angmin` / `angmax` (degrees, enforced where non-zero). Writes `opf_exactness.csv` (exactness of the relaxation, counts of binding limits) and `opf_binding_limits.csv` (binding thermal limits) |
| `time_domain` / `dqsym` | DQsym time-domain run (`dt`, `t_end`, `frequency`, `output_bus_ids`, …). Optional `"plot": true` for ABC waveforms. Optional `"snapshot_time"` (seconds) linearizes MMCs at that instant (`analyzeAtTime`); optional `"frequency_range"` for the TF sweep. Optional `"csv_file"` (path) writes the abc waveforms to CSV (`t`, `<group>_a/_b/_c`, …). Optional `"initial_state": "steady_state"` starts from the periodic steady state (default `"zero"`). Optional `"res_operating_point"`: `"power_flow"` (default; RES terminal voltage from a power flow on the DQsym network) or `"parameters"`. Loads, transformers, lines (lumped T-section ladder; optional component keys `sections`, `fit_frequency`) and RES plants (PV, WT3, WT4) take part; RES plants write `<id>_injection.csv` (`t,v_re,v_im,i_re,i_im,P,Q`) |
| `equivalent_impedance` | Area equivalent seen from every port: `<area>_Yeq.csv`, `<area>_Zeq.csv`. Optional `location` (area filter), `frequency_range`, `park_per_component`, `yeff`, `yeff_zero_sequence` (`"open"` / `"grounded"`; acts on `yeff`, not on the plain block A0), `yeff_order` (sideband pairs, default 1; for a passive grid every order gives the order-1 result exactly) |
| `eigen_analysis` | Eigenvalues and participation factors of the converter/RES state-space models: `<id>_eig.csv` (`mode,real,imag,freq_Hz,damping_ratio,dominant_state,dominant_participation`) and `<id>_participation.csv`. Optional `component_id` |
| `certificate` | Local device certificates (passivity, phase, small gain, sector, shifted passivity) over `frequency_range`: `<id>_certificate.csv` and `certificates.json`. Optional `system_check` (Her(I+H) at the converter cut, `<id>_<loc>_certificate_system.csv`), `ac_dq_block`, `phase_limit_deg`, `passivity_eps`, `shift_delta`, `gain_limit`, `sector_alpha`, `sector_beta`, `require_*` |

JSON plot flags are honored only when the CLI is run without `--no-plot`.

## See also

Documentation map: [`docs/README.md`](README.md).

- [User Manual — JSON workflow](manual/05-json-input.md)
- [User Manual — Command-line interface](manual/11-command-line.md)
- [Running Harmony](running-harmony.md)
- Build and install: [`installation.md`](installation.md)
