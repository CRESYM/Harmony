"""Unbalanced passive elements: Harmony's dq admittances A0 and Y_eff against PSCAD scans (Cases A, B, C, C').

PSCAD (data/<case>, 25-26 Nov 2026): one dq tone per EMTDC run in the fixed frame theta = 2 pi 50 t,
x_d + j x_q = (2/3)(x_a + a x_b + a^2 x_c) e^(-j theta); current drive (ideal current source: the voltage
response gives Z, Y = Z^-1) or voltage drive (ideal voltage source, suffix _v); current positive into the element.
Harmony:
  - the 3 x 3 phase admittance of each element from Harmony itself (y_matrix of its resistor, inductor, capacitor
    and overhead_line components, harmony/passive.json and harmony/lines.json), combined per phase as the
    PSCAD circuit (A: series R-L-C to ground; C, C': R-L to the short-circuited far end with the near-end shunt
    C and reactor; B: the line's sending-end block with the far end grounded);
  - A0 and Y_eff with the Park maps of src/Solver/Helper_Functions/Standard_functions.cpp (apply_park_A0,
    apply_park_Yeff; the abc admittance at f -+ f0 and f -+ 3 f0);
  - sequence quantities of the paper: Y_PP, Y_NN, Y_PN, Y_NP, Y~ = Y_PP - Y_PN Y_NP / Y_NN, eps (eq. 14), the
    rotated passivity indices rho_0, rho_eff (eqs. 15-17), f_TH and f_c (eq. 18).
Nothing is fitted. The current drive gives Y_eff, the voltage drive A0 (sideband currents / voltages free).

    python benchmarking/PSCAD/pscad_unbalanced/compare_passive.py   # PYTHONPATH=bindings/python; HARMONY_EXE or Harmony on PATH

Writes results/metrics_passive.json, results/summary_passive.md and the figures results/<case>_*.svg|pdf|png.
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony import plotting                                       # noqa: E402
from harmony.paths import find_executable                          # noqa: E402
from harmony.results import read_frequency_csv                     # noqa: E402

F0 = 50.0
A = np.exp(2j * np.pi / 3)

# --- Park maps of Standard_functions.cpp (PSCAD qaxis = 1: vd from cos, vq from -sin) -------------------------
_ang = np.exp(-2j * np.pi / 3)
KA = np.array([[1, _ang, _ang ** 2], [-1j, -1j * _ang, -1j * _ang ** 2]])
KC = np.array([[1, np.conj(_ang), np.conj(_ang ** 2)], [1j, 1j * np.conj(_ang), 1j * np.conj(_ang ** 2)]])


def park_A0(Ym, Yp):
    return (KA @ Ym @ KC.T + KC @ Yp @ KA.T) / 6.0


def park_Cm(Ym):
    return KA @ Ym @ KA.T / 6.0


def park_Cp(Yp):
    return KC @ Yp @ KC.T / 6.0


def park_Yeff(Ym3, Ym1, Yp1, Yp3):
    A0 = park_A0(Ym1, Yp1)
    return (A0 - park_Cm(Ym1) @ np.linalg.solve(park_A0(Ym3, Ym1), park_Cp(Ym1))
            - park_Cp(Yp1) @ np.linalg.solve(park_A0(Yp1, Yp3), park_Cm(Yp1)))


# --- direct response of the 3 x 3 element to one dq tone (independent check of the maps) ---------------------
def direct_dq(W, f):
    """2 x 2 dq transfer of an abc operator W(F) (Y for a voltage tone, Z for a current tone) at the dq frequency f,
    sideband outputs ignored: the abc input is the tone's positive-sequence pair at f0 + f and f0 - f."""
    out = np.zeros((2, 2), complex)
    rot = np.array([1, A ** -1, A ** -2])          # phase k carries a^-k
    for col, X in enumerate([(1.0, 0.0), (0.0, 1.0)]):
        P = X[0] + 1j * X[1]
        N = np.conj(X[0]) + 1j * np.conj(X[1])
        u1 = W(F0 + f) @ (0.5 * P * rot)
        u2 = W(F0 - f) @ (0.5 * N * rot)
        cp = (np.array([1, A, A ** 2]) @ u1) / 3.0
        cn = (np.array([1, A, A ** 2]) @ u2) / 3.0
        out[:, col] = [cp + np.conj(cn), (cp - np.conj(cn)) / 1j]
    return out


# --- sequence quantities and rotated passivity (paper eqs. 7, 12, 14-18) ------------------------------------------
PV = np.array([1, A ** 2, A])       # positive sequence a, b, c
NV = np.array([1, A, A ** 2])


def seq(Y):
    pp = PV.conj() @ Y @ PV / 3
    nn = NV.conj() @ Y @ NV / 3
    pn = PV.conj() @ Y @ NV / 3
    np_ = NV.conj() @ Y @ PV / 3
    return pp, nn, pn, np_


