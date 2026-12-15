# Case E4: PSCAD vs DQsym at the stability boundaries

| Candidate | k | PSCAD verdict | PSCAD sigma (1/s) | PSCAD f (Hz) | DQsym verdict | DQsym sigma (1/s) | DQsym f (Hz) | PSCAD PLL-frame sigma / stored | Q after step PSCAD / DQsym (MVAr) | Q ripple p-p PSCAD / DQsym (MVAr) |
|---|---:|---|---:|---:|---|---:|---:|---:|---:|---:|
| $k_s = 0.3$, Yd | 0.4024 | stable | -0.167 | 46 | unstable | +0.081 | 46 | -0.155 / -0.155 | 16.01 / 16.03 | 122 / 123 |
| $k_s = 0.3$, Yd | 0.42 | unstable | +0.311 | 46 | unstable | +0.493 | 46 | +0.324 / +0.324 | 16.03 / 15.96 | 123 / 132 |
| $k_s = 0.4$, YNd | 0.4787 | stable | -0.527 | 30 | stable | -0.871 | 30 | -0.528 / -0.528 | 15.99 / 16.01 | 160 / 154 |
| $k_s = 0.4$, YNd | 0.5 | unstable | +0.582 | 30 | unstable | +0.264 | 30 | +0.575 / +0.575 | 16.00 / 15.75 | 166 / 177 |

DQsym over the PLL gain (same run, same rule):

| Candidate | k | verdict | sigma (1/s) | f (Hz) |
|---|---:|---|---:|---:|
| $k_s = 0.3$, Yd | 0.36 | stable | -0.894 | 46 |
| $k_s = 0.3$, Yd | 0.38 | stable | -0.464 | 46 |
| $k_s = 0.3$, Yd | 0.39 | stable | -0.225 | 46 |
| $k_s = 0.3$, Yd | 0.4024 | unstable | +0.081 | 46 |
| $k_s = 0.3$, Yd | 0.41 | unstable | +0.257 | 46 |
| $k_s = 0.3$, Yd | 0.42 | unstable | +0.493 | 46 |
| $k_s = 0.4$, YNd | 0.45 | stable | -2.267 | 29 |
| $k_s = 0.4$, YNd | 0.47 | stable | -1.348 | 30 |
| $k_s = 0.4$, YNd | 0.4787 | stable | -0.871 | 30 |
| $k_s = 0.4$, YNd | 0.49 | stable | -0.276 | 30 |
| $k_s = 0.4$, YNd | 0.5 | unstable | +0.264 | 30 |
| $k_s = 0.4$, YNd | 0.51 | unstable | +0.851 | 30 |
