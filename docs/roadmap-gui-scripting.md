# Roadmap — web GUI, scripting and related features

Open work only. Effort is a rough estimate for one developer. Remove an item when it is done.

## Priority order (21 Nov 2026)

1. PSCAD verification plan (below) — about 2–3 overnight batches. Lines and
   cables (`pscad_lines`), the MMC station (`pscad_mmc_gfl`, `pscad_mmc_gfm`), the point-to-point link
   (`pscad_hvdc_p2p`), the four-terminal grid (`pscad_hvdc_grid`, D1–D4), the type-3 turbine (`pscad_wt3`:
   T1, T1a, T1b, T2, shaft and machine side), the PV plant at five more operating points (`pscad_pv`, V1–V5)
   and the unbalanced cases (`pscad_unbalanced`) are done.
2. DQsym: RES park terminal voltage.

## Open items

Effort covers the full path of an existing component: nonlinear model, linearized admittance, time-domain
integration, OPF representation, JSON, catalogue and GUI entry, C++ twin, tests and manual text. A comparison
with a PSCAD model adds about 2–4 days per model.

### Validation: PSCAD verification plan
Overnight batches of DLIA scans (PSCAD 5.1 Professional), run unattended by Claude Code in the
`harmony-verification` folder; each group becomes a `benchmarking/PSCAD/pscad_<element>` folder (`"transform": "dlia"`),
named category first, underscore, then the element: `pscad_lines`, `pscad_wt3`, `pscad_2lc_gfl`,
`pscad_2lc_gfm`, `pscad_mmc_gfl`, `pscad_mmc_gfm`, `pscad_hvdc_p2p`, `pscad_hvdc_grid`, `pscad_unbalanced`. Only
modifications, results and JSON are committed, never the MHI or EPRI `.pscx` files. The limit is building PSCAD models
whose controls match Harmony (about half to one day per converter type), so build the next night's models
during the day. The first night of a group usually needs a second night for repeats and unsettled points.
Injection amplitude for every scan: 0.003 pu at 5 Hz and below, 0.03 pu above (Project doc
`harmony-scan-amplitude-rule.md`); the existing MMC and link scans are being rescanned below 5 Hz with it.

| Order | Group | Nights | Scans and checks |
|---:|---|---:|---|
| 9 | System checks in the time domain | 2–3 | Maximum GFL share, PSS tuning: one long simulation per prediction. |
| | **Total** | **≈ 2–3** | |

### Time-domain follow-ups from the HVDC benchmarks
- [ ] DCS2 D2: confirm the narrow features of the DC voltage transfer (B3 mode at 150 Hz in Harmony, DC-network
  resonances at 624 and 972 Hz) with extra PSCAD points at 145–155, 550–700 and 900–1100 Hz — one short run.

### Future (not planned now)
- Generator saturation — ~3–5 days. Changes the machine equations and the equilibrium solve, so the existing
  generator tests must be re-established. Needed when the stability-boundary paper starts (maximum GFL share,
  PSS tuning); reference: a PSCAD scan with saturation on.
- Induction machine — ~1–1.5 weeks. New rotating machine: equilibrium with slip, linearization, time domain,
  OPF as a load. Needed when motor loads enter system studies (load dynamics, data centre or industrial cases).

### Publications
Base: the Harmony software paper (accepted Nov 2026).
- [ ] "Stability Assessment of Unbalanced AC/DC Grids: When Is the Balanced Model Enough?" — TPWRD regular paper.
  Unbalanced admittance model, rotated passivity, Schur-complement tiered framework (DW-shell Tier 0), Harmony
  bipolar implementation, pole-outage EMT case. Planned.
- [ ] Harmony bipolar implementation — CIGRE, companion to the TPWRD paper above. Planned.
- [ ] Certificate ladder: local certificates vs H = Y·Zeq, with time-domain and harmonic checks — TPWRS or TPWRD.
  Planned.
- [ ] Exact whole-network stability verdict: nodal-determinant count, characteristic loci, mode shape, IEEE 118 —
  TPWRS or TPEL. Separate paper or the top rung of the certificate ladder.
- [ ] OPF-consistent stability boundaries: maximum GFL share, SCR, PSS tuning — TSTE or IET RPG (PES GM/PSCC
  first). Needs a generic GFM for PV and wind plants.
- [ ] Stability-constrained (passivity) bipolar AC/DC OPF — TPWRS. Idea stage.
- [ ] Damping and mode shape from impedance data — TPWRS Letters or PE Letters. After a literature check.
- [ ] Harmony v2 — version update of the software paper, in 2–3 years.

---

Related: [Manual Ch. 13 — Scripting](manual/13-scripting.md) · [Ch. 14 — Web GUI](manual/14-web-gui.md) · [docs index](README.md)
