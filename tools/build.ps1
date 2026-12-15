# Build Harmony on Windows in one step (PowerShell, from any folder):
#
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1 [-GurobiPath C:\gurobi1301\win64] [-BuildDir build]
#                                                         [-Config Release] [-NoClarabel] [-UpdateEnv]
#
# 1. Activates the conda environment 'harmony' (creates it from environment.yml if it does not exist;
#    -UpdateEnv updates it). The environment has the C++ dependencies, SCIP, Ipopt and Rust, so Clarabel is
#    built with conda's cargo and rustc, not with a rustup installation.
# 2. Configures CMake (CMake checks the Rust toolchain once and leaves Clarabel out if it does not work).
# 3. Builds Clarabel first (one cargo run), then Harmony, HarmonyUI and the tests.
param(
    [string]$GurobiPath = "",
    [string]$BuildDir = "build",
    [string]$Config = "Release",
    [switch]$NoClarabel,
    [switch]$UpdateEnv
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo

function Invoke-Step([string]$what, [scriptblock]$cmd) {
    Write-Host "==> $what" -ForegroundColor Cyan
    & $cmd
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit code $LASTEXITCODE)" }
}

# --- conda environment 'harmony'
$conda = Get-Command conda -ErrorAction SilentlyContinue
if ($conda) {
    (& conda shell.powershell hook) | Out-String | Invoke-Expression
    $envs = (& conda env list) -join "`n"
    if ($envs -notmatch "(?m)^harmony\s") {
        Invoke-Step "Create the conda environment 'harmony' from environment.yml" { conda env create -f environment.yml }
    } elseif ($UpdateEnv) {
        Invoke-Step "Update the conda environment 'harmony'" { conda env update -n harmony -f environment.yml }
    }
    conda activate harmony
    Write-Host "conda environment: $env:CONDA_PREFIX"
} else {
    Write-Warning "conda not found: building with the tools on the PATH (see docs/manual/02-getting-started.md)."
}

# --- Rust: conda's (in the environment) or rustup's, whichever CMake finds first
$cargoHome = Join-Path $HOME ".cargo\bin"
if (-not (Get-Command cargo -ErrorAction SilentlyContinue) -and (Test-Path $cargoHome)) {
    $env:PATH = "$cargoHome;$env:PATH"
}

# --- configure
$cmakeArgs = @("-S", ".", "-B", $BuildDir)
if ($GurobiPath) { $cmakeArgs += "-DGUROBI_PATH=$GurobiPath"; $env:PATH = "$GurobiPath\bin;$env:PATH" }
if ($NoClarabel) { $cmakeArgs += "-DHARMONY_FETCH_CLARABEL=OFF" }
Invoke-Step "Configure ($BuildDir)" { cmake @cmakeArgs }

# --- Clarabel first (one cargo run, so no parallel rustup work), then the rest
$hasClarabel = Select-String -Path (Join-Path $BuildDir "CMakeCache.txt") -Pattern "^HARMONY_RUSTC:FILEPATH=.+rustc" -Quiet
if (-not $NoClarabel -and $hasClarabel) {
    & cmake --build $BuildDir --config $Config --target harmony_clarabel
    if ($LASTEXITCODE -ne 0) {
        throw ("Building Clarabel failed. Run CMake again with -NoClarabel to build without it, or repair " +
               "the Rust toolchain (rustup toolchain uninstall stable; rustup toolchain install stable --profile minimal).")
    }
}
Invoke-Step "Build Harmony, HarmonyUI and the tests ($Config)" {
    cmake --build $BuildDir --config $Config --target Harmony --target HarmonyUI --target testharmony
}
Write-Host "Done: $BuildDir\$Config\Harmony.exe" -ForegroundColor Green
