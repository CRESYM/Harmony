"""Linearisation about a periodic operating point: the device's harmonic transfer function and the grid over the
bands f + 2 k f0.

A device with ``y_matrix_hss`` (``mmc``, ``two_level_converter``, the plants) gives a block matrix H(f): block (k, l)
is the response on band f + 2 k f0 to an input on band f + 2 l f0, k, l = -K..K. An unbalanced grid couples
neighbouring bands as well: block (k, k) = A0 at f + 2 k f0, (k, k - 1) = C-, (k - 1, k) = C+ of the abc admittance at
the frequency between the two bands. This module holds what a script needs around those two matrices:

``y_matrix_hss``         run the computation for one component and read H, the ``y_matrix`` and the periodic orbit
``read_hss_csv``         H from ``<id>_hss.csv``
``lifted_grid``          the grid's block matrix from its abc admittance (``park_lifted_grid`` of the C++ code)
``closed_grid``          the grid with its sidebands closed by the device (``apply_park_Yclosed_order``)
``series_source_scan``   what a scan with a series source at f measures on the grid side and on the device side
``device_blocks``        the AC part of H as 2 x 2 blocks in the scan convention
``periodic_operating_point``   the periodic input of the converters of a case from their grid (no time-domain run)
``sequence_phasors``     abc phasors at f0 and 3 f0 of a dq signal with a 100 Hz component
``abc_to_dq``, ``fit_periodic``   mean and phasor of a time series (the periodic input from a time-domain run)

Frames: Harmony's dq (q mirrored against the Park frame of a scan, T = diag(1, -1)); a device's current is positive out
of a converter's AC terminal, so the scan convention (current into the device) is -T H T.
"""
from __future__ import annotations

import json
import subprocess
import time
from pathlib import Path

import numpy as np

from .paths import find_executable
from .results import read_frequency_csv

_ang = np.exp(-2j * np.pi / 3)
KA = np.array([[1, _ang, _ang ** 2], [-1j, -1j * _ang, -1j * _ang ** 2]])
KC = KA.conj()
TQ = np.diag([1.0, -1.0])


def park_A0(Ym, Yp):
    """Block Park admittance at dq frequency f from the abc admittance at f - f0 and f + f0 (Harmony's frame)."""
    return (KA @ Ym @ KC.T + KC @ Yp @ KA.T) / 6.0


def park_Cm(Y):
    """Coupling (k <- k - 1) from the abc admittance at the frequency between the two bands."""
    return KA @ Y @ KA.T / 6.0


def park_Cp(Y):
    """Coupling (k - 1 <- k) from the abc admittance at the frequency between the two bands."""
    return KC @ Y @ KC.T / 6.0


def band(order, k):
    """Rows of band k (-order..order) in a matrix of 2 x 2 blocks."""
    i = 2 * (k + order)
    return slice(i, i + 2)


def lifted_grid(Yabc, f, order=1, f0=50.0, transform=None):
    """Block matrix (2 (2 order + 1) square) of a grid over the bands f + 2 k f0.

    ``Yabc(F)``: 3 x 3 abc admittance at the signed frequency F. ``transform``: applied to each 2 x 2 block (a change
    of frame), default none (Harmony's frame)."""
    P = transform or (lambda M: M)
    nb = 2 * order + 1
    G = np.zeros((2 * nb, 2 * nb), complex)
    for k in range(-order, order + 1):
        x = f + 2 * k * f0
        G[band(order, k), band(order, k)] = P(park_A0(Yabc(x - f0), Yabc(x + f0)))
        if k > -order:
            G[band(order, k), band(order, k - 1)] = P(park_Cm(Yabc(x - f0)))
            G[band(order, k - 1), band(order, k)] = P(park_Cp(Yabc(x - f0)))
    return G


