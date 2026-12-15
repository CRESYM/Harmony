using Test
using HarmonyCLI
using JSON

const ROOT = HarmonyCLI.repo_root()
const RLC = joinpath(ROOT, "src", "examples", "json", "passives_rlc.json")

@testset "HarmonyCLI" begin
    @testset "parsing" begin
        # files/ is not in the repository, so the test writes its own CSV in Harmony's format
        csv = joinpath(mktempdir(), "R1.csv")
        write(csv, """
            1,0.1+1i*(0),-0.1+1i*(0.5),-0.1+1i*(0),0.1+1i*(0),
            10,0.1+1i*(0),-0.1+1i*(-2e-3),-0.1+1i*(0),0.1+1i*(0),
            """)
        y = read_result(csv)
        @test y isa FrequencyResponse
        @test y.name == "R1"
        @test y.f == [1.0, 10.0]
        @test size(y.Y) == (2, 2, 2)
        @test y.Y[1, 2, 1] == -0.1 + 0.5im
        @test y.Y[1, 2, 2] == -0.1 - 2e-3im
        @test y.Y[2, 1, 1] == -0.1 + 0.0im
        @test format_overrides(Dict("R_ohm" => 12)) == ["R_ohm=12.0"]
        @test format_overrides(Dict("/components/0/enabled" => false)) == ["/components/0/enabled=false"]
    end

    if haskey(ENV, "HARMONY_EXE")
        @testset "executable" begin
            ok, msg = validate_case(RLC)
            @test ok
            ok, msg = validate_case(RLC; set = ["R_ohm=abc"])
            @test !ok && occursin("numeric", msg)

            work = mktempdir()
            r = run_case(RLC; set = Dict("R_ohm" => 20), workdir = joinpath(work, "a"))
            @test r.ok
            y = read_result(r.outputs["R1"])
            @test real(y.Y[1, 1, 1]) ≈ 0.05
            @test real(y.Y[1, 2, 1]) ≈ -0.05

            runs = sweep(RLC, "R_ohm", [5.0, 50.0]; workdir = joinpath(work, "s"))
            @test [real(read_result(r.outputs["R1"]).Y[1, 1, 1]) for (_, r) in runs] ≈ [0.2, 0.02]

            doc = read_case(joinpath(ROOT, "src", "examples", "json", "stability_check.json"))
            doc["simulation"]["title"] = "from_julia"
            out = write_case(doc, joinpath(work, "from_julia.json"))
            ok, msg = validate_case(out)
            @test ok
        end
    else
        @info "HARMONY_EXE not set: skipping executable tests"
    end
end
