# Chapter 12 — HarmonyUI (graphical launcher)

[← Command-line interface](11-command-line.md) | [Manual index](README.md) | [Docs map](../README.md) 

---

Harmony ships two executables after a normal build:

| Executable | Audience | Purpose |
|------------|----------|---------|
| **`HarmonyUI`** | Interactive use | Pick examples or JSON files, run studies, view plots in-app |
| **`Harmony`** | Developers, CI, scripts | Full CLI (`--cpp`, `--json`, `--list-cpp`, …) |

Both link the same solvers and JSON pipeline. The CLI is unchanged for automation and batch runs.

---

## 12.1 Build and launch

From the repository root with `(harmony)` active:

```bash
conda activate harmony
cmake --build build --config Release --target HarmonyUI

# Windows
build\Release\HarmonyUI.exe

# Linux / macOS
./build/HarmonyUI
```

Build both targets:

```bash
cmake --build build --config Release --target Harmony --target HarmonyUI
```

Typical output paths:

| Platform | HarmonyUI | Harmony (CLI) |
|----------|-----------|---------------|
| Windows | `build/Release/HarmonyUI.exe` | `build/Release/Harmony.exe` |
| Linux / macOS | `build/HarmonyUI` | `build/Harmony` |

**Visual Studio:** Set **HarmonyUI** as the startup project to launch the GUI. Set **Working Directory** to the **repository root** so JSON examples and `src/data/` OPF cases resolve correctly.

---

## 12.2 Main window layout

HarmonyUI uses a single window with three sections (top buttons):

| Section | Contents |
|---------|----------|
| **Launcher** | HARMONY banner, example/JSON picker, **Plot** checkbox, **OPF solver** list, **Run**, **Validate JSON**, PNG output directory |
| **Plots** | Interactive charts (Bode, Nyquist, OPF network, DQsym waveforms, …) when **Plot** was checked for the run |
| **Log** | Live stdout/stderr from the solver |

After a successful run with **Plot** enabled, HarmonyUI switches to the **Plots** section automatically.

---

## 12.3 Running a study

