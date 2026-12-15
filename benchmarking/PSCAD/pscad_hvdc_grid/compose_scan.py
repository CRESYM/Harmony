"""D2: AC scan at station B3 of the CIGRE B4 DCS2 grid: Harmony against PSCAD (DLIA).

Harmony gives the 3x3 admittance (dc, d, q) of each station and the nodal admittance of each DC branch. The DC port
of B3 is closed by the DC network with the other three stations, each with its AC side closed by its grid and
transformer, and the result is compared with the scan: data/d2/pscad_Y_dt10us.csv (AC block) and
data/d2/pscad_Ydc_dt10us.csv (DC row). The DC voltages of all four terminals per v_d and v_q at B3
(data/d2/pscad_Vdc_dt10us.csv) are compared too.

    python compose_scan.py            (needs the harmony Python package; HARMONY_EXE or Harmony on PATH)

Writes results/d2_scan_B3.svg|pdf, results/d2_vdc_B3.svg|pdf and results/d2_metrics.json.
"""
import json, os, subprocess, sys, tempfile
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "bindings" / "python"))
sys.path.insert(0, str(HERE))
from harmony import plotting                                   # noqa: E402
from harmony.results import FrequencyResponse, read_frequency_csv   # noqa: E402

W0 = 2 * np.pi * 50
T, S = np.diag([1, 1, -1]), np.diag([1, -1, -1])               # Harmony (dc, d, q) -> DLIA convention
ENT = [(0, 1), (0, 2), (1, 1), (1, 2), (2, 1), (2, 2)]
NAMES = ["dc,d", "dc,q", "dd", "dq", "qd", "qq"]
STATIONS = ["B2", "B3", "F1", "E1"]
BRANCHES = {"Cable_5_6": ("DCE1", "DCF1"), "Cable_6_7": ("DCF1", "DCB5"), "Line_6_7": ("DCB5", "DCB3"),
            "Line_7_8": ("DCB3", "DCB2")}
NODES = ["DCE1", "DCF1", "DCB5", "DCB3", "DCB2"]


def read_matrix(path, n):
    f, v = [], []
    for line in open(path):
        if not line.strip() or not line[0].isdigit():
            continue
        a = line.strip().rstrip(",").split(",")
        f.append(float(a[0]))
        v.append([complex(x.replace("+1i*(", "+").replace(")", "j").replace("+-", "-")) for x in a[1:1 + n]])
    return np.array(f), np.array(v)


def ac_impedances(case):
    """AC side of each station as zfun(s): the series and parallel branches between its source and valve buses."""
    comps = {c["id"]: c for c in case["components"]}
    z = {}
    for s in STATIONS:
        if s + "_Zs" in comps:
            rs, xs = comps[s + "_Zs"]["complex"]
            xl = comps[s + "_Lp"]["complex"][1]
            rp = comps[s + "_Rp"]["complex"][0]
            z[s] = (lambda rs, xs, xl, rp: lambda p: rs + p * xs / W0 + 1 / (1 / rp + 1 / (p * xl / W0)))(rs, xs, xl, rp)
        elif s + "_load" in comps:   # islanded AC side (E1, V/f): transformer, then the load and the magnetising branch
            r, x = comps[s + "_Zt"]["complex"]
            rl = comps[s + "_load"]["complex"][0]
            xm = comps[s + "_Xm"]["complex"][1]
            z[s] = (lambda r, x, rl, xm: lambda p: r + p * x / W0 + 1 / (1 / rl + 1 / (p * xm / W0)))(r, x, rl, xm)
        else:
            r, x = comps[s + "_Zt"]["complex"]
            z[s] = (lambda r, x: lambda p: r + p * x / W0)(r, x)
    return z


def close_ac(y, zfun, s):
    """DC-port admittance of a station whose AC side is closed by zfun (dq frame, see the p2p benchmark)."""
    zp, zn = zfun(s + 1j * W0), zfun(s - 1j * W0)
    z = 0.5 * np.array([[zp + zn, 1j * (zp - zn)], [-1j * (zp - zn), zp + zn]])
    vac = -np.linalg.solve(np.eye(2) + z @ y[1:, 1:], z @ y[1:, 0])
    return y[0, 0] + y[0, 1:] @ vac


