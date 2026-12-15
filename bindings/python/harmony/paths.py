"""Locate the Harmony repository, its schema files and the Harmony executable."""
from __future__ import annotations

import os
import shutil
from pathlib import Path

_EXE_NAMES = ("Harmony.exe", "Harmony") if os.name == "nt" else ("Harmony",)


def repo_root() -> Path | None:
    """Repository root: ``HARMONY_ROOT`` or the checkout this package lives in."""
    env = os.environ.get("HARMONY_ROOT")
    if env:
        return Path(env).resolve()
    here = Path(__file__).resolve()
    for parent in here.parents:
        if (parent / "CMakeLists.txt").exists() and (parent / "src" / "examples" / "example.json").exists():
            return parent
    return None


def schema_dir() -> Path:
    """Folder holding harmony-input.schema.json and harmony-components.json."""
    env = os.environ.get("HARMONY_SCHEMA_DIR")
    if env:
        return Path(env)
    bundled = Path(__file__).resolve().parent / "schema"
    if bundled.exists():
        return bundled
    root = repo_root()
    if root and (root / "schema").exists():
        return root / "schema"
    raise FileNotFoundError("Harmony schema folder not found; set HARMONY_SCHEMA_DIR or HARMONY_ROOT")


def find_executable(explicit: str | os.PathLike | None = None) -> Path:
    """Find the Harmony command-line executable.

    Order: ``explicit`` argument, ``HARMONY_EXE``, ``PATH``, then the usual
    build folders of the repository (``build/Release``, ``build``).
    """
    if explicit:
        path = Path(explicit)
        if path.exists():
            return path.resolve()
        raise FileNotFoundError(f"Harmony executable not found: {path}")
    env = os.environ.get("HARMONY_EXE")
    if env:
        if Path(env).exists():
            return Path(env).resolve()
        raise FileNotFoundError(f"HARMONY_EXE points to a missing file: {env}")
    for name in _EXE_NAMES:
        found = shutil.which(name)
        if found:
            return Path(found).resolve()
    root = repo_root()
    if root:
        for sub in ("build/Release", "build", "build/Debug", "out/build/x64-Release"):
            for name in _EXE_NAMES:
                candidate = root / sub / name
                if candidate.is_file():
                    return candidate.resolve()
    raise FileNotFoundError(
        "Harmony executable not found. Build it (cmake --build build --config Release) "
        "or set HARMONY_EXE to its full path.")


def examples_dir() -> Path | None:
    root = repo_root()
    return root / "src" / "examples" / "json" if root else None
