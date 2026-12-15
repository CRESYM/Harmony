module HarmonyCLIJSONExt

using HarmonyCLI
using JSON

HarmonyCLI.read_case(path::AbstractString) = JSON.parse(read(path, String))

function HarmonyCLI.write_case(doc, path::AbstractString)
    mkpath(dirname(abspath(path)))
    open(path, "w") do io
        write(io, JSON.json(doc, 2))
        write(io, "\n")
    end
    return path
end

end # module