def ytilde(Y):
    pp, nn, pn, np_ = seq(Y)
    return pp - pn * np_ / nn


def eps(Y):
    pp, nn, pn, np_ = seq(Y)
    return np.sqrt(abs(pn * np_) / abs(pp * nn))


S_ROT = np.array([[0, -1], [1, 0]])
# Harmony's Park maps give the q axis with the opposite sign of the PSCAD frame x_d + j x_q =
# (2/3)(x_a + a x_b + a^2 x_c) e^(-j theta), which is the frame of the paper (eq. 13 has the sign pattern of the scans):
# Y_paper = T Y_Harmony T, T = diag(1, -1). All comparisons and passivity indices are in the paper / PSCAD frame.
TQ = np.diag([1.0, -1.0])
SM = np.array([[1, 1, 1], [1, A ** 2, A], [1, A, A ** 2]]) / np.sqrt(3)     # columns: zero, positive, negative
MH = np.array([[1, -1j], [1j, 1]])


def ytilde0(Y):
    """Positive-sequence admittance with the negative AND the zero sequence open (no zero-sequence current)."""
    Ys = SM.conj().T @ Y @ SM
    o = [0, 2]
    return Ys[1, 1] - Ys[1, o] @ np.linalg.solve(Ys[np.ix_(o, o)], Ys[o, 1])


def yeff0(W, f):
    """Eq. (13) with Y~ replaced by the zero-sequence-open Y~0 (paper frame)."""
    return 0.5 * (np.conj(ytilde0(W(F0 - f))) * MH + ytilde0(W(F0 + f)) * MH.conj())


def rho(Y2, S=S_ROT):
    return float(np.linalg.eigvalsh(Y2.conj().T @ S.conj().T + S @ Y2).min())


# --- PSCAD files ---------------------------------------------------------------------------------------------------
def _cplx(s):
    re, im = s.split("+1i*(")
    return complex(float(re), float(im.rstrip(")")))


def read_y_csv(path):
    f, Y = [], []
    for line in open(path):
        p = line.strip().split(",")
        if len(p) < 5:
            continue
        f.append(float(p[0]))
        v = [_cplx(x) for x in p[1:5]]
        Y.append([[v[0], v[1]], [v[2], v[3]]])
    return np.array(f), np.array(Y)                # PSCAD frame = the paper's Park frame


def read_z_short(path):
    f, Z = [], []
    for line in open(path):
        p = line.strip().split(",")
        if len(p) < 10:
            continue
        f.append(float(p[0]))
        Z.append(np.array([_cplx(x) for x in p[1:10]]).reshape(3, 3))
    return np.array(f), np.array(Z)


# --- Harmony runs --------------------------------------------------------------------------------------------------
def run_harmony(json_name, freqs, tmp):
    d = json.load(open(HERE / "harmony" / json_name))
    d["simulation"]["frequency_range"] = {"frequencies": [float(x) for x in freqs]}
    d["simulation"]["output_directory"] = str(Path(tmp) / json_name.replace(".json", ""))
    case = Path(tmp) / json_name
    json.dump(d, open(case, "w"))
    subprocess.run([str(find_executable()), "--json", str(case), "--no-plot", "--csv-precision", "17"], check=True, capture_output=True, cwd=tmp)
    return {c["component_id"]: read_frequency_csv(Path(d["simulation"]["output_directory"]) / f"{c['component_id']}.csv")
            for c in d["computations"]}


class Table:
    """3 x 3 abc admittance on the abc frequency grid of a Harmony run (exact grid points only)."""

    def __init__(self, freqs, mats):
        self.f = np.asarray(freqs)
        self.Y = np.asarray(mats)
        self.index = {round(float(f), 6): k for k, f in enumerate(self.f)}

    def __call__(self, F):
        k = self.index.get(round(float(F), 6))
        if k is None:                       # not on the 1e-6 Hz key: nearest grid point within 1e-9 relative
            k = int(np.argmin(abs(self.f - F)))
            if abs(self.f[k] - F) > 1e-9 * max(1.0, abs(F)):
                raise KeyError(F)
        return self.Y[k]


YEFF_ORDER = 3          # Y_eff to this harmonic order alongside order 1 (yeff_order, recursive Schur complement)
F_ZERO = 1e-3           # stands in for an abc frequency of exactly 0


def abc_grid(dq, order=YEFF_ORDER):
    """abc frequencies of A0 / Y_eff (to `order`) at the dq frequencies, and their negatives (direct check,
    conjugate check); 0 Hz replaced by F_ZERO."""
    dq = np.asarray(dq, float)
    g = np.concatenate([dq + (2 * j - 1) * F0 for j in range(-order, order + 2)])
    g = np.where(abs(g) < 1e-9, F_ZERO, g)
    return np.unique(np.round(np.concatenate([g, -g]), 9))


