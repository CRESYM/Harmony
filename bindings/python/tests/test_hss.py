"""Grid and device over the bands f + 2 k f0 (harmony.hss)."""
import json
import os
from pathlib import Path

import numpy as np
import pytest

from harmony import hss

F0 = 50.0


def _yabc(F):
    """An unbalanced R-L branch set with one mutual term."""
    R, L = np.array([1.0, 1.3, 0.7]), np.array([0.05, 0.08, 0.03])
    Y = np.diag(1.0 / (R + 2j * np.pi * F * L))
    Y[0, 1] = Y[1, 0] = 0.1 * Y[0, 0]
    return Y


def _ybal(F):
    return (1.0 / (1.0 + 2j * np.pi * F * 0.05)) * (np.eye(3) + 0.1 * (np.ones((3, 3)) - np.eye(3)))


def _yeff(f, N):
    """Y_eff to order N by folding the sideband chain inward (apply_park_Yeff_order)."""
    A0 = lambda x: hss.park_A0(_yabc(x - F0), _yabc(x + F0))
    Sm, Sp = A0(f - 2 * F0 * N), A0(f + 2 * F0 * N)
    for k in range(N - 1, 0, -1):
        x = f - 2 * F0 * k
        Sm = A0(x) - hss.park_Cm(_yabc(x - F0)) @ np.linalg.solve(Sm, hss.park_Cp(_yabc(x - F0)))
        x = f + 2 * F0 * k
        Sp = A0(x) - hss.park_Cp(_yabc(x + F0)) @ np.linalg.solve(Sp, hss.park_Cm(_yabc(x + F0)))
    return (A0(f) - hss.park_Cm(_yabc(f - F0)) @ np.linalg.solve(Sm, hss.park_Cp(_yabc(f - F0)))
            - hss.park_Cp(_yabc(f + F0)) @ np.linalg.solve(Sp, hss.park_Cm(_yabc(f + F0))))


def _device(order, rng, coupling=True):
    nb = 2 * order + 1
    S = np.zeros((2 * nb, 2 * nb), complex)
    for k in range(nb):
        for l in range(nb):
            if k == l or coupling:
                S[2 * k:2 * k + 2, 2 * l:2 * l + 2] = (rng.normal(size=(2, 2)) + 1j * rng.normal(size=(2, 2))) * (1.0 if k == l else 0.2)
    return S


@pytest.mark.parametrize("order", [1, 2, 3])
def test_closed_grid_limits(order):
    f = 23.0
    G = hss.lifted_grid(_yabc, f, order)
    A0 = hss.park_A0(_yabc(f - F0), _yabc(f + F0))
    assert np.allclose(G[hss.band(order, 0), hss.band(order, 0)], A0, rtol=1e-14, atol=0)
    yeff = _yeff(f, order)
    assert np.linalg.norm(hss.closed_grid(G) - yeff) < 1e-12 * np.linalg.norm(yeff)          # no device: Y_eff
    S = 1e9 * np.eye(len(G), dtype=complex)
    assert np.linalg.norm(hss.closed_grid(G, S) - A0) < 1e-6 * np.linalg.norm(A0)            # stiff device: A0


def test_closed_grid_order_one_formula():
    f = 23.0
    rng = np.random.default_rng(1)
    S = _device(1, rng, coupling=False)
    G = hss.lifted_grid(_yabc, f, 1)
    A = lambda x: hss.park_A0(_yabc(x - F0), _yabc(x + F0))
    ref = (A(f) - hss.park_Cm(_yabc(f - F0)) @ np.linalg.solve(A(f - 2 * F0) + S[0:2, 0:2], hss.park_Cp(_yabc(f - F0)))
           - hss.park_Cp(_yabc(f + F0)) @ np.linalg.solve(A(f + 2 * F0) + S[4:6, 4:6], hss.park_Cm(_yabc(f + F0))))
    assert np.allclose(hss.closed_grid(G, S), ref, rtol=1e-12, atol=0)
    S2 = S.copy()
    S2[2:4, 2:4] *= 7.0                                   # the device's block (0, 0) does not enter
    assert np.allclose(hss.closed_grid(G, S2), ref, rtol=1e-12, atol=0)


