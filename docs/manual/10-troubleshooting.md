# Chapter 10 — Troubleshooting

[← Examples catalog](09-examples-catalog.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Command-line interface →](11-command-line.md) | [HarmonyUI →](12-harmony-ui.md)

---

> **Running Harmony:** [`../running-harmony.md`](../running-harmony.md) — conda activation, working directory, CLI flags, and common run failures.

## 10.1 Build and environment

### `(harmony)` not shown in terminal

Conda environment is not activated.

```bash
conda activate harmony
```

On Windows in Visual Studio, ensure miniconda was installed with **Add to PATH**. See [`../installation.md`](../installation.md).

---

### Gurobi is not found

Gurobi is optional and is loaded at run time (November 2026): Harmony builds and starts without it, and uses it when it finds its library. `Harmony --list-solvers` prints where Gurobi was found, or why not. Harmony looks, in this order, at:

1. `HARMONY_GUROBI_LIBRARY`: the full path of `gurobiXXX.dll` (Windows), `libgurobiXXX.so` (Linux) or `libgurobiXXX.dylib` (macOS);
2. `GUROBI_HOME` (set by the Gurobi installer): its `bin` (Windows) or `lib` folder;
3. the installation given with `-DGUROBI_PATH=...` at configure time (optional);
4. the usual installation folders: `C:\gurobi*\win64`, `/opt/gurobi*/linux64`, `/Library/gurobi*/macos_universal2`;
5. the system library path (`PATH`, `LD_LIBRARY_PATH`, `DYLD_LIBRARY_PATH`).

Any Gurobi from 9.5 on works; the newest one found is used.

---

### CMake cannot find SymEngine / Eigen / SUNDIALS

Recreate the conda environment:

```bash
conda env remove -n harmony
conda env create -f environment.yml
conda activate harmony
```

Build always from an activated `(harmony)` environment.

---

### Link errors on Windows (Debug vs Release)

Gurobi provides separate C++ wrapper libraries for Debug (`gurobi_c++mdd*.lib`) and Release (`gurobi_c++md*.lib`). Harmony's CMake selects them by configuration. Do not mix Debug Harmony with Release Gurobi libraries.

---

## 10.2 Runtime errors

### `[WARNING] Pin mismatch`

An element terminal's pin count does not match the connected bus.

**Fix:** Set bus `pins` equal to element phases for that terminal. Converters: terminal 1 = AC pins (3), terminal 2 = DC pins (2).

---

### Gurobi license error at OPF

Obtain or refresh a Gurobi license (`grbgetkey` for academic licenses), or use another solver: `--opf-solver clarabel` (or `scip`, `ipopt`), or `"opf_solver"` in the `simulation` block. With the automatic choice a Gurobi without a licence is passed over when the build has another solver.

---

### `OPF solver '...' is not in this build of Harmony`

`Harmony --list-solvers` prints the solvers of the build. A solver is added by installing its library and running CMake again: `conda env update -n harmony -f environment.yml` installs SCIP, Ipopt and Rust (for Clarabel); Gurobi needs no rebuild: install Gurobi and its licence (see *Gurobi is not found*). The line `OPF solvers in this build: ...` of the CMake output shows the result.

---

### Clarabel is not built

CMake needs `cargo` and `rustc` (conda package `rust`) and access to GitHub at configure time. It looks for them in the active conda environment first, then on the PATH, then in rustup's `%USERPROFILE%\.cargo\bin`, and runs `rustc --version` and `cargo --version` once: a toolchain that does not work leaves Clarabel out with a message (`Clarabel: '...rustc --version' failed, solver left out`) instead of failing the build. Without `cargo` the configure output says `Clarabel: cargo (Rust) not found, solver left out`.