def park_Yeff_order(Z, f, N):
    """Y_eff to order N (Standard_functions.cpp apply_park_Yeff_order; Harmony's frame): the sideband chain
    f + 2k f0, k = -N..N, folded inward from both ends; Z(F) the abc admittance."""
    Zs = lambda F: Z(F if abs(F) > 1e-9 else F_ZERO)
    A0 = lambda x: park_A0(Zs(x - F0), Zs(x + F0))
    Sm = A0(f - 2 * F0 * N)
    for k in range(N - 1, 0, -1):
        x = f - 2 * F0 * k
        Sm = A0(x) - park_Cm(Zs(x - F0)) @ np.linalg.solve(Sm, park_Cp(Zs(x - F0)))
    Sp = A0(f + 2 * F0 * N)
    for k in range(N - 1, 0, -1):
        x = f + 2 * F0 * k
        Sp = A0(x) - park_Cp(Zs(x + F0)) @ np.linalg.solve(Sp, park_Cm(Zs(x + F0)))
    return (A0(f) - park_Cm(Zs(f - F0)) @ np.linalg.solve(Sm, park_Cp(Zs(f - F0)))
            - park_Cp(Zs(f + F0)) @ np.linalg.solve(Sp, park_Cm(Zs(f + F0))))


def conj_check(tab):
    """max |Y(-F) - conj Y(F)| / |Y(F)| over the grid points that have both signs."""
    pos = {round(f, 9): k for k, f in enumerate(tab.f) if f > 0}
    worst = 0.0
    for k, f in enumerate(tab.f):
        j = pos.get(round(-f, 9)) if f < 0 else None
        if j is not None:
            worst = max(worst, np.linalg.norm(tab.Y[k] - tab.Y[j].conj()) / np.linalg.norm(tab.Y[j]))
    return float(worst)


def zero_open(Y):
    """Stability_estimate.cpp zeroSequenceOpen: Y - Y U (U^H Y U)^-1 U^H Y (no zero-sequence current at the port)."""
    U = np.ones((3, 1)) / np.sqrt(3.0)
    Y00 = (U.T @ Y @ U)[0, 0]
    if abs(Y00) <= 1e-12 * max(np.linalg.norm(Y), 1e-300):
        return Y
    return Y - (Y @ U) @ (U.T @ Y) / Y00


def dq_models(Yabc, dq):
    """Harmony's A0, Y_eff (default yeff_zero_sequence "open") and Y_eff with "grounded" (apply_park_A0 /
    apply_park_Yeff, uncachedPortY), converted to the paper / PSCAD frame."""
    A0 = np.array([TQ @ park_A0(Yabc(f - F0), Yabc(f + F0)) @ TQ for f in dq])
    Yg = np.array([TQ @ park_Yeff(Yabc(f - 3 * F0), Yabc(f - F0), Yabc(f + F0), Yabc(f + 3 * F0)) @ TQ for f in dq])
    Z = lambda F: zero_open(Yabc(F))
    Ye = np.array([TQ @ park_Yeff(Z(f - 3 * F0), Z(f - F0), Z(f + F0), Z(f + 3 * F0)) @ TQ for f in dq])
    return A0, Ye, Yg


def yeff_order(Yabc, dq, N=YEFF_ORDER):
    """Y_eff (zero sequence open) to order N, PSCAD frame."""
    Z = lambda F: zero_open(Yabc(F))
    return np.array([TQ @ park_Yeff_order(Z, f, N) @ TQ for f in dq])


def rel_err(Ym, Yr):
    return np.linalg.norm(Ym - Yr, axis=(1, 2)) / np.linalg.norm(Yr, axis=(1, 2))


def stats(e, f):
    return {"median": float(np.median(e)), "mean": float(e.mean()), "max": float(e.max()), "max_at_Hz": float(f[e.argmax()])}


def crossings(f, y):
    out = []
    for k in range(len(f) - 1):
        if y[k] == 0 or np.sign(y[k]) != np.sign(y[k + 1]):
            out.append(float(f[k] - y[k] * (f[k + 1] - f[k]) / (y[k + 1] - y[k])))
    return out


# --- element 3 x 3 admittances from Harmony's components -----------------------------------------------------------
def diag_series(yc):
    """Per-phase admittance of a 2-terminal 3-pin component from its 6 x 6 y_matrix."""
    return lambda F: np.array([yc(F)[k, k] for k in range(3)])


CASES = {
    "a": ("A", "series R-L-C per phase to ground, $L_c$ and $C$ unequal", "current"),
    "a_v": ("A'", "Case A, voltage drive", "voltage"),
    "c": ("C", "$\\pi$-section, phase c shunt $\\times 1.43$, far end shorted", "current"),
    "c_v": ("C", "Case C, voltage drive", "voltage"),
    "cr": ("C'", "$\\pi$-section, 30 % shunt reactors, phase c reactors out", "current"),
    "cr_v": ("C'", "Case C', voltage drive", "voltage"),
    "b50": ("B 50 km", "untransposed line, far end shorted", "current"),
    "b150": ("B 150 km", "untransposed line, far end shorted", "current"),
    "b250": ("B 250 km", "untransposed line, far end shorted", "current"),
    "b250_v": ("B 250 km", "untransposed line, far end shorted, voltage drive", "voltage"),
}


