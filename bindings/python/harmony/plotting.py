"""Publication-style figures for Harmony results (matplotlib).

All labels use LaTeX math syntax. By default matplotlib's built-in mathtext with
Computer Modern glyphs is used, so no TeX installation is needed; set
``HARMONY_USETEX=1`` to typeset with a local LaTeX instead.

    from harmony import plotting, read_result
    y = read_result("files/PV1.csv")
    fig = plotting.bode([("Harmony", y)], entries=[(0, 0), (0, 1), (1, 0), (1, 1)],
                        names=["dd", "dq", "qd", "qq"], symbol="Y")
    plotting.save(fig, "results/PV1_Y")          # .svg, .pdf and .png
"""
from __future__ import annotations

import io
import os
import shutil
from contextlib import contextmanager
from pathlib import Path
from typing import Iterable, Sequence

import numpy as np

# Categorical slots 1-3 of the validated reference palette (all-pairs CVD-safe);
# series 4+ also differ by line style, so identity never rests on colour alone.
COLORS = ["#2a78d6", "#eb6834", "#1baf7a", "#6250d6", "#e34948", "#008300"]
STYLES = ["-", (0, (5, 2)), (0, (1.5, 1.5)), (0, (6, 2, 1.5, 2)), (0, (3, 1)), (0, (1, 1))]
WIDTHS = [1.6, 1.3, 1.3, 1.2, 1.2, 1.2]
INK = "#1f2328"
MUTED = "#57606a"
GRID = "#d8dee4"

#: IEEE column widths in inches.
SINGLE_COLUMN = 3.5
DOUBLE_COLUMN = 7.16


def rc_params(usetex: bool | None = None) -> dict:
    """Matplotlib rcParams of the Harmony figure style."""
    if usetex is None:
        usetex = os.environ.get("HARMONY_USETEX", "") not in ("", "0") and shutil.which("latex") is not None
    params = {
        # Computer Modern (bundled with matplotlib): text matches the LaTeX math.
        "font.family": "serif",
        "font.serif": ["cmr10", "CMU Serif", "Computer Modern Roman", "DejaVu Serif"],
        "mathtext.fontset": "cm",
        "mathtext.rm": "serif",
        "axes.formatter.use_mathtext": True,
        "axes.unicode_minus": False,
        "font.size": 9,
        "axes.labelsize": 9,
        "axes.titlesize": 9.5,
        "legend.fontsize": 8,
        "xtick.labelsize": 8,
        "ytick.labelsize": 8,
        "axes.linewidth": 0.6,
        "axes.edgecolor": INK,
        "axes.labelcolor": INK,
        "text.color": INK,
        "xtick.color": INK,
        "ytick.color": INK,
        "xtick.direction": "in",
        "ytick.direction": "in",
        "xtick.top": True,
        "ytick.right": True,
        "xtick.minor.visible": True,
        "ytick.minor.visible": True,
        "xtick.major.size": 3.0,
        "ytick.major.size": 3.0,
        "xtick.minor.size": 1.6,
        "ytick.minor.size": 1.6,
        "xtick.major.width": 0.5,
        "ytick.major.width": 0.5,
        "axes.grid": True,
        "axes.grid.which": "major",
        "grid.color": GRID,
        "grid.linewidth": 0.45,
        "lines.linewidth": 1.4,
        "lines.solid_capstyle": "round",
        "legend.frameon": False,
        "legend.handlelength": 2.6,
        "figure.dpi": 110,
        "savefig.dpi": 300,
        "savefig.bbox": "tight",
        "savefig.pad_inches": 0.03,
        "svg.fonttype": "path",
        "svg.hashsalt": "harmony",           # stable element ids: re-runs give identical SVG files
        # Type 3 (glyph outlines): the Computer Modern fonts have their own glyph codes (the minus sign of cmsy10 sits
        # at the code of an inverted exclamation mark, the bar at "j"), which some PDF viewers show as those
        # characters when the font is embedded as TrueType (type 42). Outlines are drawn the same everywhere.
        "pdf.fonttype": 3,
        "figure.facecolor": "white",
        "axes.facecolor": "white",
    }
    if usetex:
        params.update({"text.usetex": True,
                       "text.latex.preamble": r"\usepackage{amsmath}\usepackage{siunitx}"})
    return params


@contextmanager
def style(usetex: bool | None = None):
    """Context manager applying :func:`rc_params`."""
    import matplotlib as mpl
    with mpl.rc_context(rc_params(usetex)):
        yield


