# Chapter 8 — Certificates

[← Analysis workflows](07-analysis-workflows.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Examples catalog →](09-examples-catalog.md)

Decentralized **passivity / phase / geometric** device certificates on top of Harmony’s `Y(jω)` and `H = Y Z_eq` pipelines.

Narrative overview: [Chapter 7 § 7.10](07-analysis-workflows.md#710-device-certificates). Docs map: [`../README.md`](../README.md).

---

## 8.1 Workflows

| # | API | Purpose |
|---|-----|---------|
| 1 | `evaluateDeviceGate` | Local allow/block before interconnect |
| 2 | `PnPCertificateLibrary` | Catalog of gate results (JSON/CSV) |
| 3 | `certifyOperatingRegion` | (P,Q) region / post-OPF setpoint check |
| 4 | `tuneGfmDroops` | GFM droop search to restore certificates |
| 5 | `compareLocalVsSystem` | Local Y vs system `Her(I+H)` benchmark |

Paper-style ImPlot figures: `plot_certificate_*` in `Stability_certificate.h`.

---

## 8.2 Geometric metrics

Implemented in `Geometric_certificates.h` and always filled into each `CertificateSweep`:

| Metric | Meaning | Spec flag |
|--------|---------|-----------|
| Excess / shortage passivity | `ν = λ_min(Her Y)`, shortage `max(0,-ν)` | `require_passivity` + `passivity_eps` |
| Eigenphase (heuristic) | `max \|arg λ(Y)\|` | `require_phase` |
| **Numerical-range phase** | upper bound of `max \|arg z\|` for `z ∈ W(Y)` (outer polygon of `nr_theta` support lines; 180° if W reaches the negative real axis) | `require_nr_phase` |
| **0 ∉ W(Y)** | support-function zero margin (sampled directions: a lower bound) | `require_nr_zero_outside` |
| **Small-gain** | `σ_max(Y) ≤ gain_limit` | `require_small_gain` |
| **DW-lite** | 0∉W and NR phase OK (local shell screen) | `require_dw` |
| **Sector / loop-shift** | passivity of `(Y-αI)(βI-Y)^{-1}` | `require_sector` |

Plots: `plot_certificate_numerical_range`, `plot_certificate_dw_shell` (xz projection of sampled DW shell), `plot_certificate_geometric_sweep`.

---

## 8.3 Run the demo

```bash
Harmony --cpp certificate_figures
Harmony --cpp certificate_figures --no-plot
```

Also available from **HarmonyUI** (Launcher → C++ examples).

---

## 8.4 Unit tests

Build `testharmony` from the repository `build/` tree, then:

```bash
testharmony.exe --gtest_filter=GeometricCertificates*
testharmony.exe --gtest_filter=CertificateMetrics*:CertificateWorkflows*:GeometricCertificates*
```

| GTest | Covers |
|-------|--------|
| `GeometricCertificates.*` | NR, DW-lite, small-gain, sector |
| `CertificateMetrics.*` | Classical passivity / shifted |
| `CertificateWorkflows.*` | Device gate + PnP + sweep vectors, non-finite Y blocks |
| `CertificateConvention.*` | Load convention of converter Y, passive Y unchanged, AC dq block only of a converter |

End-to-end demo case: `certificate_figures`. The device is the grid-forming CIGRE B4 MMC of [`pscad_mmc_gfm`](../../benchmarking/PSCAD/pscad_mmc_gfm/README.md), case G4, taken as it is (G4 has no open-loop RHP pole at fixed terminal voltage; G1–G3 have a 12.7 Hz pair on the GFM angle). The grid is a stiff source (0.1 Ω per phase). Expected outcome:

- Device gate: BLOCK (ν ≈ −0.105, eigenphase ≈ 147°).
- PnP library: the MMC is blocked and the passive line is allowed.
- (P,Q) region: no set-point is certified.
- Droop tuning: no certified pair in the search grid (the larger P droops add RHP poles).
- Local vs system: local FAIL, but `Her(I+H)` > 0 (≈ 0.98) with no open-loop RHP pole, so the system test PASSes. The local passivity test is conservative for this grid.

Outputs in the output folder (`files/` by default, `--output-dir`): device/system sweeps, operating region CSV, PnP library JSON, tuning before/after.

---

## 8.5 Spec

`CertificateSpec` controls frequency grid, AC dq block, phase limit, passivity ε, shifted passivity δ, gain limit, sector `[α,β]`, and which gates are enforced.

Conditions of every device certificate (`sweepDeviceCertificate`, used by all five workflows):

- **Load convention.** The metrics are evaluated on the current *into* the device per terminal voltage. `compute_y_parameters` gives the AC rows of a converter (`[dc, d, q]`) and the whole Y of a plant or generator in generator convention; `loadConventionAdmittance` negates those rows, the same rule as the device stamps of the stability study. Passive elements are used as they are. `ac_dq_block` takes the 2×2 AC block of a converter only; other elements are used whole.
- **Band.** A certificate holds only on `[f_min_Hz, f_max_Hz]`; a mode outside it (e.g. a delay or current-loop resonance above 1 kHz with the default band) is not seen. The JSON study prints a `[WARN]` with the band and writes `band_Hz` into `certificates.json`.
- **Between grid points.** Each sampled local extremum of ν (and of every other required metric) is refined by a golden-section search in log f; the worst values include these points (`refined_points` in the JSON), so they can be lower than every row of `<id>_certificate.csv`.
- **Open-loop poles.** A device with RHP eigenvalues of its state matrix is not passive and is blocked whatever the metrics. The system test `Her(I+H) > 0` means no encirclement, so the closed loop has as many RHP poles as the open loop: it passes only if no device of the network has an RHP pole (`open_loop_rhp_poles` in the JSON).
- **Non-finite Y** at any point blocks the device (note in the JSON); it is never skipped.
- Tolerances are relative to the largest `σ_max` of the sweep (unit independent).

---

## 8.6 Honesty / scope

- Device checks are **sufficient local screens**, not a replacement for full eigenvalue / Nyquist studies.
- GFM MMCs often **fail** strict passivity; NR phase / shortage maps make that visible vs `H`.
- DW support here is a **sampled shell + NR projection** (DW-lite). It is **not** a full projected-shell interconnection theorem between converter and network DW shells.
- Full SRG composition and dynamic multipliers are still future work.

---

## Related documentation

- [Docs index](../README.md)
- [Chapter 7 — Analysis workflows](07-analysis-workflows.md)
- [`../running-harmony.md`](../running-harmony.md) — how to launch `certificate_figures`
- [Chapter 9 — Examples catalog](09-examples-catalog.md)
- [`../installation.md`](../installation.md) · [`../developer-guide.md`](../developer-guide.md) · [`../doxygen/README.md`](../doxygen/README.md)

[← Analysis workflows](07-analysis-workflows.md) | [Manual index](README.md) | [Docs map](../README.md) | [Next: Examples catalog →](09-examples-catalog.md)