def main():
    data = HERE / "data"
    meas = {}
    for c in CASES:
        files = sorted((data / c).glob("pscad_Y_dt*.csv"))
        meas[c] = {p.stem.replace("pscad_Y_", ""): read_y_csv(p) for p in files}

    dense_ac = np.unique(np.concatenate([np.logspace(0, 4, 400), [x for c in ("a", "a_v")
                                                                     for _, (f, _) in meas[c].items() for x in f]]))
    dense_c = np.unique(np.concatenate([np.arange(0.5, 130.01, 0.1), [x for c in ("c", "c_v", "cr", "cr_v")
                                                                       for _, (f, _) in meas[c].items() for x in f]]))
    dense_b = np.unique(np.concatenate([np.logspace(0, np.log10(2500), 500), [x for c in ("b50", "b150", "b250", "b250_v")
                                                                               for _, (f, _) in meas[c].items() for x in f]]))
    zgrid = np.arange(1.0, 2601.0, 1.0)
    keep = lambda g: g[~np.isin(np.round(g, 6), [50.0, 100.0, 150.0])]      # f -+ f0, f -+ 3 f0 = 0 there
    dense_ac, dense_c, dense_b = keep(dense_ac), keep(dense_c), keep(dense_b)
    # zoomed figures: linear frequency axis over the band where the resonances are
    zoom = {"a": (5000.0, 10000.0, np.arange(5000.0, 10000.01, 5.0)),
            "b250": (350.0, 2500.0, np.arange(350.0, 2500.01, 2.0)),
            "c": (20.0, 130.0, dense_c[dense_c >= 20.0]),
            "cr": (20.0, 130.0, dense_c[dense_c >= 20.0])}

    with tempfile.TemporaryDirectory() as tmp:
        fp = np.unique(np.concatenate([abc_grid(dense_ac), abc_grid(dense_c), abc_grid(zoom["a"][2]),
                                       np.round(F0 + np.arange(0.0, 130.0, 0.1), 9)]))
        hp = run_harmony("passive.json", fp, tmp)
        fl = np.unique(np.concatenate([abc_grid(dense_b), abc_grid(zoom["b250"][2]), zgrid, [50.0]]))
        hl = run_harmony("lines.json", fl, tmp)

    comp = {k: Table(v.frequency, v.values) for k, v in hp.items()}
    ser = {k: diag_series(v) for k, v in comp.items()}

    def yA(F):
        z = 1 / ser["A_R"](F) + 1 / ser["A_L"](F) + 1 / ser["A_C"](F)
        return np.diag(1 / z)

    def yC(F, shunt="C_Csh", reactor=None):
        y = 1 / (1 / ser["C_R"](F) + 1 / ser["C_L"](F)) + ser[shunt](F)
        if reactor:
            y = y + ser[reactor](F) * np.array([1, 1, 0])     # phase c reactors out of service
        return np.diag(y)

    lines = {L: Table(v.frequency, v.values[:, :3, :3]) for L, v in hl.items()}   # far end grounded: sending block
    elem = {"a": yA, "a_v": yA, "c": yC, "c_v": yC,
            "cr": lambda F: yC(F, "CR_Csh", "CR_Lsr"), "cr_v": lambda F: yC(F, "CR_Csh", "CR_Lsr"),
            "b50": lines["ohl50"], "b150": lines["ohl150"], "b250": lines["ohl250"], "b250_v": lines["ohl250"]}

    metrics = {"frame": "Harmony's (the paper's Park transform); PSCAD scans (x_d + j x_q = (2/3)(x_a + a x_b + a^2 x_c) e^(-j theta)) converted with T Y T, T = diag(1, -1); current into the element",
               "error": "relative Frobenius error ||Y_Harmony - Y_PSCAD||_F / ||Y_PSCAD||_F per point",
               "cases": {}}

    # map check: Harmony's A0 / Y_eff against the direct tone response of the same abc operator
    chk = {"A0_vs_voltage_drive": [], "Yeff_vs_current_drive": [], "Yeff_grounded_vs_current_drive": [],
           "Yeff_vs_eq13_with_Ytilde0": []}
    for c, fset in (("a", [10.0, 1000.0, 9000.0]), ("c", [5.0, 31.0, 90.0]), ("b250", [20.0, 300.0, 1100.0])):
        W = elem[c]
        for f in fset:
            A0, Ye, Yg = dq_models(W, [f])
            dv = direct_dq(W, f)
            di = np.linalg.inv(direct_dq(lambda F: np.linalg.inv(W(F)), f))
            nrm = lambda a, b: float(np.linalg.norm(a - b) / np.linalg.norm(b))
            chk["A0_vs_voltage_drive"].append(nrm(A0[0], dv))
            chk["Yeff_vs_current_drive"].append(nrm(Ye[0], di))
            chk["Yeff_grounded_vs_current_drive"].append(nrm(Yg[0], di))
            chk["Yeff_vs_eq13_with_Ytilde0"].append(nrm(Ye[0], yeff0(W, f)))
    metrics["map_check_max"] = {k: float(max(v)) for k, v in chk.items()}
    metrics["negative_frequency_conjugate_check_max"] = {k: conj_check(v) for k, v in {**comp, **lines}.items()}

    for c, (name, desc, drive) in CASES.items():
        W = elem[c]
        res = {"name": name, "drive": drive, "runs": {}}
        for tag, (f, Yp) in meas[c].items():
            A0, Ye, Yg = dq_models(W, f)
            Ye3 = yeff_order(W, f)
            eA0, eYe, eYg, eYe3 = rel_err(A0, Yp), rel_err(Ye, Yp), rel_err(Yg, Yp), rel_err(Ye3, Yp)
            pts = {f"{x:g}": {"err_A0": float(a), "err_Yeff": float(b), "err_Yeff_grounded": float(g),
                              "eps_minus": float(eps(W(F0 - x))), "eps_plus": float(eps(W(F0 + x)))}
                   for x, a, b, g in zip(f, eA0, eYe, eYg)}
            res["runs"][tag] = {"points": int(len(f)), "err_A0": stats(eA0, f), "err_Yeff": stats(eYe, f),
                                "err_Yeff_grounded": stats(eYg, f), f"err_Yeff_order{YEFF_ORDER}": stats(eYe3, f),
                                f"Yeff_order{YEFF_ORDER}_vs_order1_max": float(rel_err(Ye3, Ye).max()),
                                "per_frequency": pts, "_err": (f, eA0, eYe, eYg)}
            if c.startswith("c"):
                rm = np.array([rho(Y) for Y in Yp])
                res["runs"][tag]["rho_measured"] = {f"{x:g}": float(r) for x, r in zip(f, rm)}
                res["runs"][tag]["rho_measured_crossings_Hz"] = crossings(f, rm)
        metrics["cases"][c] = res

    # rotated passivity of C and C' (dense grid) -------------------------------------------------------------------
    pas = {}
    fq = dense_c[dense_c <= 50.0]
    for c in ("c", "cr"):
        W = elem[c]
        A0, Ye, Yg = dq_models(W, fq)
        r0 = np.array([rho(Y) for Y in A0])
        re0 = np.array([rho(Y) for Y in Ye])        # Harmony's Y_eff (zero sequence open)
        re = np.array([rho(Y) for Y in Yg])         # zero sequence grounded (eq. 12 as in the paper)
        # closed forms (16), (17); Y_PP(j(w0 - w)) with w0 - w > 0 here
        r0c = np.array([-2 * max(seq(W(F0 - x))[0].imag, seq(W(F0 + x))[0].imag) for x in fq])
        rec = np.array([-2 * max(ytilde(W(F0 - x)).imag, ytilde(W(F0 + x)).imag) for x in fq])
        rec0 = np.array([-2 * max(ytilde0(W(F0 - x)).imag, ytilde0(W(F0 + x)).imag) for x in fq])
        fa = np.arange(F0, F0 + 130.0, 0.1)
        imt = np.array([ytilde(W(F)).imag for F in fa])
        impp = np.array([seq(W(F))[0].imag for F in fa])
        imt0 = np.array([ytilde0(W(F)).imag for F in fa])
        up = lambda im: [float(x) for x, a, b in zip(fa[:-1], im[:-1], im[1:]) if a < 0 <= b]
        fc = lambda th: min(th[0] - F0, F0) if th else F0
        pas[c] = {"rho0_crossings_Hz": crossings(fq, r0), "rhoeff_crossings_Hz": crossings(fq, re0),
                  "rhoeff_grounded_crossings_Hz": crossings(fq, re),
                  "closed_form_max_diff": {"rho0": float(abs(r0 - r0c).max()), "rhoeff": float(abs(re0 - rec0).max()),
                                           "rhoeff_grounded": float(abs(re - rec).max())},
                  "fTH_PP_Hz": up(impp), "fTH_tilde_Hz": up(imt0), "fTH_tilde_grounded_Hz": up(imt)}
        pas[c]["fc_A0_Hz"] = fc(pas[c]["fTH_PP_Hz"])
        pas[c]["fc_Yeff_Hz"] = fc(pas[c]["fTH_tilde_Hz"])
        pas[c]["fc_Yeff_grounded_Hz"] = fc(pas[c]["fTH_tilde_grounded_Hz"])
        pas[c]["_curves"] = (fq, r0, re0, re)
    metrics["passivity"] = {c: {k: v for k, v in d.items() if not k.startswith("_")} for c, d in pas.items()}

    # Case B: Harmony's sending-end impedance against PSCAD's harmonic impedance solution ---------------------------
    zb = {}
    for L in (50, 150, 250):
        fz, Zp = read_z_short(data / f"b{L}" / "pscad_Z_short.csv")
        Zh = np.array([np.linalg.inv(lines[f"ohl{L}"](F)) for F in fz])
        e = np.linalg.norm(Zh - Zp, axis=(1, 2)) / np.linalg.norm(Zp, axis=(1, 2))
        zb[f"b{L}"] = stats(e, fz)
        zb[f"b{L}"]["phase_order_check"] = {"harmony_offdiag_ab_ac_bc_ohm_at_50Hz": [
            float(abs(np.linalg.inv(lines[f'ohl{L}'](50.0))[i, j])) for i, j in ((0, 1), (0, 2), (1, 2))],
            "pscad": [float(abs(Zp[49][i, j])) for i, j in ((0, 1), (0, 2), (1, 2))]}
    metrics["b_Z_short_vs_harmonic_solution"] = zb

    metrics["line_constants_50Hz"] = line_constants()

    (HERE / "results").mkdir(exist_ok=True)
    clean = lambda d: {k: clean(v) for k, v in d.items() if not k.startswith("_")} if isinstance(d, dict) else d
    json.dump(clean(metrics), open(HERE / "results" / "metrics_passive.json", "w"), indent=1)
    figures(meas, elem, dense_ac, dense_c, dense_b, pas, metrics, zoom)
    summary(metrics)


