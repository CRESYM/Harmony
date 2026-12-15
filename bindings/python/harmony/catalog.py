"""Access to schema/harmony-components.json (component templates and metadata)."""
from __future__ import annotations

import copy
import json
from functools import lru_cache
from pathlib import Path

from .paths import schema_dir


@lru_cache(maxsize=1)
def catalog() -> dict:
    path = schema_dir() / "harmony-components.json"
    return json.loads(path.read_text(encoding="utf-8"))


def component_types() -> list[str]:
    return sorted(catalog()["component_types"])


def component_template(ctype: str) -> dict:
    """Deep copy of the default component for ``ctype`` (id left empty)."""
    types = catalog()["component_types"]
    key = ctype.lower()
    if key not in types:
        raise KeyError(f"unknown component type '{ctype}'. Known: {', '.join(sorted(types))}")
    return copy.deepcopy(types[key]["template"])


def component_info(ctype: str) -> dict:
    return copy.deepcopy(catalog()["component_types"][ctype.lower()])
