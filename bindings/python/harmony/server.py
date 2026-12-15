"""Local web server for the Harmony GUI (``python -m harmony gui``).

Serves the built React app from ``gui/dist`` and a small JSON API that the app
uses to list examples, validate and run cases with the Harmony executable, and
return parsed results. It binds to 127.0.0.1 by default and uses only the
Python standard library (plus numpy through the result readers).

API
---
GET  /api/status                 executable, repository root, version
GET  /api/catalog                schema/harmony-components.json
GET  /api/examples               bundled and user cases (src/examples/json, src/examples, cases/)
GET  /api/example?path=<rel>     one case + its saved layout (<case>.layout.json)
GET  /api/csv_case?ac=&dc=       network of a CSV-backed OPF case (src/data) as OPF-style tables
POST /api/validate  {doc}        Harmony --validate (falls back to the JSON Schema)
POST /api/run       {doc}        start a run -> {job}
POST /api/sweep     {doc, parameter, values}  one run per value -> {job}
GET  /api/jobs/<id>              status, live log, results when finished
POST /api/save      {path, doc, layout}   write <path> and <path>.layout.json
POST /api/import    {name, data}   MATPOWER/CGMES file (base64) -> {doc, warnings}
POST /api/figure    {figure, format}  matplotlib figure (harmony.plotting style) -> svg/pdf/png bytes
"""
from __future__ import annotations

import json
import math
import mimetypes
import os
import threading
import time
import traceback
import uuid
import webbrowser
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

from . import __version__
from .case import Case
from .paths import find_executable, repo_root, schema_dir
from .csv_case import csv_case_tables
from .results import FrequencyResponse, TimeSeries, read_certificates, read_result
from .runner import default_workdir, run, validate
import numpy as np

from .stability import read_loci, stability_margins
from .schema import schema_errors

MAX_JOBS = 50


def gui_dir() -> Path | None:
    env = os.environ.get("HARMONY_GUI_DIR")
    candidates = [Path(env)] if env else []
    root = repo_root()
    if root:
        candidates.append(root / "gui" / "dist")
    candidates.append(Path(__file__).resolve().parent / "gui")
    for c in candidates:
        if (c / "index.html").exists():
            return c
    return None


def case_folders() -> list[tuple[str, Path]]:
    root = repo_root()
    if not root:
        return []
    folders = [("examples", root / "src" / "examples" / "json"),
               ("examples", root / "src" / "examples"),
               ("cases", root / "cases")]
    extra = os.environ.get("HARMONY_GUI_CASES")
    if extra:
        for item in extra.split(os.pathsep):
            folders.append(("cases", Path(item)))
    return [(group, f) for group, f in folders if f.is_dir()]


def _rel(path: Path) -> str:
    root = repo_root()
    try:
        return path.resolve().relative_to(root).as_posix() if root else str(path)
    except ValueError:
        return str(path.resolve())


def _resolve(rel: str) -> Path:
    path = Path(rel)
    if not path.is_absolute() and repo_root():
        path = repo_root() / path
    return path.resolve()


def list_cases() -> list[dict]:
    items = []
    seen = set()
    for group, folder in case_folders():
        for path in sorted(folder.glob("*.json")):
            if path.name.endswith(".layout.json") or path.resolve() in seen:
                continue
            seen.add(path.resolve())
            try:
                doc = json.loads(path.read_text(encoding="utf-8"))
                sim = doc.get("simulation", {})
                comps = doc.get("components", [])
                calcs = [c.get("type", "?") for c in doc.get("computations", [])]
            except (OSError, json.JSONDecodeError, AttributeError):
                continue
            needs_opf = any(t.lower() in ("opf", "power_flow") for t in calcs)
            items.append({
                "path": _rel(path),
                "name": path.stem,
                "group": group,
                "title": sim.get("title", path.stem),
                "description": sim.get("description", ""),
                "buses": len(doc.get("buses", [])),
                "components": len(comps),
                "types": sorted({c.get("type", "?") for c in comps}),
                "computations": calcs,
                "needs_gurobi": needs_opf,
                "has_layout": path.with_suffix(".layout.json").exists(),
            })
    return items


