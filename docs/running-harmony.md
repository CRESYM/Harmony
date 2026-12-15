# Running Harmony

![Harmony overview](../install/res/HARMONY_figure.png)

After [building](installation.md), you can run studies in two ways:

- **`HarmonyUI`** — graphical launcher (recommended for interactive use): pick examples, optional plots in the same window, log panel.
- **`Harmony`** — command-line interface for developers, scripts, and CI.

Both use the same solvers and JSON pipeline. Activate the conda environment before either executable.

**Docs map:** [docs/README.md](README.md) · **Tutorials:** [User Manual](manual/README.md) · **CLI detail:** [Chapter 11](manual/11-command-line.md) · **GUI detail:** [Chapter 12](manual/12-harmony-ui.md)

---

## Before you run

1. **Activate the conda environment** (required so DLLs and libraries are found):

   ```bash
   conda activate harmony
   ```

   The prompt should show `(harmony)`.

2. **Use the repository root as the working directory** when possible. Harmony also **auto-detects the repo root** from the executable location (e.g. `build/Release/Harmony.exe` → searches `../../src/examples/…`), so JSON files often work even when the shell cwd is `build/Release`.

3. **Locate the executables:**

   | Platform | HarmonyUI | Harmony (CLI) |
   |----------|-----------|---------------|
   | Windows | `build/Release/HarmonyUI.exe` | `build/Release/Harmony.exe` |
   | Linux / macOS | `build/HarmonyUI` | `build/Harmony` or `build/Release/Harmony` |

   Build HarmonyUI:

   ```bash
   cmake --build build --config Release --target HarmonyUI
   ```

---

## Quick start — HarmonyUI

From the **repository root**:

```bash
conda activate harmony
cmake --build build --config Release --target HarmonyUI

# Windows
build\Release\HarmonyUI.exe

# Linux / macOS
./build/HarmonyUI
```

1. On **Launcher**, pick a **C++ example** or **JSON file** (OPF cases are grouped at the top).
2. Check **Plot** only if you want charts.
3. Click **Run** — output goes to **Log**; charts appear under **Plots** when enabled.

Full UI guide: [User Manual — Chapter 12](manual/12-harmony-ui.md).

---

## Quick start — CLI (`Harmony`)

```bash
conda activate harmony

# Windows
build\Release\Harmony.exe --help
build\Release\Harmony.exe --list-cpp
build\Release\Harmony.exe --cpp stability_check
build\Release\Harmony.exe --json src/examples/json/stability_check.json --verbose

# Linux / macOS
./build/Harmony --help
./build/Harmony --cpp stability_check
./build/Harmony --json src/examples/json/stability_check.json
```

---

## Command-line interface (`Harmony`)

### Modes

| Flag | Description |
|------|-------------|
| `--help`, `-h` | Print usage (includes ASCII banner) |
| `--list-cpp` | List available C++ examples |
| `--list-json` | List JSON files in search paths |
| `--cpp <name>` | Run a C++ example (e.g. `stability_check`, `mmc`, `opf_ac`) |
| `--json <file>` | Run a JSON simulation file |
| `--validate <file>` | Validate a JSON file only (exit code 0 = valid) |
| `--state-names <file>` | Print the DQsym plant state names (`x0`, `x1`, …) of a case as JSON |

### Options

| Flag | Description |
|------|-------------|
| `--no-plot` | Disable GUI plots for C++ examples and JSON `plot` / `plot_result` flags |
| `--verbose`, `-v` | Extra console output |
| `--json-path <dir>` | Replace default JSON search directories (repeatable) |
| `--search-path <dir>` | Append directory for resolving JSON filenames (repeatable) |
| `--set NAME=VALUE` / `--set /json/pointer=VALUE` | Override a parameter or any field before validation (repeatable) — see [Scripting](manual/13-scripting.md) |
| `--output-dir <dir>` | Result folder for this run (overrides `simulation.output_directory`) |

Example names for `--cpp` omit the `example_` prefix: `example_stability_check` → `--cpp stability_check`.

### Default JSON search paths

When `HARMONY_JSON_PATH` is **unset**, Harmony looks for bare filenames in this order:

1. `src/examples`
2. `src/examples/json`
3. `src/json`
4. `examples`
5. `.` (current directory)

**Change defaults permanently** (environment variable):

```bash
# Windows
set HARMONY_JSON_PATH=D:\my_cases;D:\shared\harmony-json

# Linux / macOS
export HARMONY_JSON_PATH=/home/me/cases:/opt/harmony/json
```

**Change defaults for one run** (`--json-path` replaces built-in / env defaults):

```bash
Harmony --json-path D:\cases --json my_network.json
Harmony --json example.json
```

**Append** without replacing defaults:

```bash
Harmony --search-path D:\cases --json my_network.json
```

