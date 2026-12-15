[![DOI](https://zenodo.org/badge/DOI/10.5281/zenodo.21534064.svg)](https://doi.org/10.5281/zenodo.21534064)

[![Windows build & test](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/windows_build_and_test.yml/badge.svg?branch=main)](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/windows_build_and_test.yml?query=branch%3Amain) [![Linux build & test](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/linux_build_and_test.yml/badge.svg?branch=main)](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/linux_build_and_test.yml?query=branch%3Amain) [![macOS build & test](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/macos_build_and_test.yml/badge.svg?branch=main)](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/macos_build_and_test.yml?query=branch%3Amain)   
[![Build API docs](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/docs.yml/badge.svg?branch=main)](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/docs.yml?query=branch%3Amain) [![Web GUI build](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/gui_build.yml/badge.svg?branch=main)](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/gui_build.yml?query=branch%3Amain) [![Windows release](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/windows_release.yml/badge.svg)](https://github.com/control-protection-grids-tudelft/Harmony_new_developments/actions/workflows/windows_release.yml) [![test coverage](https://github.com/CRESYM/Harmony/actions/workflows/test_coverage.yml/badge.svg?)](https://cresym.github.io/Harmony-Doc/test_coverage/index.html)

# Harmony $`~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~`$    ![alt text](docs/assets/cresym.png?raw=true)  

HARMONic stabilitY assessment of PE-penetrated power systems

Like other power systems, the European grid experiences a massive RES development, bringing up many new challenges for system operation. One of such challenges is the massive penetration of Power Electronic (PE) converters (e.g., PV & wind generation units, batteries & chargers, HVDC connections, statcoms, etc.) on a large scale, as they may cause unstable system operation (resonance) or harmonic waves that can interfere and/or damage the neighbouring equipment. 

Where a few, local (a plant) and rather simple situations had to be analyzed in the past, the risk is growing exponentially as more devices connect, become more diverse, and are closer to one another. Grid regulations are all the more demanding because complex situations cannot be addressed directly. And, as a consequence, strong mitigation measures are integrated in every piece of equipment, at a significant additional cost… without preventing all undesired interactions.    

There is a limited number of publicly available tools for such analyses, often requiring time-consuming modeling of the power system and detailed control algorithms, which may be limited in terms of phasor-based simulation, unable to model all power converters, or unable to satisfactorily model an AC-DC hybrid system. 
Harmony (“HARMONic stabilitY assessment of PE-penetrated power systems”) project deals with the development of a mathematical framework capable of simulating all components in AC-DC systems for converter-driven stability assessment studies becomes crucial, in order to complement present tools, and eventually:  

(i) ease the performance of stability assessment studies; 

(ii) analyse complex situations; 

(iii) refine mitigation measures; and 

(iv) lower overall equipment costs. 

![alt text](/docs/assets/Harmony-UI.gif?raw=true) 

If you use this repository, please cite the following publication.
```
@inproceedings{lekic2026harmony,
  title         = {Advanced Simulation Framework for AC/MTDC Power Systems},
  author        = {Aleksandra Leki{\'c} and Azadeh Kermansaravi and Haixiao Li and Yasel Quintero Lares and Saif Alsarayreh and Robert Dimitrovski},
  year          = {2026},
  booktitle     = {CIGRE Symposium 2026},
  organization  = {CIGRE}
  url           = {https://www.e-cigre.org/publications/detail/b4-10277-2026-advanced-simulation-framework-for-acmtdc-power-systems.html}
}
```

## Installation and Usage

### Prerequisites 

Harmony can be compiled on Windows, Linux and macOS. The requirements for each operating system are:
- Compilers and build tools for C and C++
    - Linux: GNU C and C++ compilers (tested version with 11.4.0) and GNU make
    - MacOS: Apple Clang C and C++ compilers (tested with version 21.0.0) and GNU make
    - Windows: [Visual Studio](https://visualstudio.microsoft.com) - version 2022 or newer, with a "Desktop Development for C++" workload installed (See [installation docs.](https://learn.microsoft.com/en-us/visualstudio/install/install-visual-studio?view=vs-2022))
- [miniconda](https://www.anaconda.com/docs/getting-started/miniconda/main) - a miniature version of Anaconda that includes only conda, Python, and a few other packages. Select **Add to path** during installation to allow miniconda to be used from Visual Studio.
- An OPF solver (only the optimal power flow needs one). The conda environment installs the open solvers Ipopt (the default) and SCIP, and Rust to build Clarabel. [Gurobi](https://www.gurobi.com/product/download-center/optimizer-software) (license required, free for academics) is optional: Harmony loads it at run time when it is installed (no rebuild; `Harmony --list-solvers` shows whether it was found).
- Additional system packages (Linux only):
    - ```bash
      # Install the OpenGL, X11, and GLFW development libraries
      sudo apt update
      sudo apt install libgl1-mesa-dev libx11-dev libglfw3-dev
      ```

### Building

See the [detailed installation instructions](docs/installation.md) for a comprehensive, step-by-step guide to building Harmomy.   

To build and run Harmony:
* Linux and MacOS: open the terminal and type the commands below.
* Windows: open Visual Studio and select "Continue without code" on the welcome dialogue. From the top menu, select View->Terminal. This will open the Visual Studio Developer Command Prompt. From there, type the following commands.

```bash
# Download the repository
git clone https://github.com/CRESYM/Harmony.git
cd Harmony

# Create conda environment with dependencies
conda env create -f environment.yml
conda activate harmony

# Create a build directory for compilation
mkdir build
cd build

# Configure the CMake project specifying the path to your Gurobi installation, for example:
#   Windows:  cmake .. -DGUROBI_PATH="C:/gurobi1202/win64"
#   Linux:    cmake .. -DGUROBI_PATH="/opt/gurobi1301/linux64"
#   MacOS:    cmake .. -DGUROBI_PATH="/Library/gurobi1200/macos_universal2"
cmake .. -DGUROBI_PATH="gurobi_installation_dir_config"
# GUROBI_PATH is optional: Gurobi is loaded at run time when installed. Without it: cmake ..
# (the OPF uses Ipopt by default, or Clarabel, SCIP, Gurobi; "Harmony --list-solvers" lists them)

# Compile Harmony
# Replace 4 with the number of CPU cores you wish to use for parallel compilation
cmake --build . --config Release -j 4
```

> [!TIP]
> Adding the `-j` flag enables parallel compilation on Linux and macOS using the specified number of cores. For Windows, Harmony is already configured to automatically detect and use the maximum number of available cores for parallel compilation.

### Running

See the [detailed running instructions](docs/running-harmony.md) for a for a comprehensive guide to running Harmony.   

Compiling Harmony produces two executables:
* **HarmonyUI**: Run simulations via a graphical user interface (GUI). Simulations are configured via JSON input files.
* **Harmony**: Run simulations from the command-line interface (CLI). Simulations are configured via JSON input files or C++ scripts.

**Using the graphical user interface**   

To use Harmony's graphical user interface, execute the following command from the `build` directory:
```bash
# Run HarmonyUI (Windows)
./Release/HarmonyUI.exe

# Run HarmonyUI (Linux and MacOS)
./HarmonyUI
```

**Using the command-line interface**

To use Harmony's command-line interface, run one of the following commands from the `build` directory:"
```bash
# Windows
./Release/Harmony.exe <option>

# Linux and MacOS
./Harmony <option>
```

Replace `<option>` with one or more of the options listed below.

| Option | Description |
|----------|-----------|
| `--help`, `-h` | Display the help message. |
| `--cpp <example-name>` | Run one of the built-in examples. |
| `--json <path-to-file>` | Run a simulation from a JSON input file. |
| `--json-path <directory>` | Set the directory used to search for JSON input files. |
| `--list-cpp` | List all available examples. |
| `--list-json` | List all JSON input files in the current search path. |
| `--no-plot` | Disable plotting (applies to examples only). |
| `--search-path <directory>` | Add a directory to the search path for JSON input files. |
| `--set <NAME=VALUE>` | Override a named parameter, or any field with `/json/pointer=VALUE`, before the run. |
| `--validate <path-to-file>` | Check a JSON input file without running it. |
| `--verbose` `-v` | Enable verbose output. |

### Scripting and web GUI

Harmony can be driven from **Python**, **MATLAB/Octave** and **Julia** (`bindings/`), and networks can be drawn, run and plotted in a browser-based editor:

```bash
conda env update -f environment.yml   # once: also installs the Python package (bindings/python)
```

Then build Harmony as usual and start the web GUI (examples, components and run tabs; the diagram in the middle; live plots on the right) by double-clicking **`HarmonyGUI.bat`** (Windows) or running `./harmony-gui.sh` (Linux/macOS).

![Harmony web GUI](docs/assets/web-gui/web-gui-run-results.png)

See [Scripting (Manual Ch. 13)](docs/manual/13-scripting.md) and [Web GUI (Manual Ch. 14)](docs/manual/14-web-gui.md). The JSON input format is also available as a [JSON Schema](schema/harmony-input.schema.json).


### Building and running the tests

The test suite is built in much the same way as Harmony. Starting from the *root directory* of the repository, with the `harmony` Conda environment activated, run:

```bash
# From the root of the repository
cmake --build build --config Release --target testharmony -j 4
ctest --test-dir build -C Release
```

## Documentation

Browse the **[docs directory](docs/README.md)** for the full project documentation or jump directly to a topic.

| Audience | Document |
|----------|----------|
| Tutorials & workflows | [User Manual](docs/manual/README.md) |
| Install / build / test | [installation.md](docs/installation.md) |
| Run GUI / CLI | [running-harmony.md](docs/running-harmony.md) |
| JSON schema | [input-file-format.md](docs/input-file-format.md) · [harmony-input.schema.json](schema/harmony-input.schema.json) |
| Scripting (Python, MATLAB, Julia) | [Manual Ch. 13](docs/manual/13-scripting.md) |
| Web GUI (network editor) | [Manual Ch. 14](docs/manual/14-web-gui.md) |
| Certificates | [Manual Ch. 8](docs/manual/08-certificates.md) |
| Extend / contribute | [developer-guide.md](docs/developer-guide.md) |
| CI / packaging | [maintainer-guide.md](docs/maintainer-guide.md) |
| C++ API (Doxygen) | [doxygen/README.md](docs/doxygen/README.md) |


## Contributors
- **Aleksandra Lekić**, development of the mathematical framework, individual components, design of the toolbox, harmonic stability solver, supervision, and acquisition of the funding
- **Robert Dimitrovski**, dynamic phasor formulation, development of a core of DQsym, funding acquisition and supervision
- **Haixiao Li**, design of the power flow strategy, and formulation of the power flow solution
- **Saif Alsarayreh**, dynamic phasor formulation, model design, and implementation, stability assessment
- **Muhammad Noman Ashraf**, GFM control
- **Azadeh Kermansaravi**, programming of the part of the toolbox
- **Yasel Quintero**, documentation, installation setup, cross-platform compatibility, testing, issuing, release




 The development of the Harmony was supported by the [Digital Competence Centre](https://dcc.tudelft.nl/), Delft University of Technology.

 ## Technical Foundations

Built on component models and state-space methods from prior work:
- Transmission line, MMC base models: PowerImpedanceACDC.jl (A. Lekić, 2024)
- State-space solver: dc_dc_simulator (A. Lekić, GitHub)
- AC-DC OPF solver: ACDC-OpFlow (H. Li, GitHub)
- Dynamic phasor solver: DQsym (S. Alsarayreh, R. Dimitrovski, A. Lekić, GitHub)

Component models whose design follows PSCAD reference models (structure, controls and parameter sets; Harmony's equations are its own averaged dq implementations):
- PV plant (`pv_plant`): PSCAD grid-connected photovoltaic system example [5] with the Master Library *Photovoltaic Source 2* array model [6]
- Type-3 wind turbine (`wt3_plant`): PSCAD Type 3 WTG average model [7]
- Type-4 wind turbine (`wt4_plant`): PSCAD Type 4 WTG average model [8]
- Synchronous generator (`generator`): PSCAD Master Library *Synchronous Machine* (field + d-axis damper, one or two q-axis dampers, "generator" standard data) [9], [10]; exciter IEEE ST1A [11]; governor TGOV1 [13]; standard-data to equivalent-circuit conversion after [12]


This repository utilizes AI-assisted for **documentation generation**, **automated test creation** (and conversion from other tools), and **UI scaffolding**. 
All generated assets are manually reviewed, tested, and maintained to guarantee project reliability.


All analysis solvers, optimization routines, and stability assessment methods are original developments for this framework.

*License*: GPL v3

### References

[1] ELECTA, PowerImpedanceACDC-Impedance-based stability analyses, "PowerImpedanceACDC.jl," 2024, https://github.com/Electa-Git/PowerImpedanceACDC.jl

[2] Lekić, A., "DC-DC Simulator," https://github.com/kul-optec/dc_dc_simulator

[3] Li, H., Kermansaravi, A., Dimitrovski, R., & Lekić, A. (2025). ACDC-OpFlow, Unified, Cross-Language Framework for AC/DC Optimal Power Flow Solutions (Version v0.1) [Computer software]. https://doi.org/10.4121/66318317-4d5d-4dc4-ba5a-5fa65c585520

[4] Alsarayreh, S., Dimitrovski, R., & Lekić, A. (2025). DQsym: A Dynamic Phasor-Based library for Analysis of Modern Power Systems This repository presents the Dynamic Phasor library for Analysis of Modern Power Systems (Version 1.0.0) [Computer software]. https://doi.org/https://doi.org/10.5281/zenodo.18544532

[5] Manitoba Hydro International, "Grid-connected Photovoltaic System," PSCAD Knowledge Base (example `photovoltaic_systems_models.zip`; technical specification "Photovoltaic Generic Example," Rev. 1, Sep. 2018), PSCAD v4.6–v5.1. https://www.pscad.com/knowledge-base/article/176

[6] Manitoba Hydro International, "Photovoltaic Source 2," PSCAD v5.1 Master Library documentation. https://www.pscad.com/webhelp-pscad-v5.1.0-ol/Master_Library_Models/Sources/Photovoltaic_Source_2.htm

[7] Manitoba Hydro International, "Type 3 Wind Turbine Generators (WTG) (for PSCAD v4.6)," PSCAD Knowledge Base, verified Nov. 21, 2018 (example `type_3_wind_turbine_model.zip`, average model). https://www.pscad.com/knowledge-base/article/496

[8] Manitoba Hydro International, "Type 4 Wind Turbine Generators," PSCAD Knowledge Base, verified Dec. 5, 2018 (example `type4windturbinemodel_1.zip`, average model). https://www.pscad.com/knowledge-base/article/227

[9] Manitoba Hydro International, "Synchronous Machine," PSCAD Master Library documentation. https://www.pscad.com/webhelp/Master_Library_Models/Machines/Synchronous_Machine/Synchronous_Machine.htm

[10] Manitoba Hydro International, "Salient and Non-salient Models for Synchronous Generator," PSCAD Knowledge Base, updated Feb. 20, 2022. https://www.pscad.com/knowledge-base/article/292

[11] IEEE Std 421.5-2016, *IEEE Recommended Practice for Excitation System Models for Power System Stability Studies*, IEEE, 2016.

[12] P. Kundur, *Power System Stability and Control*, McGraw-Hill, 1994, Sec. 4.2.

[13] Siemens PTI, *PSS®E Model Library*, TGOV1 steam turbine-governor model.
