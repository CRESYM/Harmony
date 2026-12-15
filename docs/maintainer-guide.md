# Guide for Maintainers

Audience: people who own **build system**, **CI**, **dependencies**, and **releases**.

Docs map: [`docs/README.md`](README.md).  
Contributor-facing extension tips: [Developer guide](developer-guide.md).

## CMake structure

| Entry | Purpose |
|-------|---------|
| Root `CMakeLists.txt` | `harmony_core`, `harmony_examples`, `Harmony`, `HarmonyUI`, and `testharmony` |
| `cmake/sources.cmake` | Shared source/header lists |
| `cmake/dependencies.cmake` | `link_eigen`, `link_symengine`, `link_sundials`, `link_implot`, `link_gurobi`, … |
| `tests/CMakeLists.txt` | GoogleTest executable; links `harmony_core` and `harmony_examples` |
| `-DBUILD_DOCS=ON` | Doxygen HTML ([doxygen/README.md](doxygen/README.md)) |

Gurobi is loaded at run time (`Opf_backend_gurobi.cpp` looks up the C API with `dlopen` / `LoadLibrary`), so no build links it; `-DGUROBI_PATH=…` is optional and only adds a place to look (see [installation.md](installation.md)).

**OPF solvers.** `src/Solver/OPF/Opf_model.h` is a small modelling layer (variables, linear and convex quadratic
constraints, quadratic objective) between `Powerflow_solver.cpp` and the solvers; `Opf_backend_gurobi.cpp`,
`_clarabel.cpp`, `_scip.cpp` and `_ipopt.cpp` translate the stored model. `harmony_find_opf_solvers()` in
`cmake/dependencies.cmake` looks for the libraries and writes `<build>/generated/Harmony_solvers.h` with the
`HARMONY_HAVE_*` macros (a header, because the targets share one precompiled header); `link_opf_solvers(TARGET)`
links what was found. A new solver is one more backend file, one more macro and an entry in
`Model::optimize()`. `tests/testOpfSolvers.cpp` runs every solver of the build on models with a known answer.
Points that cost time and are easy to undo by accident: the model has large coefficients (the admittance of
a short line, 1e5 pu on a 415-bus transmission case), so Ipopt runs without bound relaxation and SCIP with
`assumeconvex` and a tight feasibility tolerance; the DC branch variable is the loss `z·l`, not `l`. The Ipopt
back end does not pass the model as stored: copied variables (`c_ij = c_ji`, `s_ij = -s_ji`, `V_i^2 = c_ii`)
are substituted out (`opf::Reduced`), rotated cones go in their convex form `x^2 / y <= z`, rows of fixed
variables are left out and the start is a flat voltage profile (`Model::setStart`); without each of these it
did not converge on that case. The cone solvers get the stored model: Clarabel and Gurobi were worse with the
substitution, with the thermal cones in per unit of the rating, and without the per-bus row `s_ii^2 <= 0`.

## Adding a dependency on a third-party library

1. Prefer **conda-forge** and add the package to [`environment.yml`](../environment.yml).
2. Add a `link_*` helper in `cmake/dependencies.cmake` and call it from the root / tests CMake files.
3. Document install impact in [installation.md](installation.md) if users must take extra steps (e.g. system OpenGL on Linux).
4. Update CI setup under `.github/actions/setup-env/` if the env change is required on runners.

Prefer documenting the conda path in [installation.md](installation.md); do not revive vcpkg-only flows without an explicit maintainer decision.

## ImPlot / ImGui

Plotting links through `link_implot` in `cmake/dependencies.cmake` (imgui, implot, glfw, OpenGL). Visualization lives under `src/ui/`. User-facing plot behaviour: [Manual Ch. 12](manual/12-harmony-ui.md).

## GitHub Actions pipelines

Workflows under `.github/workflows/`:

| Workflow | Role |
|----------|------|
| `*_build_and_test.yml` | Build Harmony/HarmonyUI/`testharmony`, then `ctest` (unit tests, then `TestExamples`). Linux and Windows also run the Python tests (scripting interface, web GUI server) and every JSON example, and start on **every push** (a newer push to the same branch cancels the run in progress); macOS runs nightly and on pull requests. |
| `gui_build.yml` | Web GUI: `npm ci`, lint, build; warns when the committed `gui/dist` is not the build of the sources |
| `windows_release.yml` | Windows release zip (see below) |
| `unix_release.yml` | Linux and macOS release archives (see below) |
| `docs.yml` | Doxygen API docs artifact |

