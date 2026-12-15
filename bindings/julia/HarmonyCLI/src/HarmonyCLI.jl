"""
    HarmonyCLI

Script the Harmony C++ toolbox from Julia: run JSON cases with the `Harmony`
executable, override parameters with `--set`, sweep them, and read the CSV
results into Julia arrays.

```julia
using HarmonyCLI
r = run_case("src/examples/json/passives_rlc.json"; set = Dict("R_ohm" => 12))
y = read_result(r.outputs["R1"])           # FrequencyResponse
y.f, y.Y[1, 1, :]
```

`read_case` / `write_case` become available after `using JSON`.
See docs/manual/13-scripting.md.
"""
module HarmonyCLI

using Dates

export find_exe, repo_root, run_case, validate_case, sweep, read_result,
       format_overrides, RunResult, FrequencyResponse, TimeSeries,
       read_case, write_case

# ----------------------------------------------------------------- paths
"""
    repo_root()

Harmony repository root: `ENV["HARMONY_ROOT"]` or the checkout containing this package.
"""
function repo_root()
    haskey(ENV, "HARMONY_ROOT") && return abspath(ENV["HARMONY_ROOT"])
    return normpath(joinpath(@__DIR__, "..", "..", "..", ".."))
end

"""
    find_exe([path])

Locate the Harmony executable: explicit `path`, `ENV["HARMONY_EXE"]`, `PATH`,
then `build/Release` and `build` under the repository.
"""
function find_exe(path::Union{Nothing,AbstractString} = nothing)
    if path !== nothing
        isfile(path) || error("Harmony executable not found: $path")
        return abspath(path)
    end
    if haskey(ENV, "HARMONY_EXE")
        isfile(ENV["HARMONY_EXE"]) || error("HARMONY_EXE points to a missing file: $(ENV["HARMONY_EXE"])")
        return ENV["HARMONY_EXE"]
    end
    name = Sys.iswindows() ? "Harmony.exe" : "Harmony"
    found = Sys.which(name)
    found !== nothing && return found
    for sub in ("build/Release", "build", "build/Debug")
        candidate = joinpath(repo_root(), sub, name)
        isfile(candidate) && return candidate
    end
    error("Harmony executable not found. Build it or set ENV[\"HARMONY_EXE\"].")
end

# ------------------------------------------------------------ overrides
"""
    format_overrides(set)

`Dict("R_ohm" => 12, "/simulation/frequency_range/points" => 400)` →
`["R_ohm=12.0", "/simulation/frequency_range/points=400"]`. A vector of strings
is passed through unchanged.
"""
format_overrides(::Nothing) = String[]
format_overrides(v::AbstractVector{<:AbstractString}) = String.(v)
function format_overrides(d::AbstractDict)
    out = String[]
    for (k, v) in d
        key = String(k)
        if startswith(key, "/")
            push!(out, "$key=$(_json_scalar(v))")
        else
            push!(out, "$key=$(repr(Float64(v)))")
        end
    end
    return out
end

_json_scalar(v::Bool) = v ? "true" : "false"
_json_scalar(v::Integer) = string(v)
_json_scalar(v::Real) = repr(Float64(v))
_json_scalar(v::AbstractString) = "\"" * escape_string(v) * "\""

# --------------------------------------------------------------- results
"""Matrix-valued frequency response: `Y[i, j, k]` is entry (i, j) at `f[k]`."""
struct FrequencyResponse
    name::String
    f::Vector{Float64}
    Y::Array{ComplexF64,3}
end

"""Time-domain waveforms from `time_domain` with `csv_file`."""
struct TimeSeries
    name::String
    t::Vector{Float64}
    signals::Dict{String,Vector{Float64}}
end

function _parse_complex(cell::AbstractString)
    i = findfirst("+1i*(", cell)
    i === nothing && return ComplexF64(parse(Float64, strip(cell)))
    re = parse(Float64, strip(cell[1:first(i)-1]))
    im = parse(Float64, strip(cell[last(i)+1:end-1]))
    return ComplexF64(re, im)
end

