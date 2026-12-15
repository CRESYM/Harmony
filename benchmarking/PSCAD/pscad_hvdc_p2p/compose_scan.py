"""AC scan of the CIGRE B4 point-to-point link at station C1: Harmony against PSCAD (DLIA).

Harmony gives the 3x3 admittance (dc, d, q) of each station and the nodal admittance of the cable. This script
closes the DC port of the scanned station with the cable and the other station (whose AC side is closed by its
grid and transformer) and compares the result with the scans at C1 and at A1: data/scan_<station>_Y.csv (DC row
and AC block) and data/scan_<station>_Vdc.csv.

    python compose_scan.py            (needs the harmony Python package; HARMONY_EXE or Harmony on PATH)

Writes results/overlay_scan_C1.svg|pdf, results/overlay_scan_A1.svg|pdf and results/scan_metrics.json.
"""
import json, os, subprocess, sys, tempfile
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
from harmony import plotting                                   # noqa: E402
from harmony.results import FrequencyResponse, read_frequency_csv   # noqa: E402

W0 = 2 * np.pi * 50
# AC side of each station on the valve side: the PSCAD source R_s + (R_p || L_p) referred to 220 kV and the
# 0.006 + j0.18 pu transformer (0.363 + j10.89 ohm). C1: 0.333 ohm, 1000 ohm || 17.5 mH at 145 kV; A1: 0.48 ohm,
# 1000 ohm || 15 mH at 380 kV.
def _source(rs, rp, lp, kv):
    k = (220 / kv) ** 2
    return lambda s: rs * k + 1 / (1 / (rp * k) + 1 / (s * lp * k)) + 0.363 + s * 10.89 / W0
Z_AC = {"C1": _source(0.333, 1000.0, 17.5e-3, 145.0), "A1": _source(0.48, 1000.0, 15e-3, 380.0)}
T, S = np.diag([1, 1, -1]), np.diag([1, -1, -1])               # Harmony (dc, d, q) -> DLIA convention
ENT = [(0, 1), (0, 2), (1, 1), (1, 2), (2, 1), (2, 2)]
NAMES = ["dc,d", "dc,q", "dd", "dq", "qd", "qq"]


def read_matrix(path, n):
    f, v = [], []
    for line in open(path):
        if not line.strip():
            continue
        a = line.strip().rstrip(",").split(",")
        f.append(float(a[0]))
        v.append([complex(x.replace("+1i*(", "+").replace(")", "j").replace("+-", "-")) for x in a[1:1 + n]])
    return np.array(f), np.array(v)


def run(case, freqs, work):
    d = json.load(open(HERE / "harmony" / f"{case}.json"))
    d["simulation"]["frequency_range"] = {"frequencies": [float(x) for x in freqs]}
    d["simulation"]["output_directory"] = str(work / case)
    p = work / f"{case}.json"
    json.dump(d, open(p, "w"))
    subprocess.run([os.environ.get("HARMONY_EXE", "Harmony"), "--json", str(p), "--no-plot"], check=True,
                   capture_output=True, cwd=work)
    return work / case


def close_ac(y, zfun, s):
    """DC-port admittance of a station whose AC side is closed by the impedance zfun(s) (grid and transformer),
    in the dq frame: Z_dq = [[Z+ + Z-, j (Z+ - Z-)], [-j (Z+ - Z-), Z+ + Z-]] / 2 with Z+- = zfun(s +- j w0)."""
    zp, zn = zfun(s + 1j * W0), zfun(s - 1j * W0)
    z = 0.5 * np.array([[zp + zn, 1j * (zp - zn)], [-1j * (zp - zn), zp + zn]])
    vac = -np.linalg.solve(np.eye(2) + z @ y[1:, 1:], z @ y[1:, 0])
    return y[0, 0] + y[0, 1:] @ vac


def compose(freqs, y_dev, y_other, z_other, ycab):
    link = np.zeros((len(freqs), 3, 3), complex)
    vn, vf = np.zeros((len(freqs), 2), complex), np.zeros((len(freqs), 2), complex)
    for k, f in enumerate(freqs):
        y_o = close_ac(y_other[k], z_other, 2j * np.pi * f)
        y_ext = ycab[k, 0, 0] - ycab[k, 0, 1] * ycab[k, 1, 0] / (ycab[k, 1, 1] + y_o)   # seen from the DC terminal
        c = y_dev[k]
        vn[k] = -c[0, 1:] / (c[0, 0] + y_ext)                  # near-end v_dc per v_d, v_q
        vf[k] = -ycab[k, 1, 0] / (ycab[k, 1, 1] + y_o) * vn[k]
        link[k, 1:, 1:] = c[1:, 1:] + np.outer(c[1:, 0], vn[k])
        link[k, 0, 1:] = c[0, 1:] + c[0, 0] * vn[k]
    return link, vn, vf


