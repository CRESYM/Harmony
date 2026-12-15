"""Stability screening from a loop transfer function H(jω) = Yn·Zeq.

Closed-loop stability of the cut is governed by det(I + H) (generalised Nyquist
criterion): the characteristic loci λ_i(jω) of H must not encircle -1. Harmony
writes H on a finite, positive frequency grid, so this is a *screening*:

- a locus that crosses the negative real axis left of -1 indicates an
  encirclement (verdict ``unstable``);
- otherwise margins are reported: minimum distance of any locus to -1, gain
  margin at phase crossover, phase margin at gain crossover; small margins give
  ``marginal``, the rest ``stable``.

The screening assumes a stable open loop. The C++ study also writes the exact
generalized Nyquist count (``<name>_nyquist.json``: closed-loop RHP poles
Z = P - N over the full contour, P from the device state matrices); when it is
present it decides the verdict (``stability_margins(..., nyquist=...)``).
``nyquist_count`` gives the same count from H alone.
"""
from __future__ import annotations

import math
from itertools import permutations

import numpy as np

from .results import FrequencyResponse

MARGINAL_DISTANCE = 0.3     # min |1 + λ| below which a cut is marginal
MARGINAL_PM_DEG = 30.0      # phase margin
MARGINAL_GM = 2.0           # gain margin (6 dB)


