# D1-D3: boundaries, passivity margin and eps0 (passivity_stability.py)

| Case | Model | boundary k (last stable - first unstable) | k at sigma = 0 | mode (Hz) | agrees with Nyquist count | f_ord / f_rot / delta f at k = 0.3991 (Hz) | k where delta f = 0 | eps0 at 50 -+ f_m |
|---|---|---|---:|---:|---|---|---:|---|
| D1 | A0 | 0.3991 - 0.4227 (stable -> unstable) | 0.421 | 28.6 | 25/25 | 49.1 / 28.0 / -21.1 | – | 0.053 / 0.055 |
| D1 | Yeff | 0.3991 - 0.4227 (stable -> unstable) | 0.418 | 28.6 | 25/25 | 49.1 / 27.9 / -21.2 | – | 0.053 / 0.055 |
| D1 | closed | 0.3991 - 0.4227 (stable -> unstable) | 0.422 | 28.6 | – | 49.1 / 28.0 / -21.1 | – | 0.053 / 0.055 |
| D2 | A0 | 0.3991 - 0.4227 (stable -> unstable) | 0.407 | 46.1 | 25/25 | 49.2 / 27.6 / -21.6 | – | 0.575 / 0.018 |
| D2 | Yeff | 0.3358 - 0.3557 (stable -> unstable) | 0.339 | 45.3 | 25/25 | 48.6 / 29.1 / -19.5 | – | 0.568 / 0.018 |
| D2 | closed | 0.3991 - 0.4227 (stable -> unstable) | 0.401 | 45.7 | – | 55.1 / 29.2 / -25.9 | – | 0.570 / 0.018 |
| D3 | A0 | 0.5024 - 0.5321 (stable -> unstable) | 0.505 | 29.9 | 24/25 (not at k 0.5024) | 48.1 / 24.1 / -23.9 | 0.202 | 1.020 / 0.036 |
| D3 | Yeff | 0.3557 - 0.3767 (stable -> unstable) | 0.361 | 45.2 | 23/25 (not at k 0.3767, 0.3991) | 48.8 / 27.3 / -21.5 | 0.203 | 1.173 / 0.025 |
| D3 | closed | 0.4743 - 0.5024 (stable -> unstable) | 0.498 | 29.8 | – | 48.0 / 27.3 / -20.7 | 0.203 | 1.049 / 0.036 |