CONVERTER_TYPES = {"mmc", "2lc", "pv_plant", "wt4_plant", "wt3_plant", "generator"}
NOT_LOOP_SUFFIXES = ("_Zin", "_Yeq", "_Zeq", "_certificate", "_certificate_system", "_eig", "_participation")


def loop_transfer_owner(name: str, doc: dict) -> str | None:
    """Converter id when ``name`` is a loop transfer function file (H = Yn Zeq),
    e.g. MMC1_AC1, MMC1_AC1_yeff, MMC1_AC (DQsym snapshot); else None."""
    if any(name.endswith(sfx) or sfx + "_" in name for sfx in NOT_LOOP_SUFFIXES):
        return None
    zeq_cuts = {(c.get("converter_id"), c.get("location")) for c in doc.get("computations", [])
                if str(c.get("quantity", "h")).lower() == "zeq"}
    # multi-port cuts ("cuts": [...]) and the whole-system cut write <name>.csv
    for c in doc.get("computations", []):
        if str(c.get("type", "")).lower() not in ("stability_assessment", "stability_assesment"):
            continue
        if str(c.get("quantity", "h")).lower() == "zeq":
            continue
        if c.get("cuts") or str(c.get("location", "")).lower() == "system":
            stem = c.get("name") or ("cut" if c.get("cuts") else "system")
            if name in (stem, stem + "_yeff"):
                return stem
    for comp in doc.get("components", []):
        cid = comp.get("id", "")
        if str(comp.get("type", "")).lower() in CONVERTER_TYPES and name.startswith(cid + "_"):
            location = name[len(cid) + 1:].removesuffix("_yeff")
            return None if (cid, location) in zeq_cuts else cid
    return None


MAX_TIME_POINTS = 6000   # per signal sent to the GUI; the CSV keeps every sample
NETWORK_VIEW_PORTS = 4   # loop transfer functions with more ports: network view (loci) instead of n^2 entries
MAX_PLOTTED_PORTS = 8    # other frequency responses above this size are listed, not sent to the browser
MAX_GRID_POINTS = 3000   # curve of the exact count sent to the GUI


def _looks_like_frequency_csv(path: Path) -> bool:
    """Harmony frequency responses have no header and complex cells written as a+1i*(b)."""
    with path.open(encoding="utf-8") as fh:
        first = fh.readline(4096)
    return "+1i*(" in first


def _matrix_size(path: Path) -> int:
    """Size n of the n x n frequency response in a Harmony CSV, from its first line."""
    with path.open(encoding="utf-8") as fh:
        first = fh.readline()
    cells = [c for c in first.strip().split(",") if c]
    return int(round(math.sqrt(max(len(cells) - 1, 0))))


def _cpp_margins(path: Path, margins: dict) -> dict:
    """Closest approach and critical mode of the C++ study (<name>_margins.json) over the screening of
    the CSV: the C++ study takes the closest approach among the dips inside the range and estimates the
    damping of the closed-loop mode there."""
    import json as _json
    m_path = path.with_name(path.stem + "_margins.json")
    if not m_path.exists():
        return margins
    try:
        mj = _json.loads(m_path.read_text(encoding="utf-8"))
    except (ValueError, OSError):
        return margins
    if mj.get("min_distance") is not None:
        margins["min_distance"] = mj["min_distance"]
        margins["min_distance_frequency"] = mj.get("min_distance_frequency_hz")
    if mj.get("critical_mode_frequency_hz") is not None:
        margins["critical_mode"] = {"frequency": mj["critical_mode_frequency_hz"],
                                    "real_part": mj.get("critical_mode_real_part"),
                                    "damping_pct": 100.0 * mj["critical_mode_damping_ratio"]
                                    if mj.get("critical_mode_damping_ratio") is not None else None}
    return margins


def read_scan(path: Path) -> dict:
    """Result of a stability scan (<name>_scan.json) for the GUI."""
    import json as _json
    d = _json.loads(path.read_text(encoding="utf-8"))
    d["kind"] = "scan"
    d["name"] = d.get("name") or path.stem
    d["file"] = _rel(path)
    return d