1. Open **Launcher**.
2. Choose **C++ example** or **JSON file**.
3. Select a case from the dropdown (OPF examples are grouped at the top).
4. Optionally check **Verbose log**, and choose the **OPF solver** (the solvers of this build; *automatic*
   takes `HARMONY_OPF_SOLVER`, else the first usable one; a solver named in the JSON case itself wins, as with
   `--opf-solver`; see [OPF solvers](07-analysis-workflows.md#opf-solvers)).
5. Check **Plot** only if you want charts (default is off — headless-friendly).
6. Click **Run**.

Runs execute on a **background thread** so the window stays responsive. Status and solver output appear in **Log**.

### Plot checkbox

| **Plot** | Behaviour |
|----------|-----------|
| Unchecked | Solvers run; no charts (same idea as `Harmony --no-plot`) |
| Checked | When the JSON computation sets `"plot": true` or `"plot_result": true`, charts appear under **Plots** |

JSON plot flags are still honoured only when **Plot** is checked in HarmonyUI.

### Stability plots (Nov 2026)

- **Network view.** A stability cut with more than one dq port (the whole system, a multi-port cut, a converter at all its ports) opens a *Network view* tab instead of the entries of H: the characteristic loci around −1 (the locus closest to −1 in red, its closest approach as a dot, the unit circle in grey), the mode shape (participation of each device in that locus), min |1+λ| over frequency and the phase of the determinant the exact count was taken on. The line above the plots gives the closest approach, the critical mode (frequency and damping ratio) and the verdict of the count. Below a minimum size the tab scrolls.
- **Stability scan.** A `stability_scan` opens a tab with the damping ratio of the critical mode and the closest approach to −1 over the scan variable (green: acceptable, red: not acceptable, orange: the bisected boundary) and the closed-loop RHP poles Z of the exact count.

---

## 12.4 OPF examples

All bundled OPF cases are listed in the dropdowns (whatever OPF solver the build has):

**C++ (Launcher → C++ example → OPF group):**

- every example whose name starts with `opf` (`opf_ac`, `opf_slo`, `opf_csv`, `opf_csv_1`, `opf_pv`, `opf_wt`, `opf_single_area`, `opf_double_area`, `opf_all_components`, `opf_ieee9`, `opf_ieee9_hvdc`, `opf_ieee39`, `opf_ieee39_hvdc`, `opf_rts24_hvdc`), and `point2point_case`, `stability_check`

**JSON (Launcher → JSON file → OPF group):**

- the JSON twins of the same examples, e.g. `opf_csv.json` — CSV OPF (`ac5` + `mtdc3` under `src/data/`)

The OPF uses the first usable solver of the build (Clarabel, Ipopt, Gurobi, SCIP) unless the case names one; see [OPF solvers](07-analysis-workflows.md#opf-solvers). Without any solver, OPF runs fail with an error in **Log**; other studies still work.

---

## 12.5 Saving plots as PNG

- **Per tab:** In **Plots**, each chart tab has a **Save PNG** button (top-right of the tab).
- **All tabs:** **Save all tabs as PNG** on the Plots toolbar saves every open chart.
- **Output directory:** Set **PNG output directory** on the Launcher tab (default: `.`).

PNG capture uses the HarmonyUI window; plots are embedded in the same process (no separate plot window).

---

## 12.6 Validate JSON

On the Launcher tab, with **JSON file** selected, click **Validate JSON** to parse and schema-check the file without running solvers. Errors are written to **Log**.

---

## 12.7 CLI vs HarmonyUI (plotting)

| Aspect | HarmonyUI | `Harmony` CLI |
|--------|-----------|---------------|
| Plot window | **Plots** tab (same process) | Separate **Harmony Visualization** window (background thread) |
| Disable plots | Leave **Plot** unchecked | `--no-plot` |
| Wait for plots | Window stays open; switch tabs freely | JSON runs block until the plot window closes (unless scripted) |
| Automation | Manual launcher | Scripts, CI, `--verbose`, env paths |

Developers and CI should keep using:

```bash
Harmony --json src/examples/json/stability_check.json --no-plot
Harmony --cpp opf_csv --verbose
```

---

## 12.8 Troubleshooting

| Problem | What to do |
|---------|------------|
| Examples / JSON not found | Run HarmonyUI from the **repo root**, or type a full path in **Or path / filename**. Click **Refresh list**. |
| OPF fails | Check **Log**: it names the solver and the reason. `Harmony --list-solvers` shows the solvers of the build ([OPF solvers](07-analysis-workflows.md#opf-solvers)). |
| No **Plots** tab content | Enable **Plot** before **Run**; JSON must include `"plot": true` or `"plot_result": true` on computations. |
| DLL error on start (Windows `0xC0000135`) | `conda activate harmony` before launching. |
| ImGui / focus errors (older builds) | Update to a build with **embedded plots** (single window). Do not run HarmonyUI and the old separate visualization window together. |

More: [Chapter 10 — Troubleshooting](10-troubleshooting.md), [`../running-harmony.md`](../running-harmony.md).

---

## 12.9 Related documentation

- [`../README.md`](../README.md) — documentation index
- [`../running-harmony.md`](../running-harmony.md) — conda, paths, CLI flags
- [Chapter 11 — Command-line interface](11-command-line.md) — `Harmony` executable reference
- [Chapter 13 — Scripting](13-scripting.md) — Python, MATLAB/Octave and Julia
- [Chapter 14 — Web GUI](14-web-gui.md) — browser-based network editor with live result plots
- [Chapter 9 — Examples catalog](09-examples-catalog.md) — JSON files in `src/examples/json/`
- [Chapter 5 — JSON input](05-json-input.md) — `computations` and plot flags
- [Chapter 10 — Troubleshooting](10-troubleshooting.md)

[← Command-line interface](11-command-line.md) | [Manual index](README.md) | [Next: Scripting →](13-scripting.md)
