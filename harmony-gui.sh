#!/usr/bin/env bash
# harmony-gui.sh - start the Harmony web GUI (Linux / macOS).
# Needs the "harmony" conda environment (conda env create -f environment.yml)
# and a built Harmony (build/Harmony or build/Release/Harmony).
# Extra options are passed on, e.g.  ./harmony-gui.sh --port 8770
set -e
cd "$(dirname "$0")"

if [ "${CONDA_DEFAULT_ENV:-}" != "harmony" ]; then
    if command -v conda >/dev/null 2>&1; then
        eval "$(conda shell.bash hook)"
        conda activate harmony
    else
        echo 'conda not found: activate the "harmony" environment first.' >&2
        exit 1
    fi
fi

python -c "import harmony" >/dev/null 2>&1 || python -m pip install -e "bindings/python[schema]"

if [ -z "${HARMONY_EXE:-}" ] && [ ! -x build/Harmony ] && [ ! -x build/Release/Harmony ]; then
    echo "Harmony executable not found in build/ - build it first (cmake --build build --config Release --target Harmony)."
fi

exec python -m harmony gui "$@"
