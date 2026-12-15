# Chapter 14 — Web GUI (network editor)

[← Scripting](13-scripting.md) | [Manual index](README.md) | [Docs map](../README.md)

---

The web GUI is a browser-based editor for Harmony networks. You draw a network (or open an example), set the computations, press **Run**, and the results appear as Bode, Nyquist and time-domain plots next to the diagram. It writes ordinary Harmony JSON, so everything you build can also be run from the command line ([Chapter 11](11-command-line.md)) or from scripts ([Chapter 13](13-scripting.md)).

It complements **HarmonyUI** ([Chapter 12](12-harmony-ui.md)), which launches existing examples; the web GUI is for **building and editing** networks.

![Web GUI after a stability assessment of mmc_unbalanced_rlc: Run tab on the left, network in the middle, H and Zin plots on the right](../assets/web-gui/web-gui-run-results.png)

```text
┌────────────────────────────────────────────────────────────────────────────────────┐
│ Harmony  case title  path                Undo Fit Download Save Validate ▶Run  ●   │
├──────────────────────┬──────────────────────────────────────┬──────────────────────┤
│ Examples │Components │                                      │ Results    run ▾     │
│ Run │ Properties     │        network diagram               │ ┌──────────────────┐ │
│                      │   (always visible: buses, devices,   │ │ R1  Bode|Nyquist │ │
│  tab content         │    connections, AC / DC colours)     │ │  |Y| (dB)        │ │
│                      │                                      │ │  phase (°)       │ │
│                      │                                      │ └──────────────────┘ │
│                      │                                      │ ▸ Log                │
└──────────────────────┴──────────────────────────────────────┴──────────────────────┘
```

---

## 14.1 Start the GUI

The GUI is a web page served by a small Python server that calls the `Harmony` executable. Requirements: the `harmony` conda environment created from `environment.yml` (it includes the Python package) and a built `Harmony` target.

**Windows:** double-click **`HarmonyGUI.bat`** in the repository root. It activates the `harmony` environment, installs the Python package if it is missing, and opens the GUI in your browser. Close the console window to stop the GUI.

**Linux / macOS:** `./harmony-gui.sh`

**Any platform, from an activated `harmony` prompt** (e.g. Visual Studio → View → Terminal):

```bash
python -m harmony gui            # opens http://127.0.0.1:8765 in your browser
```

Visual Studio users can also add `HarmonyGUI.bat` under **Tools → External Tools** to start the GUI from the menu.

Options (also for `HarmonyGUI.bat`): `--port 8770`, `--exe <path>` (a Harmony executable outside `build/`), `--no-browser`. The server listens on `127.0.0.1` only, so the GUI is not reachable from other machines.

The status pill in the top-right corner shows which `Harmony` executable is used. **Server offline** means the page cannot reach the Python server; **Harmony executable not found** means the server is running but cannot find it: build the `Harmony` target first (or start the GUI with `--exe <path>`).

The built web page is in `gui/dist`. You only need Node.js if you change the GUI source (§ 14.7).

---

## 14.2 Examples tab

![Examples tab with mmc_unbalanced_rlc opened](../assets/web-gui/web-gui-examples.png)

Lists the JSON cases in `src/examples/json/`, `src/examples/` and, if it exists, your own `cases/` folder (add more folders with the `HARMONY_GUI_CASES` environment variable, separated by `;` on Windows and `:` elsewhere). Search filters by name, description, component type and computation. Cases with an OPF computation are marked **OPF · Gurobi** because they need a Gurobi licence.

- **Click a case** to load it. Every bundled example comes with a single-line layout (`<case>.layout.json`); other cases are laid out automatically with ELK the first time. Your arrangement is remembered in the browser and saved next to the case by **Save…** (§ 14.6).
- **＋ New network** starts an empty network.
- **Open file…** loads any Harmony JSON file from your computer.
- **Import network…** converts a MATPOWER case (`.m`, `.mat`) or a CGMES model (`.zip` of EQ/SSH/TP/SV, `.xml`) into a Harmony case on the server (§ 13.4, *Importing MATPOWER and CGMES networks*) and opens it with an ELK layout. Warnings (several voltage levels, DC data not imported, no CGMES costs) are listed under the buttons. CGMES needs `pip install pypowsybl` where the server runs.

---

## 14.3 Components tab and drawing

![Components tab: a small network drawn from the palette (AC source, resistor, load, two AC buses)](../assets/web-gui/web-gui-components.png)

The palette holds every JSON component type, grouped as in the component catalogue (`schema/harmony-components.json`): buses, loads and sources, passives, lines and cables, transformers, converters and renewables.

