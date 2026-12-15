# PV plant: two loop packs, state-space vs block reduction

One `PVplant` (1 MW, 315 V, 50 Hz), two controller selections. `PV_ode` is the PSCAD loop pack from the state-space model, `PV_pscad` the same pack from the block reduction, `PV_zhao` Zhao's loop pack. All in the MMC frame. Produced by `Harmony --cpp pv_ydq_compare`.

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| block_vs_state_space | PSCAD loops, block reduction vs PSCAD loops, state space | 120 | $`1.79\times 10^{-7}`$ | $`3.13\times 10^{-7}`$ | 4.268 Hz |
| zhao_vs_pscad_loops | Zhao loops vs PSCAD loops | 120 | $`0.13`$ | $`0.207`$ | 351.7 Hz |

![block_vs_state_space](block_vs_state_space.svg)

![zhao_vs_pscad_loops](overlay_Y.svg)

Harmony runs: pv 0.42 s
