"""Run the Harmony executable from Python and collect its results."""
from __future__ import annotations

import json
import os
import re
import subprocess
import time
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path
from typing import Any, Callable, Iterable, Mapping, Sequence

from .case import Case
from .paths import find_executable, repo_root
from .results import FrequencyResponse, Table, TimeSeries, read_certificates, read_result

Overrides = Mapping[str, Any] | Sequence[str] | None


def format_overrides(overrides: Overrides) -> list[str]:
    """Turn ``{"R_ohm": 12, "/simulation/frequency_range/points": 400}`` into
    ``--set`` expressions. A list of ready-made ``NAME=VALUE`` strings is passed through."""
    if not overrides:
        return []
    if isinstance(overrides, Mapping):
        out = []
        for key, value in overrides.items():
            text = json.dumps(value) if key.startswith("/") else repr(float(value))
            out.append(f"{key}={text}")
        return out
    return [str(o) for o in overrides]


@dataclass
class RunResult:
    """Outcome of one Harmony run."""

    returncode: int
    stdout: str
    stderr: str
    workdir: Path
    case_path: Path
    command: list[str]
    seconds: float
    outputs: dict[str, Path] = field(default_factory=dict)
    _cache: dict[str, FrequencyResponse | TimeSeries | Table] = field(default_factory=dict, repr=False)

    @property
    def ok(self) -> bool:
        return self.returncode == 0

    def check(self) -> "RunResult":
        """Raise :class:`HarmonyError` when the run failed."""
        if not self.ok:
            raise HarmonyError(self)
        return self

    def result(self, name: str) -> FrequencyResponse | TimeSeries | Table:
        """Load one output by file stem, e.g. ``run.result("R1")`` or ``"MMC1_AC1_Zin"``."""
        if name not in self._cache:
            if name not in self.outputs:
                raise KeyError(f"no output '{name}'. Available: {', '.join(sorted(self.outputs))}")
            self._cache[name] = read_result(self.outputs[name])
        return self._cache[name]

    def results(self) -> dict[str, FrequencyResponse | TimeSeries | Table]:
        """Load every CSV output that can be parsed."""
        loaded = {}
        for name, path in self.outputs.items():
            if path.suffix != ".csv":
                continue
            try:
                loaded[name] = self.result(name)
            except (ValueError, OSError):
                continue
        return loaded

    def certificates(self) -> list[dict]:
        """Verdicts from a ``certificate`` computation (empty if none ran)."""
        path = self.outputs.get("certificates")
        return read_certificates(path) if path else []


class HarmonyError(RuntimeError):
    def __init__(self, run: RunResult):
        tail = (run.stderr or run.stdout).strip().splitlines()[-15:]
        super().__init__(f"Harmony exited with code {run.returncode}:\n" + "\n".join(tail))
        self.run = run


def _slug(text: str) -> str:
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", text).strip("_") or "case"


def default_workdir(title: str) -> Path:
    """``<repo>/runs/<title>_<timestamp>`` when inside a checkout (so CSV OPF cases
    still find ``src/data``), otherwise ``./harmony_runs/<title>_<timestamp>``."""
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    base = (repo_root() / "runs") if repo_root() else Path.cwd() / "harmony_runs"
    return base / f"{_slug(title)}_{stamp}"


def _snapshot(folder: Path) -> dict[Path, float]:
    """Result files under ``folder``: all CSV files, plus JSON files in ``files/``
    (e.g. certificates.json, <name>_scan.json). The case file itself is not a result."""
    if not folder.exists():
        return {}
    def own(p: Path) -> bool:
        # the per-point studies of a stability scan (<name>_scan/point_k/) are not results of the run
        return not any(part.endswith("_scan") for part in p.relative_to(folder).parts[:-1])
    found = {p: p.stat().st_mtime for p in folder.rglob("*.csv") if own(p)}
    out_dir = folder / "files"
    if out_dir.exists():
        found.update({p: p.stat().st_mtime for p in out_dir.rglob("*.json") if own(p)})
    return found


