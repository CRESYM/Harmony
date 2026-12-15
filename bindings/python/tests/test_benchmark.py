"""Built-in benchmark runner: references, transforms, metrics and figures (no Harmony run)."""
import json

import numpy as np

from harmony.benchmark import Benchmark, apply_transform, matrix_error, on_grid
from harmony.results import FrequencyResponse


def _write_harmony_csv(path, f, Y):
    with open(path, "w") as fh:
        for k in range(len(f)):
            fh.write(f"{f[k]:.12g}," + ",".join(f"{z.real:.15g}+1i*({z.imag:.15g})" for z in Y[k].flat) + ",\n")


def test_transform_and_error():
    f = np.logspace(0, 3, 30)
    Y = np.array([[[1 + 1j * x, 0.1], [0.2, 2 - 1j * x]] for x in f])
    r = FrequencyResponse("r", f, Y)
    s = apply_transform(r, {"diag": [1, -1]})
    d = apply_transform(r, "dlia")
    assert np.allclose(d.values, -s.values)
    assert np.allclose(s.values[:, 0, 1], -0.1) and np.allclose(s.values[:, 0, 0], Y[:, 0, 0])
    t = apply_transform(r, {"left": ["I1", [[2]]], "right": "I2"}, {"I1": np.eye(1), "I2": np.eye(2)})
    assert np.allclose(t.values[:, 1, :], 2 * Y[:, 1, :])
    assert np.allclose(matrix_error(r, r), 0)
    g = on_grid(r, f[3:-3])
    assert np.allclose(g.values, Y[3:-3])


def test_kron_keeps_ports_with_the_others_open():
    rng = np.random.default_rng(1)
    A = rng.normal(size=(4, 4)) + 1j * rng.normal(size=(4, 4))
    Y = np.array([A + A.T + 8 * np.eye(4)] * 3)             # symmetric, invertible
    r = FrequencyResponse("r", np.array([1.0, 2.0, 3.0]), Y)
    z = apply_transform(r, {"kron": [0, 1], "invert": True})
    # open far end: Z seen at ports 0, 1 equals the [0:2, 0:2] block of Y^-1
    assert np.allclose(z.values, np.linalg.inv(Y)[:, :2, :2])


def test_manifest_compare_writes_metrics_and_figures(tmp_path):
    f = np.logspace(0, 3, 40)
    Y = np.array([[[1 / (1 + 1j * x / 100), 0], [0, 2.0]] for x in f])
    _write_harmony_csv(tmp_path / "ref.csv", f, Y)
    _write_harmony_csv(tmp_path / "model.csv", f, Y * 1.001)
    (tmp_path / "benchmark.json").write_text(json.dumps({
        "title": "unit", "references": {"a": {"file": "ref.csv", "label": "ref"}, "b": {"file": "model.csv"}},
        "comparisons": [{"name": "c", "model": {"ref": "b"}, "reference": {"ref": "a"},
                         "names": ["dd", "dq", "qd", "qq"], "formats": ["svg"], "acceptance": {"mean": 0.01}}]}))
    rep = Benchmark.load(tmp_path).execute()
    m = rep["comparisons"]["c"]
    assert abs(m["mean_rel_error"] - 1e-3) < 1e-9 and m["passed"]
    assert (tmp_path / "results" / "c.svg").exists()
    assert (tmp_path / "results" / "summary.md").read_text().count("| c |") == 1
