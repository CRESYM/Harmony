# +harmony (MATLAB / GNU Octave)

```matlab
addpath('bindings/matlab')
r = harmony.run('src/examples/json/passives_rlc.json', 'Set', {'R_ohm=12'});
y = harmony.readResult(r.outputs.R1);     % y.f, y.Y(i,j,k)
```

Functions: `run`, `validate`, `sweep`, `readResult`, `readCase`, `writeCase`, `findExe`, `repoRoot`, `formatOverrides`.
Example: `examples/demo_harmony.m`. Tests: `tests/test_harmony.m` (`addpath('bindings/matlab/tests'); test_harmony`).
Guide: [docs/manual/13-scripting.md](../../docs/manual/13-scripting.md#135-matlab-and-gnu-octave).

On Windows, MATLAB puts its own libraries first on the path of a program it starts. A `Harmony.exe` that takes its
libraries from a conda environment can then fail to start (exit status without a message). Use the release
package, which has the libraries next to the executable, or copy them there, and point `HARMONY_EXE` to it.
