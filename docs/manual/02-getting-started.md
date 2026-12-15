# Chapter 2 — Getting Started

[← Introduction](01-introduction.md) | [Manual index](README.md) | [Next: Core concepts →](03-core-concepts.md)

---

## 2.1 Overview

This chapter walks through installing Harmony, building it, running an example, and running the test suite.

| Depth | Document |
|-------|----------|
| This chapter | Short path to a working build |
| Platform detail / screenshots | [`../installation.md`](../installation.md) |
| How to run studies after building | [`../running-harmony.md`](../running-harmony.md), [Chapter 11](11-command-line.md), [Chapter 12](12-harmony-ui.md) |
| Full docs map | [`../README.md`](../README.md) |

Supported platforms: **Windows**, **Linux** (Ubuntu 22.04+ tested), **macOS** (Sequoia tested).

---

## 2.2 Prerequisites

| Requirement | Purpose |
|-------------|---------|
| C++17 compiler | MSVC 2022+ (Windows), GCC 11+ (Linux), Clang (macOS) |
| [miniconda](https://docs.anaconda.com/miniconda/) | Dependency management via `environment.yml` |
| [CMake](https://cmake.org/) 4.0+ | Build system |
| OPF solver | Ipopt (the default), Clarabel and SCIP are open and installed through `environment.yml`; [Gurobi Optimizer](https://www.gurobi.com/) (licence required) is used when it is installed, without rebuilding. Only the OPF needs one. |
| Eigen, SymEngine, SUNDIALS, ImPlot | Installed via conda (see `environment.yml`) |

> **Tip:** When installing miniconda, enable **Add to PATH** so Visual Studio and terminals find `conda`.

---

## 2.3 Clone and create the environment

```bash
git clone https://github.com/CRESYM/Harmony.git
cd Harmony
conda env create -f environment.yml
conda activate harmony
```

Verify the prompt shows `(harmony)`.

---

## 2.4 Build the main executable

```bash
mkdir build
cd build
cmake .. -DGUROBI_PATH="/path/to/gurobi"
cmake --build . --config Release -j 4
```

`-DGUROBI_PATH` is optional. Gurobi is loaded at run time: every build starts without Gurobi and uses it
when Gurobi is installed (through `GUROBI_HOME`, which the Gurobi installer sets); `-DGUROBI_PATH` only adds
one more place to look. CMake prints the solvers it found (`OPF solvers in this build: ...`); see
[OPF solvers](07-analysis-workflows.md#opf-solvers). Clarabel is fetched from GitHub and built with
`cargo` at the first build (about a minute); `-DHARMONY_FETCH_CLARABEL=OFF`, `-DHARMONY_WITH_SCIP=OFF`
and `-DHARMONY_WITH_IPOPT=OFF` leave a solver out.

On Windows, `powershell -ExecutionPolicy Bypass -File tools\build.ps1 [-GurobiPath C:\gurobi1301\win64]` does all of
this in the conda environment `harmony` (creating it if needed) and builds Clarabel first.

**Gurobi path examples:**

| OS | Typical path |
|----|--------------|
| Windows | `C:\gurobi1202\win64` |
| Linux | `/opt/gurobi1301/linux64` |
| macOS | `/Library/gurobi1200/macos_universal2` |

On Windows you may also open `build/Harmony.sln` in Visual Studio, set **HarmonyUI** (GUI) or **Harmony** (CLI) as startup project, and build Release.

Build both executables explicitly:

```bash
cmake --build . --config Release --target Harmony --target HarmonyUI
```

---

## 2.5 Running Harmony

Harmony ships two executables. Use **HarmonyUI** for interactive work, or **`Harmony`** for the command line (scripts, CI, developers). Use the **repository root** as the working directory and keep `(harmony)` active.

### HarmonyUI (recommended for interactive use)

```bash
conda activate harmony
cmake --build build --config Release --target HarmonyUI
# Windows
build\Release\HarmonyUI.exe
# Linux / macOS
./build/HarmonyUI
```

On **Launcher**, pick a C++ example or JSON file, optionally check **Plot**, then **Run**. Output appears under **Log**; charts under **Plots** when enabled. See [Chapter 12 — HarmonyUI](12-harmony-ui.md).

### Harmony (CLI)

```bash
conda activate harmony
cd ..    # repository root if you are still in build/
# Windows
build\Release\Harmony.exe --help
build\Release\Harmony.exe --list-cpp
build\Release\Harmony.exe --list-json
# Linux / macOS
./build/Harmony --help
./build/Harmony --list-cpp
```

### Run a C++ example

```bash
# Windows
build\Release\Harmony.exe --cpp stability_check
build\Release\Harmony.exe --cpp mmc --no-plot
# Linux / macOS
./build/Harmony --cpp stability_check
```

Example names omit the `example_` prefix. Use `--list-cpp` for the full list.

**Expected behavior for `stability_check`:**

- Builds an AC–DC network with loads, branches, and two MMC converters

- Runs OPF to obtain an operating point

- Computes transfer functions and optionally shows Bode/Nyquist plots

- Writes Y-parameter data under `./files/` when applicable

Use `--no-plot` on machines without a display or in CI.

### Run a JSON simulation

```bash
build\Release\Harmony.exe --json src/examples/json/stability_check.json --verbose   # Windows
./build/Harmony --json src/examples/json/stability_check.json --verbose             # Linux / macOS
```

See [Chapter 5](05-json-input.md) and [`../running-harmony.md`](../running-harmony.md).

### Command summary

| Goal | Command |
|------|---------|
| Help | `Harmony --help` |
| List examples | `Harmony --list-cpp` |
| C++ study | `Harmony --cpp <name>` |
| JSON study | `Harmony --json <file>` |
| No GUI | `--no-plot` |
| Verbose log | `--verbose` |
| Replace JSON search dirs | `--json-path <dir>` or `HARMONY_JSON_PATH` |
| Append JSON search dir | `--search-path <dir>` |

Full reference: [Chapter 11 — Command-line interface](11-command-line.md).

---

## 2.6 Output files

Many examples write CSV frequency sweeps to:

```
./files/<element_id>.csv
```

Create this folder if an example fails to write (the test CMake target creates it automatically). Each row contains frequency and complex Y-matrix entries.

---

## 2.7 Running the test suite

Unit tests use GoogleTest and link `harmony_core` and `harmony_examples` (same `build/` as Harmony):

```bash
cmake --build build --config Release --target testharmony
ctest --test-dir build -C Release
```

Tests cover network wiring, individual elements, MMC Y-matrices, state-space formation, stability estimation, and OPF smoke tests.

---

## 2.8 Recommended learning path

| Step | Action |
|------|--------|
| 1 | Build successfully; run `Harmony --cpp constructors` or `--cpp transformer` |
| 2 | Read [Chapter 3 — Core concepts](03-core-concepts.md) |
| 3 | Run `Harmony --cpp mmc` to inspect a single converter |
| 4 | Run `Harmony --cpp stability_check` for a full AC–DC study |
| 5 | Run `Harmony --json src/examples/json/stability_check.json` ([Chapter 5](05-json-input.md)) |
| 6 | Try **HarmonyUI** for interactive runs ([Chapter 12](12-harmony-ui.md)) |
| 7 | Explore OPF: `Harmony --cpp opf_ac` or `--cpp opf_csv` |

---

## 2.9 Regenerating the build after CMake changes

Regenerate the build directory when you:

- Add or remove `.cpp` / `.h` files (update `cmake/sources.cmake`)

- Change `CMakeLists.txt` or dependencies

```bash
rm -rf build    # or delete the folder on Windows
mkdir build && cd build
cmake .. -DGUROBI_PATH="..."
cmake --build . --config Release
```

---

## 2.10 Generate API documentation (optional)

Harmony source includes Doxygen comments on all headers and `.cpp` files. Build HTML reference:

```bash
cmake .. -DGUROBI_PATH="/path/to/gurobi" -DBUILD_DOCS=ON
cmake --build . --target harmony-docs
```

Open `build/docs/html/index.html`. Requires Doxygen and Graphviz (class diagrams) — both are in [`environment.yml`](../../environment.yml). See [`../doxygen/README.md`](../doxygen/README.md) for CI builds and how to copy HTML into your separate GitHub Pages project.

[← Introduction](01-introduction.md) | [Manual index](README.md) | [Next: Core concepts →](03-core-concepts.md)