Build in the conda environment `harmony` (prompt `(harmony)`, not `(base)`): it has Rust, so no rustup installation is involved. On Windows, `powershell -ExecutionPolicy Bypass -File tools\build.ps1 [-GurobiPath C:\gurobi1301\win64]` activates (or creates) the environment, configures, builds Clarabel first and then Harmony, HarmonyUI and the tests. A rustup toolchain that is half installed (errors such as `could not rename ... .partial`, `detected conflict`, or `program not found` from `autocfg`) is repaired with `rustup toolchain uninstall stable` and `rustup toolchain install stable --profile minimal`; `-DHARMONY_FETCH_CLARABEL=OFF` builds without Clarabel. A Clarabel.cpp tree built elsewhere (`cargo build --release` in its `rust_wrapper` folder) can be given with `-DCLARABEL_ROOT=<folder>`.

---

### `./files/` write failure

Harmony now creates the output folder itself (`simulation.output_directory`, default `./files`, or `--output-dir <dir>`). If writing still fails, the folder is not writable (permissions, a file with the same name, or a synced/locked folder): choose another one with `--output-dir`.

### DQsym: `the network equations are singular`

The MNA system has no unique solution: a sub-network without any connection to ground or a source (e.g. a floating DC side), a loop of ideal voltage sources, or a cut-set of current sources. Nodes reached only through inductors are handled automatically: their inductor currents are constrained exactly (log line `[SSM] ... their inductor currents are constrained exactly`), and a group of nodes that floats as a whole gets a voltage reference (`[SSM] ... their mean voltage is the reference`). No element is added to the network. A current injected into a node with only inductive branches is reported as an error; such a node needs a capacitance or a resistive path in the case itself.

### DQsym: `power flow did not converge` / `[WARN] DQsym start fallback`

The requested P, Q cannot be delivered through the network (too weak a connection, or a voltage far from the plant rating), or a device has no equilibrium at the solved point; the run then starts the devices from their parameters, not from an operating point of the network (every such fallback prints a `[WARN] DQsym start fallback: …` line on stderr). Check the line data and set-points, or use `"res_operating_point": "parameters"` to start from the plant parameters.

### DQsym: `... is rated for 60 Hz but the DQsym run uses 50 Hz`

A RES plant model and the DQsym run use different fundamental frequencies. Set `"frequency"` of the dqsym computation to the plant frequency (or change the plant data).

### DQsym: transformer with `phase_shift`

A three-phase `transformer_real` with a phase shift has a time-domain model (the shift is made by the windings,
§6.3). Only a transformer with one pin and a phase shift is refused: on one phase alone a complex turns ratio has no
time-domain equivalent.

---

### Plot window does not appear (CLI)

- Plots are enabled by default in most C++ examples
- Headless/remote sessions may lack OpenGL/GLFW display
- Disable plots from the CLI: `Harmony --cpp stability_check --no-plot`
- JSON plots need `"plot": true` or `"plot_result": true` in the computation block

### HarmonyUI / ImGui blank window or immediate exit (Linux / macOS)

- Install system OpenGL/GLFW packages (see [`../installation.md`](../installation.md)): on Ubuntu, `libgl1-mesa-dev`, `libx11-dev`, and `libglfw3-dev`.
- Run from a local desktop session with a GPU/display (`echo $DISPLAY` set on Linux; not SSH without X forwarding).
- Rebuild after updating Harmony — Linux/macOS use OpenGL 3.x context hints before creating the GLFW window.
- Use `--no-plot` on headless CI machines; GitHub Actions only **compile** HarmonyUI, they do not run the GUI.

### No charts in HarmonyUI

- Check **Plot** on the Launcher tab before clicking **Run** (default is off)
- JSON must include `"plot": true` or `"plot_result": true` on the relevant computation
- After a run with plots, open the **Plots** section (HarmonyUI switches there automatically)

### HarmonyUI crash or ImGui focus errors

Older builds opened plots in a second GLFW/ImGui window, which could trigger `PopFocusScope()` errors. Current **HarmonyUI** embeds plots in the **Plots** tab (single window). Rebuild **HarmonyUI** from an up-to-date source tree.

### Save PNG button missing or clipped

Rebuild **HarmonyUI** — plot toolbar sizing was adjusted for larger fonts. Use **Save all tabs as PNG** on the Plots toolbar if a per-tab button is off-screen.