---

## C++ examples

List and run bundled demonstrations:

```bash
Harmony --list-cpp
Harmony --cpp mmc
Harmony --cpp opf_ac --no-plot
Harmony --cpp dqsym_simple_mmc --verbose
```

Common examples:

| `--cpp` name | Study |
|--------------|--------|
| `stability_check` | Full AC–DC hybrid stability |
| `mmc` | MMC equilibrium and Y-matrix |
| `mmc_gfm` | GFM MMC mode + StabilityEstimate (`H = Y Z_eq`) |
| `certificate_figures` | Paper-style passivity/phase/gate/(P,Q)/local-vs-H certificate plots |
| `opf_ac`, `opf_slo`, `opf_csv`, `opf_csv_1`, `opf_pv`, `opf_wt`, `opf_ieee9`, `opf_ieee39`, … | Optimal power flow (all names starting with `opf`; `Harmony --list-cpp`) |
| `cable`, `ohl` | Line/cable Y-parameter sweeps |
| `wt3_plant`, `wt4_plant`, `pv_plant` | RES models |
| `dqsym_rlc`, `dqsym_simple_mmc` | Dynamic phasor (DQsym) |

See also [Manual Chapter 8 — Certificates](manual/08-certificates.md) for the five certificate workflows (device gate, PnP library, operating region, GFM tuning, local vs system).

Full catalog: [User Manual — Examples](manual/09-examples-catalog.md).

---

## JSON simulations

Define buses, components, and computations in a JSON file. See [input file format](input-file-format.md) and [User Manual Chapter 5](manual/05-json-input.md).

```bash
Harmony --json src/examples/json/mmc.json
Harmony --json src/examples/json/stability_check.json --verbose
Harmony --json src/examples/json/opf_csv.json --no-plot
```

The file can include a `computations` array for post-build steps (`y_matrix`, `opf`, `dqsym`, `stability_assessment`, etc.). Enable plots in JSON with `"plot": true` or `"plot_result": true`; disable from CLI with `--no-plot`.

**HarmonyUI:** Check **Plot** on the Launcher tab (equivalent to omitting `--no-plot`).

---

## Visual Studio

### HarmonyUI (GUI)

1. Set **HarmonyUI** as the startup project.
2. Set **Working Directory** to the **repository root**.
3. Press Run (no command-line arguments needed).

### Harmony (CLI)

1. Set **Harmony** as the startup project.
2. **Project → Properties → Debugging → Command Arguments**, for example:
   - `--cpp stability_check --no-plot`
   - `--json src/examples/json/stability_check.json --verbose`
3. Set **Working Directory** to the **repository root**.

You can also run from **View → Terminal** at the repo root using the commands above.

---

## Output files

Many studies write CSV frequency data to:

```
./files/<element_id>.csv
```

Create `./files` if needed, or set `"output_directory"` in the JSON `simulation` section.

---

## Troubleshooting

| Problem | What to do |
|---------|------------|
| Executable exits immediately (Windows `0xC0000135`) | Run `conda activate harmony` first; dependencies must be on `PATH`. |
| `Unknown C++ example` | Run `--list-cpp` for valid names. |
| JSON file not found | Run `Harmony --list-json`. Use repo root as cwd, a full path, or `--json-path`. |
| Plots block the terminal (CLI) | Use `--no-plot`. In HarmonyUI, leave **Plot** unchecked. |
| OPF fails | The log names the solver and the reason. `Harmony --list-solvers` shows the OPF solvers of the build; choose one with `--opf-solver clarabel` (or `gurobi`, `scip`, `ipopt`). |
| HarmonyUI: no charts | Check **Plot** before Run; JSON needs `"plot": true` or `"plot_result": true`. |
| ImGui focus / plot crash (old builds) | Use current HarmonyUI with embedded **Plots** tab (single window). |

More detail: [User Manual — Troubleshooting](manual/10-troubleshooting.md), [Chapter 11 — CLI](manual/11-command-line.md), [Chapter 12 — HarmonyUI](manual/12-harmony-ui.md).

---

## Related documentation

Documentation map: [`docs/README.md`](README.md).

- [Installation](installation.md) — build the executables
- [HarmonyUI (Chapter 12)](manual/12-harmony-ui.md) — graphical launcher
- [CLI reference (Chapter 11)](manual/11-command-line.md)
- [User Manual](manual/README.md) — workflows and components
- [JSON input format](input-file-format.md) — schema for `--json`
- [Certificates (Chapter 8)](manual/08-certificates.md) — passivity / geometric screens
- [Troubleshooting (Chapter 10)](manual/10-troubleshooting.md)
- [Developer guide](developer-guide.md) · [Maintainer guide](maintainer-guide.md) · [Doxygen](doxygen/README.md)
