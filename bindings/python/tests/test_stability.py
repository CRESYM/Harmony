"""Generalized Nyquist count on transfer functions with known closed-loop poles."""


def _siso(fun):
    import numpy as np
    f = np.logspace(-3, 6, 600)
    s = 2j * np.pi * f
    return fun(s).reshape(-1, 1, 1), f


def test_nyquist_count_known_cases():
    from harmony.stability import nyquist_count
    H, f = _siso(lambda s: 2.0 / (s + 1.0))            # 1 + H = (s + 3)/(s + 1): stable
    r = nyquist_count(H, f)
    assert r["closed_loop_rhp_poles"] == 0 and r["verdict"] == "stable"
    H, f = _siso(lambda s: -2.0 / (s + 1.0))           # (s - 1)/(s + 1): one RHP closed-loop pole
    r = nyquist_count(H, f)
    assert r["closed_loop_rhp_poles"] == 1 and r["verdict"] == "unstable"
    H, f = _siso(lambda s: 3.0 / (s - 1.0))            # (s + 2)/(s - 1): unstable open loop, stabilised
    r = nyquist_count(H, f, open_loop_rhp=1)
    assert r["encirclements_det_I_plus_H"] == 1 and r["closed_loop_rhp_poles"] == 0
    H, f = _siso(lambda s: 2000.0 / ((s + 1.0) * (0.01 * s + 1.0) * (0.001 * s + 1.0)))   # Routh: 2 RHP poles
    r = nyquist_count(H, f)
    assert r["closed_loop_rhp_poles"] == 2
