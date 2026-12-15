r"""Check (and fix) math in the Markdown docs so GitHub renders it.

GitHub applies Markdown before MathJax to plain `$...$` and `$$` math: `\, \; \{ \} \|` lose the backslash,
`_` and `*` can turn into emphasis, and a `$` glued to text or punctuation (`$R$–$L$`) is not read as a
delimiter. Math that Markdown leaves alone:
  * inline:  $`...`$          (a code span between dollars)
  * display: ```math ... ```  (a fenced block)
Inside a table a `|` in math still splits the cell: write `\vert`.

    python tools/check_markdown_math.py            # report problems (exit 1 if any)
    python tools/check_markdown_math.py --fix      # rewrite $...$ -> $`...`$, $$ / \[ blocks -> ```math
"""
import pathlib
import re
import sys

FENCE = re.compile(r'^\s*(```|~~~)')


def tokens(line):
    """Split a line into (kind, text): 'math' ($`...`$), 'code' (`...`), 'plain' ($...$ or $$...$$ inline,
    body only in text), 'text'."""
    out, i, buf = [], 0, []

    def flush():
        if buf:
            out.append(('text', ''.join(buf)))
            buf.clear()
    while i < len(line):
        c = line[i]
        if c == '\\' and i + 1 < len(line):
            buf.append(line[i:i + 2]); i += 2; continue
        if line.startswith('$`', i):
            j = line.find('`$', i + 2)
            if j > 0:
                flush(); out.append(('math', line[i:j + 2])); i = j + 2; continue
        if c == '`':
            n = len(line[i:]) - len(line[i:].lstrip('`'))
            j = line.find('`' * n, i + n)
            if j > 0:
                flush(); out.append(('code', line[i:j + n])); i = j + n; continue
        if c == '$':
            d = '$$' if line.startswith('$$', i) else '$'
            j = i + len(d)
            while j < len(line):
                if line[j] == '\\':
                    j += 2; continue
                if line.startswith(d, j):
                    break
                j += 1
            if j < len(line) and j > i + len(d):
                flush(); out.append(('plain' if d == '$' else 'plain2', line[i + len(d):j])); i = j + len(d); continue
        buf.append(c); i += 1
    flush()
    return out


def as_math(body, in_table):
    body = body.strip()
    if in_table:
        body = re.sub(r'(?<!\\)\|', r'\\vert ', body)
    return '$`' + body + '`$'


def fix_line(line):
    line = re.sub(r'(?<!\\)\\\((.+?)(?<!\\)\\\)', lambda m: '$' + m.group(1).strip() + '$', line)
    table = line.strip().startswith('|')
    return ''.join(as_math(t, table) if k in ('plain', 'plain2') else t for k, t in tokens(line))


def fix_text(src):
    lines = src.split('\n')
    res, in_code, k = [], False, 0
    while k < len(lines):
        line = lines[k]
        if FENCE.match(line):
            in_code = not in_code; res.append(line); k += 1; continue
        if in_code:
            res.append(line); k += 1; continue
        s = line.strip()
        if s in ('$$', r'\[') or (s.startswith('$$') and s.endswith('$$') and len(s) > 4 and s.count('$$') == 2):
            ind = line[:len(line) - len(line.lstrip())]
            if s in ('$$', r'\['):
                close = '$$' if s == '$$' else r'\]'
                j = k + 1
                while j < len(lines) and lines[j].strip() != close:
                    j += 1
                body = lines[k + 1:j]
            else:
                j, body = k, [ind + s[2:-2].strip()]
            res += [ind + '```math'] + body + [ind + '```']
            k = j + 1; continue
        res.append(fix_line(line))
        k += 1
    return '\n'.join(res)


def scan(path):
    issues = []
    in_code = False
    for n, line in enumerate(path.read_text(encoding='utf-8').split('\n'), 1):
        if FENCE.match(line):
            in_code = not in_code; continue
        if in_code:
            continue
        s = line.strip()
        if s == '$$' or s == r'\[':
            issues.append((n, 'display math: use a ```math block', s)); continue
        toks = tokens(line)
        text = ''.join(t for k, t in toks if k == 'text')
        if re.search(r'(?<!\\)\\\(|(?<!\\)\\\[', text):
            issues.append((n, r'\( or \[ delimiters', s[:90]))
        for k, t in toks:
            if k in ('plain', 'plain2'):
                issues.append((n, "plain $...$: use $`...`$", t[:60]))
            if k == 'math' and s.startswith('|') and re.search(r'(?<!\\)\|', t):
                issues.append((n, r'| in table math: use \vert', t[:60]))
        if re.search(r'(?<!\\)\$', text):
            issues.append((n, r'stray $ (write \$ for an amount)', s[:90]))
    return issues


def markdown_files(root):
    """The Markdown files under version control (build trees and dependencies left out)."""
    import subprocess
    try:
        out = subprocess.run(["git", "-C", str(root), "ls-files", "*.md"], capture_output=True, text=True, check=True)
        return sorted(root / f for f in out.stdout.split("\n") if f)
    except (OSError, subprocess.CalledProcessError):
        skip = {"node_modules", "dist", ".work"}
        return sorted(p for p in root.rglob("*.md")
                      if not skip & set(p.parts) and not any(q.startswith("build") for q in p.parts))


if __name__ == "__main__":
    root = pathlib.Path(__file__).resolve().parents[1]
    files = markdown_files(root)
    if "--fix" in sys.argv:
        for p in files:
            raw = p.read_bytes().decode("utf-8")
            crlf = "\r\n" in raw
            text = raw.replace("\r\n", "\n")
            new = fix_text(text)
            if new != text:
                p.write_bytes((new.replace("\n", "\r\n") if crlf else new).encode("utf-8"))
                print("fixed", p.relative_to(root))
    total = 0
    for p in files:
        for n, kind, s in scan(p):
            print(f"{p.relative_to(root)}:{n}: {kind}: {s}")
            total += 1
    print(f"{total} problem(s)")
    sys.exit(1 if total else 0)