@pytest.mark.parametrize("order", [1, 2])
def test_balanced_grid_has_no_coupling(order):
    """A balanced grid: the bands do not couple, the closed grid is A0 whatever the device."""
    f = 31.0
    rng = np.random.default_rng(2)
    G = hss.lifted_grid(_ybal, f, order)
    off = G.copy()
    for k in range(-order, order + 1):
        off[hss.band(order, k), hss.band(order, k)] = 0.0
    assert np.abs(off).max() < 1e-14 * np.abs(G).max()
    A0 = G[hss.band(order, 0), hss.band(order, 0)]
    S = _device(order, rng, coupling=False)
    assert np.allclose(hss.closed_grid(G, S), A0, rtol=1e-12, atol=0)
    Yg, Yd = hss.series_source_scan(G, S)
    assert np.allclose(Yg, A0, rtol=1e-10, atol=0)
    assert np.allclose(Yd, S[hss.band(order, 0), hss.band(order, 0)], rtol=1e-10, atol=0)


@pytest.mark.parametrize("order", [1, 2])
def test_series_source_scan(order):
    f = 23.0
    rng = np.random.default_rng(3)
    G = hss.lifted_grid(_yabc, f, order)
    b0 = hss.band(order, 0)
    S = _device(order, rng, coupling=False)               # no coupling blocks: the closed model, the device's own Y
    Yg, Yd = hss.series_source_scan(G, S)
    assert np.allclose(Yg, hss.closed_grid(G, S), rtol=1e-10, atol=0)
    assert np.allclose(Yd, S[b0, b0], rtol=1e-10, atol=0)
    S = _device(order, rng)                               # with coupling: the same current on both sides of the source
    Yg, Yd = hss.series_source_scan(G, S)
    M = G + S
    M[:, b0] = S[:, b0]
    X = np.linalg.solve(M, -G[:, b0])
    Ig = G[b0, :] @ X - G[b0, b0] @ X[b0] + G[b0, b0]     # into the grid, V_g = 1
    assert np.allclose(Ig, Yg, rtol=1e-10, atol=0)
    assert np.allclose(Yd @ X[b0], -Yg, rtol=1e-10, atol=0)
    assert np.linalg.norm(Yg - hss.closed_grid(G, S)) > 1e-3 * np.linalg.norm(Yg)


def test_device_blocks_and_csv(tmp_path):
    rng = np.random.default_rng(4)
    order, ports, n = 1, 3, 2
    nb = 2 * order + 1
    H = rng.normal(size=(n, ports * nb, ports * nb)) + 1j * rng.normal(size=(n, ports * nb, ports * nb))
    rows = []
    for i in range(n):
        v = H[i].reshape(nb, ports, nb, ports).transpose(0, 2, 1, 3).reshape(-1)
        rows.append(",".join([repr(10.0 * (i + 1))] + [f"{float(z.real)!r},{float(z.imag)!r}" for z in v]))
    p = tmp_path / "x_hss.csv"
    p.write_text("f,blocks\n" + "\n".join(rows) + "\n")
    f, H2 = hss.read_hss_csv(p, order, ports)
    assert np.allclose(f, [10.0, 20.0]) and np.allclose(H2, H)
    shift = np.exp(0.4j)
    S = hss.device_blocks(H[0], ports, shift=shift)
    assert S.shape == (6, 6)
    assert np.allclose(S[2:4, 2:4], -hss.TQ @ H[0][4:6, 4:6] @ hss.TQ)
    assert np.allclose(S[0:2, 2:4], -hss.TQ @ H[0][1:3, 4:6] @ hss.TQ * shift)          # (-1 <- 0)
    assert np.allclose(S[4:6, 2:4], -hss.TQ @ H[0][7:9, 4:6] @ hss.TQ / shift)          # (+1 <- 0)


def test_fit_periodic_and_sequences():
    t = np.arange(0.0, 0.06, 1e-4)
    w = 2 * np.pi * F0
    pos, neg = 100.0 * np.exp(0.3j), 7.0 * np.exp(-1.1j)
    x = pos * np.exp(1j * w * t) + neg * np.exp(-1j * w * t)                 # space vector
    ph = [np.real(x * np.exp(-2j * np.pi * k / 3)) for k in range(3)]
    dq = hss.abc_to_dq(t, *ph)
    mean, X, res = hss.fit_periodic(t, dq, 2 * F0)
    assert np.allclose(mean[0] + 1j * mean[1], pos) and res < 1e-9
    assert abs(hss.negative_sequence(X[0], X[1]) - abs(neg)) < 1e-9
    # Harmony's dq frame has the opposite q (q = +2/3 sum sin(w0 t - 2 pi k/3) x_k)
    assert abs(hss.negative_sequence(X[0], -X[1], frame="harmony") - abs(neg)) < 1e-9
    with pytest.raises(ValueError):
        hss.negative_sequence(X[0], X[1], frame="pscad")


