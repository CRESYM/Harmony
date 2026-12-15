"""Tests for the web-GUI server API (uses the fake Harmony executable)."""
import json
import os
import stat
import sys
import threading
import time
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from harmony.server import GuiState, make_handler  # noqa: E402

HERE = Path(__file__).resolve().parent


@pytest.fixture()
def server(tmp_path):
    exe = tmp_path / "Harmony"
    exe.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{HERE / "fake_harmony.py"}" "$@"\n')
    exe.chmod(exe.stat().st_mode | stat.S_IEXEC)
    httpd = ThreadingHTTPServer(("127.0.0.1", 0), make_handler(GuiState(str(exe))))
    thread = threading.Thread(target=httpd.serve_forever, daemon=True)
    thread.start()
    yield f"http://127.0.0.1:{httpd.server_address[1]}"
    httpd.shutdown()


def get(url):
    with urllib.request.urlopen(url) as r:
        return json.loads(r.read())


def post(url, body):
    req = urllib.request.Request(url, data=json.dumps(body).encode(), headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req) as r:
        return json.loads(r.read())


DOC = {
    "simulation": {"title": "srv_test", "frequency_range": {"start": 1, "end": 100, "points": 4}},
    "parameters": {"R_ohm": 4.0},
    "buses": [{"id": "B1", "location": "AC1", "pins": 3}],
    "components": [{"id": "R1", "type": "resistor", "location": "AC1", "pins": 3, "values": ["R_ohm"],
                    "connected_bus": {"bus_id": "B1", "terminal": 1}}],
    "computations": [{"type": "y_matrix", "component_id": "R1"}],
}


@pytest.mark.skipif(os.name == "nt", reason="shell wrapper for the fake executable")
def test_status_examples_validate_run(server):
    status = get(server + "/api/status")
    assert status["exe"]
    cases = get(server + "/api/examples")["cases"]
    names = {c["name"] for c in cases}
    assert {"mmc", "passives_rlc"} <= names
    one = get(server + "/api/example?path=" + next(c["path"] for c in cases if c["name"] == "mmc"))
    assert one["doc"]["components"][0]["type"] == "mmc"

    assert post(server + "/api/validate", {"doc": DOC})["ok"]

    job = post(server + "/api/run", {"doc": DOC})["job"]
    for _ in range(100):
        snap = get(f"{server}/api/jobs/{job}")
        if snap["state"] in ("done", "failed"):
            break
        time.sleep(0.05)
    assert snap["state"] == "done", snap["log"]
    res = {r["name"]: r for r in snap["result"]["results"]}
    assert res["R1"]["entries"]["11"]["re"][0] == pytest.approx(0.25)
    assert "Simulation finished" in snap["log"]


@pytest.mark.skipif(os.name == "nt", reason="shell wrapper for the fake executable")
def test_sweep_job(server):
    job = post(server + "/api/sweep", {"doc": DOC, "parameter": "R_ohm", "values": [2.0, 4.0, 8.0]})["job"]
    for _ in range(200):
        snap = get(f"{server}/api/jobs/{job}")
        if snap["state"] in ("done", "failed"):
            break
        time.sleep(0.05)
    assert snap["state"] == "done", snap["log"]
    runs = snap["result"]["sweep"]["runs"]
    assert [r["value"] for r in runs] == [2.0, 4.0, 8.0]
    gains = [next(x for x in r["results"] if x["name"] == "R1")["entries"]["11"]["re"][0] for r in runs]
    assert gains == pytest.approx([0.5, 0.25, 0.125])


def test_loop_transfer_owner():
    from harmony.server import loop_transfer_owner
    doc = {"components": [{"id": "MMC1", "type": "mmc"}, {"id": "R1", "type": "resistor"}],
           "computations": [{"type": "stability_assessment", "converter_id": "MMC1", "location": "DC1", "quantity": "zeq"}]}
    assert loop_transfer_owner("MMC1_AC1", doc) == "MMC1"
    assert loop_transfer_owner("MMC1_AC1_yeff", doc) == "MMC1"
    assert loop_transfer_owner("MMC1_AC1_Zin", doc) is None
    assert loop_transfer_owner("MMC1_DC1", doc) is None     # quantity zeq: not a loop gain
    assert loop_transfer_owner("MMC1_eig", doc) is None
    assert loop_transfer_owner("R1", doc) is None


