# AC/DC optimal power flow: Harmony against PowerModelsACDC and PyFlow ACDC

Generation cost in $/h.

## Same model, same relaxation

| Case | Harmony, relaxation | PowerModelsACDC, same model, relaxation | Difference | Largest converter P difference (MW) | Largest DC voltage difference (pu) |
|---|---:|---:|---:|---:|---:|
| case24_3zones_acdc | 150088.4397 | 150088.4063 | +2.2e-07 | 0.0002 | 0.000000 |
| case2869pegase | 133880.0253 | 133879.0940 | +7.0e-06 |  |  |
| case300 | 718654.3770 | 718654.2909 | +1.2e-07 |  |  |
| case39_acdc | 41961.8356 | 41961.8323 | +7.8e-08 | 186.6718 | 0.004489 |
| case5_acdc | 183.7632 | 183.7632 | +9.2e-09 | 0.0002 | 0.000000 |
| case9 | 5296.6661 | 5296.6661 | +6.8e-10 |  |  |
| case9_acdc | 5357.7707 | 5357.7705 | +3.8e-08 | 0.0014 | 0.000000 |

## Relaxation against the exact problem (same model)

| Case | Harmony, relaxation | Harmony, AC power flow at the dispatch | Harmony, exact AC OPF | PowerModelsACDC, same model, exact | Difference of the exact optima | Relaxation gap | Loop-closure error (deg) |
|---|---:|---:|---:|---:|---:|---:|---:|
| case24_3zones_acdc | 150088.44 | 150143.09 (1 generator, 1 voltage limit(s) exceeded) | 150159.11 | 150159.08 | +2.3e-07 | -4.7e-04 | 3.37 |
| case2869pegase | 133880.03 | 133974.40 (5 thermal, 111 voltage limit(s) exceeded) | 133999.29 | 133999.29 | +2.7e-08 | -9.0e-04 | 12.35 |
| case300 | 718654.38 | 719737.69 (1 generator, 12 voltage limit(s) exceeded) | 719725.19 | 719725.10 | +1.2e-07 | -1.5e-03 | 14.83 |
| case39_acdc | 41961.84 | 41966.15 (1 generator, 9 voltage limit(s) exceeded) | 41968.90 | 41968.89 | +7.4e-08 | -1.7e-04 | 2.77 |
| case5_acdc | 183.76 | 183.35 (1 thermal limit(s) exceeded) | 194.14 | 194.14 | +6.1e-08 | -5.3e-02 | 3.72 |
| case9 | 5296.67 | 5296.48 (2 voltage limit(s) exceeded) | 5296.69 | 5296.69 | +3.3e-10 | -3.8e-06 | 0.30 |
| case9_acdc | 5357.77 | 5357.63 (2 voltage limit(s) exceeded) | 5357.85 | 5357.85 | +3.8e-08 | -1.4e-05 | 0.54 |

## Converter station model and limits (exact problem)

| Case | PowerModelsACDC, file | PyFlow ACDC, file | PowerModelsACDC, series | PyFlow ACDC, series | PowerModelsACDC, Harmony model | Harmony, exact AC OPF | Harmony against the file |
|---|---:|---:|---:|---:|---:|---:|---:|
| case24_3zones_acdc | 150228.15 | 150154.53 | 149559.42 | 149589.41 | 150159.08 | 150159.11 | -4.6e-04 |
| case2869pegase | 133999.29 | 133999.25 |  |  |  | 133999.29 | +2.7e-08 |
| case300 | 719725.10 | 719725.10 |  |  |  | 719725.19 | +1.2e-07 |
| case39_acdc | 41968.88 | 42000.21 | 41804.21 | 41848.50 | 41968.89 | 41968.90 | +3.1e-07 |
| case5_acdc | 194.14 | 194.00 | 187.21 | 187.54 | 194.14 | 194.14 | +1.1e-07 |
| case9 | 5296.69 | 5296.69 |  |  |  | 5296.69 | +3.3e-10 |
| case9_acdc | 5358.06 | 5353.67 | 5272.88 | 5272.03 | 5357.85 | 5357.85 | -4.0e-05 |
