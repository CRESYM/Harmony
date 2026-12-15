# Chapter 5 — JSON Input Workflow

[← Building networks](04-building-networks.md) | [Manual index](README.md) | [Next: Component reference →](06-component-reference.md)

---

## 5.1 Purpose

The **`src/json/`** module lets you define a study in **JSON** and run it with:

```bash
Harmony --json src/examples/example.json
```

Full run instructions: [`../running-harmony.md`](../running-harmony.md). It is suitable for:

- Parameter sweeps on passives and transformers
- Automated batch runs
- Sharing case definitions with non-developers

Full field-level specification: [`../input-file-format.md`](../input-file-format.md). Docs map: [`../README.md`](../README.md).

JSON cases mirroring C++ examples live under `src/examples/json/` (see [Chapter 9 § JSON examples](09-examples-catalog.md#96-json-examples-from-c-examples)).

---

## 5.2 Run a JSON case

Build the main executable once ([Chapter 2 § Build](02-getting-started.md#24-build-the-main-executable)), then from the **repository root**:

```bash
conda activate harmony
# Windows
build\Release\Harmony.exe --json src/examples/example.json
build\Release\Harmony.exe --json example.json --verbose
build\Release\Harmony.exe --search-path /path/to/cases --json my_case.json

# Linux / macOS
./build/Harmony --json src/examples/example.json
./build/Harmony --json example.json --verbose
```

Full run guide: [`../running-harmony.md`](../running-harmony.md). CLI reference: [Chapter 11](11-command-line.md).

---

## 5.3 File structure

```json
{
  "simulation": { … },
  "buses": [ … ],
  "components": [ … ],
  "computations": [ … ]
}
```

| Section | Required | Role |
|---------|----------|------|
| `simulation` | Yes | Title, output directory, default frequency range, base values |
| `buses` | Yes | Nodes with `id`, `location`, `pins` |
| `components` | Yes | Devices with `type`, parameters, and bus connections |
| `computations` | No | Analysis steps run after the network is built |

### `pins` on components

| JSON `pins` | Component types |
|-------------|-----------------|
| **Required** | Passives, sources, loads, switches, lines, transformers, impedance/admittance |
| **Optional** (default `1`) | `cable` |
| **Omit** (fixed in C++ model) | `overhead_line`, `mmc`, `2lc`, `wt3_plant`, `wt4_plant`, `pv_plant` |

Buses always need `pins`. When JSON `pins` is required, it must match the connected bus pin count. Converters use 3 pins on AC buses and 2 on DC buses automatically.

See [`../input-file-format.md`](../input-file-format.md) for the full table.

---

## 5.4 Minimal working example

See `src/examples/example.json`:

- Two three-phase AC buses
- A load on `bus2`
- A real transformer between `bus1` and `bus2`
- Computations: print connections, Y-matrix sweep on the load, network summary

---

## 5.5 Connecting components to buses

**Single connection** (loads, single-terminal devices):

```json
"connected_bus": {
  "bus_id": "bus2",
  "terminal": 1
}
```

**Multiple connections** (transformers, branches):

```json
"connected_buses": [
  { "bus_id": "bus1", "terminal": 1 },
  { "bus_id": "bus2", "terminal": 2 }
]
```

---

## 5.6 Supported component types (JSON)

| `type` | Notes |
|--------|-------|
| `load` | `"values"`: R, L, C (3 values, or 3 per phase) |
| `load_pq` | `"values": [P, Q, …]` |
| `ac_source`, `generator` | Requires `"voltage"` and `"values"` |
| `resistor`, `inductor`, `capacitor` | Per-phase `"values"` array |
| `transformer_real`, `transformer_yy_real`, `transformer_ydelta_real`, `transformer_deltay_real`, `transformer_deltadelta_real` | Object `"values"` with R, L, turns ratio, phase shift; optional `R_magnetizing`, `L_magnetizing`; optional `neutral_primary` / `neutral_secondary`: `"grounded"` (default) or `"floating"` (ungrounded star) |
| `transformer_classic`, `transformer_yy`, `transformer_deltay`, … | Object `"values"` with R, L, M |
| `dc_source` | `"voltage"` (scalar or array), optional `"resistance"` / `"values"` |
| `impedance`, `admittance` | Per-phase or matrix `"values"` |
| `switch` | `"state"` (bool array) or `"closed"` (bool) |
| `transmission_line` | `"values"`: `[R, L, G, C, length]` (5 numbers) |
| `pi_line` | `"values"`: `[R, L, G, C, length]` (5 numbers, as `transmission_line`): one nominal pi section |
| `cable` | `"cable_type"`, `"length"`, `"earth"`, `"conductors"`, `"insulators"`, `"positions"` |
| `overhead_line` | `"length"` (m) or `"length_km"` (×1000), `"earth"`, `"conductor"` (`rc`, `Rdc`, `dsag`, `dsb`, `geometry` = `[Δxbc, ybc, …]`), `"groundwire"` (`count`, `geometry`, `mu_g`) |
| `mmc`, `2lc` | `"converter"` (named values); `"controllers"` optional for mmc, required for 2lc; `"filters"` optional for both — §6.6 |
| `pv_plant`, `wt3_plant`, `wt4_plant` | `"plant"` (named values), `"controllers"`; optional `"filters"` (wt4_plant) — §6.7 |

JSON is validated strictly at load time: unknown keys are rejected. See [`../input-file-format.md`](../input-file-format.md).

Converters and plants use named blocks only. Cases with the old numeric vectors (`converter_params`, `plant_params`, `controller_params`, `filter_params`) stop with a message; `python tools/convert_named_blocks.py case.json` converts them (same model).

---

## 5.7 Computations block

After the network is built, the runner executes each entry in `computations`:

| `type` | Description |
|--------|-------------|
| `print_connections` | Print wiring table |
| `network_summary` | AC/DC area breakdown |
| `y_matrix` | CSV frequency sweep; optional `"component_id"`, `"plot": true` (Bode GUI). A passive element in its own abc / pin frame, a device in dq, whatever steps ran before |
| `stability_assessment` | Impedance-based stability at a cut (§7.6): `"converter_id"` + `"location"` (`"AC"`, `"DC"` or `"device"`), `"location": "system"` (every device), or `"cuts": [{"device", "port"}, …]` with `"name"`; optional `"plot"`, `"plot_type": "bode"` or `"nyquist"`. Writes `<id>_<location>.csv` (or `<name>.csv`), `…_Zin.csv`, `…_ports.txt` |
| `power_flow` / `opf` | Built-network OPF when `case_name` is omitted; CSV cases with `"case_name"` and optional `"dc_case_name"`; optional `"plot_result": true`. Branch `rateA` > 0 and `angmin` / `angmax` are enforced (`rateA` 0 = no limit); writes `opf_exactness.csv` and `opf_binding_limits.csv` (§7) |
| `dqsym` / `time_domain` | Time-domain DQsym on the built network; optional `"plot": true`, `"snapshot_time"` (s) to linearize MMCs and PV/WT plants at that instant (`<name>_eig.csv`, `<name>_participation.csv`), `"csv_file"`, `"initial_state": "steady_state"`, `"res_operating_point"` (`"power_flow"` default / `"parameters"`), `"signals_file"` with `"signal_bus_ids"` / `"signal_element_ids"` (named signals written during the run), `"store_history": false` (no network history in memory) |
| `equivalent_impedance` | Area equivalent (`<area>_Yeq.csv`, `<area>_Zeq.csv`); optional `"location"`, `"park_per_component"`, `"yeff"` |
| `eigen_analysis` | Eigenvalues + participation factors of each converter / RES model (`<id>_eig.csv`, `<id>_participation.csv`) |
| `certificate` | Local device certificates (`<id>_certificate.csv`, `certificates.json`); `"system_check": true` adds the Her(I+H) check at the converter cut |

Use `--no-plot` on the CLI to disable all JSON plot flags (same as C++ examples).

Example:

```json
"computations": [
  { "type": "print_connections" },
  {
    "type": "y_matrix",
    "component_id": "l1",
    "plot": true,
    "frequency_range": { "start": 10, "end": 1000, "points": 20 }
  },
  {
    "type": "stability_assessment",
    "converter_id": "MMC1",
    "location": "DC",
    "plot": true,
    "plot_type": "nyquist"
  },
  {
    "type": "dqsym",
    "t_end": 0.02,
    "output_bus_ids": ["AC1"],
    "snapshot_time": 0.02,
    "plot": true
  }
]
```

Output CSV files go to `"output_directory"` in `simulation` (default `./files/`); `--output-dir <dir>` on the command line overrides it.

`"frequency_range"` (in `simulation` or a computation) is a logarithmic grid `{ "start", "end", "points" }` with 0 < start < end, or a list `{ "frequencies": [...] }` (Hz, finite and non-zero; negative values are allowed). `"step"` is accepted instead of `"points"` but only sets the number of points, (end − start)/step + 1; it is not an increment of the grid.

---

## 5.8 Validation errors

The builder validates:

- Required top-level sections
- Unique bus and component IDs (among the enabled ones)
- Required fields per component type; `pins` an integer ≥ 1
- Bus existence when connecting (`bus_id` must name an enabled bus)
- Known computation types; `component_id`, `converter_id` and cut devices that name enabled components;
  `stability_assessment` with `converter_id` and `location`, `"location": "system"` or `cuts`
- Frequency ranges with 0 < start < end, listed `frequencies` finite and non-zero; `simulation.omega` > 0

`Harmony --validate` runs the same checks. Errors print to stderr and terminate with a non-zero exit code.

---

## 5.9 When to use JSON vs C++

| Use JSON | Use C++ examples |
|----------|------------------|
| Repeatable Y-matrix sweeps | MMC with custom controllers (fine-tune in C++) |
| Batch runs via `--json` | Complex breaker schedules in DQsym (C++ for now) |
| Teaching / case sharing | Full hybrid OPF cases with RES when JSON is insufficient |

[← Building networks](04-building-networks.md) | [Manual index](README.md) | [Next: Component reference →](06-component-reference.md)
