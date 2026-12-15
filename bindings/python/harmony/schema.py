"""Validation against schema/harmony-input.schema.json."""
from __future__ import annotations

import json
from functools import lru_cache

from .paths import schema_dir


@lru_cache(maxsize=1)
def input_schema() -> dict:
    return json.loads((schema_dir() / "harmony-input.schema.json").read_text(encoding="utf-8"))


def schema_errors(doc: dict) -> list[str]:
    """Return human-readable schema errors for ``doc`` (empty list = valid)."""
    try:
        import jsonschema
    except ImportError as exc:  # pragma: no cover - optional dependency
        raise ImportError("install 'jsonschema' to validate in Python, "
                          "or use harmony.validate() which calls Harmony --validate") from exc
    validator = jsonschema.Draft202012Validator(input_schema())
    errors = []
    for err in sorted(validator.iter_errors(doc), key=lambda e: list(e.absolute_path)):
        where = "/" + "/".join(str(p) for p in err.absolute_path)
        detail = err.message
        if err.context:  # oneOf: report the closest branch
            best = min(err.context, key=lambda e: len(list(e.absolute_path)) * -1)
            detail = best.message
        errors.append(f"{where}: {detail}")
    return errors
