#!/usr/bin/env python3
"""Assemble a self-contained Harmony release folder and zip it (used by the release workflow).

    python tools/package_release.py --build build/Release --version 1.2.0 --dll-dir "%CONDA_PREFIX%/Library/bin"

Layout of Harmony-<version>-<platform>/ (same relative paths as the repository, so the scripting
package and the web GUI find everything through HARMONY_ROOT):

    bin/                 Harmony(.exe), HarmonyUI(.exe) and the libraries they load
    gui/dist/            built web GUI
    bindings/python/     scripting package and web-GUI server (pure Python)
    schema/              input schema and component catalogue
    src/examples/json/   JSON examples (+ layouts), src/data/ CSV cases
    docs/manual/         user manual (Markdown)
    HarmonyGUI.bat / harmony-gui.sh, README_RELEASE.txt, LICENSE

On Windows the DLLs the executables import are collected from --dll-dir (recursively, with the
``pefile`` package). A DLL that is not directly in a --dll-dir is looked for below it, below its
parent (conda's Library, e.g. mingw-w64/bin) and in the build tree. System DLLs are left out. If a
non-system DLL is still not found, it is reported (README_RELEASE.txt and a warning); --strict makes
that an error. tools/check_package_libs.py lists what the packaged program could not load. On Linux (``ldd``, ``patchelf``) and macOS (``otool``,
``install_name_tool``) the shared libraries that live under --dll-dir (the conda ``lib`` folder) are
copied into bin/ and the binaries are pointed at them, so the folder runs without the conda
environment; libraries of the system (libc, OpenGL, ...) are not bundled. Gurobi is never bundled
(licence): the README says whether this build needs it to start. Windows gives a .zip, Linux and
macOS a .tar.gz (keeps the executable bits).
"""
from __future__ import annotations

import argparse
import os
import platform
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

GUI_BAT = r"""@echo off
rem Harmony web GUI (release build). Needs Python 3.9 or newer on PATH (python.org or conda).
rem The first start creates a private environment in .venv next to this file.
setlocal
cd /d "%~dp0"
set "HARMONY_ROOT=%~dp0."
set "HARMONY_EXE=%~dp0bin\Harmony.exe"
set "PATH=%~dp0bin;%PATH%"
if not exist ".venv\Scripts\python.exe" (
    echo First start: creating the Python environment ...
    where py >nul 2>&1 && (py -3 -m venv .venv) || (python -m venv .venv)
    if not exist ".venv\Scripts\python.exe" (
        echo Python 3.9 or newer was not found. Install it from https://www.python.org/downloads/ and start again.
        pause
        exit /b 1
    )
    ".venv\Scripts\python.exe" -m pip install --quiet --upgrade pip
    ".venv\Scripts\python.exe" -m pip install --quiet "bindings\python[schema]"
    if errorlevel 1 (
        echo Installing the Harmony Python package failed ^(internet access is needed once^).
        pause
        exit /b 1
    )
)
".venv\Scripts\python.exe" -m harmony gui %*
if errorlevel 1 pause
"""

GUI_SH = """#!/usr/bin/env bash
# Harmony web GUI (release build). Needs Python 3.9 or newer. First start creates ./.venv.
set -e
cd "$(dirname "$0")"
export HARMONY_ROOT="$(pwd)"
export HARMONY_EXE="$(pwd)/bin/Harmony"
export LD_LIBRARY_PATH="$(pwd)/bin:${LD_LIBRARY_PATH:-}"
export PATH="$(pwd)/bin:$PATH"
if [ ! -x .venv/bin/python ]; then
    python3 -m venv .venv
    .venv/bin/python -m pip install --quiet --upgrade pip
    .venv/bin/python -m pip install --quiet "bindings/python[schema]"
fi
exec .venv/bin/python -m harmony gui "$@"
"""