# PSCAD line constants of the 250 km line at 50 Hz (data/line_constants/unb_b250_LINE1.out), per km
PSCAD_LC = {"R1_ohm": 0.032538, "L1_mH": 1.01866, "C1_nF": 11.748, "R0_ohm": 0.25655, "L0_mH": 3.00068, "C0_nF": 8.0220,
            "Z21_ohm": complex(-0.000588, -0.024886), "Z12_ohm": complex(-0.000368, -0.024673)}


def line_constants():
    """Per-km sequence constants of Harmony's line at 50 Hz from a 1 km copy: Z' = -Y12^-1, Y' = 2 (Y11 + Y12)
    (truncation (gamma l)^2 ~ 1e-6)."""
    d = json.load(open(HERE / "harmony" / "lines.json"))
    c = json.loads(json.dumps(d["components"][0]))
    c["id"], c["length_km"] = "ohl1", 1.0
    c["connected_buses"] = [{"bus_id": "o1_s", "terminal": 1}, {"bus_id": "o1_r", "terminal": 2}]
    doc = {"simulation": {"title": "lc", "output_directory": "", "frequency_range": {"frequencies": [50.0]}},
           "buses": [{"id": b, "location": "AC1", "pins": 3} for b in ("o1_s", "o1_r")], "components": [c],
           "computations": [{"type": "y_matrix", "component_id": "ohl1", "plot": False}]}
    with tempfile.TemporaryDirectory() as tmp:
        doc["simulation"]["output_directory"] = str(Path(tmp) / "o")
        json.dump(doc, open(Path(tmp) / "lc.json", "w"))
        subprocess.run([str(find_executable()), "--json", str(Path(tmp) / "lc.json"), "--no-plot", "--csv-precision", "17"], check=True,
                       capture_output=True, cwd=tmp)
        Y = read_frequency_csv(Path(tmp) / "o" / "ohl1.csv").values[0]
    Zp = -np.linalg.inv(Y[:3, 3:])
    Yp = 2 * (Y[:3, :3] + Y[:3, 3:])
    Sm = np.array([[1, 1, 1], [1, A ** 2, A], [1, A, A ** 2]])       # columns: zero, positive, negative
    Zs = np.linalg.solve(Sm, Zp @ Sm)
    Ys = np.linalg.solve(Sm, Yp @ Sm)
    w = 2 * np.pi * F0
    h = {"R1_ohm": Zs[1, 1].real, "L1_mH": Zs[1, 1].imag / w * 1e3, "C1_nF": Ys[1, 1].imag / w * 1e9,
         "R0_ohm": Zs[0, 0].real, "L0_mH": Zs[0, 0].imag / w * 1e3, "C0_nF": Ys[0, 0].imag / w * 1e9,
         "Z21_ohm": Zs[2, 1], "Z12_ohm": Zs[1, 2]}
    out = {}
    for k, v in PSCAD_LC.items():
        hv = h[k]
        rel = abs(hv - v) / abs(v)
        out[k] = {"harmony": [hv.real, hv.imag] if isinstance(hv, complex) else float(hv),
                  "pscad": [v.real, v.imag] if isinstance(v, complex) else v, "rel_diff": float(rel)}
    return out