def _plt():
    import threading
    import matplotlib
    # Figures are rendered to files or bytes, so no GUI backend is needed. A GUI backend must not be
    # started outside the main thread (the web GUI server renders in a worker thread; with Tk the
    # request hung on Windows, where Git Bash sets DISPLAY). Agg unless the user chose a backend and
    # the call comes from the main thread of a session with a display.
    worker = threading.current_thread() is not threading.main_thread()
    if worker or (os.environ.get("MPLBACKEND") is None and not os.environ.get("DISPLAY")):
        try:
            matplotlib.use("Agg", force=True)
        except Exception:
            pass
    import matplotlib.pyplot as plt
    if worker and plt.get_backend().lower() != "agg":
        plt.switch_backend("Agg")
    return plt


def series_style(k: int) -> dict:
    return {"color": COLORS[k % len(COLORS)], "linestyle": STYLES[k % len(STYLES)],
            "linewidth": WIDTHS[k % len(WIDTHS)]}


def wrapped_phase_deg(z: np.ndarray) -> np.ndarray:
    """Phase in (-180, 180] degrees with NaN at the ±180° jumps (no vertical lines)."""
    ph = np.degrees(np.angle(z))
    jumps = np.abs(np.diff(ph)) > 180.0
    if jumps.any():
        ph = ph.astype(float).copy()
        out = np.insert(ph, np.where(jumps)[0] + 1, np.nan)
        return out
    return ph


def _phase_xy(f: np.ndarray, z: np.ndarray):
    ph = np.degrees(np.angle(z))
    jumps = np.where(np.abs(np.diff(ph)) > 180.0)[0] + 1
    return np.insert(f.astype(float), jumps, np.nan), np.insert(ph, jumps, np.nan)


def entry_label(symbol: str, name: str) -> str:
    """``Y`` + ``dq`` -> ``Y_{dq}``; ``H`` + ``11`` -> ``H_{11}``."""
    return f"{symbol}_{{{name}}}" if name else symbol


def _outside_legend(fig, handles, labels, ncol):
    """Legend below the axes (never on top of a curve or the title). Needs matplotlib >= 3.7 for 'outside'."""
    if not labels:
        return
    try:
        fig.legend(handles, labels, loc="outside lower center", ncol=ncol)
    except ValueError:   # older matplotlib: anchor just below the figure
        fig.legend(handles, labels, loc="upper center", bbox_to_anchor=(0.5, 0.0), ncol=ncol)