def main():
    scans = {"C1": read_matrix(HERE / "data" / "scan_C1_Y.csv", 9), "A1": read_matrix(HERE / "data" / "scan_A1_Y.csv", 9)}
    fmin = min(f.min() for f, _ in scans.values())
    fmax = max(f.max() for f, _ in scans.values())
    freqs = np.unique(np.concatenate([f for f, _ in scans.values()] + [np.logspace(np.log10(fmin), np.log10(fmax), 350)]))
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        y = {"C1": np.einsum("ij,fjk,kl->fil", S @ T, read_frequency_csv(run("c1", freqs, work) / "MMC1.csv").values, T),
             "A1": np.einsum("ij,fjk,kl->fil", S @ T, read_frequency_csv(run("a1", freqs, work) / "MMC1.csv").values, T)}
        _, cb = read_matrix(run("cable", freqs, work) / "b4cable.csv", 16)
    mm, pm = np.array([[.5, -.5, 0, 0], [0, 0, .5, -.5]]), np.array([[.5, 0], [-.5, 0], [0, .5], [0, -.5]])
    ycab = np.einsum("ij,fjk,kl->fil", mm, cb.reshape(-1, 4, 4), pm)   # pole-to-pole two-port of the cable
    bands = [(0.5, 10), (10, 50), (50, 100), (100, 500), (500, 2001)]
    titles = {"C1": "station C1, valve side (P control, rectifier 0.8 pu)",
              "A1": "station A1, valve side ($V_{dc}$ control, inverter 0.78 pu)"}
    metrics = {}
    (HERE / "results").mkdir(exist_ok=True)
    for name, other in (("C1", "A1"), ("A1", "C1")):
        fp, m = scans[name]
        m = m.reshape(-1, 3, 3)
        fv, vdc = read_matrix(HERE / "data" / f"scan_{name}_Vdc.csv", 4)   # near (d, q), far (d, q); own frequency list
        idv = [int(np.argmin(abs(freqs - x))) for x in fv]
        link, vn, vf = compose(freqs, y[name], y[other], Z_AC[other], ycab)
        idx = [int(np.argmin(abs(freqs - x))) for x in fp]
        den = np.sqrt(sum(abs(m[:, i, j]) ** 2 for i, j in ENT))
        num = lambda yy: np.sqrt(sum(abs(yy[idx][:, i, j] - m[:, i, j]) ** 2 for i, j in ENT))
        err, err_single = num(link) / den, num(y[name]) / den
        band = lambda e, ff=fp: {f"{a:g}-{b:g} Hz": float(e[(ff >= a) & (ff < b)].mean()) for a, b in bands}
        rel = lambda x, yy: np.linalg.norm(x - yy, axis=1) / np.linalg.norm(yy, axis=1)
        metrics[name] = {"points": int(len(fp)),
                         "link": {"mean": float(err.mean()), "median": float(np.median(err)), "max": float(err.max()),
                                  "max_at_Hz": float(fp[err.argmax()]), "bands": band(err)},
                         "station_with_ideal_DC_source": {"mean": float(err_single.mean()), "median": float(np.median(err_single)),
                                                          "max": float(err_single.max()), "bands": band(err_single)},
                         "v_dc_near": band(rel(vn[idv], vdc[:, :2]), fv), "v_dc_far": band(rel(vf[idv], vdc[:, 2:]), fv)}
        low = fp <= 5.0                                         # measured with 0.003 pu (amplitude rule)
        meas = np.full(m.shape, np.nan, complex)
        for i, j in ENT:
            meas[:, i, j] = m[:, i, j]
        fig = plotting.bode([("Harmony, link (two stations and cable)", FrequencyResponse("h", freqs, link)),
                             (f"Harmony, station {name} with ideal DC source", FrequencyResponse("s", freqs, y[name])),
                             ("PSCAD (DLIA, 10 $\\mu$s), 0.03 pu", FrequencyResponse("p", fp[~low], meas[~low])),
                             ("PSCAD (DLIA, 10 $\\mu$s), 0.003 pu (5 Hz and below)", FrequencyResponse("a", fp[low], meas[low]))],
                            entries=ENT, names=NAMES, symbol="Y", unit="S", error=(fp, err),
                            error_label=r"$\|\Delta Y\|_F/\|Y_{\mathrm{PSCAD}}\|_F$", markers=[False, False, True, True], unwrap=True,
                            colors=[None, None, None, "#6a4fd8"],
                            title="CIGRE B4 point-to-point link: Harmony vs PSCAD at " + titles[name])
        plotting.save(fig, HERE / "results" / f"overlay_scan_{name}", ("svg", "pdf"))
    json.dump(metrics, open(HERE / "results" / "scan_metrics.json", "w"), indent=2)
    print(json.dumps(metrics, indent=2))


if __name__ == "__main__":
    main()