def figures(*args):
    """Repository figure style (Computer Modern; LaTeX text with HARMONY_USETEX=1); svg, pdf and png."""
    with plotting.style():
        _figures(*args)


DRIVE = {"current": ("o", "current drive"), "voltage": ("s", "voltage drive")}
MODELS = [("A0", r"Harmony $A_0$", 1, 1), ("Yeff", r"Harmony $Y_{\mathrm{eff}}$", 0, 0),
          ("Yg", r"$Y_{\mathrm{eff}}$, zero sequence grounded", 3, 2)]


def _overlay(plt, meas, elem, metrics, c, dense, title, out, xlim=None):
    """|Y_dd|, |Y_dq|, |Y_qd|, |Y_qq| in dB (models and PSCAD scans) and the error against PSCAD. xlim = None:
    logarithmic frequency axis over the whole scan; xlim = (lo, hi): linear axis over that band (zoom)."""
    db = lambda y: 20 * np.log10(np.maximum(abs(y), 1e-300))
    inside = (lambda f: np.ones(len(f), bool)) if xlim is None else (lambda f: (f >= xlim[0]) & (f <= xlim[1]))
    line = (lambda ax: ax.semilogx) if xlim is None else (lambda ax: ax.plot)
    dense = np.asarray(dense)[inside(np.asarray(dense))]
    A0, Ye, Yg = dq_models(elem[c], dense)
    Ye3 = yeff_order(elem[c], dense)
    mod = {"A0": A0, "Yeff": Ye, "Yg": Yg}
    fig = plt.figure(figsize=(plotting.DOUBLE_COLUMN, 6.6))
    gs = fig.add_gridspec(3, 2, height_ratios=[1, 1, 0.8], hspace=0.38, wspace=0.22)
    names = [["dd", "dq"], ["qd", "qq"]]
    for i in range(2):
        for j in range(2):
            ax = fig.add_subplot(gs[i, j])
            for key, lab, col, sty in MODELS:
                line(ax)(dense, db(mod[key][:, i, j]), color=plotting.COLORS[col], ls=plotting.STYLES[sty],
                         lw=1.8 if key == "Yeff" else 1.4, label=lab, zorder=3 if key == "Yeff" else 2)
            line(ax)(dense, db(Ye3[:, i, j]), color=plotting.INK, ls=":", lw=1.0, zorder=5,
                     label=rf"Harmony $Y_{{\mathrm{{eff}}}}$, order {YEFF_ORDER}")
            k = 2
            for cc in (c, c + "_v"):
                for tag, (f, Y) in meas.get(cc, {}).items():
                    sel = inside(f)
                    mk, dlab = DRIVE[CASES[cc][2]]
                    step = tag.replace("dt", "").replace("us", r"\,\mu\mathrm{s}")
                    line(ax)(f[sel], db(Y[sel, i, j]), ls="none", marker=mk, ms=4.8, mew=0.9, mfc="white",
                             mec=plotting.COLORS[(k + 2) % len(plotting.COLORS)], zorder=4,
                             label=f"PSCAD {dlab}, ${step}$")
                    k += 1
            if xlim is not None:
                ax.set_xlim(*xlim)
            ax.set_title(rf"$|Y_{{{names[i][j]}}}|$")
            ax.set_ylabel(r"[dB S]" if j == 0 else "")
            if i == 0:
                ax.tick_params(labelbottom=False)
    # relative error of each model against the scan that measures it
    ax = fig.add_subplot(gs[2, :])
    for cc in (c, c + "_v"):
        for tag, run in metrics["cases"].get(cc, {"runs": {}})["runs"].items():
            f, eA0, eYe, eYg = run["_err"]
            sel = inside(f)
            mk, dlab = DRIVE[CASES[cc][2]]
            for key, e, col in (("A0", eA0, 1), ("Yeff", eYe, 0), ("Yg", eYg, 3)):
                ax.plot(f[sel], e[sel], marker=mk, ms=3.8, lw=0.9, color=plotting.COLORS[col],
                        mfc="white" if cc.endswith("_v") else plotting.COLORS[col])
    ax.set_yscale("log")
    if xlim is None:
        ax.set_xscale("log")
    else:
        ax.set_xlim(*xlim)
    ax.set_xlabel(r"Frequency [Hz] ($dq$)")
    ax.set_ylabel(r"$\|Y - Y_{\mathrm{PSCAD}}\|_F / \|Y_{\mathrm{PSCAD}}\|_F$")
    ax.set_title(r"error vs PSCAD (filled: current drive, open: voltage drive; colours as above)")
    h, l = fig.axes[0].get_legend_handles_labels()
    fig.legend(h, l, loc="upper center", ncol=3, frameon=False, bbox_to_anchor=(0.5, 1.0))
    fig.suptitle(title if xlim is None else rf"{title} (zoom, {xlim[0]:g} to {xlim[1]:g} Hz)", y=1.04)
    plotting.save(fig, HERE / "results" / out)
    plt.close(fig)