def _split(n):
    order = (n // 2 - 1) // 2
    i0 = np.arange(2 * order, 2 * order + 2)
    return order, i0, np.setdiff1d(np.arange(n), i0)


def closed_grid(G, S=None):
    """The grid on band 0 with its sidebands closed by a device: A0 - L_0s L_ss^-1 L_s0, L = G + S.

    ``S``: the device over the same bands (current into the device), ``None`` for open sidebands (Y_eff to that
    order). The device's block (0, 0) does not enter."""
    _, i0, s = _split(len(G))
    if len(s) == 0:
        return G[np.ix_(i0, i0)]
    L = G if S is None else G + S
    return G[np.ix_(i0, i0)] - L[np.ix_(i0, s)] @ np.linalg.solve(L[np.ix_(s, s)], L[np.ix_(s, i0)])


def series_source_scan(G, S):
    """Grid-side and device-side admittance of a scan with a series voltage source at band 0.

    The source sits between the grid (voltage V_g) and the device (voltage V) at f; on the sidebands the two are
    connected. Returns (Y_grid, Y_device): -I V_g^-1 and I V^-1 with I the current into the device at f. With a
    device without coupling blocks Y_grid is ``closed_grid`` and Y_device its block (0, 0)."""
    _, i0, s = _split(len(G))
    M = G + S
    M[:, i0] = S[:, i0]
    X = np.linalg.solve(M, -G[:, i0])              # columns: unit V_g on d, on q
    I = S @ X
    return -I[i0], I[i0] @ np.linalg.inv(X[i0])


def device_blocks(H, ports=3, ac=(1, 2), shift=1.0):
    """The AC part of a device's lifted matrix as 2 x 2 blocks in the scan convention (-T H T, current into the
    device). ``ac``: the d and q rows inside a block of ``ports``. ``shift``: block (k, l) is multiplied by
    shift^(l - k), the change of time reference t -> t + dt with shift = e^{j 2 w0 dt}."""
    nb = H.shape[-1] // ports
    order = (nb - 1) // 2
    idx = np.array([ports * b + a for b in range(nb) for a in ac])
    S = H[..., idx[:, None], idx[None, :]].astype(complex)
    T = np.kron(np.eye(nb), TQ)
    S = -T @ S @ T
    k = np.repeat(np.arange(-order, order + 1), 2)
    return S * np.asarray(shift, complex) ** (k[None, :] - k[:, None])


def read_hss_csv(path, order=1, ports=3):
    """(f, H) of ``<id>_hss.csv``: H[n] is ports (2 order + 1) square, block (k, l) at rows ports (k + order)."""
    d = np.atleast_2d(np.genfromtxt(path, delimiter=",", skip_header=1))
    nb = 2 * order + 1
    v = (d[:, 1::2] + 1j * d[:, 2::2]).reshape(len(d), nb, nb, ports, ports)   # blocks row-major, entries row-major
    return d[:, 0], v.transpose(0, 1, 3, 2, 4).reshape(len(d), ports * nb, ports * nb)


def y_matrix_hss(component, freqs, periodic_input=(0.0, 0.0), order=1, points=17, workdir=".", buses=None,
                 ports=3, exe=None, lifted=True):
    """Run ``y_matrix`` and ``y_matrix_hss`` of one component alone.

    ``component``: its JSON object (``connected_buses`` are set here). ``periodic_input``: the 100 Hz phasors
    (vd, vq) of its terminal voltage, V, in its own frame. ``buses``: default one AC bus (3 pins) and one DC bus
    (2 pins). Returns a dict: ``f``, ``H`` (see ``read_hss_csv``), ``Y`` (the ``y_matrix`` on the same rows),
    ``orbit`` (``<id>_hss_orbit.json``), ``log``, ``seconds`` (wall time of the run). ``lifted=False`` runs the
    ``y_matrix`` alone (``H`` and ``orbit`` are then ``None``)."""
    work = Path(workdir)
    work.mkdir(parents=True, exist_ok=True)
    out = work / "out"
    buses = buses or [{"id": "ac", "location": "AC1", "pins": 3}, {"id": "dc", "location": "DC1", "pins": 2}]
    comp = dict(component)
    comp["connected_buses"] = [{"bus_id": b["id"], "terminal": i + 1} for i, b in enumerate(buses)]
    vd, vq = (complex(z) for z in periodic_input)
    doc = {"simulation": {"title": "hss", "output_directory": str(out), "csv_precision": 17,
                          "frequency_range": {"frequencies": [float(x) for x in freqs]}},
           "buses": buses, "components": [comp],
           "computations": [{"type": "y_matrix", "component_id": comp["id"], "plot": False},
                            {"type": "y_matrix_hss", "component_id": comp["id"], "hss_order": int(order),
                             "hss_points": int(points),
                             "periodic_input": {"vd": [vd.real, vd.imag], "vq": [vq.real, vq.imag]}}]}
    if not lifted:
        doc["computations"] = doc["computations"][:1]
    case = work / "case.json"
    json.dump(doc, open(case, "w"))
    t0 = time.perf_counter()
    r = subprocess.run([str(exe or find_executable()), "--json", str(case), "--no-plot"], capture_output=True,
                       text=True, cwd=work)
    seconds = time.perf_counter() - t0
    if r.returncode != 0:
        raise RuntimeError((r.stdout + r.stderr)[-3000:])
    y = read_frequency_csv(out / f"{comp['id']}.csv")
    if not lifted:
        return {"f": np.asarray(y.frequency), "H": None, "Y": np.asarray(y.values), "log": r.stdout, "seconds": seconds,
                "orbit": None}
    f, H = read_hss_csv(out / f"{comp['id']}_hss.csv", order, ports)
    k = [int(np.argmin(np.abs(y.frequency - x))) for x in f]
    return {"f": f, "H": H, "Y": np.asarray(y.values)[k], "log": r.stdout, "seconds": seconds,
            "orbit": json.load(open(out / f"{comp['id']}_hss_orbit.json"))}


def abc_to_dq(t, a, b, c, f0=50.0):
    """(2 x n) d, q of three phase signals in the frame 2 pi f0 t:
    x_d + j x_q = (2/3)(x_a + a x_b + a^2 x_c) e^{-j 2 pi f0 t}."""
    x = (2.0 / 3.0) * (a + np.exp(2j * np.pi / 3) * b + np.exp(-2j * np.pi / 3) * c) * np.exp(-2j * np.pi * f0 * t)
    return np.vstack([x.real, x.imag])


def fit_periodic(t, x, f):
    """Least-squares mean and phasor of x (m x n): x = mean + Re(X e^{j 2 pi f t}). Returns (mean, X, rms residual)."""
    x = np.atleast_2d(x)
    M = np.column_stack([np.ones_like(t), np.cos(2 * np.pi * f * t), -np.sin(2 * np.pi * f * t)])
    c = np.linalg.lstsq(M, x.T, rcond=None)[0]
    res = x.T - M @ c
    return c[0], c[1] + 1j * c[2], float(np.sqrt(np.mean(res ** 2)))


def negative_sequence(xd, xq, frame="emt"):
    """Amplitude of the negative-sequence fundamental from the 100 Hz dq phasors (the e^{-j 2 w0 t} part).

    ``frame="emt"`` (default): phasors in the frame of ``abc_to_dq`` (x_d + j x_q = (2/3)(x_a + a x_b + a^2 x_c)
    e^{-j w0 t}, q = -2/3 sum sin(...) x_k, as PSCAD): 1/2 |X_d - j X_q|. ``frame="harmony"``: phasors in Harmony's dq
    frame (q = +2/3 sum sin(w0 t - 2 pi k/3) x_k; ``periodic_input``, ``<id>_hss_operating_point.json``, the orbit):
    1/2 |X_d + j X_q|, as the C++ (``V_neg``, ``I_neg``)."""
    if frame == "emt":
        return 0.5 * abs(xd - 1j * xq)
    if frame == "harmony":
        return 0.5 * abs(xd + 1j * xq)
    raise ValueError(f"negative_sequence: frame must be 'emt' or 'harmony', not {frame!r}")


def periodic_operating_point(case, workdir=".", exe=None):
    """The 100 Hz terminal voltage of the converters of ``case`` solved with their grid (``periodic_operating_point``).

    ``case``: a JSON document with the converters in their grid; its computations are replaced by one
    ``stability_assessment`` with ``periodic_linearisation``. Returns {id: ``<id>_hss_operating_point.json``} with, per
    converter, the complex ``vd``, ``vq`` (its ``periodic_input``) and ``seconds`` (wall time of the run)."""
    work = Path(workdir)
    work.mkdir(parents=True, exist_ok=True)
    doc = json.loads(json.dumps(case))
    doc["simulation"]["output_directory"] = str(work / "out")
    doc["computations"] = [{"type": "stability_assessment", "location": "system", "skip_opf": True,
                            "park_per_component": False, "yeff": False, "plot": False, "periodic_linearisation": True,
                            "periodic_operating_point": True,
                            "frequency_range": {"start": 1.0, "end": 10.0, "points": 3}}]
    p = work / "case.json"
    json.dump(doc, open(p, "w"))
    t0 = time.perf_counter()
    r = subprocess.run([str(exe or find_executable()), "--json", str(p), "--no-plot"], capture_output=True, text=True, cwd=work)
    seconds = time.perf_counter() - t0
    if r.returncode != 0:
        raise RuntimeError((r.stdout + r.stderr)[-3000:])
    out = {}
    for f in sorted((work / "out").glob("*_hss_operating_point.json")):
        o = json.load(open(f))
        o["vd"], o["vq"] = complex(*o["periodic_input"]["vd"]), complex(*o["periodic_input"]["vq"])
        o["seconds"] = seconds
        out[f.name[:-len("_hss_operating_point.json")]] = o
    return out


def sequence_phasors(mean, phasor):
    """abc phasors (at f0, at 3 f0) of a dq signal x = mean + Re(X e^{j 2 w0 t}) in Harmony's frame,
    x_abc = Re(KA^T x_dq e^{j w0 t}): the mean is the positive-sequence fundamental, the 100 Hz component the
    negative-sequence fundamental and the positive-sequence third harmonic."""
    X = np.asarray(phasor, complex)
    return KA.T @ np.asarray(mean, float) + 0.5 * KC.T @ X, 0.5 * KA.T @ X
