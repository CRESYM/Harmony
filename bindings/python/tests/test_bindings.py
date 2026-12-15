"""Tests for the Harmony Python bindings.

Unit tests use tests/fake_harmony.py instead of the real executable. The
integration tests at the bottom run only when HARMONY_EXE points to a built
Harmony binary.
"""
import json
import os
import stat
import sys
from pathlib import Path

import numpy as np
import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import harmony  # noqa: E402

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
EXAMPLES = ROOT / "src" / "examples" / "json"


@pytest.fixture()
def fake_exe(tmp_path):
    wrapper = tmp_path / ("Harmony.bat" if os.name == "nt" else "Harmony")
    script = HERE / "fake_harmony.py"
    if os.name == "nt":
        wrapper.write_text(f'@"{sys.executable}" "{script}" %*\n')
    else:
        wrapper.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{script}" "$@"\n')
        wrapper.chmod(wrapper.stat().st_mode | stat.S_IEXEC)
    return wrapper


def rlc_case():
    case = harmony.Case.new("rlc_test", frequency_range={"start": 10, "end": 1000, "points": 5})
    case.add_bus("B1")
    case.add_bus("B2")
    case.set_param("R_ohm", 10.0)
    case.add_component("resistor", "R1", values=["R_ohm"])
    case.connect("R1", "B1", 1).connect("R1", "B2", 2)
    case.add_computation("y_matrix", component_id="R1")
    return case


# ---------------------------------------------------------------- parsing
def test_parse_complex():
    assert harmony.parse_complex("0.1+1i*(-2.5e-3)") == complex(0.1, -2.5e-3)
    assert harmony.parse_complex("-1.27769+1i*(0.561075)") == complex(-1.27769, 0.561075)
    assert harmony.parse_complex("3.5") == complex(3.5, 0)


@pytest.mark.parametrize("name", ["R1.csv", "MMC1_AC.csv", "PV1_AC_Zin.csv"])
def test_read_bundled_results(name):
    path = ROOT / "files" / name
    if not path.exists():
        pytest.skip(f"{name} not in files/")
    res = harmony.read_result(path)
    assert res.values.shape[1] == res.values.shape[2]
    assert len(res.frequency) == res.values.shape[0]
    assert np.all(np.diff(res.frequency) > 0)
    d = res.to_dict()
    assert d["kind"] == "frequency" and "11" in d["entries"]


def test_read_time_csv(tmp_path):
    p = tmp_path / "td.csv"
    p.write_text("t,v_a,v_b,v_c\n0,1,0,-1\n0.1,0.5,0.5,-1\n")
    res = harmony.read_result(p)
    assert isinstance(res, harmony.TimeSeries)
    assert list(res.signals) == ["v_a", "v_b", "v_c"]
    assert res.time[-1] == pytest.approx(0.1)


# ------------------------------------------------------------- case model
def test_case_build_and_schema():
    case = rlc_case()
    assert case.validate() == []
    comp = case.component("R1")
    assert comp["values"] == ["R_ohm"]
    assert comp["connected_buses"] == [{"bus_id": "B1", "terminal": 1}, {"bus_id": "B2", "terminal": 2}]


def test_case_schema_reports_errors():
    case = rlc_case()
    case.component("R1")["colour"] = "red"
    assert case.validate(), "unknown key must be reported"


def test_case_roundtrip(tmp_path):
    case = rlc_case()
    path = case.save(tmp_path / "c.json")
    again = harmony.Case.load(path)
    assert again.doc == case.doc


def test_remove_bus_drops_connections():
    case = rlc_case().remove("B2")
    assert case.component("R1")["connected_buses"] == [{"bus_id": "B1", "terminal": 1}]


@pytest.mark.parametrize("path", sorted(p for p in EXAMPLES.glob("*.json") if not p.name.endswith(".layout.json")),
                         ids=lambda p: p.name)
def test_examples_pass_schema(path):
    assert harmony.Case.load(path).validate() == []


def test_catalog_templates_are_valid():
    for ctype in harmony.component_types():
        case = harmony.Case.new("t")
        case.add_bus("B1")
        case.add_component(ctype, "X")
        assert case.validate() == [], ctype


def test_format_overrides():
    out = harmony.format_overrides({"R_ohm": 12, "/simulation/frequency_range/points": 400})
    assert out == ["R_ohm=12.0", "/simulation/frequency_range/points=400"]
    assert harmony.format_overrides(["a=1"]) == ["a=1"]


# -------------------------------------------------------- running (fake)
def test_run_collects_outputs(fake_exe, tmp_path):
    result = harmony.run(rlc_case(), overrides={"R_ohm": 20.0}, workdir=tmp_path / "w", exe=fake_exe)
    assert result.ok, result.stderr
    assert "R1" in result.outputs
    y = result.result("R1")
    assert y.size == 2
    assert y.entry(0, 0)[0] == pytest.approx(1 / 20.0)
    args = json.loads((tmp_path / "w" / "files" / "args.json").read_text())
    assert args["sets"] == ["R_ohm=20.0"]


def test_validate_with_cli(fake_exe):
    ok, message = harmony.validate(rlc_case(), exe=fake_exe)
    assert ok and message.startswith("OK")


def test_sweep(fake_exe, tmp_path):
    runs = harmony.sweep(rlc_case(), "R_ohm", [5.0, 50.0], workdir=tmp_path / "s", exe=fake_exe)
    gains = [r.result("R1").entry(0, 0)[0].real for _, r in runs]
    assert gains == pytest.approx([0.2, 0.02])


