# Harmony scripting bindings

Drive the `Harmony` executable from other languages: build or edit JSON cases, run them (with `--set` overrides), sweep parameters and read the CSV results.

| Folder | Language | Start |
|--------|----------|-------|
| [`python/`](python) | Python ≥ 3.9 (+ web GUI server) | `pip install -e bindings/python[schema]` |
| [`matlab/`](matlab) | MATLAB R2019b+ / GNU Octave 7+ | `addpath('bindings/matlab')` |
| [`julia/HarmonyCLI/`](julia/HarmonyCLI) | Julia ≥ 1.9 | `Pkg.develop(path="bindings/julia/HarmonyCLI")` |

All of them find Harmony through `HARMONY_EXE`, then `PATH`, then `build/Release` and `build/`.
The shared contract (input JSON, `--validate`, `--set`, output CSV format) and examples for each language are in [docs/manual/13-scripting.md](../docs/manual/13-scripting.md).
