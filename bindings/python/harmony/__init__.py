"""Python scripting interface for Harmony (CRESYM/Harmony).

Harmony itself stays a C++ program; this package builds JSON cases, runs the
``Harmony`` executable and reads its CSV results into NumPy arrays::

    import harmony
    case = harmony.Case.load("src/examples/json/passives_rlc.json")
    run = harmony.run(case, overrides={"R_ohm": 12.0})
    y = run.result("R1")              # FrequencyResponse
    print(y.frequency[:3], y.entry(0, 0)[:3])

See docs/manual/13-scripting.md.
"""
from .case import Case
from .catalog import component_info, component_template, component_types
from .paths import examples_dir, find_executable, repo_root
from .results import (FrequencyResponse, Table, TimeSeries, parse_complex, read_certificates,
                      read_frequency_csv, read_result, read_time_csv)
from .stability import characteristic_loci, nyquist_count, stability_margins
from .runner import HarmonyError, RunResult, format_overrides, opf_solvers, run, state_names, sweep, validate

__all__ = [
    "Case", "run", "validate", "state_names", "sweep", "opf_solvers", "RunResult", "HarmonyError", "format_overrides",
    "FrequencyResponse", "TimeSeries", "Table", "read_result", "read_frequency_csv", "read_time_csv",
    "read_certificates", "stability_margins", "characteristic_loci", "nyquist_count",
    "parse_complex", "component_template", "component_types", "component_info",
    "find_executable", "repo_root", "examples_dir",
]
__version__ = "0.1.0"
