# One PV plant, two loop packs

Case data: the C++ example `pv_ydq_compare` (`src/examples/`), run by `benchmark.json`; both curves come from it, so
there is no external reference file.

Same 1 MW, 315 V, 50 Hz plant. One class, `PVplant`, constructed like MMC: a plant vector and a controller vector.

The plant is the PSCAD array, scheduled at `Pref` on the high-voltage side, with the current-loop voltage applied directly. Reported Y is the MMC frame. Zhao's loop pack is the PV-voltage boost, the DC-voltage loop, and no Q or decoupling. The PSCAD pack is the power boost, the DC-voltage loop, the Q loop and decoupling.

The block form needs $`L_2=0`$ and a control angle of zero; the state-space form also covers a grid inductor and a nonzero angle.

```bash
python -m harmony benchmark benchmarking/pv_ode     # runs Harmony --cpp pv_ydq_compare
```

![Zhao loops vs PSCAD loops](results/overlay_Y.svg)

![Block reduction vs state space](results/block_vs_state_space.svg)

Numbers: [results/summary.md](results/summary.md). The block-vs-state-space error
($`\sim 10^{-7}`$, with CSVs written at 15 digits) is the numerical difference between the two evaluations
(block reduction vs $`(sI-A)^{-1}`$ of the assembled state space), well below any model difference.

## Result

120 log-spaced points, 1 Hz to 1000 Hz. Both packs share the scheduled point:

```math
v_{pv} = 508.05\thinspace\mathrm{V}, \quad i_{pv} = 1987\thinspace\mathrm{A}.
```

The error is $`\lVert Y_a-Y_b\rVert_F/\lVert Y_b\rVert_F`$.

| Pair | Mean | Maximum |
|------|------|---------|
| PSCAD block vs state-space | $`1.8\times 10^{-7}`$ | $`3.1\times 10^{-7}`$ at 4.3 Hz |
| Zhao loops vs PSCAD | 0.13 | 0.21 at 352 Hz |

The block reduction and the state-space overlie. The remaining gap is the loop choice: voltage boost without Q or decoupling, against the power boost with both.
