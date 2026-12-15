# DQsym RLC: Harmony vs Python/NumPy vs Julia

Case data: the C++ example `example_DQsym_RLC` and its two twins in this folder (same matrices and inputs).

The Python (`dqsym_rlc_python.py`) and Julia (`dqsym_rlc_julia.jl`) twins use the same matrices, inputs,
time step ($`2\times10^{-5}`$ s), frequency (50 Hz) and 25 001 steps as Harmony's `example_DQsym_RLC`.

```bash
python -m harmony benchmark benchmarking/dqsym_rlc      # Julia is used when `julia` is on PATH
```

Stepping-loop time only (median of 5 runs for Python/Julia, one run for Harmony; start-up and Julia compilation excluded), 6 Dec 2026, Windows, 12 logical cores, idle machine:

| Implementation | Time (s) |
|---|---:|
| Harmony (C++/Eigen) | 0.042 |
| Julia | 0.091 |
| Python/NumPy | 3.195 |

![timings](results/timings.svg)
