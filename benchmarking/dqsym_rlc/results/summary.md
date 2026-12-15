# DQsym RLC: Harmony C++ vs Python/NumPy vs Julia

Same discretised RLC matrices, inputs, $\Delta t=20\thinspace\mu\mathrm{s}$, 50 Hz and 25 001 steps as `example_DQsym_RLC`. Times are the stepping loop only (median of 5 runs for Python/Julia, one run for Harmony); process start-up and Julia compilation are excluded.

| Run | Wall time (s) |
|---|---:|
| Python/NumPy | 3.195 |
| Julia | 0.091 |
| Harmony (C++/Eigen) | 0.042 |

Harmony runs: harmony 0.31 s
