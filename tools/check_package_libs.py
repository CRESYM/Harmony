#!/usr/bin/env python3
"""List the DLLs a packaged Harmony cannot load (Windows), for the release smoke test.

    python tools/check_package_libs.py <release folder> [extra folder ...]

1. Static: every .exe/.dll in <release>/bin, the DLLs they import (normal and delay-load) and the DLLs
   their exports are forwarded to, resolved as the Windows loader would with PATH = bin, the extra
   folders (e.g. Gurobi's bin) and System32. DLLs found in bin or an extra folder are followed further.
2. Runtime: every DLL in bin is loaded with LoadLibraryEx (search: its own folder, bin, the extra
   folders, System32 - not this Python's folder), so DllMain and dynamic loads also run. A failure
   names the DLL and the Windows error.
Prints what it finds. Always exits 0: it only explains a failure, the smoke test decides.
"""
import os
import sys
from pathlib import Path


def imports(path: Path) -> list[str]:
    import pefile
    pe = pefile.PE(str(path), fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
                                           pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"],
                                           pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
    names = [e.dll.decode("ascii", "replace") for a in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT")
             for e in (getattr(pe, a, []) or [])]
    export = getattr(pe, "DIRECTORY_ENTRY_EXPORT", None)
    for sym in (export.symbols if export else []):
        fwd = getattr(sym, "forwarder", None)
        if fwd:
            target = fwd.decode("ascii", "replace").rsplit(".", 1)[0]
            names.append(target if target.lower().endswith(".dll") else target + ".dll")
    pe.close()
    return sorted(set(names), key=names.index)


def static_check(bin_dir: Path, extra: list[Path], dirs: list[Path]) -> None:
    todo = sorted(bin_dir.glob("*.exe")) + sorted(bin_dir.glob("*.dll"))
    seen: set[str] = {f.name.lower() for f in todo}
    unresolved: dict[str, set[str]] = {}
    while todo:
        f = todo.pop()
        try:
            names = imports(f)
        except Exception as exc:   # noqa: BLE001 - diagnostic only
            print(f"  cannot read {f.name}: {exc}")
            continue
        for n in names:
            low = n.lower()
            if low.startswith(("api-ms-win-", "ext-ms-")):
                continue          # API sets, resolved by the loader itself
            hit = next((d / n for d in dirs if (d / n).is_file()), None)
            if hit is None:
                unresolved.setdefault(n, set()).add(f.name)
            elif low not in seen and (hit.parent == bin_dir or hit.parent in extra):
                seen.add(low)
                todo.append(hit)
    if unresolved:
        print("static: DLLs the package cannot find (name <- needed by):")
        for n, by in sorted(unresolved.items()):
            print(f"  {n} <- {', '.join(sorted(by))}")
    else:
        print("static: all imported and forwarded DLLs found (bin, extra folders, System32)")


def runtime_check(bin_dir: Path, extra: list[Path]) -> None:
    if os.name != "nt":
        return
    import ctypes
    from ctypes import wintypes
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.LoadLibraryExW.restype = wintypes.HMODULE
    k32.LoadLibraryExW.argtypes = [wintypes.LPCWSTR, wintypes.HANDLE, wintypes.DWORD]
    k32.FreeLibrary.argtypes = [wintypes.HMODULE]
    k32.SetDefaultDllDirectories(0x00001000)          # LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
    for d in [bin_dir] + extra:
        if d.is_dir():
            os.add_dll_directory(str(d))
    # DLL_LOAD_DIR | USER_DIRS | SYSTEM32: no application (python.exe) folder, so conda cannot hide a gap
    flags = 0x00000100 | 0x00000400 | 0x00000800
    k32.SetErrorMode(0x8007)
    failed = []
    targets = sorted(bin_dir.glob("*.dll"))
    for exe in sorted(bin_dir.glob("*.exe")):      # plus what the executables take from the extra folders
        for n in imports(exe):
            hit = next((d / n for d in extra if (d / n).is_file()), None)
            if hit is not None and hit not in targets:
                targets.append(hit)
    for f in targets:
        h = k32.LoadLibraryExW(str(f), None, flags)
        if not h:
            failed.append((f.name, ctypes.get_last_error()))
        else:
            k32.FreeLibrary(h)
    if failed:
        print("runtime: DLLs that do not load (Windows error 126 = a dependency is missing,"
              " 127 = a function is missing, 193 = wrong architecture, 1114 = DllMain failed):")
        for n, e in failed:
            print(f"  {n}: error {e} ({ctypes.FormatError(e).strip()})")
    else:
        print(f"runtime: all {len(targets)} DLLs load (bin and those the executables use from extra folders)")


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 0
    bin_dir = Path(sys.argv[1]) / "bin"
    extra = [Path(p) for p in sys.argv[2:]]
    windir = Path(os.environ.get("SystemRoot", r"C:\Windows"))
    dirs = [bin_dir] + extra + [windir / "System32", windir]
    static_check(bin_dir, extra, dirs)
    try:
        runtime_check(bin_dir, extra)
    except Exception as exc:   # noqa: BLE001 - diagnostic only
        print(f"runtime check skipped: {exc}")
    return 0


if __name__ == "__main__":
    sys.exit(main())