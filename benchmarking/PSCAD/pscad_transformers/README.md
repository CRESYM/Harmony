# Transformers: Harmony versus PSCAD

Test cases for the two-winding transformer models of Harmony against PSCAD: the real (T-circuit) model in
its four winding connections, the classic (coupled-inductor) model, and the phase shifter of the real model.
`data/<case>/setup.json` holds, per case, the circuit, the element data, the measurements and the PSCAD run
as it was made (PSCAD 5.1.0, 10 µs); [`data/pscad_runs.md`](data/pscad_runs.md) is the step-by-step sheet of
the PSCAD runs.

| Case | Harmony id | Type | Connection | Voltages | Load |
|---|---|---|---|---|---|
| TYY | `TYY` | `transformer_yy_real` | YNyn | 400 / 220 kV | 60.5 Ω + 50 mH |
| TYD | `TYD` | `transformer_yd_real` | YNd, secondary lags by 30° | 400 / 220 kV | 60.5 Ω + 50 mH |
| TDY | `TDY` | `transformer_dy_real` | Dyn, secondary leads by 30° | 400 / 220 kV | 60.5 Ω + 50 mH |
| TDD | `TDD` | `transformer_dd_real` | Dd | 400 / 220 kV | 60.5 Ω + 50 mH |
| TYY | `TCL` | `transformer_yy` (classic) | YNyn, same PSCAD case as TYY | 400 / 220 kV | 60.5 Ω + 50 mH |
| TPS0 | `TPS0` | `transformer_yy_real`, `phase_shift` 0 | winding bank, 0° | 400 / 400 kV | 200 Ω + 150 mH, bypass |
| TPS20 | `TPS20` | `transformer_yy_real`, `phase_shift` +20° | winding bank, secondary lags by 20° | 400 / 400 kV | 200 Ω + 150 mH, bypass |
| TPSM20 | `TPSM20` | `transformer_yy_real`, `phase_shift` −20° | winding bank, secondary leads by 20° | 400 / 400 kV | 200 Ω + 150 mH, bypass |

Common data: 800 MVA, 50 Hz, 0.006 + j0.18 pu split equally between the windings (400/220 kV: primary
0.6 Ω + 57.296 mH, secondary 0.1815 Ω + 17.332 mH). TYY to TDD and TCL carry a magnetizing branch (1 %
magnetizing current, 63.66 H at the primary; no core loss in PSCAD, 2·10⁷ Ω in Harmony). The phase-shifter
cases have no magnetizing branch and ratio 1 (0.6 Ω + 57.296 mH on each side). All star points are grounded
solidly. `harmony/transformers.json` holds every transformer, the loads and the bypass branch as components
with a `y_matrix` sweep each.

## Circuit

An ideal 400 kV source at the primary terminal, the transformer, and a star-grounded series R-L load at the
secondary terminal. The phase-shifter cases add a series R-L branch per phase (2 Ω + 100 mH) from the primary
terminal to the secondary terminal, in parallel with the transformer. A load alone hides the shift from the
primary terminal (the admittance seen at the primary does not depend on the angle); the loop through the bypass
makes it depend on the angle and on its sign.

PSCAD elements:

- TYY, TYD, TDY, TDD: the master-library three-phase two-winding transformer (three single-phase units, no
  saturation, not ideal, 0.18 pu leakage, 0.006 pu copper loss, 1 % magnetizing current, no tap). For TYD and
  TDY the delta is set so that the phase shift is the one of the table (Harmony: primary leads by 30° for
  Y-delta, secondary leads by 30° for delta-Y); the setting used is recorded in `setup.json`.
- TPS0, TPS20, TPSM20: nine single-phase two-winding units, close to ideal (no magnetizing branch, 10⁻⁴ pu
  leakage). The three units of a leg have their primaries in parallel across that leg's voltage; each secondary
  phase is the series connection of one unit of every leg, with the turns of `setup.json`
  (+20°: own leg 0.959795, next leg 0.217568, previous leg −0.177363, a negative sign being reversed polarity;
  −20°: next and previous swapped; 0°: the own-leg unit alone, ratio 1). The series impedances are external R-L elements on
  both sides. This bank is the winding matrix of the Harmony model, a rotation of the phase quantities by the
  angle about the zero-sequence axis: positive sequence shifted by the angle, negative sequence by the opposite
  angle, zero sequence not shifted.

## Measurements

| Measurement | PSCAD | File to export into `data/<case>/` | Cases |
|---|---|---|---|
| dq admittance at the primary | DLIA scan block between source and transformer, fixed frame θ = 2π·50·t (no PLL), series voltage injection of 3 %, d run and q run, 10 µs | `pscad_Ydq.csv`: `f, Ydd, Ydq, Yqd, Yqq`, each `re+1i*(im)`, in S | all (28 frequencies 1 Hz to 1 kHz; TPSM20: 6) |
| dq admittance at the secondary | the same scan block between the secondary terminal and the load, looking into the transformer (source of 1 µΩ at the primary, bypass connected); current positive into the secondary | `pscad_Ydq_secondary.csv`, same format | all (28 frequencies; TPSM20: 6) |
| phase impedance matrix at the primary | harmonic impedance solution (`master:phasorimp`), source removed, load connected, phase impedances in Ω, 1 Hz to 5 kHz | `pscad_Z_abc.csv`: `f`, then the 3 × 3 matrix row by row | TYY, TYD, TPS0, TPS20, TPSM20 |
| 50 Hz phasors, balanced source | Fourier at 50 Hz in steady state: primary and secondary phase voltages and currents, peak values, angle against the phase-a source voltage | `phasors.json`, run `balanced` | all |
| 50 Hz phasors, single-phase source | as above with phases b and c of the source at 0 V | `phasors.json`, run `single_phase` | all |

