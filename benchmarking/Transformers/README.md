# Three-phase real transformers

Data of the TPWRD paper (Lekić et al., 2026, doi:10.1109/TPWRD.2026.3718749):
$`R_p=4.3218\thinspace\Omega`$, $`L_p=0`$, $`R_s=0.7938\thinspace\Omega`$, $`L_s=84.2\thinspace\mathrm{mH}`$, $`a=2`$, no magnetising branch.

## Harmony check (no MATLAB needed)

```bash
python -m harmony benchmark benchmarking/Transformers      # PYTHONPATH=bindings/python
```

Runs `src/examples/json/transformer.json` (the four real-transformer connections, 10 Hz–10 kHz, 1000 points)
and compares the native Y-Δ, Δ-Y and Δ-Δ models with the Y-Y model mapped by the connection matrices of the
paper, $`Y = L\thinspace Y_{YY}\thinspace R`$ with $`T_v`$ and $`M`$ as in the MATLAB scripts:

| Connection | $`L`$ | $`R`$ | Mean | Max |
|---|---|---|---:|---:|
| Δ-Y | $`\mathrm{diag}(M, I_3)`$ | $`\mathrm{diag}(T_v, I_3)`$ | 5.08e-16 | 1.84e-15 |
| Y-Δ | $`\mathrm{diag}(I_3, M)`$ | $`\mathrm{diag}(I_3, T_v)`$ | 1.48e-15 | 5.72e-15 |
| Δ-Δ | $`\mathrm{diag}(M, M)`$ | $`\mathrm{diag}(T_v, T_v)`$ | 1.63e-15 | 5.76e-15 |

The residual ($`\sim 10^{-15}`$) is double-precision round-off: the native connections and the transformed Y-Y model are the same equations (CSVs written with 15 digits).

![Δ-Y](results/delta_y_overlay.svg)

The run also writes the Y-Y sweep to `YY/YY/T3.csv`, `YD/T3.csv`, `DY/T3.csv` and `DD/T3.csv`. The Simulink
models of the paper and their MATLAB scripts, which compare against these files, are not part of this repository.

## More figures

**Δ-Δ**

![delta_delta_overlay](results/delta_delta_overlay.svg)

**Y-Δ**

![y_delta_overlay](results/y_delta_overlay.svg)