1. **Drag** a block onto the diagram (or double-click it to drop it in the centre). New blocks get the working default parameters from the bundled examples, e.g. a complete MMC or PV plant.
2. **Connect** a block by dragging from one of its terminal dots to a bus bar. Two-port devices have terminal 1 on the left and terminal 2 on the right; the MMC has its **AC** side on terminal 1 and its **DC** side on terminal 2. Sources can optionally connect terminal 2 to a ground/return bus.
3. When you connect a block, the GUI copies the bus `location` (and its `pins`, for types that need them) to the block. An MMC gets the location `AC…_DC…` from its two buses.
4. Drag blocks and buses to arrange them; drag the end handles of a selected bus bar to make it longer. **Delete**/**Backspace** removes the selection, **Ctrl+Z** undoes.

Arranging the diagram:

| Action | How |
|---|---|
| Automatic layout | **Auto-layout** in the top bar (ELK layered single-line layout: buses as bars, series devices between them, shunt devices below, ground at the bottom). **Ctrl+Z** restores the previous arrangement. |
| Select several | Shift/Ctrl+click, or Shift+drag a box; **Ctrl+A** selects all |
| Align / distribute | With two or more blocks selected, a toolbar at the bottom of the canvas aligns left/centre/right or top/middle/bottom, and (three or more) distributes them evenly |
| Copy, paste, duplicate | **Ctrl+C**, **Ctrl+V**, **Ctrl+D**. Pasted blocks get new ids (`BUS3`, `MMC2`, …); connections between copied blocks are kept |
| Dark mode | ☾ / ☀ in the top bar (remembered by the browser; diagram exports are always light) |

**Presets.** A configured block (for example a tuned MMC) can be kept with **Save as preset** in the Properties tab. Presets appear under **My presets** at the top of the Components tab and are dragged in like any other block (id and location are set when it is placed). **Export** / **Import** there share a preset library as a JSON file. Presets are stored in the browser.

Colours: AC buses and connections are blue, DC are orange, AC/DC converters violet. Disabled elements (`"enabled": false`) are faded.

---

## 14.4 Properties tab

Clicking a block or bus opens it here:

![Properties of MMC1: terminals and the converter / controllers blocks](../assets/web-gui/web-gui-properties.png)

- `id` (renaming updates computations that refer to it), `location`, `pins`, `enabled`;
- the terminals and the buses they connect to;
- every parameter of the component. Blocks are shown as groups, e.g. the MMC `converter` (`omega_0`, `P_nom`, …, `t_delay`) and `controllers` (one group per loop with `kp`, `ki`, `ref`). In `controllers` and `filters`, **+ add** switches a loop or filter on and **×** switches it off. Plant blocks with optional values (PV: `G`, `diode_ideality`; WT4: `pitch_speed_gain`, `P_aero_max_pu`, `pitch_rate_deg_s`; WT3: `Rconv_ohm`, `Imag_pu`, `NLL_pu`, `Sconv_VA`, `control_mode`, `Rbrk_ohm`, `Ptorque_base_W`, `Prated_W`, `gsc_only`, `gsc_delay_s`) show **+ add optional value** under the block; values that the reader takes only together (the three WT3 losses, which the WT3 additions need) are added and removed as a group, and **×** goes back to the built-in default. Long vectors are shown as labelled tables. Any numeric field also accepts the **name of a parameter** from the Run tab;
- **+ add option…** under the parameters and inside every group (e.g. `control_options` of an MMC, `machine`, `exciter`, `governor`, `pss` of a generator, `island_voltage_loop`): the keys of the component that are not set yet, from the input schema (`schema/harmony-input.schema.json`, the list `Harmony --validate` checks against). An added key starts at its default (an object with its required keys); its description is the tooltip; **×** removes an optional key again. Choices (e.g. `decoupling_frequency`) are drop-down lists.
- **Edit JSON** for the raw component JSON (for cables, overhead lines and other nested data).

---

## 14.5 Run tab and results

The Run tab holds everything that is not drawn:

| Section | Content |
|---------|---------|
| Case | title, default frequency range, **OPF solver** (`default`, `gurobi`, `clarabel`, `scip`, `ipopt`; see [OPF solvers](07-analysis-workflows.md#opf-solvers)) |
| Parameters | named parameters (`"parameters"`), editable values; add or remove |
| Computations | the `computations` list: Y-matrix sweep, stability assessment, eigenvalues & participation, device certificates, equivalent impedance (area), OPF, time domain (DQsym), network summary, print connections. Each row opens to show its options (component, converter, location, frequency range, `quantity`, `yeff`, `initial_state`, …). A stability assessment has a **cut** selector: AC port, DC port, whole device, whole system, or several ports (a list of device + port rows with an output name) |
| Parameter sweep | sweep a named parameter or any field (JSON pointer) over a list or a range (linear/log, up to 50 values); one run per value |

- The checkbox on a computation includes it in **Run**; **▶** on a row runs only that computation.
- **+ add option…** in the Case section and in every computation: the simulation and computation keys of the schema without their own control (e.g. `nominal_power`, `csv_precision`; `file_prefix`, `signals_file`, `switch_on_resistance`), typed by the schema (check box, number, choice, list).
- **Validate** runs `Harmony --validate` on the current network (no simulation) and shows the result. Errors use Harmony's own messages, e.g. *unknown key* or *bus 'B9' not found*.
- **Run** saves the network to `runs/gui_<title>_<timestamp>/case.json`, starts Harmony there and streams the console output to the **Log** at the bottom of the right panel.

When the run finishes, the right panel shows one card per result file:

| Result | Plot |
|--------|------|
| `y_matrix` | `|Y|` (dB S) and phase of the selected entries; switch to Nyquist |
| `stability_assessment` (one port, device, several ports, system) | `H` (or `Zeq`) and `Zin` transfer functions with the stability verdict; the port order is in `<stem>_ports.txt` |
| `time_domain` | abc waveforms per output group (the GUI adds `csv_file` automatically) |
| `eigen_analysis` | eigenvalue map with damping lines (filter ζ < 30 %); click a mode for its participation factors |
| `certificate` | table with the local gate (pass/block) and the system Her(I+H) check per device, the individual checks and the passivity index vs frequency |
| `equivalent_impedance` | `Yeq` / `Zeq` of each area, like a Y-matrix card |

**Stability verdict.** For every converter result the GUI computes the characteristic loci of H and reports gain/phase margin and the closest approach to −1. When the run wrote the exact generalized Nyquist count (`<stem>_nyquist.json`, §7.6), that count decides the verdict, and the row shows *RHP poles Z (P, N)*. Hover over it for the frequency range, the devices with open-loop RHP poles and any notes. A summary at the top of the results and a badge on the converter in the diagram show *stable* / *marginal* / *unstable* with an icon (not colour only); certificate results add a *cert* badge. The **Loci** button on an H card draws the generalised Nyquist plot. The margins row also shows the critical mode (frequency and damping ratio ζ, red when negative) when the study found one (§7.6).

**Network view and stability scan.** A cut with more than four ports (the whole system of a larger network) shows a *network view* card: the characteristic loci with the closest locus in red, *Distance to −1* (min |1+λ| in dB over frequency), *Exact count* (phase of the determinant) and the mode shape with the device names. A `stability_scan` shows a card with the boundary, and the damping of the critical mode, the distance to −1 and Z over the scan variable (green: acceptable, red: not acceptable, dashed: boundary); hover a point for its verdict, mode and dominant device. The studies of the single values (`<name>_scan/point_<k>/`) are not listed as results.

**Sweeps and comparison.** A sweep shows one curve per value in the same card (legend = value). The 📌 button pins a run; later runs are drawn dashed on top of the pinned one.

**Views.** `dq` / `+/−` switches a 2×2 result between the dq frame and the modified sequence frame (Y_pn = A Y_dq A⁻¹). *Compare with* overlays another result of the same size (e.g. the `yeff` variant).

**Reference curves.** **+ Reference** loads a CSV (Harmony format, or columns `frequency_Hz, <name>_<entry>_Re, <name>_<entry>_Im`, e.g. `benchmarking/PSCAD/pscad_pv/results/admittance.csv`) and overlays it dashed. The card reports the mean and maximum relative error, its frequency and the max |Δ| in dB per entry over the common frequency points.

**Time-domain options.** The time-domain computation has *set-point events* (steps, ramps or first-order lags of a reference: device, quantity, time, new value, ramp duration, lag, start value), with *states…* next to a PV, WT3 or WT4 plant: it asks the server for the plant's state names (`Harmony --state-names`) and sets the event to the chosen state `x<k>`; *timed breakers* (element, time, closes / opens); `measurement_filter_hz`, `mmc_start_ramp`, `mmc_precharge_voltage_V` and `mmc_pll_release` (cold start of MMCs, chapter 7). Cables and overhead lines have *line model* (ladder / wideband) in the Properties tab. An OPF case that reads CSV case files (`opf_ieee39`, `opf_ieee9_hvdc`, `opf_rts24_hvdc`, …) has no buses or components in its JSON; the canvas draws the network of its `src/data/<case>_*.csv` files (server request `GET /api/csv_case`) in the OPF network view with the case data: |V| set-points as labels, generation and load set-points on the buses, r and x of the branches, converter P and Q set-points. After a run the OPF solution card shows the solved network as for any OPF case.

**OPF network.** The AC/DC OPF card draws buses, branches (coloured by |S|) and converters. Each connected part is laid out separately and the labels are pushed apart. Drag to pan, Ctrl + wheel (or **+** / **−**) to zoom, double-click or **Fit** to reset. Hover a bus or branch for its values.

**Zoom.** Drag across a plot to zoom to that range (in eigenvalue and Nyquist plots the box sets both axes); Ctrl + wheel (⌘ + wheel on macOS) zooms about the cursor, Shift + wheel zooms the vertical axis only. The y axis rescales to the visible range. Double-click or **Reset zoom** shows everything again. The magnitude and phase plots of a card zoom together.

**Linearize or continue at t\* (DQsym).** Click a time-domain plot to place a dashed marker at t\*. **Linearize at t\*** re-runs the case up to t\* with `snapshot_time` = t\* and adds, for every MMC and PV/WT plant, the eigenvalues, participation factors, Y(f) and impedance margins at that operating point. **Continue from t\*** re-runs the case to t\* + Δt. Both repeat the run up to t\* (the simulation is deterministic, so the waveform up to t\* is the same).

**Export.** Each card exports PNG, SVG or PDF at IEEE single (3.5 in) or double (7.16 in) column width. *Style: Paper* (default for Bode, Nyquist, loci, time-domain and eigenvalue cards) renders the figure on the server with `harmony.plotting`, the same matplotlib style as the figures in `benchmarking/` (Computer Modern, magnitude and phase columns, LaTeX labels); it keeps the current zoom and the t\* marker. *Style: As shown* saves the on-screen chart (300/600 dpi, optional serif font). **Export diagram** in the top bar saves the network diagram as PNG or SVG.

![dqsym_mmc: frequency responses and the time-domain waveforms (state_abc1, phases a, b, c) with the hover read-out](../assets/web-gui/web-gui-time-domain.png)

Entry chips (`Y11`, `Y22`, …) select which matrix entries are drawn; for large matrices the diagonal is shown first. Hover a plot for the values at that frequency. Clicking a card title selects the component on the diagram, and selecting a component moves its results to the top. Earlier runs stay available in the run selector at the top of the panel. Each run folder is kept under `runs/` so you can open the CSV files in other tools.

---

## 14.6 Saving

- **Save…** writes the case (relative to the repository root, default `cases/<title>.json`) together with the diagram layout in `<name>.layout.json`. Harmony ignores the layout file; the GUI uses it the next time you open the case. Cases saved in `cases/` appear in the Examples tab.
- **Download JSON** saves the case through the browser.

The JSON is exactly what `Harmony --json` reads: opening an example and saving it again keeps every component, connection and computation.

---

## 14.7 For developers

```text
gui/                       React + React Flow (@xyflow/react), built with Vite
├── src/App.jsx            layout, state, editing, run handling
├── src/model.js           JSON case <-> diagram conversion, quick layered layout
├── src/layout.js          ELK single-line layout (also used by scripts/layouts.mjs)
├── src/AlignBar.jsx       align/distribute toolbar; presets.js: user presets
├── src/nodes.jsx          bus and component nodes; symbols.jsx: SLD symbols
├── src/edges.jsx          terminal-to-bus connection lines
├── src/tabs/*.jsx         Examples, Components, Run, Properties tabs
├── src/ResultsPanel.jsx   result cards; charts.jsx: SVG line charts
└── dist/                  built page served by the Python server
bindings/python/harmony/server.py   HTTP API used by the page
```

```bash
cd gui
npm install
npm run dev        # http://localhost:5173, proxies /api to python -m harmony gui --no-browser
npm run build      # updates gui/dist (commit it so users do not need Node.js)
```

`node gui/scripts/layouts.mjs` writes the ELK layout of every bundled example that has none yet (`--force` rewrites all).

The palette, terminals and default parameters come from `schema/harmony-components.json`; after adding a component type to Harmony, add it to `tools/generate_component_catalog.py`, run the script and rebuild the GUI. The API is listed at the top of `server.py`.

[← Scripting](13-scripting.md) | [Manual index](README.md) | [Docs map](../README.md)