def main(tag="d2"):
    fp, yac = read_matrix(HERE / "data" / tag / "pscad_Y_dt10us.csv", 4)
    fd, ydc = read_matrix(HERE / "data" / tag / "pscad_Ydc_dt10us.csv", 2)
    freqs = np.unique(np.concatenate([fp, np.logspace(np.log10(fp.min()), np.log10(fp.max()), 300)]))
    case = json.load(open(HERE / "harmony" / "d1_steady.json"))
    case["computations"] = [{"type": "y_matrix", "component_id": c, "plot": False} for c in STATIONS + list(BRANCHES)]
    case["simulation"]["frequency_range"] = {"frequencies": [float(x) for x in freqs]}
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        case["simulation"]["output_directory"] = str(work / "out")
        json.dump(case, open(work / "case.json", "w"))
        subprocess.run([os.environ.get("HARMONY_EXE", "Harmony"), "--json", str(work / "case.json"), "--no-plot"],
                       check=True, capture_output=True, cwd=work)
        y = {s: np.einsum("ij,fjk,kl->fil", S @ T, read_frequency_csv(work / "out" / f"{s}.csv").values, T) for s in STATIONS}
        mm, pm = np.array([[.5, -.5, 0, 0], [0, 0, .5, -.5]]), np.array([[.5, 0], [-.5, 0], [0, .5], [0, -.5]])
        yb = {b: np.einsum("ij,fjk,kl->fil", mm, read_matrix(work / "out" / f"{b}.csv", 16)[1].reshape(-1, 4, 4), pm)
              for b in BRANCHES}
    zac = ac_impedances(case)
    link, vdc = compose(freqs, y, yb, zac)
    finish(tag, freqs, y, link, vdc, fp, yac, fd, ydc)


def compose(freqs, y, yb, zac):
    """B3 with its DC port closed by the DC network and the other three stations: (dc, d, q) admittance and the
    DC voltages of the four terminals per (v_d, v_q) at B3."""
    n = len(NODES)
    ib = NODES.index("DCB3")
    link = np.zeros((len(freqs), 3, 3), complex)
    vdc = np.zeros((len(freqs), 4, 2), complex)           # V_dc at B3, B2, F1, E1 per (v_d, v_q) at B3
    for k, f in enumerate(freqs):
        s = 2j * np.pi * f
        Yn = np.zeros((n, n), complex)
        for b, (a, c) in BRANCHES.items():
            i, j = NODES.index(a), NODES.index(c)
            Yn[np.ix_([i, j], [i, j])] += yb[b][k]
        for st in ("B2", "F1", "E1"):
            Yn[NODES.index("DC" + st), NODES.index("DC" + st)] += close_ac(y[st][k], zac[st], s)
        o = [i for i in range(n) if i != ib]           # DC network seen from the B3 terminal
        yext = Yn[ib, ib] - Yn[ib, o] @ np.linalg.solve(Yn[np.ix_(o, o)], Yn[o, ib])
        c = y["B3"][k]
        vn = -c[0, 1:] / (c[0, 0] + yext)
        link[k, 1:, 1:] = c[1:, 1:] + np.outer(c[1:, 0], vn)
        link[k, 0, 1:] = c[0, 1:] + c[0, 0] * vn
        vo = -np.linalg.solve(Yn[np.ix_(o, o)], Yn[o, ib])          # other nodes per volt at B3
        for r, node in enumerate(["DCB3", "DCB2", "DCF1", "DCE1"]):
            vdc[k, r] = vn if node == "DCB3" else vo[o.index(NODES.index(node))] * vn
    return link, vdc