def test_zero_ripple_is_y_matrix(tmp_path):
    """With the executable: block (0, 0) is the y_matrix and the coupling blocks are zero without a periodic input."""
    try:
        from harmony.paths import find_executable, repo_root
        exe = find_executable()
        src = Path(repo_root()) / "benchmarking" / "PSCAD" / "pscad_mmc_gfl" / "harmony" / "c1.json"
    except Exception:
        pytest.skip("no Harmony executable")
    if not os.path.exists(src):
        pytest.skip("no station case")
    mmc = next(c for c in json.load(open(src))["components"] if c["type"] == "mmc")
    r = hss.y_matrix_hss(mmc, [7.0, 33.0, 120.0], workdir=tmp_path, exe=exe)
    for H, Y in zip(r["H"], r["Y"]):
        assert np.linalg.norm(H[3:6, 3:6] - Y) < 1e-10 * np.linalg.norm(Y)
        H = H.copy()
        for k in range(3):
            H[3 * k:3 * k + 3, 3 * k:3 * k + 3] = 0.0
        assert np.abs(H).max() == 0.0


@pytest.mark.parametrize("device,L", [("mmc", (0.04, 0.06, 0.03)), ("mmc", (0.05, 0.05, 0.05)),
                                      ("pv_plant", (2e-5, 4e-5, 1e-5)), ("pv_plant", (2e-5, 2e-5, 2e-5))])
def test_periodic_operating_point(tmp_path, device, L):
    """With the executable: a station (ports dc, d, q) or a PV plant (d, q) behind an unbalanced series inductance and
    a source. The solved operating point satisfies the abc network at 50 Hz (with the factor on the source) and at
    150 Hz; a balanced branch gives no 100 Hz component."""
    try:
        from harmony.paths import find_executable, repo_root
        exe = find_executable()
        src = Path(repo_root()) / "benchmarking" / "PSCAD" / (
            "pscad_unbalanced/harmony/e_0p3_yd.json" if device == "mmc" else "pscad_time_domain/harmony/pv_vstep.json")
    except Exception:
        pytest.skip("no Harmony executable")
    if not os.path.exists(src):
        pytest.skip("no case")
    d = json.load(open(src))
    if device == "mmc":
        d["components"] = [c for c in d["components"] if c["type"] in ("ac_source", "dc_source", "mmc")] + [
            {"id": "LG", "location": "AC1", "type": "inductor", "pins": 3, "values": list(L), "enabled": True,
             "connected_buses": [{"bus_id": "valve", "terminal": 1}, {"bus_id": "src", "terminal": 2}]}]
        used = {b["bus_id"] for c in d["components"] for b in c["connected_buses"]}
        d["buses"] = [b for b in d["buses"] if b["id"] in used]
    else:
        next(c for c in d["components"] if c["type"] == "inductor")["values"] = list(L)
    vs = next(c for c in d["components"] if c["type"] == "ac_source")
    if vs["values"][0] == 0.0:      # an ideal source is stamped as 1e12 S: the comparison then holds to 1e-5 only
        vs["values"] = [1e-4]
    dev =next(c for c in d["components"] if c["type"] == device)
    r = hss.periodic_operating_point(d, tmp_path, exe)[dev["id"]]
    V1, V3 = hss.sequence_phasors(r["mean_voltage"], [r["vd"], r["vq"]])
    I = [complex(*r["current_100Hz"][k]) for k in ("id", "iq")]
    I1, I3 = hss.sequence_phasors(r["mean_current"], I)                # out of the device
    a = np.exp(2j * np.pi / 3)
    E = complex(*r["source_scale"]) * vs["voltage"] * np.array([1, a * a, a])
    for V, Ic, Es, h in ((V1, I1, E, 1), (V3, I3, 0 * E, 3)):
        Y = 1.0 / (max(vs["values"][0], 1e-12) + 2j * np.pi * F0 * h * np.array(L))
        x = Y * (V - Es)
        v0 = -x.sum() / Y.sum()                                        # no zero-sequence current at the device
        res = Ic - (x + Y * v0)
        if h == 3:                  # the negative sequence at 150 Hz is a 200 Hz dq component: not part of the model
            res = (res[0] + a * res[1] + a * a * res[2]) / 3
        assert np.linalg.norm(res) < 1e-6 * np.linalg.norm(I1), h
    assert r["residual"] < 1e-6
    vn = r["V_neg"] / np.hypot(*r["mean_voltage"])
    if len(set(L)) == 1:
        assert vn < 1e-6
    else:
        assert 0.005 < vn < 0.2
        assert abs(r["V_neg"] - 0.5 * abs(r["vd"] + 1j * r["vq"])) < 1e-9 * r["V_neg"]