def test_run_failure_raises(fake_exe, tmp_path):
    case = rlc_case()
    case.doc["computations"] = [{"type": "y_matrix", "component_id": "missing"}]
    result = harmony.run(case, workdir=tmp_path / "x", exe=fake_exe)
    with pytest.raises(KeyError):
        result.result("R1")


# ------------------------------------------------- real executable (optional)
real = pytest.mark.skipif(not os.environ.get("HARMONY_EXE"), reason="HARMONY_EXE not set")


@real
def test_real_validate_example():
    ok, message = harmony.validate(EXAMPLES / "passives_rlc.json")
    assert ok, message


@real
def test_real_validate_rejects_bad_override():
    ok, message = harmony.validate(EXAMPLES / "passives_rlc.json", overrides=["R_ohm=abc"])
    assert not ok and "numeric" in message


@real
def test_real_parameter_override_changes_result(tmp_path):
    case = harmony.Case.load(EXAMPLES / "passives_rlc.json")
    a = harmony.run(case, workdir=tmp_path / "a").check().result("R1")
    b = harmony.run(case, overrides={"R_ohm": 2 * case.parameters["R_ohm"]},
                    workdir=tmp_path / "b").check().result("R1")
    assert np.allclose(b.entry(0, 0), a.entry(0, 0) / 2)


@real
def test_real_python_built_case(tmp_path):
    res = harmony.run(rlc_case(), workdir=tmp_path / "c").check()
    y = res.result("R1")
    assert y.entry(0, 0)[0].real == pytest.approx(0.1, rel=1e-6)


# ------------------------------------------------------ stability screening
def _loop(K):
    f = np.logspace(-2, 2, 400)
    s = 2j * np.pi * f
    L = K / (s * (s + 1) * (s + 2))
    return f, L.reshape(-1, 1, 1)


def test_margins_classic_third_order():
    # L = K / (s (s+1)(s+2)): phase crossover at w = sqrt(2) rad/s, |L| = K/6 there.
    f, H = _loop(12.0)
    assert harmony.stability_margins(H, f)["verdict"] == "unstable"
    f, H = _loop(0.6)
    m = harmony.stability_margins(H, f)
    assert m["verdict"] == "stable"
    assert m["gain_margin"] == pytest.approx(10.0, rel=0.02)
    assert m["phase_margin_deg"] is not None
    f, H = _loop(4.0)
    assert harmony.stability_margins(H, f)["verdict"] == "marginal"


def test_characteristic_loci_tracking():
    f = np.linspace(1, 10, 50)
    H = np.zeros((50, 2, 2), dtype=complex)
    H[:, 0, 0] = 1j * f
    H[:, 1, 1] = -f
    loci = harmony.characteristic_loci(H)
    assert np.allclose(sorted([loci[-1, 0].imag, loci[-1, 1].imag]), [0, 10])
    assert abs(loci[0, 0] - loci[1, 0]) < 1.0  # continuous


def test_read_tables(tmp_path):
    p = tmp_path / "MMC1_eig.csv"
    p.write_text("mode,real,imag,freq_Hz,damping_ratio,dominant_state,dominant_participation\n1,-3,10,1.59,0.29,iDelta_d,0.8\n")
    t = harmony.read_result(p)
    assert t.kind == "eigen" and t.columns["dominant_state"] == ["iDelta_d"]
    p = tmp_path / "MMC1_certificate.csv"
    p.write_text("freq_Hz,passivity_index,shifted_passivity,max_phase_deg,nr_phase_deg,nr_zero_margin,small_gain,shortage_passivity,min_real_eig,dw_margin\n1,0.1,0.1,10,10,0.1,1,0,0.1,0.1\n")
    assert harmony.read_result(p).kind == "certificate"


@real
def test_real_analysis_computations(tmp_path):
    case = harmony.Case.load(EXAMPLES / "mmc_unbalanced_rlc.json")
    case.add_computation("eigen_analysis")
    case.add_computation("certificate", frequency_range={"start": 1, "end": 1000, "points": 20})
    case.add_computation("equivalent_impedance", frequency_range={"start": 10, "end": 1000, "points": 10})
    res = harmony.run(case, workdir=tmp_path / "a").check()
    eig = res.result("MMC1_eig")
    assert eig.kind == "eigen" and len(eig.columns["real"]) > 0
    certs = res.certificates()
    assert certs and certs[0]["device_id"] == "MMC1" and "allow" in certs[0]
    assert res.result("AC1_Zeq").values.shape[1] == 2
    m = harmony.stability_margins(res.result("MMC1_AC"))
    assert m["verdict"] in ("stable", "marginal", "unstable")


@real
def test_real_output_dir_is_used(tmp_path):
    res = harmony.run(EXAMPLES / "passives_rlc.json", workdir=tmp_path / "w").check()
    assert all(p.parent == (tmp_path / "w" / "files").resolve() for p in res.outputs.values())


def test_opf_solver_option_and_list(fake_exe, tmp_path):
    assert harmony.opf_solvers(exe=fake_exe) == ["clarabel", "scip"]
    result = harmony.run(rlc_case(), workdir=tmp_path / "w", exe=fake_exe, opf_solver="clarabel")
    assert result.ok, result.stderr


def test_run_streams_non_utf8_output(fake_exe, tmp_path):
    """The GUI streams the log; bytes that are not UTF-8 (Windows solver output) must not stop the run."""
    lines = []
    res = harmony.run(rlc_case(), workdir=tmp_path / "w", exe=fake_exe, on_output=lines.append)
    assert res.returncode == 0
    assert any("solver log" in l for l in lines)