def read_loci(path) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Read ``<name>_loci.csv`` written by Harmony: (frequency, min |1+λ| per frequency, loci (n_freq, n))."""
    data = np.loadtxt(path, delimiter=",", skiprows=1, ndmin=2)
    f, dmin = data[:, 0], data[:, 1]
    loci = data[:, 2::2] + 1j * data[:, 3::2]
    return f, dmin, loci


def characteristic_loci(H: np.ndarray) -> np.ndarray:
    """Eigenvalues of H at each frequency, ordered so each column is a continuous locus.

    ``H`` has shape (n_freq, n, n); returns (n_freq, n) complex.
    """
    nf, n, _ = H.shape
    loci = np.empty((nf, n), dtype=complex)
    loci[0] = np.linalg.eigvals(H[0])
    for k in range(1, nf):
        ev = np.linalg.eigvals(H[k])
        if n <= 4:
            best = min(permutations(range(n)), key=lambda p: sum(abs(ev[p[i]] - loci[k - 1, i]) for i in range(n)))
            loci[k] = ev[list(best)]
        else:  # greedy matching for larger cuts
            left = list(range(n))
            for i in range(n):
                j = min(left, key=lambda c: abs(ev[c] - loci[k - 1, i]))
                loci[k, i] = ev[j]
                left.remove(j)
    return loci


def _encirclements(f: np.ndarray, d: np.ndarray) -> tuple[int, float, float]:
    """Counter-clockwise encirclements of the origin by d(jw) over the full Nyquist contour, for a
    real-rational d (d(-jw) = conj d(jw)). Near 0 and infinity d ~ c s^m; m and k come from the slope
    of |d| at the grid ends and the end phases are snapped to arg c (a multiple of pi).
    Returns (N, worst snapping error in rad, largest phase step in rad)."""
    ph = np.unwrap(np.angle(d))
    steps = np.abs(np.diff(ph))
    la, lf = np.log(np.abs(d) + 1e-300), np.log(f)
    s0 = (la[min(2, len(f) - 1)] - la[0]) / (lf[min(2, len(f) - 1)] - lf[0])
    si = (la[-1] - la[-3]) / (lf[-1] - lf[-3]) if len(f) >= 3 else 0.0
    m0, k = round(s0), round(si)
    lo, hi = ph[0] - m0 * math.pi / 2, ph[-1] - k * math.pi / 2
    a0, ai = round(lo / math.pi) * math.pi, round(hi / math.pi) * math.pi
    # not asymptotic yet: |d| slope not an integer or phase away from arg c (both ends)
    residual = max(abs(lo - a0), abs(hi - ai), abs(s0 - m0) * math.pi, abs(si - k) * math.pi)
    return int(round((ai - a0) / math.pi)), residual, float(steps.max(initial=0.0))


def nyquist_count(result: FrequencyResponse | np.ndarray, frequency: np.ndarray | None = None,
                  open_loop_rhp: int = 0) -> dict:
    """Generalized Nyquist count from a loop transfer function H written by Harmony: closed-loop
    right-half-plane poles Z = P - N, N = counter-clockwise encirclements of the origin by det(I + H)
    over the full contour (negative frequencies by symmetry, ends extrapolated), P = open-loop RHP
    poles of H (0 when the devices and the grid are stable on their own).

    The C++ stability study writes the exact count of the full nodal determinant on its own refined
    grid (``<name>_nyquist.json``); use this function for H you obtained otherwise. The result is only
    as good as the grid: ``reliable`` is False when the phase moves by more than 90 deg between points or
    has not settled at the ends (widen the range / add points)."""
    if isinstance(result, FrequencyResponse):
        H, f = result.values, result.frequency
    else:
        H, f = np.asarray(result), np.asarray(frequency)
    n = H.shape[1]
    d = np.array([np.linalg.det(np.eye(n) + H[i]) for i in range(len(f))])
    N, residual, step = _encirclements(np.asarray(f, float), d)
    notes = []
    if step > math.pi / 2:
        notes.append("phase changes by more than 90 deg between grid points; use more frequency points")
    if f[0] > 0.01 or f[-1] < 1e5:
        notes.append("the frequency range does not reach the asymptotes (use about 1 mHz to 1 MHz)")
    if residual > math.pi / 12:
        notes.append("the phase has not settled at the ends of the frequency range; widen the range")
    Z = open_loop_rhp - N
    if Z < 0:
        notes.append("inconsistent count (Z < 0): the response is not resolved or P is wrong")
    reliable = not notes
    return {"encirclements_det_I_plus_H": N, "open_loop_rhp_poles": open_loop_rhp, "closed_loop_rhp_poles": Z,
            "reliable": reliable, "verdict": ("unstable" if Z > 0 else "stable") if reliable else "undetermined",
            "notes": notes}


def stability_margins(result: FrequencyResponse | np.ndarray | None, frequency: np.ndarray | None = None,
                      nyquist: dict | None = None, loci: np.ndarray | None = None) -> dict:
    """Screen a loop transfer function. Returns a JSON-friendly dict:

    ``verdict`` (stable / marginal / unstable), ``min_distance`` (to -1) and the
    frequency where it occurs, ``gain_margin`` / ``phase_margin_deg`` (worst over
    all loci, None when there is no crossover), ``crossings`` left of -1, and a
    one-line ``reason``.
    """
    if isinstance(result, FrequencyResponse):
        H, f = result.values, result.frequency
    elif result is None:
        H, f = None, np.asarray(frequency)
    else:
        H, f = np.asarray(result), np.asarray(frequency)
    # ``loci`` (n_freq, n): precomputed characteristic loci, e.g. Harmony's <name>_loci.csv
    loci = characteristic_loci(H) if loci is None else np.asarray(loci)
    dist = np.abs(1.0 + loci)
    k_min, i_min = np.unravel_index(np.argmin(dist), dist.shape)

    gain_margin = None
    phase_margin = None
    crossings = []
    for i in range(loci.shape[1]):
        lam = loci[:, i]
        for k in range(len(lam) - 1):
            a, b = lam[k], lam[k + 1]
            # Phase crossover: Im changes sign while Re < 0.
            if not (a.imag == 0 and b.imag == 0) and (a.imag == 0 or (a.imag > 0) != (b.imag > 0)):
                t = a.imag / (a.imag - b.imag) if a.imag != b.imag else 0.0
                re = a.real + t * (b.real - a.real)
                if re < -1e-9:
                    fx = f[k] + t * (f[k + 1] - f[k])
                    if re < -1.0:
                        crossings.append({"locus": i + 1, "frequency": float(fx), "real": float(re)})
                    gm = 1.0 / abs(re)
                    gain_margin = gm if gain_margin is None else min(gain_margin, gm)
            # Gain crossover: |λ| passes through 1.
            ma, mb = abs(a), abs(b)
            if (ma - 1.0) * (mb - 1.0) <= 0 and ma != mb:
                t = (1.0 - ma) / (mb - ma)
                z = a + t * (b - a)
                pm = 180.0 - abs(math.degrees(math.atan2(z.imag, z.real)))
                phase_margin = pm if phase_margin is None else min(phase_margin, pm)

    min_distance = float(dist[k_min, i_min])
    if crossings:
        verdict = "unstable"
        c = crossings[0]
        reason = f"locus {c['locus']} crosses the negative real axis at {c['real']:.3g} (left of -1) near {c['frequency']:.4g} Hz"
    elif min_distance < MARGINAL_DISTANCE or (phase_margin is not None and phase_margin < MARGINAL_PM_DEG) \
            or (gain_margin is not None and gain_margin < MARGINAL_GM):
        verdict = "marginal"
        reason = f"closest approach to -1 is {min_distance:.3g} at {f[k_min]:.4g} Hz"
    else:
        verdict = "stable"
        reason = f"no encirclement of -1; closest approach {min_distance:.3g} at {f[k_min]:.4g} Hz"
    screening = "Generalised Nyquist screening on the computed frequency grid; assumes a stable open loop."
    if nyquist:
        # Exact count from the C++ study (<name>_nyquist.json): closed-loop RHP poles decide.
        z = nyquist.get("closed_loop_rhp_poles")
        if nyquist.get("verdict") == "unstable":
            verdict = "unstable"
            reason = f"{z} closed-loop pole(s) in the right half plane (generalized Nyquist count)"
        elif nyquist.get("verdict") == "stable":
            if verdict == "unstable":   # the screening crossing was a false alarm
                verdict = "stable"
            reason = "no closed-loop RHP poles (generalized Nyquist count); " + reason
        elif nyquist.get("verdict") == "marginal":
            verdict, reason = "marginal", "closed-loop mode at s = 0 (generalized Nyquist count)"
        else:
            reason += "; exact count undetermined: " + "; ".join(nyquist.get("notes", []))
        screening = ("Exact generalized Nyquist count over the full contour (P = %s open-loop RHP poles, "
                     "N = %s encirclements) with margins on the computed grid."
                     % (nyquist.get("open_loop_rhp_poles"), nyquist.get("encirclements_closed_loop_det")))
    return {
        "verdict": verdict,
        "reason": reason,
        "min_distance": min_distance,
        "min_distance_frequency": float(f[k_min]),
        "gain_margin": gain_margin,
        "gain_margin_db": None if gain_margin is None else 20 * math.log10(gain_margin),
        "phase_margin_deg": phase_margin,
        "crossings": crossings,
        "loci": {f"{i + 1}": {"re": loci[:, i].real.tolist(), "im": loci[:, i].imag.tolist()}
                 for i in range(loci.shape[1])},
        "screening_note": screening,
        "nyquist": nyquist,
    }


def growth_rate(t, x, f_low: float, f_high: float, t_from: float | None = None, periods: float = 5.0,
                rel_low: float = 1e-2, rel_high: float = 0.3) -> dict:
    """Growth rate of an oscillation in a time series, e.g. a closed-loop mode in a DQsym run.

    The series (uniform step) is cut into windows of ``periods`` periods of the band centre. In each
    window a quadratic trend (e.g. a 50 Hz waveform under a kHz mode) is removed and the amplitude in
    [f_low, f_high] is read from the spectrum (Hann window). A line is fitted to the log of these
    amplitudes: for a growing mode over the windows before the largest amplitude that lie between
    ``rel_low`` and ``rel_high`` of it (above the start noise, before saturation), for a decaying mode
    over the windows after it down to ``rel_low``. Non-finite samples end the series. Returns ``sigma``
    (1/s, > 0 grows), ``frequency_hz`` (zero crossings of the detrended windows used) and the window
    ``t0``, ``t1``.
    """
    t = np.asarray(t, dtype=float)
    x = np.asarray(x, dtype=float)
    if x.ndim == 1:
        x = x[:, None]
    bad = np.where(~np.isfinite(x).all(axis=1))[0]
    if len(bad):
        t, x = t[: bad[0]], x[: bad[0]]
    if t_from is not None:
        keep = t >= t_from
        t, x = t[keep], x[keep]
    dt = float(np.median(np.diff(t)))
    m = max(16, int(round(periods / (0.5 * (f_low + f_high)) / dt)))
    starts = range(0, len(x) - m + 1, m)
    tc, amp, freq = [], [], []
    hann = np.hanning(m)
    fr = np.fft.rfftfreq(m, dt)
    band = (fr >= f_low) & (fr <= f_high)
    tt = np.arange(m) * dt
    for s in starts:
        seg = x[s: s + m]
        seg = seg - np.polynomial.polynomial.polyval(tt, np.polynomial.polynomial.polyfit(tt, seg, 2)).T
        spec = np.abs(np.fft.rfft(seg * hann[:, None], axis=0))
        amp.append(np.sqrt((spec[band] ** 2).sum()) if band.any() else 0.0)
        zc = np.where(np.diff(np.sign(seg[:, 0])) != 0)[0]
        freq.append((len(zc) - 1) / (2.0 * (zc[-1] - zc[0]) * dt) if len(zc) > 2 else np.nan)
        tc.append(t[s] + 0.5 * m * dt)
    tc, amp, freq = np.array(tc), np.array(amp), np.array(freq)
    k = int(np.argmax(amp))
    top = amp[k]
    if k > 0 and amp[:k].min() < 0.5 * top:          # grows
        sel = np.arange(k + 1)
        sel = sel[(amp[sel] >= rel_low * top) & (amp[sel] <= rel_high * top)]
    else:                                             # decays
        after = np.arange(k, len(amp))
        low = np.where(amp[after] < rel_low * top)[0]
        sel = after[: low[0]] if len(low) else after
    if len(sel) < 3:
        sel = np.arange(len(amp))
    sigma, _ = np.polyfit(tc[sel], np.log(np.maximum(amp[sel], 1e-300)), 1)
    fz = freq[sel]
    f_hz = float(np.nanmedian(fz)) if np.isfinite(fz).any() else float("nan")
    return {"sigma": float(sigma), "frequency_hz": float(f_hz), "t0": float(tc[sel[0]]), "t1": float(tc[sel[-1]])}