def _figures(meas, elem, dense_ac, dense_c, dense_b, pas, metrics, zoom):
    plt = plotting._plt()
    for c, dense, title in (("a", dense_ac, "Case A: unbalanced series RLC"),
                            ("c", dense_c, r"Case C: $\pi$-section, $C_{sh,c} = 1.43\,C_{sh}$"),
                            ("cr", dense_c, r"Case C$'$: $\pi$-section, phase c reactors out"),
                            ("b250", dense_b, "Case B: untransposed line, 250 km")):
        _overlay(plt, meas, elem, metrics, c, dense, title, f"{c}_overlay")
        lo, hi, grid = zoom[c]
        _overlay(plt, meas, elem, metrics, c, grid, title, f"{c}_overlay_zoom", (lo, hi))

    fig, axs = plt.subplots(1, 2, figsize=(plotting.DOUBLE_COLUMN, 3.4), sharey=True)
    for ax, c, title in zip(axs, ("c", "cr"), (r"Case C: $C_{sh,c} = 1.43\,C_{sh}$", r"Case C$'$: phase c reactors out")):
        fq, r0, re0, re = pas[c]["_curves"]
        ax.plot(fq, r0, color=plotting.COLORS[1], ls=plotting.STYLES[1], lw=1.6, label=r"$\rho_0$ (Harmony $A_0$)")
        ax.plot(fq, re0, color=plotting.COLORS[0], lw=2.0, label=r"$\rho_{\mathrm{eff}}$ (Harmony $Y_{\mathrm{eff}}$)")
        ax.plot(fq, re, color=plotting.COLORS[3], ls=plotting.STYLES[2], lw=1.6,
                label=r"$\rho_{\mathrm{eff}}$, zero sequence grounded")
        for cc, col in ((c, 2), (c + "_v", 4)):
            for tag, (f, Y) in meas[cc].items():
                sel = f <= 50
                mk, dlab = DRIVE[CASES[cc][2]]
                ax.plot(f[sel], [rho(y) for y in Y[sel]], ls="none", marker=mk, ms=5, mew=0.9, mfc="white",
                        mec=plotting.COLORS[col], zorder=4, label=f"PSCAD {dlab}")
        ax.axhline(0, color=plotting.INK, lw=0.7)
        ax.set_xlabel(r"Frequency [Hz] ($dq$)")
        ax.set_title(title)
    axs[0].set_ylabel(r"$\rho(\omega)$ [S]")
    h, l = axs[0].get_legend_handles_labels()
    fig.legend(h, l, loc="upper center", ncol=3, frameon=False, bbox_to_anchor=(0.5, 1.12))
    fig.tight_layout()
    plotting.save(fig, HERE / "results" / "c_passivity")
    plt.close(fig)