def bode(curves: Sequence[tuple[str, object]],
         entries: Sequence[tuple[int, int]] | None = None,
         names: Sequence[str] | None = None,
         symbol: str = "Y",
         unit: str = r"\mathrm{S}",
         db: bool = True,
         title: str | None = None,
         error: tuple[np.ndarray, np.ndarray] | None = None,
         error_label: str = r"$\|\Delta Y\|_F / \|Y_{\mathrm{ref}}\|_F$",
         width: float = DOUBLE_COLUMN,
         row_height: float = 1.32,
         xlim: tuple[float, float] | None = None,
         markers: Sequence[bool] | None = None,
         unwrap: bool = False,
         colors: Sequence[str | None] | None = None):
    """Magnitude/phase overlay: one row per matrix entry, columns |·| and ∠·.

    ``curves`` is ``[(label, response), ...]`` where each response has ``frequency``
    and ``values`` (``n×n`` per frequency), e.g. :class:`harmony.results.FrequencyResponse`.
    ``error`` = (f, e) adds a bottom panel with the relative matrix error.
    ``markers[k]`` draws curve ``k`` as unconnected dots (sparse measurements, e.g. a PSCAD scan).
    ``colors[k]`` (optional, None = the default sequence) overrides the colour of curve ``k``.
    ``unwrap`` plots continuous phase; every other curve is put on the 360° branch of the first one
    (dots point by point, lines as a whole), so equal responses overlap.
    """
    plt = _plt()
    markers = list(markers or [])
    first = curves[0][1]
    n = first.values.shape[1]
    if entries is None:
        entries = [(i, j) for i in range(n) for j in range(n)]
    if names is None:
        names = [f"{i + 1}{j + 1}" for i, j in entries]
    rows = len(entries) + (1 if error is not None else 0)
    with style():
        fig = plt.figure(figsize=(width, row_height * rows + 0.5), constrained_layout=True)
        gs = fig.add_gridspec(rows, 2)
        axes = []
        ref_ax = None
        for r in range(len(entries)):
            ax_m = fig.add_subplot(gs[r, 0], sharex=ref_ax)
            ref_ax = ref_ax or ax_m
            ax_p = fig.add_subplot(gs[r, 1], sharex=ref_ax)
            axes.append((ax_m, ax_p))
        for r, ((i, j), name) in enumerate(zip(entries, names)):
            ax_m, ax_p = axes[r]
            sym = entry_label(symbol, name)
            f0 = np.asarray(curves[0][1].frequency, dtype=float)
            ph0 = np.degrees(np.unwrap(np.angle(np.asarray(curves[0][1].values)[:, i, j])))
            ph0 = ph0 - 360.0 * np.round(np.median(ph0) / 360.0)   # branch with the median in [-180, 180]
            for k, (label, resp) in enumerate(curves):
                f = np.asarray(resp.frequency, dtype=float)
                z = np.asarray(resp.values)[:, i, j]
                st = series_style(k)
                if colors and k < len(colors) and colors[k]:
                    st = dict(st, color=colors[k])
                dotted = k < len(markers) and markers[k]
                if unwrap:
                    ph = np.degrees(np.unwrap(np.angle(z)))
                    if True:
                        target = np.interp(np.log(f), np.log(f0), ph0)
                        if dotted:
                            ph = ph + 360.0 * np.round((target - ph) / 360.0)
                        else:
                            ph = ph + 360.0 * np.round(np.median(target - ph) / 360.0)
                mag = 20 * np.log10(np.maximum(np.abs(z), 1e-300)) if db else np.abs(z)
                if k < len(markers) and markers[k]:
                    # At most ~45 dots, spread evenly in log f, so a dense scan doesn't hide the line.
                    keep = np.arange(len(f))
                    if len(f) > 45 and f.min() > 0:
                        grid = np.logspace(np.log10(f.min()), np.log10(f.max()), 45)
                        keep = np.unique([int(np.argmin(np.abs(np.log(f / g)))) for g in grid])
                    dot = {"color": st["color"], "linestyle": "none", "marker": "o", "markersize": 4.2,
                           "markeredgecolor": "white", "markeredgewidth": 0.6, "zorder": 3}
                    ax_m.plot(f[keep], mag[keep], label=label, **dot)
                    ax_p.plot(f[keep], (ph if unwrap else np.degrees(np.angle(z)))[keep], **dot)
                    continue
                ax_m.plot(f, mag, label=label, **st)
                if unwrap:
                    ax_p.plot(f, ph, **st)
                else:
                    fx, ph = _phase_xy(f, z)
                    ax_p.plot(fx, ph, **st)
            if not unit:
                ax_m.set_ylabel(rf"$|{sym}|$ (dB)" if db else rf"$|{sym}|$")
            else:
                ax_m.set_ylabel(rf"$|{sym}|$ (dB$\,{unit}$)" if db else rf"$|{sym}|$ (${unit}$)")
            ax_p.set_ylabel(rf"$\angle {sym}$ ($^\circ$)")
            if unwrap:
                from matplotlib.ticker import MultipleLocator
                lo, hi = ax_p.get_ylim()
                steps = (1, 2, 5, 10, 15, 30, 45, 90, 180, 360, 720, 1440)
                k = next((i for i, b in enumerate(steps) if (hi - lo) / b <= 4.5), len(steps) - 1)
                if k > 0 and (hi - lo) / steps[k] < 2.5:   # keep at least two labelled ticks
                    k -= 1
                base = steps[k]
                ax_p.yaxis.set_major_locator(MultipleLocator(base))
            else:
                ax_p.set_ylim(-200, 200)
                ax_p.set_yticks([-180, -90, 0, 90, 180])
            ax_m.set_xscale("log")
            if not db:
                ax_m.set_yscale("log")
            last = r == len(entries) - 1
            for ax in (ax_m, ax_p):
                ax.tick_params(labelbottom=last)
        if error is not None:
            fe, e = error
            ax_e = fig.add_subplot(gs[-1, :], sharex=ref_ax)
            ax_e.semilogy(fe, np.maximum(e, 1e-16), color=INK, linewidth=1.0,
                          marker="o" if any(markers) and len(fe) <= 45 else None, markersize=3)
            ax_e.set_ylabel(error_label)
            mean, mx = float(np.mean(e)), float(np.max(e))
            fmx = float(fe[int(np.argmax(e))])
            ax_e.axhline(mean, color=MUTED, linewidth=0.8, linestyle=(0, (4, 2)))
            ax_e.set_title(rf"mean ${latex_sci(mean)}$ (dashed),  max ${latex_sci(mx)}$ at ${fmx:.4g}\,\mathrm{{Hz}}$",
                           loc="right", fontsize=8, color=INK, pad=3)
            ax_e.set_xlabel(r"$f$ (Hz)")
        else:
            for ax in axes[-1]:
                ax.set_xlabel(r"$f$ (Hz)")
        if xlim:
            ref_ax.set_xlim(*xlim)
        axes[0][0].set_title("Magnitude")
        axes[0][1].set_title("Phase")
        if title:
            fig.suptitle(title, fontsize=10.5)
        if len(curves) > 1:   # outside the axes, so it never covers a curve
            h, l = axes[0][0].get_legend_handles_labels()
            _outside_legend(fig, h, l, min(len(l), 4))
    return fig