---

### JSON input: `unable to initialize simulation`

Check stderr for the first validation error (missing field, unknown type, duplicate id). Compare your file to `src/examples/example.json`.

---

### JSON input: `bus 'X' not found`

Component references a bus id not defined in `"buses"`, or the bus has `"enabled": false`.

---

## 10.3 Model assembly

### Converter missing from area summary

- Location must match `ACi_DCj` pattern (e.g. `AC1_DC1`)
- Both AC and DC terminals must be connected to buses in the respective areas

---

### OPF infeasible or unexpected dispatch

- Verify CSV case name matches files in `src/data/`
- Check `setOPFInfo` on generators and converter limits
- Inspect `print_info = true` output from `make_OPF`

---

### MMC equilibrium fails to converge

- Review converter parameter vector order ([Chapter 6](06-component-reference.md))
- Compare against working vectors in `example_stability_check.cpp` or `tests/testMMC.cpp`
- Reduce controller gains if eigenvalues indicate instability
- `no closed-loop equilibrium at the operating point` or `the power homotopy did not converge at full power`: the
  operating point (P, Q, V, V_dc) has no steady state with the converter's controls, typically beyond its rating or
  current limits. The solver first ramps the power with open-loop modulation (20 … 100 %) and then solves the
  closed loop from there; it reports which power it reached (`converged up to 60 % of the operating point only`).
  It never returns the state of a lower power step or the open-loop state as the equilibrium. When the operating
  point moves (for example the power flow at a DQsym start), a stored equilibrium that still satisfies the
  equations is kept; if the solve from the seeds fails, the solver continues from the stored equilibrium to the new
  point in steps before it tries the homotopy.
- `[Robust] Newton failed: KINSOL flag -11 ...` (or `LineSearch failed`, `Warmup/Newton failed`) on the console is
  one stage of the equilibrium cascade (Newton, line search, relaxed warm-up, damped Picard) giving way to the next;
  the message of the nonlinear solver, if any, follows the flag on the same line. It is not an error while a later
  stage converges; only `[KINSOL] All strategies exhausted.` means no equilibrium was found.

### MMC equilibrium does not match the AC–DC OPF point

- `make_OPF` writes the PCC angle in **radians** (from `atan2`); do not treat `theta_s_k` as degrees
- The OPF converter row must match the MMC plant: no default AC filter (`bf`) or MatACDC polynomial losses. `MMC::computePowerFlow` (and `TwoLC::computePowerFlow`, with its reactor) sets these unless `setOPFInfo` overrides them, and uses `rc + jω L_eq` with `L_eq = L_arm/2 + L_reactor`
- After `make_OPF`, `dumpLinearizationOp` prints scheduled `Pac_MW` vs plant `Pac_ss_MW` from the equilibrium currents

---

## 10.4 Memory and crashes on exit

Harmony expects the `Network` to own all heap-allocated buses and elements. Do not delete objects after handing them to `connectElementToBus`.

If extending the code:

- SubNetworks from `add_areas()` are non-owning views — do not delete their buses separately
- MMC controllers are freed by the `Converter` destructor when the element is destroyed with the network

---

## 10.5 Getting help

1. Check GitHub [Issues](https://github.com/CRESYM/Harmony/issues) for known problems
2. Run `ctest` to isolate library vs example issues
3. Compare against the closest bundled example from [Chapter 9](09-examples-catalog.md)
4. Include Harmony commit hash, OS, conda environment export, and minimal reproduction when reporting bugs

---

## 10.6 Known limitations (current release)

| Limitation | Workaround |
|------------|------------|
| Complex DQsym breaker schedules | C++ DQsym examples; basic `dqsym` in JSON |
| `equivalent_impedance` not in JSON | C++ `StabilityEstimate` API |
| User manual PDF not auto-generated from this draft | Export Markdown via Pandoc or publish to GitHub Pages |

[← Examples catalog](09-examples-catalog.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Command-line interface →](11-command-line.md) | [HarmonyUI →](12-harmony-ui.md)