def summary(m):
    out = ["# Unbalanced passive elements: Harmony vs PSCAD", "",
           f"Map check against the direct tone response: {m['map_check_max']}", "",
           f"| Case | Drive | Run | Points | A0 median / max | Y_eff median / max | Y_eff grounded median / max | "
           f"Y_eff order {YEFF_ORDER} vs order 1, max |",
           "|---|---|---|---:|---|---|---|---:|"]
    for c, r in m["cases"].items():
        for tag, run in r["runs"].items():
            cell = lambda e: f"{e['median']:.2e} / {e['max']:.2e} ({e['max_at_Hz']:g})"
            out.append(f"| {r['name']} | {r['drive']} | {tag} | {run['points']} | {cell(run['err_A0'])} | "
                       f"{cell(run['err_Yeff'])} | {cell(run['err_Yeff_grounded'])} | "
                       f"{run[f'Yeff_order{YEFF_ORDER}_vs_order1_max']:.1e} |")
    out += ["", "## Rotated passivity", ""]
    for c, p in m["passivity"].items():
        out.append(f"- {c}: " + ", ".join(f"{k} {v}" for k, v in p.items()))
    for c in ("c", "c_v", "cr", "cr_v"):
        for tag, run in m["cases"][c]["runs"].items():
            out.append(f"- measured {c} {tag}: rho crossings {run['rho_measured_crossings_Hz']}")
    out += ["", "## Line constants at 50 Hz (per km)", ""]
    for k, v in m["line_constants_50Hz"].items():
        out.append(f"- {k}: Harmony {v['harmony']}, PSCAD {v['pscad']}, rel. diff {v['rel_diff']:.2e}")
    out += ["", f"Negative-frequency check |Y(-F) - conj Y(F)|/|Y(F)|: {m['negative_frequency_conjugate_check_max']}"]
    out += ["", "## Case B: Z_short vs PSCAD harmonic impedance solution", ""]
    for k, v in m["b_Z_short_vs_harmonic_solution"].items():
        out.append(f"- {k}: median {v['median']:.2e}, max {v['max']:.2e} at {v['max_at_Hz']:g} Hz")
    (HERE / "results" / "summary_passive.md").write_text("\n".join(out) + "\n")

if __name__ == "__main__":
    main()