def nyquist(curves: Sequence[tuple[str, np.ndarray]], title: str | None = None,
            critical: bool = True, width: float = SINGLE_COLUMN * 1.25, symbol: str = r"\lambda",
            mirror: bool = False, zoom: float | None = None):
    """Nyquist overlay. ``curves`` is ``[(label, z), ...]`` where ``z`` is one locus
    (shape ``(n_f,)``) or several (``(n_f, n_loci)``); all loci of one entry share
    its colour and line style. ``mirror`` adds the negative-frequency branch,
    ``zoom`` limits the view to a box of that half-width around the origin.
    """
    plt = _plt()
    with style():
        fig, ax = plt.subplots(figsize=(width, width * 0.92), constrained_layout=True)
        for k, (label, z) in enumerate(curves):
            z = np.asarray(z)
            z = z[:, None] if z.ndim == 1 else z
            st = series_style(k)
            for i in range(z.shape[1]):
                ax.plot(z[:, i].real, z[:, i].imag, label=label if i == 0 else None, **st)
                # direction arrow at mid-locus
                m = len(z) // 2
                if len(z) > 3:
                    ax.annotate("", xy=(z[m + 1, i].real, z[m + 1, i].imag), xytext=(z[m, i].real, z[m, i].imag),
                                arrowprops=dict(arrowstyle="-|>", color=st["color"], lw=0.8, mutation_scale=7))
                if mirror:
                    ax.plot(z[:, i].real, -z[:, i].imag, alpha=0.3, **{**st, "linewidth": st["linewidth"] * 0.7})
        if critical:
            ax.plot([-1], [0], marker="x", color=INK, markersize=6, mew=1.2, linestyle="none",
                    label=r"$-1$")
        ax.axhline(0, color=MUTED, linewidth=0.5)
        ax.axvline(0, color=MUTED, linewidth=0.5)
        ax.set_xlabel(rf"$\mathrm{{Re}}\,{symbol}$")
        ax.set_ylabel(rf"$\mathrm{{Im}}\,{symbol}$")
        if zoom:
            ax.set_xlim(-zoom, zoom)
            ax.set_ylim(-zoom, zoom)
        ax.set_aspect("equal", adjustable="datalim")
        _outside_legend(fig, *ax.get_legend_handles_labels(), 4)
        if title:
            ax.set_title(title)
    return fig


def time_series(curves: Sequence[tuple[str, np.ndarray, np.ndarray]], ylabel: str,
                title: str | None = None, width: float = DOUBLE_COLUMN, height: float = 2.4,
                xlabel: str = r"$t$ (s)"):
    """Overlay of time-domain signals ``[(label, t, y), ...]``. The first curve (the model) is drawn on top."""
    plt = _plt()
    with style():
        fig, ax = plt.subplots(figsize=(width, height), constrained_layout=True)
        for k, (label, t, y) in enumerate(curves):
            ax.plot(t, y, label=label, zorder=3 if k == 0 else 2, **series_style(k))
        ax.set_xlabel(xlabel)
        ax.set_ylabel(ylabel)
        if len(curves) > 1:
            _outside_legend(fig, *ax.get_legend_handles_labels(), min(len(curves), 4))
        if title:
            ax.set_title(title)
    return fig


