#!/usr/bin/env python3
"""Convert old cases (numeric vectors) to the named blocks Harmony reads.

    python tools/convert_named_blocks.py case.json              # rewrites case.json in place
    python tools/convert_named_blocks.py case.json out.json     # writes out.json
    python tools/convert_named_blocks.py --all folder           # every *.json below folder, in place

Harmony reads the MMC, the 2LC and the PV, type-3 and type-4 plants only with named blocks ("converter" or
"plant", "controllers", "filters"), like the synchronous generator. Old files with converter_params,
plant_params, controller_params or filter_params are converted here; the model is the same (Manual §6).
"""
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bindings" / "python"))
from harmony.named_blocks import convert_case, to_named, uses_vectors  # noqa: E402,F401


def convert_file(src: Path, dst: Path) -> bool:
    text = src.read_bytes().decode("utf-8")   # keep the line endings
    doc = json.loads(text)
    if not isinstance(doc, dict) or not any(isinstance(c, dict) and uses_vectors(c) for c in doc.get("components", [])):
        return False
    new = convert_case(doc)
    out = splice(text, doc, new)
    if out is None or json.loads(out) != new:
        out = dump_like(new, text)
    dst.write_bytes(out.encode("utf-8"))
    return True


_BLOCK = {"converter_params": "converter", "plant_params": "plant", "controller_params": "controllers",
          "filter_params": "filters"}


def _vector_spans(text: str):
    """(key, start, end) of every '"<vector key>": [...]' in the text, in order."""
    spans = []
    for m in re.finditer(r'"(converter_params|plant_params|controller_params|filter_params)"\s*:\s*', text):
        i = m.end()
        if i >= len(text) or text[i] != "[":
            continue
        depth, j, in_str = 0, i, False
        while j < len(text):
            ch = text[j]
            if in_str:
                if ch == "\\":
                    j += 1
                elif ch == '"':
                    in_str = False
            elif ch == '"':
                in_str = True
            elif ch == "[":
                depth += 1
            elif ch == "]":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        spans.append((m.group(1), m.start(), j + 1))
    return spans


def _block_text(name: str, block, pad: str, step: str, compact: bool) -> str:
    """'"name": {...}' with one entry per line and each loop / filter on one line."""
    if compact:
        return json.dumps({name: block})[1:-1]
    one = lambda v: json.dumps(v, ensure_ascii=False).replace('{"', '{ "').replace('}', ' }') \
        if isinstance(v, dict) else json.dumps(v, ensure_ascii=False)
    if not block:
        return f'"{name}": {{}}'
    rows = [f'{pad}{step}{json.dumps(k)}: {one(v)}' for k, v in block.items()]
    return f'"{name}": {{\n' + ",\n".join(rows) + f"\n{pad}}}"


def splice(text: str, old: dict, new: dict):
    """Replace only the vector entries of the text by the named blocks; None if the text cannot be matched."""
    spans = _vector_spans(text)
    keys = [k for c in old.get("components", []) if isinstance(c, dict) for k in c if k in _BLOCK]
    if [s[0] for s in spans] != keys:
        return None
    compact = "\n" not in text.strip()
    nl = "\r\n" if "\r\n" in text else "\n"
    lines = [ln for ln in text.splitlines()[1:] if ln.strip()]
    step = " " * ((len(lines[0]) - len(lines[0].lstrip())) if lines else 2) or "  "
    blocks = []
    for c_old, c_new in zip(old["components"], new["components"]):
        for k in c_old:
            if k in _BLOCK:
                blocks.append(c_new.get(_BLOCK[k]))   # None: the block does not exist for this type
    out, last = [], 0
    for (k, a, b), blk in zip(spans, blocks):
        line_start = text.rfind("\n", 0, a) + 1
        pad = text[line_start:a]
        pad = pad if pad.strip() == "" else ""
        if blk is None:   # drop the entry and its comma
            pre = text[:a].rstrip()
            if pre.endswith(","):
                a = len(pre) - 1
            out.append(text[last:a])
        else:
            out.append(text[last:a])
            out.append(_block_text(_BLOCK[k], blk, pad.lstrip("\r"), step, compact).replace("\n", nl))
        last = b
    out.append(text[last:])
    return "".join(out)


def dump_like(doc, text: str) -> str:
    """Write in the layout of the original file (indent, escaping, final newline), so only the blocks change."""
    lines = [ln for ln in text.splitlines()[1:] if ln.strip()]
    indent = (len(lines[0]) - len(lines[0].lstrip())) if lines else 2
    out = json.dumps(doc, indent=indent or 2, ensure_ascii="\\u" in text)
    return out + ("\n" if text.endswith("\n") else "")


def main() -> int:
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 1
    if args[0] == "--all":
        n = 0
        for f in sorted(Path(args[1]).rglob("*.json")):
            if f.name.endswith(".layout.json"):
                continue
            try:
                if convert_file(f, f):
                    print(f"converted {f}")
                    n += 1
            except (json.JSONDecodeError, UnicodeDecodeError):
                pass
        print(f"{n} file(s) converted")
        return 0
    src = Path(args[0])
    dst = Path(args[1]) if len(args) > 1 else src
    print(f"wrote {dst}" if convert_file(src, dst) else f"{src}: nothing to convert")
    return 0


if __name__ == "__main__":
    sys.exit(main())