A delta primary carries no zero-sequence current, so TDY and TDD have no phase impedance matrix. The
single-phase source excites the positive, negative and zero sequence together: it is the run that separates the
winding connections and the three sequence behaviors of the phase shifter. Currents are positive from the
source into the transformer and from the transformer into the load.

## Harmony

    python benchmarking/PSCAD/pscad_transformers/compare_transformers.py

runs `harmony/transformers.json` and connects the admittances as in PSCAD: Y_in = Y₁₁ − Y₁₂ (Y₂₂ + Y_load)⁻¹ Y₂₁
at the primary (with the bypass added to the transformer matrix for the phase-shifter cases), the dq admittance
as the Park transform of Y_in(f − 50 Hz) and Y_in(f + 50 Hz), Z_abc = Y_in⁻¹ and the 50 Hz phasors. The scan at
the secondary is the same with Y_sec = Y₂₂ − Y₂₁ (Y₁₁ + Y_source)⁻¹ Y₁₂. It writes
`results/harmony_<case>_Ydq.csv`, `_Ydq_secondary.csv`, `_Zabc.csv` and `_phasors.json` and, for every PSCAD file present, the relative
error to `results/summary.md` (‖ΔY‖_F / ‖Y_PSCAD‖_F per frequency; phasors: largest difference over the largest
PSCAD phasor of the quantity). Nothing is fitted.

Harmony values at 50 Hz (peak, angle against the phase-a source voltage; kV, kA):

| Harmony id | Balanced: V_s,a | Balanced: I_p,a | Single-phase: V_s,a / V_s,b / V_s,c |
|---|---:|---:|---|
| TYY, TCL | 168.89 ∠ −9.0° | 1.49 ∠ −24.2° | 168.89 ∠ −9.0° / 0 / 0 |
| TYD | 168.89 ∠ −39.0° | 1.49 ∠ −24.2° | 97.51 ∠ −9.0° / 97.51 ∠ 171.0° / 0 |
| TDY | 168.89 ∠ 21.0° | 1.49 ∠ −24.2° | 97.51 ∠ −9.0° / 0 / 97.51 ∠ 171.0° |
| TDD | 168.89 ∠ −9.0° | 1.49 ∠ −24.2° | 112.60 ∠ −9.0° / 56.30 ∠ 171.0° / 56.30 ∠ 171.0° |
| TPS0 | 318.42 ∠ −4.4° | 1.55 ∠ −17.7° | 318.42 ∠ −4.4° / 0 / 0 |
| TPS20 | 312.77 ∠ −13.7° | 1.79 ∠ −35.4° | 312.45 ∠ −4.4° / 26.34 ∠ 174.7° / 32.31 ∠ −5.3° |
| TPSM20 | 314.44 ∠ 4.9° | 1.79 ∠ −35.4° | 312.45 ∠ −4.4° / 32.31 ∠ −5.3° / 26.34 ∠ 174.7° |

## Results

Relative error of Harmony to PSCAD, mean and (maximum); all values in [`results/summary.md`](results/summary.md).

| Harmony id | Y_dq at the primary | Y_dq at the secondary | Z_abc at the primary | 50 Hz phasors (max) |
|---|---:|---:|---:|---:|
| TYY | 4.7·10⁻⁵ (3.4·10⁻⁴) | 2.5·10⁻⁵ (3.3·10⁻⁴) | 6.2·10⁻⁵ (4.0·10⁻⁴) | 1.4·10⁻⁵ |
| TYD | 4.7·10⁻⁵ (3.4·10⁻⁴) | 2.5·10⁻⁵ (3.3·10⁻⁴) | 6.0·10⁻⁵ (4.0·10⁻⁴) | 1.4·10⁻⁵ |
| TDY | 4.7·10⁻⁵ (3.4·10⁻⁴) | 2.5·10⁻⁵ (3.3·10⁻⁴) | | 1.4·10⁻⁵ |
| TDD | 4.7·10⁻⁵ (3.4·10⁻⁴) | 2.5·10⁻⁵ (3.3·10⁻⁴) | | 1.4·10⁻⁵ |
| TCL | 3.9·10⁻⁵ (3.2·10⁻⁴) | 2.5·10⁻⁵ (3.3·10⁻⁴) | 2.0·10⁻⁵ (4.0·10⁻⁴) | 9.5·10⁻⁶ |
| TPS0 | 5.9·10⁻⁵ (3.9·10⁻⁴) | 2.8·10⁻⁴ (5.9·10⁻⁴) | 4.1·10⁻⁵ (6.8·10⁻⁵) | 2.1·10⁻⁵ |
| TPS20 | 1.4·10⁻⁴ (4.1·10⁻⁴) | 2.8·10⁻⁴ (5.9·10⁻⁴) | 8.1·10⁻⁵ (1.3·10⁻⁴) | 8.4·10⁻⁵ |
| TPSM20 | 1.3·10⁻⁴ (2.1·10⁻⁴), 6 points | 2.7·10⁻⁴ (2.9·10⁻⁴), 6 points | 8.1·10⁻⁵ (1.3·10⁻⁴) | 8.4·10⁻⁵ |

The largest errors of the scans are at 1 kHz. Figures per Harmony id in `results/`: `<id>_Ydq.svg`,
`<id>_Ydq_secondary.svg` and `<id>_Zabc.svg` (Harmony as a line, PSCAD as dots, relative error below).

![TYD, primary](results/TYD_Ydq.svg)

![TYD, secondary](results/TYD_Ydq_secondary.svg)

![TPS20, primary](results/TPS20_Ydq.svg)

![TPS20, secondary](results/TPS20_Ydq_secondary.svg)

![TPS20, phase impedance](results/TPS20_Zabc.svg)