def finish(tag, freqs, y, link, vdc, fp, yac, fd, ydc):
    m = np.zeros((len(fp), 3, 3), complex)
    m[:, 1:, 1:] = yac.reshape(-1, 2, 2)
    idd = [int(np.argmin(abs(fd - x))) for x in fp]
    m[:, 0, 1:] = ydc[idd]
    idx = [int(np.argmin(abs(freqs - x))) for x in fp]
    den = np.sqrt(sum(abs(m[:, i, j]) ** 2 for i, j in ENT))
    num = lambda yy: np.sqrt(sum(abs(yy[idx][:, i, j] - m[:, i, j]) ** 2 for i, j in ENT))
    err, err_single = num(link) / den, num(y["B3"]) / den
    bands = [(0.5, 10), (10, 50), (50, 100), (100, 500), (500, 2001)]
    band = lambda e: {f"{a:g}-{b:g} Hz": float(e[(fp >= a) & (fp < b)].mean()) for a, b in bands}
    metrics = {"points": int(len(fp)),
               "grid": {"mean": float(err.mean()), "median": float(np.median(err)), "max": float(err.max()),
                        "max_at_Hz": float(fp[err.argmax()]), "bands": band(err)},
               "station_with_ideal_DC_source": {"mean": float(err_single.mean()), "median": float(np.median(err_single)),
                                                "max": float(err_single.max()), "bands": band(err_single)}}
    low = fp <= 5.0
    meas = np.full(m.shape, np.nan, complex)
    for i, j in ENT:
        meas[:, i, j] = m[:, i, j]
    fig = plotting.bode([("Harmony, B3 with the DC grid (three stations, cables, line)", FrequencyResponse("h", freqs, link)),
                         ("Harmony, B3 with ideal DC source", FrequencyResponse("s", freqs, y["B3"])),
                         ("PSCAD (DLIA, 10 $\\mu$s), 0.03 pu", FrequencyResponse("p", fp[~low], meas[~low])),
                         ("PSCAD (DLIA, 10 $\\mu$s), 0.003 pu (5 Hz and below)", FrequencyResponse("a", fp[low], meas[low]))],
                        entries=ENT, names=NAMES, symbol="Y", unit="S", error=(fp, err),
                        error_label=r"$\|\Delta Y\|_F/\|Y_{\mathrm{PSCAD}}\|_F$", markers=[False, False, True, True], unwrap=True,
                        colors=[None, None, None, "#6a4fd8"],
                        title=f"CIGRE B4 DCS2 {tag.upper()}: Harmony vs PSCAD at station B3, valve side (P-$V_{{dc}}$ droop, 1200 MVA)")
    (HERE / "results").mkdir(exist_ok=True)
    plotting.save(fig, HERE / "results" / f"{tag}_scan_B3", ("svg", "pdf"))
    metrics["dc_voltages"] = compare_vdc(freqs, vdc, tag)
    json.dump(metrics, open(HERE / "results" / f"{tag}_metrics.json", "w"), indent=2)
    print(json.dumps(metrics, indent=2))


def compare_vdc(freqs, vdc, tag="d2"):
    """DC voltages of the four terminals per v_d, v_q at B3 (kV per kV), Harmony vs PSCAD."""
    path = HERE / "data" / tag / "pscad_Vdc_dt10us.csv"
    head = open(path).readline().strip().split(",")
    fv, raw = read_matrix(path, 8)
    agree = np.genfromtxt(path, delimiter=",", skip_header=1)[:, 9:13]
    m = raw.reshape(-1, 4, 2)
    idx = [int(np.argmin(abs(freqs - x))) for x in fv]
    num = np.sqrt((abs(vdc[idx] - m) ** 2).sum(axis=(1, 2)))
    err = num / np.sqrt((abs(m) ** 2).sum(axis=(1, 2)))
    good = agree.max(axis=1) <= 0.05                    # both averaging windows agree within 5 % at every terminal
    low = fv <= 5.0
    def part(sel):
        return np.where(sel[:, None, None], m, np.nan)
    ent = [(r, c) for r in range(4) for c in range(2)]
    names = [f"{t},{a}" for t in ("B3", "B2", "F1", "E1") for a in ("d", "q")]
    fig = plotting.bode([("Harmony (DC grid closed)", FrequencyResponse("h", freqs, vdc)),
                         ("PSCAD, 0.03 pu", FrequencyResponse("p", fv[~low & good], part(~low & good)[~low & good])),
                         ("PSCAD, 0.003 pu (5 Hz and below)", FrequencyResponse("a", fv[low & good], part(low & good)[low & good])),
                         ("PSCAD, windows differ by more than 5 %", FrequencyResponse("u", fv[~good], part(~good)[~good]))],
                        entries=ent, names=names, symbol="H", unit=r"\mathrm{kV/kV}", error=(fv[good], err[good]),
                        error_label=r"$\|\Delta H\|_F/\|H_{\mathrm{PSCAD}}\|_F$", markers=[False, True, True, True], unwrap=True,
                        colors=[None, None, "#6a4fd8", "#9a9a9a"],
                        title=f"CIGRE B4 DCS2 {tag.upper()}: DC voltage at each terminal per $v_d$, $v_q$ at B3 (pole to pole per valve phase peak)")
    plotting.save(fig, HERE / "results" / f"{tag}_vdc_B3", ("svg", "pdf"))
    assert head[0] == "f_Hz"
    return {"points": int(len(fv)), "points_settled_5pct": int(good.sum()),
            "mean_settled": float(err[good].mean()), "median_settled": float(np.median(err[good])),
            "max_settled": float(err[good].max()), "max_settled_at_Hz": float(fv[good][err[good].argmax()]),
            "bands_settled": {f"{a:g}-{b:g} Hz": {"mean": float(err[good & (fv >= a) & (fv < b)].mean()),
                                                  "median": float(np.median(err[good & (fv >= a) & (fv < b)]))}
                              for a, b in [(0.5, 10), (10, 50), (50, 100), (100, 500), (500, 2001)]
                              if (good & (fv >= a) & (fv < b)).any()},
            "mean_all": float(err.mean())}


if __name__ == "__main__":
    main()
