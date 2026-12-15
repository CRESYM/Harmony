# Unbalanced passive elements: Harmony vs PSCAD

Map check against the direct tone response: {'A0_vs_voltage_drive': 3.068803790078068e-13, 'Yeff_vs_current_drive': 3.2654557636297604e-15, 'Yeff_grounded_vs_current_drive': 0.3968016337444889, 'Yeff_vs_eq13_with_Ytilde0': 6.8381933163042594e-15}

| Case | Drive | Run | Points | A0 median / max | Y_eff median / max | Y_eff grounded median / max | Y_eff order 3 vs order 1, max |
|---|---|---|---:|---|---|---|---:|
| A | current | dt10us | 34 | 1.78e-01 / 2.84e+01 (8900) | 9.74e-03 / 3.66e-01 (10000) | 7.53e-02 / 2.11e+01 (10000) | 4.3e-15 |
| A | current | dt1us | 18 | 1.72e+00 / 3.26e+01 (8900) | 1.22e-03 / 3.56e-03 (10000) | 2.97e-01 / 3.28e+01 (10000) | 4.3e-15 |
| A' | voltage | dt1us | 12 | 3.49e-03 / 1.25e-01 (8900) | 5.65e-01 / 2.53e+01 (10000) | 4.81e-01 / 8.00e+02 (10000) | 4.3e-15 |
| C | current | dt10us | 39 | 3.22e-02 / 1.67e-01 (130) | 1.72e-06 / 1.72e-05 (130) | 1.85e-02 / 1.38e-01 (130) | 1.8e-16 |
| C | voltage | dt10us | 39 | 1.11e-06 / 1.67e-05 (130) | 3.22e-02 / 1.64e-01 (130) | 2.15e-02 / 6.62e-02 (130) | 1.8e-16 |
| C' | current | dt10us | 39 | 3.21e-03 / 2.78e-02 (48) | 4.87e-06 / 1.33e-04 (45) | 1.72e-03 / 1.47e-02 (48) | 1.0e-16 |
| C' | voltage | dt10us | 39 | 1.00e-06 / 1.82e-05 (130) | 3.20e-03 / 2.83e-02 (48) | 1.49e-03 / 1.35e-02 (48) | 1.0e-16 |
| B 50 km | current | dt10us | 44 | 9.23e-02 / 4.59e-01 (1477) | 1.58e-03 / 1.55e-02 (1488) | 8.56e-02 / 1.14e+00 (1500) | 1.6e-16 |
| B 150 km | current | dt10us | 84 | 2.07e-01 / 1.63e+00 (1038) | 1.94e-03 / 1.36e-02 (2496) | 2.34e-01 / 1.98e+00 (1038) | 2.1e-16 |
| B 250 km | current | dt10us | 105 | 1.32e-01 / 8.08e-01 (631.5) | 1.19e-03 / 8.60e-03 (631.5) | 1.30e-01 / 9.23e-01 (1143) | 2.1e-16 |
| B 250 km | voltage | dt10us | 105 | 9.67e-04 / 1.18e-02 (1143) | 1.26e-01 / 1.25e+00 (631.5) | 2.97e-02 / 4.46e-01 (910.5) | 2.1e-16 |

## Rotated passivity

- c: rho0_crossings_Hz [33.82246013502247], rhoeff_crossings_Hz [39.26190887909307], rhoeff_grounded_crossings_Hz [31.061547140912634, 33.82218555304756, 38.154459053779156], closed_form_max_diff {'rho0': 4.163336342344337e-17, 'rhoeff': 4.683753385137379e-17, 'rhoeff_grounded': 4.597017211338539e-17}, fTH_PP_Hz [83.80000000000048], fTH_tilde_Hz [89.20000000000056], fTH_tilde_grounded_Hz [81.00000000000044, 88.10000000000053], fc_A0_Hz 33.80000000000048, fc_Yeff_Hz 39.20000000000056, fc_Yeff_grounded_Hz 31.00000000000044
- cr: rho0_crossings_Hz [42.44438436300499], rhoeff_crossings_Hz [42.819237728980035], rhoeff_grounded_crossings_Hz [42.444391945961634], closed_form_max_diff {'rho0': 2.0469737016526324e-16, 'rhoeff': 1.3097162243624894e-16, 'rhoeff_grounded': 1.1362438767648086e-16}, fTH_PP_Hz [92.4000000000006], fTH_tilde_Hz [92.80000000000061], fTH_tilde_grounded_Hz [92.4000000000006], fc_A0_Hz 42.4000000000006, fc_Yeff_Hz 42.80000000000061, fc_Yeff_grounded_Hz 42.4000000000006
- measured c dt10us: rho crossings [39.26458511101085]
- measured c_v dt10us: rho crossings [33.82258610064391]
- measured cr dt10us: rho crossings [42.74370010551817]
- measured cr_v dt10us: rho crossings [42.45001561605248]

## Line constants at 50 Hz (per km)

- R1_ohm: Harmony 0.03253767999357185, PSCAD 0.032538, rel. diff 9.83e-06
- L1_mH: Harmony 1.0186592327018331, PSCAD 1.01866, rel. diff 7.53e-07
- C1_nF: Harmony 11.747590405048438, PSCAD 11.748, rel. diff 3.49e-05
- R0_ohm: Harmony 0.2565450962033732, PSCAD 0.25655, rel. diff 1.91e-05
- L0_mH: Harmony 3.0006826179440957, PSCAD 3.00068, rel. diff 8.72e-07
- C0_nF: Harmony 8.021847338307907, PSCAD 8.022, rel. diff 1.90e-05
- Z21_ohm: Harmony [np.float64(-0.0005882379534815924), np.float64(-0.024885750491964842)], PSCAD [-0.000588, -0.024886], rel. diff 1.39e-05
- Z12_ohm: Harmony [np.float64(-0.000367731170367128), np.float64(-0.02467267316400653)], PSCAD [-0.000368, -0.024673], rel. diff 1.72e-05

Negative-frequency check |Y(-F) - conj Y(F)|/|Y(F)|: {'A_R': 0.0, 'A_L': 1.1762404656504737e-15, 'A_C': 1.1336888464655832e-15, 'C_R': 0.0, 'C_L': 1.1960315166842586e-15, 'C_Csh': 1.1739205715293743e-15, 'CR_Csh': 1.1696977953603464e-15, 'CR_Lsr': 1.2090671536721963e-15, 'ohl50': 3.412859741164571e-14, 'ohl150': 1.8730877109263387e-13, 'ohl250': 2.7243740610712845e-13}

## Case B: Z_short vs PSCAD harmonic impedance solution

- b50: median 6.74e-05, max 1.70e-03 at 1490 Hz
- b150: median 1.39e-04, max 2.28e-03 at 2486 Hz
- b250: median 1.70e-04, max 2.04e-03 at 2087 Hz