def run(case: Case | str | os.PathLike,
        overrides: Overrides = None,
        workdir: str | os.PathLike | None = None,
        exe: str | os.PathLike | None = None,
        plot: bool = False,
        verbose: bool = False,
        timeout: float | None = None,
        env: Mapping[str, str] | None = None,
        on_output: Callable[[str], None] | None = None,
        opf_solver: str | None = None) -> RunResult:
    """Run a case with the Harmony CLI.

    ``case`` is a :class:`Case` (written to ``<workdir>/case.json``) or a path to a
    JSON file. Harmony writes its CSV files to ``<workdir>/files``; every CSV that
    is new or changed after the run is listed in ``RunResult.outputs``.

    ``on_output`` is called with each line of console output while Harmony runs
    (stdout and stderr merged); the web GUI uses it to stream the log.

    ``opf_solver`` is the OPF solver of this run where the case names none: ``"gurobi"``,
    ``"clarabel"``, ``"scip"``, ``"ipopt"`` or ``"auto"`` (see :func:`opf_solvers`).
    """
    exe_path = find_executable(exe)
    if isinstance(case, Case):
        title = case.simulation.get("title", "case")
    else:
        title = Path(case).stem
    work = Path(workdir) if workdir else default_workdir(title)
    work.mkdir(parents=True, exist_ok=True)
    (work / "files").mkdir(exist_ok=True)

    if isinstance(case, Case):
        case_path = case.copy().save(work / "case.json")
    else:
        case_path = Path(case).resolve()

    cmd = [str(exe_path), "--json", str(case_path), "--output-dir", str((work / "files").resolve())]
    if not plot:
        cmd.append("--no-plot")
    if verbose:
        cmd.append("--verbose")
    if opf_solver:
        cmd += ["--opf-solver", str(opf_solver)]
    for expr in format_overrides(overrides):
        cmd += ["--set", expr]

    before = _snapshot(work)
    started = time.perf_counter()
    full_env = {**os.environ, **(env or {})}
    if on_output is None:
        proc = subprocess.run(cmd, cwd=work, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout,
                              env=full_env)
        returncode, stdout, stderr = proc.returncode, proc.stdout, proc.stderr
    else:
        lines: list[str] = []
        with subprocess.Popen(cmd, cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, encoding="utf-8", errors="replace", bufsize=1, env=full_env) as proc:
            assert proc.stdout is not None
            for line in proc.stdout:
                lines.append(line)
                on_output(line)
            returncode = proc.wait(timeout=timeout)
        stdout, stderr = "".join(lines), ""
    seconds = time.perf_counter() - started
    after = _snapshot(work)
    outputs = {p.stem: p for p, mtime in sorted(after.items())
               if p not in before or before[p] != mtime}
    return RunResult(returncode, stdout, stderr, work, case_path, cmd, seconds, outputs)


def opf_solvers(exe: str | os.PathLike | None = None) -> list[str]:
    """OPF solvers of the Harmony executable (``Harmony --list-solvers``), e.g. ``["gurobi", "clarabel"]``."""
    proc = subprocess.run([str(find_executable(exe)), "--list-solvers"], capture_output=True, text=True, encoding="utf-8", errors="replace")
    for line in proc.stdout.splitlines():
        if line.startswith("OPF solvers in this build:"):
            return [name for name in line.split(":", 1)[1].split() if name != "none"]
    return []


def validate(case: Case | str | os.PathLike,
             overrides: Overrides = None,
             exe: str | os.PathLike | None = None) -> tuple[bool, str]:
    """Authoritative validation with ``Harmony --validate``. Returns ``(ok, message)``."""
    exe_path = find_executable(exe)
    tmp_dir = None
    if isinstance(case, Case):
        tmp_dir = default_workdir(case.simulation.get("title", "case") + "_validate")
        path = case.copy().save(tmp_dir / "case.json")
    else:
        path = Path(case).resolve()
    cmd = [str(exe_path), "--validate", str(path)]
    for expr in format_overrides(overrides):
        cmd += ["--set", expr]
    proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if tmp_dir is not None:
        try:
            path.unlink()
            tmp_dir.rmdir()
        except OSError:
            pass
    message = (proc.stdout + proc.stderr).strip()
    return proc.returncode == 0, message


def state_names(case: Case | str | os.PathLike,
                exe: str | os.PathLike | None = None) -> dict:
    """Names of the DQsym plant states (``x0``, ``x1``, ...) per element: ``Harmony --state-names``.

    Returns ``{element_id: ["x0 stator current d", ...]}`` for the plants that have named states (PV, WT3, WT4).
    The ``x<k>`` index is what a set-point event ``{"quantity": "x<k>"}`` sets.
    """
    import json as _json
    exe_path = find_executable(exe)
    tmp_dir = None
    if isinstance(case, Case):
        tmp_dir = default_workdir(case.simulation.get("title", "case") + "_states")
        path = case.copy().save(tmp_dir / "case.json")
    else:
        path = Path(case).resolve()
    proc = subprocess.run([str(exe_path), "--state-names", str(path)], capture_output=True, text=True,
                          encoding="utf-8", errors="replace")
    if tmp_dir is not None:
        try:
            path.unlink()
            tmp_dir.rmdir()
        except OSError:
            pass
    if proc.returncode != 0:
        raise RuntimeError((proc.stdout + proc.stderr).strip() or "Harmony --state-names failed")
    line = next((ln for ln in reversed(proc.stdout.splitlines()) if ln.startswith("{")), "{}")
    return _json.loads(line)


def sweep(case: Case | str | os.PathLike,
          parameter: str,
          values: Iterable[float],
          workdir: str | os.PathLike | None = None,
          **run_kwargs: Any) -> list[tuple[float, RunResult]]:
    """Run ``case`` once per value of ``parameter`` (a root parameter name or a
    ``/json/pointer``). Each run gets its own sub-folder of ``workdir``."""
    title = case.simulation.get("title", "case") if isinstance(case, Case) else Path(case).stem
    base = Path(workdir) if workdir else default_workdir(f"{title}_sweep_{_slug(parameter)}")
    results = []
    for k, value in enumerate(values):
        sub = base / f"{k:03d}_{_slug(str(value))}"
        results.append((value, run(case, overrides={parameter: value}, workdir=sub, **run_kwargs)))
    return results