SYSTEM_DLL_PREFIXES = ("api-ms-", "ext-ms-")
SYSTEM_DLLS = {
    "kernel32.dll", "user32.dll", "gdi32.dll", "advapi32.dll", "shell32.dll", "ole32.dll", "oleaut32.dll",
    "ws2_32.dll", "comdlg32.dll", "comctl32.dll", "imm32.dll", "winmm.dll", "version.dll", "shlwapi.dll",
    "opengl32.dll", "glu32.dll", "ntdll.dll", "msvcrt.dll", "bcrypt.dll", "crypt32.dll", "rpcrt4.dll",
    "setupapi.dll", "dwmapi.dll", "uxtheme.dll", "psapi.dll", "dbghelp.dll", "iphlpapi.dll", "userenv.dll",
    "secur32.dll", "wsock32.dll", "netapi32.dll", "powrprof.dll", "cfgmgr32.dll", "hid.dll", "dinput8.dll",
    "xinput1_4.dll", "xinput9_1_0.dll", "d3d9.dll", "d3d11.dll", "dxgi.dll", "mpr.dll", "wtsapi32.dll",
}


def imported_dlls(binary: Path) -> list[str]:
    import pefile   # only needed on Windows; installed by the release workflow

    pe = pefile.PE(str(binary), fast_load=True)
    pe.parse_data_directories(directories=[
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"],
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
    names = []
    for attr in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT"):
        for entry in getattr(pe, attr, []) or []:
            names.append(entry.dll.decode("ascii", "replace"))
    names += forwarded_dlls(pe)
    pe.close()
    return names


def forwarded_dlls(pe) -> list[str]:
    """DLLs that exports of ``pe`` are forwarded to ("OTHER.func"). They are not in the import table,
    but the loader needs them as soon as a forwarded function is imported (conda's libblas.dll /
    liblapack.dll forward to the real BLAS this way)."""
    out = []
    export = getattr(pe, "DIRECTORY_ENTRY_EXPORT", None)
    for sym in (export.symbols if export else []):
        fwd = getattr(sym, "forwarder", None)
        if fwd:
            target = fwd.decode("ascii", "replace").rsplit(".", 1)[0]
            name = target if target.lower().endswith(".dll") else target + ".dll"
            if name not in out:
                out.append(name)
    return out


_DEEP: dict[tuple, dict[str, Path]] = {}


def _deep_index(dll_dirs: list[Path]) -> dict[str, Path]:
    """All DLLs below the --dll-dir folders, their parents (conda's Library: mingw-w64/bin, lib, ...)
    and the extra roots, by lower-case name; first found wins. Built once."""
    key = tuple(dll_dirs) + tuple(EXTRA_DLL_ROOTS)
    if key not in _DEEP:
        index: dict[str, Path] = {}
        roots = list(dll_dirs) + [d.parent for d in dll_dirs] + list(EXTRA_DLL_ROOTS)
        for root in roots:
            if root.is_dir():
                for f in root.rglob("*.dll"):
                    index.setdefault(f.name.lower(), f)
        _DEEP[key] = index
    return _DEEP[key]


EXTRA_DLL_ROOTS: list[Path] = []   # the build folder, set in main()


def collect_dlls(binaries: list[Path], dll_dirs: list[Path], dest: Path) -> tuple[list[str], list[str]]:
    """Copy the non-system DLLs the binaries need. Returns (copied, missing) names."""
    copied: dict[str, Path] = {}
    missing: set[str] = set()
    todo = list(binaries)
    seen: set[str] = set()
    while todo:
        binary = todo.pop()
        for name in imported_dlls(binary):
            low = name.lower()
            if low in seen or low in SYSTEM_DLLS or low.startswith(SYSTEM_DLL_PREFIXES):
                continue
            seen.add(low)
            if low.startswith("gurobi"):
                missing.add(name)          # never redistributed
                continue
            src = next((d / name for d in dll_dirs if (d / name).is_file()), None)
            if src is None:
                src = _deep_index(dll_dirs).get(low)   # e.g. conda's Library/mingw-w64/bin, or a DLL in the build tree
            if src is None:
                # MSVC runtime and friends live in System32 on every supported Windows; anything else is reported
                if not low.startswith(("vcruntime", "msvcp", "ucrtbase", "concrt", "vcomp")) and not (Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32" / name).is_file():
                    missing.add(name)
                continue
            shutil.copy2(src, dest / name)
            copied[low] = dest / name
            todo.append(src)
    # Loaded at run time, so not in any import table: SDL2.dll of conda is sdl2-compat and loads SDL3.dll.
    # Without it the program stops at start with a message box ("Failed loading SDL3 library"), which on a
    # build runner nobody closes.
    if "sdl2.dll" in copied and "sdl3.dll" not in copied:
        src = next((d / "SDL3.dll" for d in dll_dirs if (d / "SDL3.dll").is_file()), None)
        if src is not None:
            shutil.copy2(src, dest / "SDL3.dll")
            copied["sdl3.dll"] = dest / "SDL3.dll"
            more, miss = collect_dlls([src], dll_dirs, dest)
            for n in more:
                copied.setdefault(n.lower(), dest / n)
            missing.update(miss)
        else:
            missing.add("SDL3.dll")
    return sorted(p.name for p in copied.values()), sorted(missing)


# ---------------------------------------------------------------- Linux / macOS shared libraries
# never bundled: the C library and loader must be the ones of the machine the program runs on
UNIX_SYSTEM_LIBS = ("libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so", "libutil.so", "ld-linux", "linux-vdso",
                    "libresolv.so", "libnsl.so", "libSystem", "libobjc", "libc++.1", "libc++abi",
                    # graphics drivers belong to the machine
                    "libGL.so", "libGLX.so", "libGLdispatch.so", "libEGL.so", "libOpenGL.so", "libvulkan.so", "libdrm.so")


def _under(path: Path, roots: list[Path]) -> bool:
    try:
        rp = path.resolve()
    except OSError:
        return False
    return any(str(rp).startswith(str(r.resolve()) + os.sep) for r in roots)


def collect_linux(binaries: list[Path], lib_dirs: list[Path], dest: Path) -> tuple[list[str], list[str]]:
    """Copy the shared libraries found under lib_dirs (ldd) and set RUNPATH=$ORIGIN (patchelf)."""
    env = dict(os.environ, LD_LIBRARY_PATH=os.pathsep.join([str(d) for d in lib_dirs] + [os.environ.get("LD_LIBRARY_PATH", "")]))
    copied: dict[str, Path] = {}
    missing: set[str] = set()
    todo = list(binaries)
    extras_done = False
    while todo or not extras_done:
        if not todo:
            # libraries loaded at run time (dlopen), which ldd does not list: SDL2 of conda is sdl2-compat and loads SDL3
            extras_done = True
            if any(n.startswith("libSDL2") for n in copied):
                for d in lib_dirs:
                    for f in sorted(d.glob("libSDL3.so.0")):
                        if f.name not in copied:
                            shutil.copy2(f.resolve(), dest / f.name)
                            (dest / f.name).chmod(0o755)
                            copied[f.name] = dest / f.name
                            todo.append(dest / f.name)
            continue
        binary = todo.pop()
        out = subprocess.run(["ldd", str(binary)], capture_output=True, text=True, env=env).stdout
        for line in out.splitlines():
            m = re.match(r"\s*(\S+)\s+=>\s+(\S+)", line)
            if not m:
                continue
            name, target = m.group(1), m.group(2)
            if name.startswith(UNIX_SYSTEM_LIBS):
                continue
            if "gurobi" in name.lower():
                missing.add(name)
                continue
            if target == "not":
                missing.add(name)
                continue
            if _under(Path(target), lib_dirs) and name not in copied:
                shutil.copy2(Path(target).resolve(), dest / name)     # the file behind the symlink, under the needed name
                (dest / name).chmod(0o755)
                copied[name] = dest / name
    patchelf = shutil.which("patchelf")
    if patchelf is None:
        print("warning: patchelf not found; the libraries in bin/ are only found through harmony-gui.sh / LD_LIBRARY_PATH")
    else:
        for f in list(binaries) + list(copied.values()):
            subprocess.run([patchelf, "--set-rpath", "$ORIGIN", str(f)], check=False)
        # Check the package as it will run (no conda on the library path) and add what the loader still cannot
        # find, e.g. a library needed only by a bundled library (liblapack.so.3 of conda's BLAS switch).
        bare = {k: v for k, v in os.environ.items() if k != "LD_LIBRARY_PATH"}
        for _ in range(8):
            need: set[str] = set()
            for f in list(binaries) + list(copied.values()):
                out = subprocess.run(["ldd", str(f)], capture_output=True, text=True, env=bare).stdout
                need |= {m.group(1) for m in re.finditer(r"^\s*(\S+)\s+=>\s+not found", out, re.M)
                         if "gurobi" not in m.group(1).lower()}
            need -= set(copied)
            if not need:
                break
            added = False
            for name in sorted(need):
                src = next((d / name for d in lib_dirs if (d / name).exists()), None)
                if src is None:
                    src = next((f for d in lib_dirs for f in d.rglob(name)), None)
                if src is None:
                    missing.add(name)
                    continue
                shutil.copy2(src.resolve(), dest / name)
                (dest / name).chmod(0o755)
                subprocess.run([patchelf, "--set-rpath", "$ORIGIN", str(dest / name)], check=False)
                copied[name] = dest / name
                missing.discard(name)
                added = True
            if not added:
                break
    return sorted(copied), sorted(missing)


def collect_macos(binaries: list[Path], lib_dirs: list[Path], dest: Path) -> tuple[list[str], list[str]]:
    """Copy the dylibs found under lib_dirs (otool -L), point every reference at bin/ and re-sign (ad hoc)."""
    def deps(f: Path) -> list[str]:
        out = subprocess.run(["otool", "-L", str(f)], capture_output=True, text=True).stdout.splitlines()[1:]
        return [l.strip().split(" (")[0] for l in out if l.strip()]

    def locate(ref: str) -> Path | None:
        if ref.startswith(("@rpath/", "@loader_path/", "@executable_path/")):
            base = ref.split("/", 1)[1]
            return next((d / base for d in lib_dirs if (d / base).exists()), None)
        p = Path(ref)
        return p if p.exists() and _under(p, lib_dirs) else None

    copied: dict[str, Path] = {}
    missing: set[str] = set()
    refs: dict[Path, list[tuple[str, str]]] = {}
    todo = list(binaries)
    extras_done = False
    while todo or not extras_done:
        if not todo:
            extras_done = True          # loaded at run time (dlopen): SDL2 of conda is sdl2-compat and loads SDL3
            if any(n.startswith("libSDL2") for n in copied):
                for d in lib_dirs:
                    for src3 in sorted(d.glob("libSDL3.0.dylib")):
                        if src3.name not in copied:
                            shutil.copy2(src3.resolve(), dest / src3.name)
                            (dest / src3.name).chmod(0o755)
                            copied[src3.name] = dest / src3.name
                            todo.append(dest / src3.name)
            continue
        f = todo.pop()
        for ref in deps(f):
            name = Path(ref).name
            if ref.startswith(("/usr/lib/", "/System/")) or name.startswith(UNIX_SYSTEM_LIBS):
                continue
            if "gurobi" in name.lower():
                missing.add(name)
                continue
            if name == f.name:                      # the library's own id
                continue
            src = locate(ref)
            if src is None:
                if ref.startswith("@"):
                    missing.add(name)
                continue
            refs.setdefault(f, []).append((ref, name))
            if name not in copied:
                shutil.copy2(src.resolve(), dest / name)
                (dest / name).chmod(0o755)
                copied[name] = dest / name
                todo.append(dest / name)
    for f, pairs in refs.items():
        prefix = "@executable_path" if f in binaries else "@loader_path"
        for ref, name in pairs:
            subprocess.run(["install_name_tool", "-change", ref, f"{prefix}/{name}", str(f)], check=False, capture_output=True)
    for name, f in copied.items():
        subprocess.run(["install_name_tool", "-id", f"@loader_path/{name}", str(f)], check=False, capture_output=True)
    for f in list(copied.values()) + list(binaries):   # changed binaries must be signed again (Apple silicon refuses them otherwise)
        subprocess.run(["codesign", "--force", "--sign", "-", str(f)], check=False, capture_output=True)
    return sorted(copied), sorted(missing)


def copy_tree(src: Path, dst: Path, ignore=()) -> None:
    if src.exists():
        shutil.copytree(src, dst, ignore=shutil.ignore_patterns("__pycache__", "*.pyc", ".pytest_cache", "*.egg-info", *ignore),
                        dirs_exist_ok=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", type=Path, required=True, help="folder with the built Harmony executable(s)")
    ap.add_argument("--version", required=True)
    ap.add_argument("--out", type=Path, default=ROOT / "release")
    ap.add_argument("--dll-dir", type=Path, action="append", default=[], help="where dependent DLLs are (repeatable)")
    ap.add_argument("--strict", action="store_true",
                    help="fail if a non-system library was not found (default: warn; the package test then shows it)")
    ap.add_argument("--allow-missing", action="store_true", help=argparse.SUPPRESS)   # old option, now the default
    args = ap.parse_args()

    windows = platform.system() == "Windows"
    machine = {"amd64": "x86_64", "aarch64": "arm64"}.get(platform.machine().lower(), platform.machine().lower())
    plat = "win64" if windows else f"{'macos' if platform.system() == 'Darwin' else platform.system().lower()}-{machine}"
    name = f"Harmony-{args.version.lstrip('v')}-{plat}"
    stage = args.out / name
    if stage.exists():
        shutil.rmtree(stage)
    (stage / "bin").mkdir(parents=True)

    suffix = ".exe" if windows else ""
    binaries = []
    for exe in ("Harmony", "HarmonyUI"):
        src = args.build / f"{exe}{suffix}"
        if src.is_file():
            shutil.copy2(src, stage / "bin" / src.name)
            binaries.append(stage / "bin" / src.name)
    if not any(b.name.startswith("Harmony" + suffix) or b.stem == "Harmony" for b in binaries):
        print(f"Harmony{suffix} not found in {args.build}", file=sys.stderr)
        return 1

    copied, missing = ([], [])
    lib_dirs = [d for d in args.dll_dir if d.is_dir()]
    if windows:
        EXTRA_DLL_ROOTS.append(args.build.resolve().parent if args.build.name.lower() in ("release", "debug")
                               else args.build.resolve())
        copied, missing = collect_dlls(binaries, lib_dirs, stage / "bin")
    elif platform.system() == "Darwin":
        copied, missing = collect_macos(binaries, lib_dirs, stage / "bin")
    else:
        copied, missing = collect_linux(binaries, lib_dirs, stage / "bin")

    if not (ROOT / "gui" / "dist" / "index.html").exists():
        print("gui/dist is missing: run 'npm ci && npm run build' in gui/ first", file=sys.stderr)
        return 1
    copy_tree(ROOT / "gui" / "dist", stage / "gui" / "dist")
    copy_tree(ROOT / "bindings" / "python", stage / "bindings" / "python", ignore=("tests",))
    copy_tree(ROOT / "schema", stage / "schema")
    copy_tree(ROOT / "src" / "examples" / "json", stage / "src" / "examples" / "json")
    for extra in ("example.json",):
        if (ROOT / "src" / "examples" / extra).exists():
            shutil.copy2(ROOT / "src" / "examples" / extra, stage / "src" / "examples" / extra)
    copy_tree(ROOT / "src" / "data", stage / "src" / "data")
    copy_tree(ROOT / "docs" / "manual", stage / "docs" / "manual")
    for f in ("LICENSE", "CITATION.cff"):
        if (ROOT / f).exists():
            shutil.copy2(ROOT / f, stage / f)

    if windows:
        (stage / "HarmonyGUI.bat").write_text(GUI_BAT.replace("\n", "\r\n"), encoding="ascii")
    else:
        sh = stage / "harmony-gui.sh"
        sh.write_text(GUI_SH, encoding="utf-8")
        sh.chmod(0o755)

    gurobi = [m for m in missing if "gurobi" in m.lower()]   # gurobi130.dll, libgurobi130.so, libgurobi130.dylib
    other = [m for m in missing if m not in gurobi]
    nl = "\r\n" if windows else "\n"
    lines = [
        f"Harmony {args.version.lstrip('v')} ({plat})",
        "",
        "Start the web GUI:   HarmonyGUI.bat   (Windows)   /   ./harmony-gui.sh   (Linux, macOS)",
        "  Needs Python 3.9 or newer. The first start creates a private environment (.venv) and",
        "  installs the Harmony Python package from bindings/python (internet access needed once).",
        "Command line:        bin/Harmony --json src/examples/json/mmc.json",
        "                     bin/Harmony --help",
        "Manual:              docs/manual/README.md",
        "",
    ]
    if gurobi:
        lines += [
            "Gurobi: this build loads " + ", ".join(gurobi) + " at start. Install Gurobi (same major version;",
            "free academic licence at gurobi.com) and make sure the loader finds it: its bin folder on PATH",
            "(Windows), its lib folder on LD_LIBRARY_PATH (Linux) or DYLD_LIBRARY_PATH (macOS). Without it",
            "Harmony does not start. Only the optimal power flow uses Gurobi.",
            "",
        ]
    else:
        lines += [
            "Harmony starts without Gurobi. The optimal power flow uses Ipopt by default; Clarabel, SCIP and",
            "Gurobi can be chosen.",
            "",
            "Gurobi (optional, licence needed; free for academics at gurobi.com): install it and its licence.",
            "  Harmony finds it through GUROBI_HOME (set by the Gurobi installer), the usual installation",
            "  folders (C:\\gurobi*\\win64, /opt/gurobi*/linux64, /Library/gurobi*/macos_universal2), or",
            "  HARMONY_GUROBI_LIBRARY=<full path of gurobiXXX.dll / libgurobiXXX.so / libgurobiXXX.dylib>.",
            "  bin/Harmony --list-solvers shows whether it was found.",
            "",
        ]
    lines += [
        "OPF solvers of this build:   bin/Harmony --list-solvers",
        "  Default (automatic): Ipopt, then Gurobi, Clarabel, SCIP; a mixed-integer model (MISOCP) goes to",
        "  Gurobi, Clarabel or SCIP. Choose one with --opf-solver <name>, or \"opf_solver\" in the",
        "  simulation block of a case. Clarabel (Apache 2.0), SCIP (Apache 2.0) and Ipopt (EPL 2.0, with",
        "  MUMPS) are bundled when the build has them; they need no licence.",
        "",
    ]
    if other:
        lines += ["Not bundled (expected on the system): " + ", ".join(other), ""]
    if copied:
        lines += ["Bundled libraries: " + ", ".join(copied), ""]
    (stage / "README_RELEASE.txt").write_text(nl.join(lines), encoding="utf-8")

    if platform.system() == "Darwin":
        lines += ["macOS: the programs are not signed by an Apple developer. If macOS refuses to open them, run once:",
                  "  xattr -dr com.apple.quarantine <this folder>", ""]
        (stage / "README_RELEASE.txt").write_text(nl.join(lines), encoding="utf-8")
    archive = shutil.make_archive(str(args.out / name), "zip" if windows else "gztar", root_dir=args.out, base_dir=name)
    print(f"release folder: {stage}")
    print(f"archive:        {archive}")
    if other:
        print("warning: not bundled and not a system library: " + ", ".join(other))
        if args.strict:
            # The package would not start (Windows 0xC0000135, Linux "not found"): stop here with the names.
            print("error (--strict): add the folder that has these libraries with --dll-dir.", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
