# Three-phase real transformers: native connections vs transformed Y-Y

Harmony's native Y-Δ, Δ-Y and Δ-Δ real-transformer models against the Y-Y model mapped with the connection matrices of the TPWRD paper ($`Y=L\thinspace Y_{YY}R`$, $`T_v`$ and $`M`$ below), as in the MATLAB/Simulink scripts of each folder. Data: $`R_p=4.3218\thinspace\Omega`$, $`R_s=0.7938\thinspace\Omega`$, $`L_s=84.2\thinspace\mathrm{mH}`$, $`a=2`$. The Y-Y sweep is also exported as `*/T3.csv` for the Simulink comparison (needs MATLAB).

| Comparison | Model vs reference | Points | Mean | Max | at |
|---|---|---:|---:|---:|---:|
| delta_y | native $`\Delta`$-Y vs $`L\thinspace Y_{YY}\thinspace R`$ | 1000 | $`5.08\times 10^{-16}`$ | $`1.84\times 10^{-15}`$ | 511.3 Hz |
| y_delta | native Y-$`\Delta`$ vs $`L\thinspace Y_{YY}\thinspace R`$ | 1000 | $`1.48\times 10^{-15}`$ | $`5.72\times 10^{-15}`$ | 1197 Hz |
| delta_delta | native $`\Delta`$-$`\Delta`$ vs $`L\thinspace Y_{YY}\thinspace R`$ | 1000 | $`1.63\times 10^{-15}`$ | $`5.76\times 10^{-15}`$ | 1197 Hz |

![delta_y](delta_y_overlay.svg)

![y_delta](y_delta_overlay.svg)

![delta_delta](delta_delta_overlay.svg)

Harmony runs: tr 0.49 s