def bars(labels: Sequence[str], values: Sequence[float], xlabel: str, title: str | None = None,
         width: float = SINGLE_COLUMN * 1.6, log: bool = False, fmt: str = "{:.3g}"):
    """Horizontal bar chart (e.g. run times), values labelled at the bar ends."""
    plt = _plt()
    with style():
        h = 0.17 * len(labels) + 0.7
        fig, ax = plt.subplots(figsize=(width, h), constrained_layout=True)
        y = np.arange(len(labels))
        ax.barh(y, values, height=0.62, color=COLORS[0])
        # identifiers (with "_") in a monospace face: Computer Modern has no underscore glyph
        mono = any("_" in str(l) for l in labels)
        ax.set_yticks(y, labels, fontfamily="DejaVu Sans Mono" if mono else None,
                      fontsize=7 if mono else None)
        ax.invert_yaxis()
        ax.tick_params(axis="y", which="both", length=0)
        ax.grid(axis="y", visible=False)
        ax.minorticks_off() if not log else None
        if log:
            ax.set_xscale("log")
        for yi, v in zip(y, values):
            ax.text(v, yi, " " + fmt.format(v), va="center", ha="left", fontsize=7.5, color=MUTED)
        ax.set_xlabel(xlabel)
        ax.set_xlim(right=max(values) * (2.2 if log else 1.18))
        if title:
            ax.set_title(title)
    return fig


def eigen_map(real: Sequence[float], freq_hz: Sequence[float], title: str | None = None,
              width: float = SINGLE_COLUMN * 1.25, damping_guides: Sequence[float] = (0.05, 0.1)):
    """Eigenvalue map: real part (1/s) against imaginary part as frequency (Hz),
    with constant-damping guide lines; unstable modes in red."""
    plt = _plt()
    re = np.asarray(real, dtype=float)
    fq = np.asarray(freq_hz, dtype=float)
    with style():
        fig, ax = plt.subplots(figsize=(width, width * 0.8), constrained_layout=True)
        fmax = max(1.0, float(np.max(np.abs(fq))) if fq.size else 1.0)
        for k, z in enumerate(damping_guides):
            slope = -z * 2 * np.pi / np.sqrt(1 - z * z)
            ax.plot([0, slope * fmax], [0, fmax], color=MUTED, linewidth=0.6, linestyle=STYLES[k + 1],
                    label=rf"$\zeta = {z * 100:g}\,\%$")
            ax.plot([0, slope * fmax], [0, -fmax], color=MUTED, linewidth=0.6, linestyle=STYLES[k + 1])
        stable = re <= 0
        ax.plot(re[stable], fq[stable], "o", color=COLORS[0], markersize=3.2, markeredgewidth=0, label="stable")
        if np.any(~stable):
            ax.plot(re[~stable], fq[~stable], "x", color="#e34948", markersize=5, markeredgewidth=1.1, label="unstable")
        ax.axvline(0, color=INK, linewidth=0.6)
        ax.set_xlabel(r"$\mathrm{Re}\,\lambda$ (1/s)")
        ax.set_ylabel(r"$\mathrm{Im}\,\lambda / 2\pi$ (Hz)")
        _outside_legend(fig, *ax.get_legend_handles_labels(), 4)
        if title:
            ax.set_title(title)
    return fig


def text_label(s: str) -> str:
    """Plain identifier -> label that renders with Computer Modern (no underscore glyph)."""
    s = str(s)
    if "$" in s:
        return s
    greek = {"λ": r"\lambda", "ζ": r"\zeta", "ω": r"\omega", "Δ": r"\Delta", "θ": r"\theta", "°": r"^\circ",
             "Ω": r"\Omega", "·": r"\cdot", "×": r"\times", "∠": r"\angle"}
    for k, v in greek.items():
        s = s.replace(k, f"${v}$")
    return s.replace("_", r"$\_$")


class _Resp:
    def __init__(self, f, values):
        self.frequency = f
        self.values = values