Shared steps: `.github/actions/setup-env`, `build-harmony`, `run-ctest`, `run-scripting-tests`.

Run the same checks locally before a push:

```bash
python -m pytest bindings/python/tests -q
python tools/run_examples.py --exe build/Release/Harmony.exe      # add --no-opf for a build without an OPF solver
```

### Windows release

`windows_release.yml` builds, tests and packages `Harmony-<version>-win64.zip`: `bin/Harmony.exe` and
`HarmonyUI.exe` with the DLLs they load (collected from the conda environment by
`tools/package_release.py`), the built web GUI, the Python package, schema, JSON examples, CSV cases and
the manual. No Visual Studio is needed to use it; the web GUI needs Python 3.9+ (`HarmonyGUI.bat`
creates its own `.venv` on the first start). Gurobi is not bundled (licence): `README_RELEASE.txt` in
the zip says whether the build needs it to start.

- **Automatic:** every push to `main` builds, tests and publishes the pre-release **latest** (tag `latest`,
  replaced each time; the zip is named `Harmony-main-<date>-<commit>-win64.zip`). A failing test publishes nothing.
- **Release:** push a tag, e.g. `git tag v1.2.0 && git push origin v1.2.0`. The workflow creates the
  GitHub release with the zip attached.
- **Trial build:** Actions → *Windows Release* → *Run workflow*; the zip is a workflow artifact.

The workflow tests the packaged folder itself (only its own `bin/` and Gurobi on `PATH`), so a missing
DLL fails the release instead of reaching users.

### Linux and macOS release

`unix_release.yml` does the same on `ubuntu-latest` and `macos-latest` and publishes
`Harmony-<version>-linux-x86_64.tar.gz` and `Harmony-<version>-macos-arm64.tar.gz`. `tools/package_release.py`
copies the shared libraries that come from the conda environment into `bin/` and points the programs at them
(`patchelf` on Linux; `install_name_tool` and an ad-hoc signature on macOS), so the folder runs without the
environment. Libraries of the system (C library, OpenGL drivers) and Gurobi are not bundled.

- The three platforms share the pre-release **latest**: each workflow replaces only its own archive, so they
  can finish in any order. On a tag, each attaches its archive to the same GitHub release.
- The Linux archive is built on the Ubuntu version of the runner and needs a C library at least that new.
- The macOS programs are not signed by an Apple developer (that needs a paid account): users allow them once
  with `xattr -dr com.apple.quarantine <folder>`, as the README in the archive says.
- Libraries loaded at run time are not in any import table and must be listed in the packaging script: SDL2
  from conda is `sdl2-compat` and loads SDL3. Without it the program stops at start with a message box, which
  on a runner hangs the step; the package tests therefore run with a time limit.


## Gurobi in GitHub Actions

CI does not install Gurobi: Harmony is built without it and loads it at run time only when it is installed, so the
builds, tests and release packages need no Gurobi download or licence. The tests cover the case without Gurobi
(`OpfSolvers.GurobiIsListedOnlyWhenItsLibraryLoads`). The repository secrets `GUROBI_WLSACCESSID`,
`GUROBI_WLSSECRET` and `GUROBI_LICENSEID` are no longer used and can be deleted under
**Settings → Secrets and variables → Actions**.

## Math in Markdown

READMEs and the manual are read on GitHub, which renders math with MathJax after Markdown has run over plain
`$...$` and `$$` math (`\,` and `\{` lose the backslash, a `$` next to a dash is not a delimiter). Write inline
math as ``$`...`$`` and display math as a ```` ```math ```` block; Markdown leaves both alone. In a table write
`\vert` for `|` inside math, and `\$` for an amount in dollars. Check or fix all files with

```bash
python tools/check_markdown_math.py          # report
python tools/check_markdown_math.py --fix    # rewrite
```

## Related documentation

- [Docs index](README.md)
- [Installation](installation.md) · [Running Harmony](running-harmony.md)
- [Developer guide](developer-guide.md) · [User Manual](manual/README.md)
- [Doxygen](doxygen/README.md) · [Roadmap](roadmap-gui-scripting.md)