"""
    read_result(path) -> FrequencyResponse | TimeSeries

Read a CSV written by Harmony (`files/<id>.csv`, `..._Zin.csv`, `time_domain` CSV).
"""
function read_result(path::AbstractString)
    lines = filter(l -> !isempty(strip(l)), readlines(path))
    isempty(lines) && error("$path: no data rows")
    name = splitext(basename(path))[1]
    first_cell = strip(split(lines[1], ',')[1])
    if tryparse(Float64, first_cell) === nothing
        header = filter(!isempty, strip.(split(lines[1], ',')))
        data = [parse.(Float64, split(l, ',')[1:length(header)]) for l in lines[2:end]]
        t = [row[1] for row in data]
        signals = Dict(String(header[c]) => [row[c] for row in data] for c in 2:length(header))
        return TimeSeries(name, t, signals)
    end
    f = Float64[]
    rows = Vector{Vector{ComplexF64}}()
    for l in lines
        cells = filter(c -> !isempty(strip(c)), split(l, ','))
        push!(f, parse(Float64, strip(cells[1])))
        push!(rows, _parse_complex.(cells[2:end]))
    end
    width = length(rows[1])
    n = round(Int, sqrt(width))
    n * n == width || error("$path: expected n*n entries per row, got $width")
    Y = Array{ComplexF64,3}(undef, n, n, length(rows))
    for (k, row) in enumerate(rows)
        Y[:, :, k] = permutedims(reshape(row, n, n))   # rows are written row-major
    end
    return FrequencyResponse(name, f, Y)
end

# --------------------------------------------------------------- running
"""Outcome of one Harmony run."""
struct RunResult
    ok::Bool
    exitcode::Int
    output::String
    workdir::String
    command::Cmd
    seconds::Float64
    outputs::Dict{String,String}
end

function _csv_snapshot(folder)
    snap = Dict{String,Float64}()
    for dir in (folder, joinpath(folder, "files"))
        isdir(dir) || continue
        for f in readdir(dir; join = true)
            endswith(f, ".csv") && (snap[f] = mtime(f))
        end
    end
    return snap
end

_default_workdir(name) = joinpath(repo_root(), "runs",
    "$(replace(name, r"[^A-Za-z0-9_.-]" => "_"))_$(Dates.format(now(), "yyyymmdd-HHMMSS-sss"))")

"""
    run_case(case_path; set=nothing, workdir=nothing, exe=nothing, plot=false, verbose=false)

Run a JSON case. Harmony writes CSV files to `<workdir>/files`; every CSV that is
new or changed is returned in `outputs` (file stem => path).
"""
function run_case(case_path::AbstractString; set = nothing, workdir = nothing,
                  exe = nothing, plot::Bool = false, verbose::Bool = false)
    exe_path = find_exe(exe)
    case_abs = abspath(case_path)
    isfile(case_abs) || error("case file not found: $case_abs")
    work = workdir === nothing ? _default_workdir(splitext(basename(case_abs))[1]) : abspath(workdir)
    mkpath(joinpath(work, "files"))
    args = ["--json", case_abs]
    plot || push!(args, "--no-plot")
    verbose && push!(args, "--verbose")
    for expr in format_overrides(set)
        append!(args, ["--set", expr])
    end
    cmd = Cmd(`$exe_path $args`; dir = work, ignorestatus = true)
    before = _csv_snapshot(work)
    out = IOBuffer()
    t0 = time()
    proc = run(pipeline(cmd; stdout = out, stderr = out))
    seconds = time() - t0
    after = _csv_snapshot(work)
    outputs = Dict{String,String}()
    for (path, m) in after
        if !haskey(before, path) || before[path] != m
            outputs[splitext(basename(path))[1]] = path
        end
    end
    return RunResult(proc.exitcode == 0, proc.exitcode, String(take!(out)), work, cmd, seconds, outputs)
end

"""
    validate_case(case_path; set=nothing, exe=nothing) -> (ok, message)

Check a case with `Harmony --validate` (nothing is simulated).
"""
function validate_case(case_path::AbstractString; set = nothing, exe = nothing)
    args = ["--validate", abspath(case_path)]
    for expr in format_overrides(set)
        append!(args, ["--set", expr])
    end
    out = IOBuffer()
    proc = run(pipeline(Cmd(`$(find_exe(exe)) $args`; ignorestatus = true); stdout = out, stderr = out))
    return proc.exitcode == 0, strip(String(take!(out)))
end

"""
    sweep(case_path, parameter, values; workdir=nothing, kwargs...) -> Vector{Pair}

Run once per value; returns `value => RunResult` pairs.
"""
function sweep(case_path::AbstractString, parameter::AbstractString, values;
               workdir = nothing, kwargs...)
    base = workdir === nothing ?
        _default_workdir("$(splitext(basename(case_path))[1])_sweep_$(parameter)") : abspath(workdir)
    return [v => run_case(case_path; set = Dict(parameter => v),
                          workdir = joinpath(base, lpad(k - 1, 3, '0')), kwargs...)
            for (k, v) in enumerate(values)]
end

# Implemented in ext/HarmonyCLIJSONExt.jl (load JSON.jl to enable).
"""
    read_case(path) -> Dict

Load a JSON case (requires `using JSON`).
"""
function read_case end

"""
    write_case(doc, path)

Save a case as JSON (requires `using JSON`).
"""
function write_case end

end # module