def from_payload(p: dict):
    """Figure from a JSON description (used by the web GUI's "Paper style" export).

    ``kind``: ``bode`` {symbol, unit, db, names[], curves[{label, frequency[], entries{name:{re[],im[]}}}], xlim?},
    ``nyquist`` {curves[{label, re[], im[]}], critical, symbol},
    ``time`` {ylabel, curves[{label, t[], y[]}], tstar?},
    ``eigen`` {real[], freq[]}. Common: ``width`` (inches), ``title``.
    """
    kind = p.get("kind")
    width = float(p.get("width") or DOUBLE_COLUMN)
    title = p.get("title") or None
    if title:
        title = text_label(title)
    if kind == "bode":
        names = [str(n) for n in p["names"]]
        curves = []
        for c in p["curves"]:
            f = np.asarray(c["frequency"], dtype=float)
            vals = np.full((len(f), 1, len(names)), np.nan, dtype=complex)
            for j, n in enumerate(names):
                e = c["entries"].get(n)
                if e:
                    vals[:, 0, j] = np.asarray(e["re"], dtype=float) + 1j * np.asarray(e["im"], dtype=float)
            curves.append((text_label(c["label"]), _Resp(f, vals)))
        unit = {"S": r"\mathrm{S}", "Ohm": r"\Omega", "": ""}.get(p.get("unit", "S"), r"\mathrm{S}")
        xlim = p.get("xlim")
        return bode(curves, entries=[(0, j) for j in range(len(names))], names=names,
                    symbol=p.get("symbol", "Y"), unit=unit, db=bool(p.get("db", True)), title=title,
                    width=width, xlim=tuple(xlim) if xlim else None)
    if kind == "nyquist":
        curves = [(text_label(c["label"]), np.asarray(c["re"], dtype=float) + 1j * np.asarray(c["im"], dtype=float))
                  for c in p["curves"]]
        return nyquist(curves, title=title, critical=bool(p.get("critical", False)), width=width,
                       symbol=p.get("symbol", r"\lambda"))
    if kind == "time":
        curves = [(text_label(c["label"]), np.asarray(c["t"], dtype=float), np.asarray(c["y"], dtype=float))
                  for c in p["curves"]]
        fig = time_series(curves, ylabel=text_label(p.get("ylabel", "")), title=title, width=width,
                          height=float(p.get("height") or width * 0.38))
        ax = fig.axes[0]
        if p.get("xlim"):
            ax.set_xlim(*p["xlim"])
        if p.get("tstar") is not None:
            with style():
                ax.axvline(float(p["tstar"]), color="#e34948", linewidth=0.9, linestyle=(0, (4, 2)))
                ax.annotate(rf"$t^* = {float(p['tstar']):.4g}\,\mathrm{{s}}$", xy=(float(p["tstar"]), 1),
                            xycoords=("data", "axes fraction"), xytext=(3, -10), textcoords="offset points",
                            color="#e34948", fontsize=8,
                            bbox=dict(boxstyle="square,pad=0.15", facecolor="white", edgecolor="none", alpha=0.85))
        return fig
    if kind == "eigen":
        return eigen_map(p["real"], p["freq"], title=title, width=width)
    raise ValueError(f"unknown figure kind {kind!r}")


def render(fig, fmt: str = "svg") -> bytes:
    """Figure -> bytes in ``svg``/``pdf``/``png`` (deterministic metadata); closes the figure."""
    plt = _plt()
    buf = io.BytesIO()
    meta = {"pdf": {"CreationDate": None, "ModDate": None}, "svg": {"Date": None}}.get(fmt)
    with style():
        fig.savefig(buf, format=fmt, metadata=meta)
    plt.close(fig)
    return buf.getvalue()


def latex_sci(x: float, digits: int = 2) -> str:
    """``0.000123`` -> ``1.23\\times 10^{-4}`` (for math labels and tables)."""
    if x == 0 or not np.isfinite(x):
        return "0" if x == 0 else str(x)
    exp = int(np.floor(np.log10(abs(x))))
    if -2 <= exp <= 3:
        return f"{x:.{digits + max(0, -exp)}g}"
    mant = x / 10 ** exp
    return rf"{mant:.{digits}f}\times 10^{{{exp}}}"


def save(fig, stem: str | Path, formats: Iterable[str] = ("svg", "pdf", "png")) -> list[Path]:
    """Write ``stem.svg/.pdf/.png`` atomically (rendered in memory first)."""
    plt = _plt()
    stem = Path(stem)
    stem.parent.mkdir(parents=True, exist_ok=True)
    written = []
    with style():
        for ext in formats:
            buf = io.BytesIO()
            meta = {"pdf": {"CreationDate": None, "ModDate": None}, "svg": {"Date": None},
                    "png": {}}.get(ext, {})
            fig.savefig(buf, format=ext, metadata=meta or None)
            target = stem.with_suffix("." + ext)
            tmp = target.with_name(target.stem + ".tmp." + ext)
            tmp.write_bytes(buf.getvalue())
            tmp.replace(target)
            written.append(target)
    plt.close(fig)
    return written