def network_view(path: Path, nyq: dict | None) -> dict | None:
    """Network view of a loop transfer function with many ports, from the files the C++ study writes:
    <name>_loci.csv (characteristic loci), <name>_margins.json (mode shape), <name>_nyquist_grid.csv
    (curve of the exact count), <name>_ports.txt (port labels). None if the loci file is missing."""
    import json as _json
    loci_path = path.with_name(path.stem + "_loci.csv")
    if not loci_path.exists():
        return None
    f, dmin, loci = read_loci(loci_path)
    margins = _cpp_margins(path, stability_margins(None, f, nyquist=nyq, loci=loci))
    view = {"ports": [], "min_distance_curve": dmin.tolist(), "mode_shape": [], "grid": None}
    ports_path = path.with_name(path.stem + "_ports.txt")
    if ports_path.exists():
        view["ports"] = [l.strip() for l in ports_path.read_text(encoding="utf-8").splitlines() if l.strip()]
    m_path = path.with_name(path.stem + "_margins.json")
    if m_path.exists():
        mj = _json.loads(m_path.read_text(encoding="utf-8"))
        view["mode_shape"] = mj.get("mode_shape", [])
        view["critical_locus"] = mj.get("critical_locus")
    g_path = path.with_name(path.stem + "_nyquist_grid.csv")
    if g_path.exists():
        g = np.loadtxt(g_path, delimiter=",", skiprows=1, ndmin=2)
        step = max(1, -(-len(g) // MAX_GRID_POINTS))
        view["grid"] = {"frequency": g[::step, 0].tolist(), "phase_deg": g[::step, 1].tolist(),
                        "log10_abs_det": g[::step, 2].tolist()}
    return {"name": path.stem, "kind": "frequency", "frequency": f.tolist(), "size": loci.shape[1],
            "entries": {}, "network": view, "margins": margins}


def collect_results(res, doc: dict) -> dict:
    """Parse every output of a run into JSON for the GUI (with stability
    screening attached to loop transfer functions)."""
    results, skipped = [], []
    for name, path in res.outputs.items():
        try:
            if path.suffix == ".json":
                if name == "certificates":
                    results.append({"name": name, "kind": "certificates", "devices": read_certificates(path),
                                    "file": _rel(path)})
                elif name.endswith("_scan"):
                    results.append(read_scan(path))
                continue
            if path.suffix == ".csv" and path.stem.endswith("_loci"):
                continue   # characteristic loci: used by the margins and the network view of their study
            if path.suffix == ".csv" and path.stem.endswith("_scan"):
                continue   # stability scan: the GUI reads <name>_scan.json
            if path.suffix == ".csv" and not path.stem.endswith("_nyquist_grid"):
                size = _matrix_size(path) if _looks_like_frequency_csv(path) else 0
                owner = loop_transfer_owner(name, doc) if size else None
                if owner and size > NETWORK_VIEW_PORTS:
                    nyq_path = path.with_name(path.stem + "_nyquist.json")
                    import json as _json
                    nyq = _json.loads(nyq_path.read_text(encoding="utf-8")) if nyq_path.exists() else None
                    view = network_view(path, nyq)
                    if view is not None:
                        view["converter_id"] = owner
                        view["file"] = _rel(path)
                        results.append(view)
                        continue
                if size > MAX_PLOTTED_PORTS:
                    skipped.append(_rel(path))   # too large for the browser (n^2 entries); the CSV has it
                    continue
            data_obj = read_result(path)
            # Long time-domain runs (e.g. DQsym MMC, 200 000 steps) are thinned for the browser.
            data = data_obj.to_dict(MAX_TIME_POINTS) if isinstance(data_obj, TimeSeries) else data_obj.to_dict()
            data["file"] = _rel(path)
            if isinstance(data_obj, FrequencyResponse):
                owner = loop_transfer_owner(name, doc)
                if owner:
                    data["converter_id"] = owner
                    try:
                        nyq = None
                        nyq_path = path.with_name(path.stem + "_nyquist.json")
                        if nyq_path.exists():
                            import json as _json
                            nyq = _json.loads(nyq_path.read_text(encoding="utf-8"))
                        # loci of the C++ study (full precision) when written, else from the CSV
                        loci_path = path.with_name(path.stem + "_loci.csv")
                        loci = None
                        if loci_path.exists():
                            lf, _, ll = read_loci(loci_path)
                            if ll.shape == (len(data_obj.frequency), data_obj.size) and np.allclose(lf, data_obj.frequency, rtol=1e-6):
                                loci = ll
                        data["margins"] = _cpp_margins(path, stability_margins(data_obj, nyquist=nyq, loci=loci))
                    except Exception as exc:  # screening must never break a run
                        data["margins_error"] = str(exc)
            results.append(data)
        except (ValueError, OSError):
            skipped.append(_rel(path))
    return {
        "ok": res.ok,
        "returncode": res.returncode,
        "seconds": res.seconds,
        "workdir": _rel(res.workdir),
        "results": results,
        "other_files": skipped,
    }


class Job:
    def __init__(self, doc: dict):
        self.id = uuid.uuid4().hex[:12]
        self.doc = doc
        self.state = "queued"
        self.log: list[str] = []
        self.result: dict | None = None
        self.sweep: dict | None = None
        self.started = time.time()
        self.lock = threading.Lock()

    def snapshot(self, since: int = 0) -> dict:
        with self.lock:
            return {
                "id": self.id,
                "state": self.state,
                "log": "".join(self.log[since:]),
                "log_lines": len(self.log),
                "elapsed": time.time() - self.started,
                "result": self.result,
            }

    def append(self, line: str) -> None:
        with self.lock:
            self.log.append(line)


class GuiState:
    def __init__(self, exe: str | None):
        self.exe_arg = exe
        self.jobs: dict[str, Job] = {}
        self.lock = threading.Lock()

    def exe(self) -> Path | None:
        try:
            return find_executable(self.exe_arg)
        except FileNotFoundError:
            return None

    def start_job(self, doc: dict, sweep: dict | None = None) -> Job:
        job = Job(doc)
        job.sweep = sweep
        with self.lock:
            self.jobs[job.id] = job
            if len(self.jobs) > MAX_JOBS:
                for old in list(self.jobs)[: len(self.jobs) - MAX_JOBS]:
                    self.jobs.pop(old, None)
        target = self._run_sweep if sweep else self._run_job
        threading.Thread(target=target, args=(job,), daemon=True).start()
        return job

    def _run_sweep(self, job: Job) -> None:
        """One run per value of job.sweep["parameter"]; results grouped per value."""
        job.state = "running"
        sweep = job.sweep or {}
        parameter = sweep.get("parameter", "")
        values = sweep.get("values", [])
        try:
            exe = self.exe()
            if exe is None:
                raise FileNotFoundError("Harmony executable not found. Build Harmony or set HARMONY_EXE.")
            if not parameter or not values:
                raise ValueError("sweep needs a parameter and at least one value")
            case = Case(job.doc)
            base = default_workdir("gui_sweep_" + case.simulation.get("title", "case"))
            runs, all_ok, total = [], True, 0.0
            for k, value in enumerate(values):
                job.append(f"\n=== {parameter} = {value}  ({k + 1}/{len(values)}) ===\n")
                res = run(case, overrides={parameter: value}, workdir=base / f"{k:03d}", exe=exe,
                          on_output=job.append)
                collected = collect_results(res, job.doc)
                collected["value"] = value
                runs.append(collected)
                all_ok = all_ok and res.ok
                total += res.seconds
            job.result = {"ok": all_ok, "returncode": 0 if all_ok else 1, "seconds": total,
                          "workdir": _rel(base), "sweep": {"parameter": parameter, "values": values, "runs": runs},
                          "results": runs[-1]["results"] if runs else []}
            job.state = "done" if all_ok else "failed"
        except Exception as exc:
            job.append(f"\n[GUI server] {exc}\n")
            job.append(traceback.format_exc())
            job.result = {"ok": False, "returncode": -1, "results": [], "error": str(exc)}
            job.state = "failed"

    def _run_job(self, job: Job) -> None:
        job.state = "running"
        try:
            exe = self.exe()
            if exe is None:
                raise FileNotFoundError("Harmony executable not found. Set HARMONY_EXE or start "
                                        "the GUI with: python -m harmony gui --exe <path>")
            case = Case(job.doc)
            work = default_workdir("gui_" + case.simulation.get("title", "case"))
            job.append(f"$ Harmony --json {work / 'case.json'} --no-plot\n")
            res = run(case, workdir=work, exe=exe, on_output=job.append)
            job.result = collect_results(res, job.doc)
            job.state = "done" if res.ok else "failed"
        except Exception as exc:  # report every failure to the GUI
            job.append(f"\n[GUI server] {exc}\n")
            job.append(traceback.format_exc())
            job.result = {"ok": False, "returncode": -1, "results": [], "error": str(exc)}
            job.state = "failed"



def make_handler(state: GuiState):
    static = gui_dir()

    class Handler(BaseHTTPRequestHandler):
        server_version = f"HarmonyGUI/{__version__}"

        def log_message(self, fmt, *args):  # quieter console
            if os.environ.get("HARMONY_GUI_DEBUG"):
                super().log_message(fmt, *args)

        # ------------------------------------------------------ helpers
        def _json(self, payload, status=HTTPStatus.OK):
            body = json.dumps(payload).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _body(self) -> dict:
            length = int(self.headers.get("Content-Length", "0"))
            return json.loads(self.rfile.read(length) or b"{}")

        def _static(self, path: str):
            if static is None:
                msg = ("<h1>Harmony GUI is not built</h1><p>Run <code>npm install</code> and "
                       "<code>npm run build</code> in the <code>gui/</code> folder.</p>").encode()
                self.send_response(HTTPStatus.OK)
                self.send_header("Content-Type", "text/html")
                self.send_header("Content-Length", str(len(msg)))
                self.end_headers()
                self.wfile.write(msg)
                return
            target = (static / path.lstrip("/")).resolve()
            if not str(target).startswith(str(static.resolve())) or not target.is_file():
                target = static / "index.html"
            data = target.read_bytes()
            ctype = mimetypes.guess_type(target.name)[0] or "application/octet-stream"
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            if target.name == "index.html":
                self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            self.wfile.write(data)

        # ------------------------------------------------------- routes
        def do_GET(self):
            url = urlparse(self.path)
            try:
                if url.path == "/api/status":
                    exe = state.exe()
                    return self._json({
                        "version": __version__,
                        "exe": str(exe) if exe else None,
                        "repo_root": str(repo_root()) if repo_root() else None,
                        "gui_dir": str(static) if static else None,
                    })
                if url.path == "/api/catalog":
                    return self._json(json.loads((schema_dir() / "harmony-components.json").read_text()))
                if url.path == "/api/examples":
                    return self._json({"cases": list_cases()})
                if url.path == "/api/example":
                    rel = parse_qs(url.query).get("path", [""])[0]
                    path = _resolve(rel)
                    if path.suffix != ".json" or not path.is_file():
                        return self._json({"error": f"not found: {rel}"}, HTTPStatus.NOT_FOUND)
                    layout_path = path.with_suffix(".layout.json")
                    layout = json.loads(layout_path.read_text()) if layout_path.exists() else None
                    return self._json({"path": _rel(path), "doc": json.loads(path.read_text(encoding="utf-8")),
                                       "layout": layout})
                if url.path == "/api/csv_case":
                    q = parse_qs(url.query)
                    names = {k: q.get(k, [""])[0] for k in ("ac", "dc")}
                    if any(n and not n.replace("_", "").isalnum() for n in names.values()):
                        return self._json({"error": "invalid case name"}, HTTPStatus.BAD_REQUEST)
                    root = repo_root()
                    if root is None:
                        return self._json({"error": "repository root not found"}, HTTPStatus.NOT_FOUND)
                    return self._json({"tables": csv_case_tables(root / "src" / "data", names["ac"] or None, names["dc"] or None)})
                if url.path.startswith("/api/jobs/"):
                    job = state.jobs.get(url.path.rsplit("/", 1)[-1])
                    if job is None:
                        return self._json({"error": "unknown job"}, HTTPStatus.NOT_FOUND)
                    since = int(parse_qs(url.query).get("since", ["0"])[0])
                    return self._json(job.snapshot(since))
                if url.path.startswith("/api/"):
                    return self._json({"error": "unknown endpoint"}, HTTPStatus.NOT_FOUND)
                return self._static(url.path if url.path != "/" else "index.html")
            except Exception as exc:
                return self._json({"error": str(exc)}, HTTPStatus.INTERNAL_SERVER_ERROR)

        def do_POST(self):
            url = urlparse(self.path)
            try:
                body = self._body()
                if url.path == "/api/validate":
                    doc = body.get("doc", {})
                    schema = schema_errors(doc) if _has_jsonschema() else []
                    exe = state.exe()
                    if exe is None:
                        return self._json({"ok": not schema, "source": "schema",
                                           "message": "\n".join(schema) or "Valid (JSON Schema only)",
                                           "schema_errors": schema})
                    ok, message = validate(Case(doc), exe=exe)
                    # The temporary file name means nothing to the user.
                    message = "\n".join(line for line in message.splitlines()
                                        if not line.startswith(("OK: ", "INVALID: ")))
                    if ok:
                        message = "Valid: Harmony accepted the case (" + exe.name + " --validate)."
                    return self._json({"ok": ok, "source": "harmony", "message": message,
                                       "schema_errors": schema})
                if url.path == "/api/state_names":
                    # names of the DQsym plant states, for state events "x<k>" in the run tab
                    exe = state.exe()
                    if exe is None:
                        return self._json({"error": "Harmony executable not found"}, HTTPStatus.SERVICE_UNAVAILABLE)
                    from .runner import state_names
                    try:
                        return self._json({"names": state_names(Case(body.get("doc", {})), exe=exe)})
                    except RuntimeError as e:
                        return self._json({"error": str(e)}, HTTPStatus.BAD_REQUEST)
                if url.path == "/api/run":
                    job = state.start_job(body.get("doc", {}))
                    return self._json({"job": job.id})
                if url.path == "/api/sweep":
                    sweep = {"parameter": body.get("parameter", ""), "values": list(body.get("values", []))}
                    if len(sweep["values"]) > 50:
                        return self._json({"error": "at most 50 sweep values"}, HTTPStatus.BAD_REQUEST)
                    job = state.start_job(body.get("doc", {}), sweep=sweep)
                    return self._json({"job": job.id})
                if url.path == "/api/import":
                    import base64
                    import tempfile

                    from .importers import import_network
                    name = Path(str(body.get("name", "network.m"))).name
                    with tempfile.TemporaryDirectory() as tmp:
                        src = Path(tmp) / name
                        src.write_bytes(base64.b64decode(body.get("data", "")))
                        res = import_network(src)
                    return self._json({"doc": dict(res), "warnings": res.warnings})
                if url.path == "/api/figure":
                    from . import plotting
                    fmt = str(body.get("format", "svg")).lower()
                    if fmt not in ("svg", "pdf", "png"):
                        return self._json({"error": "format must be svg, pdf or png"}, HTTPStatus.BAD_REQUEST)
                    data = plotting.render(plotting.from_payload(body.get("figure", {})), fmt)
                    ctype = {"svg": "image/svg+xml", "pdf": "application/pdf", "png": "image/png"}[fmt]
                    self.send_response(HTTPStatus.OK)
                    self.send_header("Content-Type", ctype)
                    self.send_header("Content-Length", str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
                    return None
                if url.path == "/api/save":
                    path = _resolve(body["path"])
                    if path.suffix != ".json":
                        path = path.with_suffix(".json")
                    Case(body["doc"]).save(path)
                    if body.get("layout") is not None:
                        path.with_suffix(".layout.json").write_text(
                            json.dumps(body["layout"], indent=1) + "\n", encoding="utf-8")
                    return self._json({"ok": True, "path": _rel(path)})
                return self._json({"error": "unknown endpoint"}, HTTPStatus.NOT_FOUND)
            except Exception as exc:
                return self._json({"error": str(exc)}, HTTPStatus.INTERNAL_SERVER_ERROR)

    return Handler


def _has_jsonschema() -> bool:
    try:
        import jsonschema  # noqa: F401
        return True
    except ImportError:
        return False


def serve(host: str = "127.0.0.1", port: int = 8765, exe: str | None = None,
          open_browser: bool = True) -> None:
    state = GuiState(exe)
    httpd = ThreadingHTTPServer((host, port), make_handler(state))
    url = f"http://{host}:{port}/"
    found = state.exe()
    print(f"Harmony GUI on {url}")
    print(f"  Harmony executable: {found or 'NOT FOUND - build Harmony (build/Release) or set HARMONY_EXE'}")
    print(f"  GUI files: {gui_dir() or 'not built (npm run build in gui/)'}")
    print("  Press Ctrl+C to stop.")
    if open_browser:
        threading.Timer(0.8, lambda: webbrowser.open(url)).start()
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