def test_import_matpower(server):
    import base64
    data = base64.b64encode((HERE / "data" / "case9.m").read_bytes()).decode()
    r = post(server + "/api/import", {"name": "case9.m", "data": data})
    assert len(r["doc"]["buses"]) == 9
    assert len(r["warnings"]) == 1 and "r = 0" in r["warnings"][0]   # lossless branches are reported


def test_figure_export(server):
    """Paper-style figures rendered by harmony.plotting for the GUI's export menu."""
    pytest.importorskip("matplotlib")
    f = [0.1 * 10 ** (k / 10) for k in range(40)]
    entry = {"re": [1.0 / (1 + x) for x in f], "im": [-x / (1 + x) for x in f]}
    figures = [
        {"kind": "bode", "symbol": "Y", "unit": "S", "names": ["11"], "xlim": [1, 100],
         "curves": [{"label": "PV1_AC", "frequency": f, "entries": {"11": entry}}]},
        {"kind": "nyquist", "critical": True, "curves": [{"label": "λ1", "re": entry["re"], "im": entry["im"]}]},
        {"kind": "time", "ylabel": "v_re", "tstar": 0.5, "curves": [{"label": "a", "t": [0, 0.5, 1], "y": [0, 1, 0]}]},
        {"kind": "eigen", "real": [-5, -5, 1], "freq": [10, -10, 0], "title": "PV1 eigenvalues"},
    ]
    for fig in figures:
        for fmt, magic in (("svg", b"<?xml"), ("pdf", b"%PDF"), ("png", b"\x89PNG")):
            req = urllib.request.Request(server + "/api/figure", method="POST",
                                         data=json.dumps({"figure": fig, "format": fmt}).encode(),
                                         headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(req, timeout=60) as resp:
                assert resp.read(5).startswith(magic[:4])


def test_scan_and_cpp_margins(tmp_path):
    """<name>_scan.json becomes a scan result; the C++ margins (closest approach inside the range, critical
    mode) replace those of the CSV screening; the studies of the scan points are not results of the run."""
    from harmony.runner import _snapshot
    from harmony.server import _cpp_margins, read_scan
    files = tmp_path / "files"
    (files / "gfl_share_scan" / "point_0").mkdir(parents=True)
    (files / "gfl_share_scan" / "point_0" / "system.csv").write_text("f\n")
    (files / "system.csv").write_text("f\n")
    scan = {"kind": "stability_scan", "name": "gfl_share", "variable": "GFL share", "unit": "%", "criterion": "stable",
            "threshold": 0, "boundary_found": True, "boundary": 75.8, "boundary_unacceptable": 76.4, "summary": "s",
            "points": [{"x": 30, "evaluated": True, "acceptable": True, "Z": 0, "verdict": "marginal"}]}
    (files / "gfl_share_scan.json").write_text(json.dumps(scan))
    found = _snapshot(tmp_path)
    assert files / "system.csv" in found and files / "gfl_share_scan.json" in found
    assert not any("point_0" in str(p) for p in found)
    r = read_scan(files / "gfl_share_scan.json")
    assert r["kind"] == "scan" and r["boundary"] == 75.8 and r["points"][0]["Z"] == 0
    (files / "system_margins.json").write_text(json.dumps({
        "min_distance": 0.2, "min_distance_frequency_hz": 1.7, "critical_mode_frequency_hz": 1.65,
        "critical_mode_real_part": -0.5, "critical_mode_damping_ratio": 0.048}))
    m = _cpp_margins(files / "system.csv", {"min_distance": 0.01, "min_distance_frequency": 0.1})
    assert m["min_distance"] == 0.2 and m["min_distance_frequency"] == 1.7
    assert abs(m["critical_mode"]["damping_pct"] - 4.8) < 1e-12

