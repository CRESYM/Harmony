# Chapter 11 — Command-Line Interface

[← Troubleshooting](10-troubleshooting.md) | [Manual index](README.md) | [Next: HarmonyUI →](12-harmony-ui.md)

---

> **Canonical run guide:** [`../running-harmony.md`](../running-harmony.md) (conda, paths, Visual Studio, troubleshooting). This chapter is the detailed **CLI** reference for the `Harmony` executable.
>
> For interactive use with embedded plots, see [Chapter 12 — HarmonyUI](12-harmony-ui.md).
> Docs map: [`../README.md`](../README.md).

After you have built Harmony (see [Chapter 2 § Build](02-getting-started.md#24-build-the-main-executable)), use the **`Harmony`** executable to run **C++ examples** or **JSON simulation files**. No recompile is needed to switch studies. **`HarmonyUI`** is a separate target for the graphical launcher.

Run from the **repository root** so default JSON search paths resolve correctly:

```bash
conda activate harmony

# Windows
build\Release\Harmony.exe --help

# Linux / macOS
./build/Harmony --help
```

---

## 11.1 Overview

| Mode | Flag | Purpose |
|------|------|---------|
| C++ example | `--cpp <name>` | Run a bundled demonstration program |
| JSON case | `--json <file>` | Build a network from JSON and run configured computations |
| Check only | `--validate <file>` | Validate a JSON file without building or running it (exit code 0 = valid) |
| Plant states | `--state-names <file>` | Build the network and print the DQsym state names of the PV, WT3 and WT4 plants as JSON (`{"WT4": ["x0 stator current d", …]}`), for `x<k>` set-point events |
| Discover | `--list-cpp`, `--list-json` | List available examples or JSON files |
| Help | `--help`, `-h` | Print usage (exit code 0; after an unknown or incomplete argument the usage is printed with exit code 1) |

Common options:

| Flag | Purpose |
|------|---------|
| `--no-plot` | Disable GUI plotting in examples that support it |
| `--verbose`, `-v` | Extra console output |
| `--json-path <dir>` | Replace default JSON search directories (repeatable) |
| `--search-path <dir>` | Append a directory when resolving JSON filenames (repeatable) |
| `--set NAME=VALUE` | Override root parameter `NAME` before validation (repeatable) |
| `--set /json/pointer=VALUE` | Override any field, e.g. `/simulation/frequency_range/points=400` (repeatable) |
| `--output-dir <dir>` | Write all result files to `<dir>` (overrides `simulation.output_directory`; lets parallel runs use separate folders). Also works with `--cpp` for the files written through the common output folder |
| `--csv-precision <n>` | Significant digits in frequency-domain result CSVs (1–17, default 6); `simulation.csv_precision` in the case takes precedence. Also works with `--cpp` |
| `--opf-solver <name>` | OPF solver of this run where the case names none: `gurobi`, `clarabel`, `scip`, `ipopt` or `auto` (JSON and `--cpp`); see [OPF solvers](07-analysis-workflows.md#opf-solvers) |
| `--list-solvers` | Print the OPF solvers of this build and exit |

---

## 11.2 Help and discovery

```bash
./build/Harmony --help
./build/Harmony --list-cpp
./build/Harmony --list-json
```

Example names in `--list-cpp` omit the `example_` prefix (e.g. `stability_check` for `example_stability_check()`).

---

## 11.3 Run a C++ example

```bash
./build/Harmony --cpp stability_check
./build/Harmony --cpp mmc --no-plot
./build/Harmony --cpp opf_csv --verbose
```

Examples that open plot windows respect `--no-plot` (useful on headless machines or in CI). The CLI opens a separate **Harmony Visualization** window and waits for it to close on JSON runs with plots. In **HarmonyUI**, charts appear in the **Plots** tab of the same window instead.

**Visual Studio:** Set **Harmony** as the startup project. In **Project → Properties → Debugging → Command Arguments**, enter for example:

```text
--cpp stability_check --no-plot
```

Set the **working directory** to the repository root.

---

## 11.4 Run a JSON simulation

```bash
./build/Harmony --json example.json
./build/Harmony --json src/examples/example.json --verbose
```

If `<file>` is not found in the current directory, Harmony searches configured paths **in order** (see below).

Built-in defaults (when `HARMONY_JSON_PATH` is unset):

1. `src/examples`
2. `src/examples/json`
3. `src/json`
4. `examples`
5. `.` (current directory)

Override defaults for one run:

```bash
./build/Harmony --json-path /path/to/my_cases --json case_01.json
```

Set defaults for all runs in the shell:

```bash
export HARMONY_JSON_PATH=/path/to/my_cases:/path/to/other     # Linux / macOS: ':' or ';'
set HARMONY_JSON_PATH=D:\cases;D:\other                       # Windows: ';' only (':' belongs to the drive letter)
```

Append a directory without replacing defaults:

```bash
./build/Harmony --search-path /path/to/my_cases --json case_01.json
```

JSON format and component types: [Chapter 5](05-json-input.md) and [`../input-file-format.md`](../input-file-format.md).

### Validate and override (for scripts)

```bash
./build/Harmony --validate my_case.json                       # exit 0 = valid, nothing is run
./build/Harmony --json passives_rlc.json --set R_ohm=12 --no-plot
./build/Harmony --json mmc.json --set /simulation/frequency_range/points=400 --no-plot
```

`--set NAME=VALUE` changes a root named parameter (numeric); a name that is neither a root parameter nor used in the case is an error. `--set /json/pointer=VALUE` changes any field (zero-based array indices; VALUE parsed as JSON). Overrides are applied in order before the strict validation, and also work with `--validate`. Result CSV files are written to `simulation.output_directory` (default `files/` under the working directory) or to `--output-dir <dir>`. Full scripting guide: [Chapter 13](13-scripting.md).

---

## 11.5 Example names (C++)

| CLI name | Topic |
|----------|--------|
| `stability_check` | Full AC–DC hybrid stability study |
| `mmc` | MMC equilibrium, ABCD, Y-matrix |
| `opf_csv`, `opf_csv_1`, `opf_pv`, `opf_wt` | Optimal power flow cases |
| `dqsym_rlc`, `dqsym_simple_mmc`, `dqsym_dsss2` | Dynamic phasor (DQsym) demos |
| `cable`, `ohl` | Cable and overhead line Y sweeps |
| `wt3_plant`, `wt4_plant`, `pv_plant` | RES models |
| `state_space`, `constructors`, `transformer` | Learning / component demos |

Run `./build/Harmony --list-cpp` (or `build\Release\Harmony.exe --list-cpp` on Windows) for the full list registered in `src/ui/cli.cpp`.

---

## 11.6 JSON computations from the CLI

When using `--json`, the `computations` array in the file runs after the network is built. Supported types include:

| `type` | Description |
|--------|-------------|
| `print_connections`, `network_summary` | Wiring and area summary |
| `y_matrix` | Y-parameter frequency sweep to CSV |
| `stability_assessment` | Impedance-based stability (needs converters in model) |
| `opf`, `power_flow` | OPF of the built network, or with `"case_name"` (CSV prefix under `src/data/`) of a CSV case; optional `"plot_result": true` |
| `dqsym`, `time_domain` | DQsym time-domain run on the built network; optional `"plot": true`, `"snapshot_time"` |
| `stability_scan` | Stability boundary scan over one variable (e.g. share of grid-following generation), §7.6 |

Environment: `HARMONY_THREADS` sets the number of threads of the exact Nyquist count (default: all cores, at most 16; `1` runs it sequentially; the result is the same).

Plot flags in JSON are ignored when you pass `--no-plot` on the CLI.

Example DQsym block:

```json
{
  "type": "dqsym",
  "dt": 2.0e-5,
  "t_start": 0.0,
  "t_end": 0.1,
  "frequency": 50,
  "n_keep": 5,
  "output_bus_ids": ["bus1"],
  "snapshot_time": 0.1,
  "plot": true
}
```

`"snapshot_time"` linearizes each MMC and PV/WT plant at the nearest stored sample (frozen `x,u`, not Newton). With `"plot": true`, Harmony opens eigenvalue / participation / Bode-Nyquist tabs; with `--no-plot` it still writes transfer-function CSV. Optional `"frequency_range"` overrides the default 0.1 Hz–10 kHz sweep.

---

## 11.7 Runtime issues

### Executable exits immediately (Windows)

Exit code `0xC0000135` usually means a dependency DLL is not on `PATH`. Activate the conda environment before running:

```bash
conda activate harmony
./build/Harmony --help
```

### JSON file not found

Use an explicit path, or add `--search-path`. Confirm the file exists:

```bash
./build/Harmony --list-json
```

### Plots block the terminal

JSON runs with `"plot": true` or `"plot_result": true` keep the CLI open until the **Harmony Visualization** window closes. Use `--no-plot`, or use **HarmonyUI** with the **Plot** checkbox for interactive viewing without blocking a script.

More build and environment issues: [Chapter 10](10-troubleshooting.md).

---

## 11.8 Adding new examples (developers)

To expose a new C++ example on the command line, register it in `src/ui/cli.cpp`. You do not need to edit `src/main.cpp` or rebuild to switch between already-registered examples. New examples appear automatically in **HarmonyUI** dropdowns after rebuild.

[← Troubleshooting](10-troubleshooting.md) | [Manual index](README.md) | [Next: HarmonyUI →](12-harmony-ui.md)
