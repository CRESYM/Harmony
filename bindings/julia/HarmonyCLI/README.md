# HarmonyCLI.jl

```julia
using Pkg; Pkg.develop(path = "bindings/julia/HarmonyCLI")
using HarmonyCLI
r = run_case("src/examples/json/passives_rlc.json"; set = Dict("R_ohm" => 12))
y = read_result(r.outputs["R1"])          # y.f, y.Y[i, j, k]
```

`read_case` / `write_case` are available after `using JSON`. Tests: `Pkg.test("HarmonyCLI")` (set `ENV["HARMONY_EXE"]` to run Harmony).
Guide: [docs/manual/13-scripting.md](../../../docs/manual/13-scripting.md#136-julia).
