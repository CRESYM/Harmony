# Reference solutions with PowerModelsACDC (and PowerModels for an AC-only case), solver Ipopt.
#   julia --project=reference reference/run_powermodelsacdc.jl          (from benchmarking/opf_acdc)
# For every cases/<case>.m: data/<case>/powermodelsacdc.json with the objective and the solution of
#   file     the case as given (full converter station: transformer, filter, reactor, losses a + b I + c I^2, limits)
#   series   the station as one series impedance with the quadratic loss only (no filter, LossA = LossB = 0)
#   harmony  the station as Harmony imports it: transformer and filter of the file, and the converter table and the
#            limits of the Harmony OPF (results/<case>_converter_table.json, written by compare_opf.py): the phase
#            reactor with LossC / 3 in its resistance, LossA and LossB as in the file, Harmony's current, voltage and P/Q limits
#            of the converters (those of the file, as imported); the DC branch ratings of the file
# each as the exact AC problem (acp) and as the second-order cone relaxations (soc_bfm, soc_wr).
using PowerModels, PowerModelsACDC, Ipopt, JuMP, JSON
const PM = PowerModels
PM.silence()
const HERE = dirname(@__DIR__)

function load(file, variant, table)
    data = PM.parse_file(file)
    for (_, g) in data["gen"]                # PowerModels refuses an infinite bound: a reactive limit of +-Inf becomes +-1e4 pu
        isfinite(g["qmax"]) || (g["qmax"] = 1e4)
        isfinite(g["qmin"]) || (g["qmin"] = -1e4)
    end
    haskey(data, "convdc") || return data
    for (k, c) in data["convdc"]
        if variant == "series"
            c["filter"] = 0; c["LossA"] = 0.0; c["LossB"] = 0.0
        elseif variant == "harmony"
            t = table[parse(Int, k)]
            c["rc"] = t["r"]; c["xc"] = t["x"]; c["reactor"] = 1
            c["transformer"] = (c["transformer"] != 0 && c["xtf"] > 0) ? 1 : 0
            # losses: a and b as Harmony has them (those of the file; b referred to the base voltage of this row when
            # Harmony's converter bus is at another voltage); c is in the resistance of the reactor
            c["LossA"] = get(t, "LossA", 0.0)
            c["LossB"] = get(t, "LossB", 0.0) * c["basekVac"] / get(t, "basekVac", c["basekVac"])
            c["LossCrec"] = 0.0; c["LossCinv"] = 0.0
            c["Vmmax"] = t["Vmmax"]; c["Vmmin"] = t["Vmmin"]
        end
    end
    PowerModelsACDC.process_additional_data!(data)
    if variant == "harmony"
        for (k, c) in data["convdc"]
            t = table[parse(Int, k)]
            imax = t["Imax"]
            c["Imax"] = imax
            base = data["baseMVA"]
            for (hi, lo) in (("Pacmax", "Pacmin"), ("Qacmax", "Qacmin"))
                limited = t[hi] > t[lo]                       # Harmony: a pair with max > min is a limit
                c[hi] = limited ? t[hi] / base : 2.0 * imax
                c[lo] = limited ? t[lo] / base : -2.0 * imax
            end
            c["Pacrated"] = max(abs(c["Pacmax"]), abs(c["Pacmin"])); c["Qacrated"] = max(abs(c["Qacmax"]), abs(c["Qacmin"]))
        end
    end
    return data
end

num(x) = (x isa AbstractFloat && !isfinite(x)) ? nothing : x
vm(b) = haskey(b, "vm") ? b["vm"] : sqrt(max(get(b, "w", get(b, "wdc", 0.0)), 0.0))
byid(d) = sort(collect(d), by = p -> parse(Int, first(p)))

function compact(r, base)
    s = r["solution"]
    out = Dict{String,Any}("status" => string(r["termination_status"]), "objective" => num(r["objective"]), "solve_time_s" => r["solve_time"])
    out["gen"] = [Dict("id" => parse(Int, k), "pg_mw" => num(g["pg"] * base), "qg_mvar" => num(g["qg"] * base)) for (k, g) in byid(s["gen"])]
    out["bus_vm_pu"] = [Dict("id" => parse(Int, k), "vm" => num(vm(b))) for (k, b) in byid(s["bus"])]
    if haskey(s, "convdc")
        # p_ac, q_ac: at the AC bus of the station; p_conv_bus: into the phase reactor at the converter (filter) bus,
        # the bus of the converter in the Harmony import
        out["converter"] = [Dict("id" => parse(Int, k), "p_ac_mw" => num(c["pgrid"] * base), "q_ac_mvar" => num(c["qgrid"] * base), "p_dc_mw" => num(c["pdc"] * base),
                                 "p_conv_bus_mw" => num(get(c, "ppr_fr", c["pgrid"]) * base)) for (k, c) in byid(s["convdc"])]
        out["busdc_vm_pu"] = [Dict("id" => parse(Int, k), "vm" => num(vm(b))) for (k, b) in byid(s["busdc"])]
    end
    return out
end

function run(name)
    file = joinpath(HERE, "cases", name * ".m")
    tfile = joinpath(HERE, "results", name * "_converter_table.json")
    table = isfile(tfile) ? JSON.parsefile(tfile) : nothing
    acdc = haskey(PM.parse_file(file), "convdc")
    res = Dict{String,Any}()
    variants = acdc ? (table === nothing ? ("file", "series") : ("file", "series", "harmony")) : ("file",)
    for variant in variants, (form_name, form) in (("acp", ACPPowerModel), ("soc_bfm", SOCBFPowerModel), ("soc_wr", SOCWRPowerModel))
        data = load(file, variant, table)
        ipopt = optimizer_with_attributes(Ipopt.Optimizer, "tol" => 1e-8, "print_level" => 0, "max_iter" => 10000)
        s = Dict("output" => Dict("branch_flows" => true), "conv_losses_mp" => true)
        key = variant * "_" * form_name
        try
            r = if acdc
                form_name == "soc_bfm" ? PowerModelsACDC.solve_acdcopf_bf(data, form, ipopt; setting = s) : PowerModelsACDC.solve_acdcopf(data, form, ipopt; setting = s)
            else
                form_name == "soc_bfm" ? PM.solve_opf_bf(data, form, ipopt) : PM.solve_opf(data, form, ipopt)
            end
            res[key] = compact(r, data["baseMVA"])
        catch e
            res[key] = Dict("status" => "error: " * first(sprint(showerror, e), 300))
        end
        println(name, " ", key, " ", res[key]["status"], " ", get(res[key], "objective", nothing))
    end
    res["versions"] = Dict("julia" => string(VERSION), "PowerModelsACDC" => string(pkgversion(PowerModelsACDC)), "PowerModels" => string(pkgversion(PowerModels)), "Ipopt.jl" => string(pkgversion(Ipopt)))
    mkpath(joinpath(HERE, "data", name))
    open(joinpath(HERE, "data", name, "powermodelsacdc.json"), "w") do io; JSON.print(io, res, 1); end
end

cases = isempty(ARGS) ? [splitext(f)[1] for f in sort(readdir(joinpath(HERE, "cases"))) if endswith(f, ".m")] : ARGS
foreach(run, cases)
