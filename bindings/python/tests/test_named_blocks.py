"""Named blocks of the converters and plants: conversion of old cases, vectors for the C++ twins."""
import importlib.util
import json
import os
import subprocess
from pathlib import Path

import pytest

from harmony.named_blocks import TYPES, VECTOR_KEYS, WT4_PLANT, convert_case, to_named, to_vectors

ROOT = Path(__file__).resolve().parents[3]


def _cases():
    files = list((ROOT / "src" / "examples" / "json").glob("*.json")) + list((ROOT / "benchmarking").rglob("*.json"))
    for f in sorted(files):
        if f.name.endswith(".layout.json"):
            continue
        try:
            doc = json.loads(f.read_text(encoding="utf-8"))
        except (json.JSONDecodeError, UnicodeDecodeError):
            continue
        if isinstance(doc, dict) and isinstance(doc.get("components"), list):
            yield f, doc


def _converter():
    spec = importlib.util.spec_from_file_location("convert_named_blocks", ROOT / "tools" / "convert_named_blocks.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


MMC_VECTORS = {
    "id": "M", "type": "mmc", "location": "AC1_DC1",
    "converter_params": [314.159, 1e8, 0, 0, 1e5, 1e8, 2e5, 0.05, 1.07, 0.01, 400, 0.06, 0.535, 1.5e-4],
    "controller_params": [0, 0, 1, 0, 6.67e-7, 3.33e-4, 1, 1e8, 0, 0, 1, 0, 120, 400, 1, 0,
                          1, 0, 19.93, 4500, 1, 166.67, 1, 0, 117.93, 85000, 2, 666.67, 0,
                          1, 0, 19.93, 4500, 2, 0, 0, 1, 1, 20, 1, 0],
    "filter_params": [1, 0.02, 0, 0, 0, 0, 0, 1, 0, 0.7, 1257],
    "connected_buses": [{"bus_id": "ac", "terminal": 1}, {"bus_id": "dc", "terminal": 2}],
}


def test_repository_cases_use_named_blocks_only():
    n = 0
    for f, doc in _cases():
        for c in doc["components"]:
            assert not any(k in c for k in VECTOR_KEYS), f"{f}: {c.get('id')} still has numeric vectors"
            n += str(c.get("type", "")).lower() in TYPES
    assert n > 30


def _norm(t, k, block):
    """Optional WT4 plant values that are 0 are the same as absent."""
    block = dict(block or {})
    if t == "wt4_plant" and k == "plant":
        for name in WT4_PLANT[33:]:
            if block.get(name) == 0:
                block.pop(name)
    return block


def test_named_vectors_named_round_trip():
    """Every converter / plant of the repository: named -> vectors -> named gives the same blocks."""
    for f, doc in _cases():
        params = doc.get("parameters", {})
        for c in doc["components"]:
            t = str(c.get("type", "")).lower()
            if t not in TYPES:
                continue
            v = to_vectors(c)
            first = "converter" if t in ("mmc", "2lc") else "plant"
            old = {"id": c["id"], "type": c["type"], first + "_params": v[first], "controller_params": v["controllers"]}
            if "filters" in v:
                old["filter_params"] = v["filters"]
            back = to_named(old, params)
            for k in (first, "controllers", "filters"):
                assert _norm(t, k, back.get(k)) == _norm(t, k, c.get(k)), f"{f}: {c['id']} {k}"


def test_mmc_vectors_to_named():
    m = to_named(MMC_VECTORS)
    assert list(m)[:5] == ["id", "type", "location", "converter", "controllers"]   # blocks where the vectors were
    assert m["converter"]["N_sm"] == 400 and m["converter"]["t_delay"] == 1.5e-4
    assert set(m["controllers"]) == {"active_power", "energy", "zcc", "occ", "ccc", "droop"}
    assert m["controllers"]["occ"] == {"kp": 117.93, "ki": 85000, "ref": [666.67, 0]}
    assert m["controllers"]["droop"] == {"type": "P", "kp": 20, "ref": 0}
    assert m["filters"] == {"ac_voltage_dq": {"T": 0.02}, "dc_voltage": {"zeta": 0.7, "omega_n": 1257}}
    v = to_vectors(m)
    assert v["converter"] == MMC_VECTORS["converter_params"]
    assert v["controllers"] == MMC_VECTORS["controller_params"] + [0]          # + the gfm slot (off)
    assert v["filters"] == [1, 0.02, 0.0, 0.0, 0, 0, 0, 1, 0.0, 0.7, 1257]


def test_wt4_filters_and_pv_forms():
    w = {"type": "wt4_plant", "plant": {}, "controllers": {"decoupling": True},
         "filters": {"grid_current": {"shape": "high_reject", "f": 360, "zeta": 0.9},
                     "voltage_meter": {"shape": "moving_average", "T": 1 / 60},
                     "dc_voltage": {"shape": "lead_lag", "T": 0.01, "T_lead": 0.005}}}
    w["plant"] = {n: 1.0 for n in WT4_PLANT[:33]}
    v = to_vectors(w)
    assert len(v["plant"]) == 33 and v["controllers"][-3:] == [1, 0, 0]   # decoupling, pll_machine and msc_q off
    assert v["filters"][3:8] == [1, 0.0, 0.9, 360, 1] and v["filters"][-10:-5] == [1, 0.01, 0.005, 0.0, 3]
    back = to_named({"type": "wt4_plant", "plant_params": v["plant"], "controller_params": v["controllers"],
                     "filter_params": v["filters"]})
    assert back["filters"] == w["filters"]
    pv = to_named({"type": "pv_plant", "plant_params": list(range(22)) + [0.1, 50.0], "controller_params": []})
    assert pv["plant"]["Rsr"] == 0.1 and pv["plant"]["Rsh"] == 50.0
    pv = to_named({"type": "pv_plant", "plant_params": list(range(22)) + list(range(13)), "controller_params": []})
    assert "G" not in pv["plant"] and pv["plant"]["Tcell_C"] == 12
    pv = to_named({"type": "pv_plant", "plant_params": list(range(22)) + list(range(13)) + [1000, 1.4], "controller_params": []})
    assert pv["plant"]["G"] == 1000 and pv["plant"]["diode_ideality"] == 1.4


def test_convert_file_changes_only_the_blocks(tmp_path):
    conv = _converter()
    text = ('{\r\n    "simulation": { "title": "t", "description": "µ" },\r\n    "components": [\r\n        {\r\n'
            '            "id": "M", "type": "mmc",\r\n            "converter_params": [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14],\r\n'
            '            "controller_params": [0, 0, 1, 0, 1, 2, 1, 3],\r\n            "connected_buses": [ { "bus_id": "a", "terminal": 1 } ]\r\n'
            '        }\r\n    ]\r\n}\r\n')
    src = tmp_path / "c.json"
    src.write_bytes(text.encode("utf-8"))
    assert conv.convert_file(src, src)
    out = src.read_bytes().decode("utf-8")
    assert '"description": "µ" }' in out and '"connected_buses": [ { "bus_id": "a", "terminal": 1 } ]' in out
    assert "\n" not in out.replace("\r\n", "")                                 # line endings kept
    doc = json.loads(out)
    assert doc == convert_case(json.loads(text))
    assert doc["components"][0]["controllers"] == {"active_power": {"kp": 1, "ki": 2, "ref": 3}}
    assert not conv.convert_file(src, src)                                     # nothing left to convert


@pytest.mark.skipif(not os.environ.get("HARMONY_EXE"), reason="HARMONY_EXE not set")
def test_harmony_rejects_vectors(tmp_path):
    case = {"simulation": {"title": "t"},
            "buses": [{"id": "ac", "location": "AC1", "pins": 3}, {"id": "dc", "location": "DC1", "pins": 2}],
            "components": [MMC_VECTORS], "computations": []}
    (tmp_path / "old.json").write_text(json.dumps(case))
    r = subprocess.run([os.environ["HARMONY_EXE"], "--validate", "old.json"], cwd=tmp_path,
                       capture_output=True, text=True)
    assert r.returncode != 0 and "convert_named_blocks.py" in r.stdout + r.stderr
    named = to_named(MMC_VECTORS)
    named["controllers"].pop("droop")   # --validate builds the MMC, which rejects P control together with the droop
    case["components"] = [named]
    (tmp_path / "new.json").write_text(json.dumps(case))
    r = subprocess.run([os.environ["HARMONY_EXE"], "--validate", "new.json"], cwd=tmp_path,
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stdout + r.stderr


def test_wt3_optional_plant_values():
    from harmony.named_blocks import WT3_PLANT
    plant = {n: float(k + 1) for k, n in enumerate(WT3_PLANT[:43])}
    v = to_vectors({"type": "wt3_plant", "plant": dict(plant), "controllers": {}})
    assert len(v["plant"]) == 43
    v = to_vectors({"type": "wt3_plant", "plant": {**plant, "control_mode": 1}, "controllers": {}})
    assert len(v["plant"]) == 45 and v["plant"][43:] == [0.0, 1]
    back = to_named({"type": "wt3_plant", "plant_params": v["plant"], "controller_params": []})
    assert back["plant"]["Sconv_VA"] == 0.0 and back["plant"]["control_mode"] == 1
    v = to_vectors({"type": "wt3_plant", "plant": {**plant, "Rbrk_ohm": 0.001}, "controllers": {}})
    assert len(v["plant"]) == 46 and v["plant"][43:] == [0.0, 0.0, 0.001]
    back = to_named({"type": "wt3_plant", "plant_params": v["plant"], "controller_params": []})
    assert back["plant"]["Rbrk_ohm"] == 0.001
    v = to_vectors({"type": "wt3_plant", "plant": {**plant, "Ptorque_base_W": 2e6}, "controllers": {}})
    assert len(v["plant"]) == 47 and v["plant"][43:] == [0.0, 0.0, 0.0, 2e6]
    v = to_vectors({"type": "wt3_plant", "plant": {**plant, "Prated_W": 2e6}, "controllers": {}})
    assert len(v["plant"]) == 48 and v["plant"][43:] == [0.0, 0.0, 0.0, 0.0, 2e6]
    back = to_named({"type": "wt3_plant", "plant_params": v["plant"], "controller_params": []})
    assert back["plant"]["Prated_W"] == 2e6


def test_wt4_pitch_tail():
    from harmony.named_blocks import WT4_PLANT
    assert WT4_PLANT[49:] == ["pitch_speed_gain", "P_aero_max_pu", "pitch_rate_deg_s", "R_mr", "S_rated_VA"]
    plant = {n: float(k + 1) for k, n in enumerate(WT4_PLANT[:33])}
    v = to_vectors({"type": "wt4_plant", "plant": {**plant, "pitch_rate_deg_s": 5.0}, "controllers": {}})
    assert len(v["plant"]) == 52 and v["plant"][51] == 5.0 and v["plant"][49] == 0.0


def test_cpp_twin_wt3_plant():
    """tools/json_to_cpp_twin.py writes a WT3plant with the named blocks as its vectors and the y_matrix sweep."""
    spec = importlib.util.spec_from_file_location("json_to_cpp_twin", ROOT / "tools" / "json_to_cpp_twin.py")
    twin = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(twin)
    src = ROOT / "benchmarking" / "PSCAD" / "pscad_wt3" / "harmony" / "t1.json"
    cpp = twin.main(str(src), "example_t1", "example_t1", "WT3 T1", "t1")
    v = to_vectors(json.loads(src.read_text())["components"][0])
    assert 'new WT3plant("WT3", "AC1",' in cpp
    assert twin.vec(v["plant"]) in cpp and twin.vec(v["filters"]) in cpp
    assert "wt3->writeFile(" in cpp and "PowerFlow pf;" not in cpp
