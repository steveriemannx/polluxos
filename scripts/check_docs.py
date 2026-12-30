#!/usr/bin/env python3
"""Check relative Markdown links and the documentation index.

Portable: only the Python standard library is required. This is intentionally
limited to structural checks (file existence and index coverage); reviewers
still verify commands and behavior against the implementation.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parent.parent
INDEX = ROOT / "docs" / "Summary.md"
LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
REF_RE = re.compile(r"^\s*\[[^\]]+\]:\s*(\S+)")
FENCE_RE = re.compile(r"^\s*```")


def markdown_files() -> list[Path]:
    files: list[Path] = []
    for name in ("README.md", "CONTRIBUTING.md", "SECURITY.md", "CHANGELOG.md"):
        path = ROOT / name
        if path.exists():
            files.append(path)
    files.extend(sorted((ROOT / "docs").rglob("*.md")))
    for path in sorted((ROOT / "userland" / "polluxdesk").rglob("*.md")):
        files.append(path)
    for path in sorted((ROOT / "patches").glob("*.md")):
        files.append(path)
    return files


def strip_code_fences(text: str) -> str:
    kept: list[str] = []
    in_fence = False
    for line in text.splitlines():
        if FENCE_RE.match(line):
            in_fence = not in_fence
            continue
        if not in_fence:
            kept.append(re.sub(r"`[^`]*`", "", line))
    return "\n".join(kept)


def check_links(path: Path) -> list[str]:
    errors: list[str] = []
    text = strip_code_fences(path.read_text(encoding="utf-8", errors="replace"))
    for lineno, line in enumerate(text.splitlines(), 1):
        targets: list[str] = []
        for match in LINK_RE.finditer(line):
            targets.append(match.group(1))
        ref = REF_RE.match(line)
        if ref:
            targets.append(ref.group(1))
        for raw in targets:
            target = raw.strip()
            if target.startswith("<") and ">" in target:
                target = target[1:target.index(">")]
            else:
                target = target.split()[0] if target.split() else ""
            if not target or target.startswith("#"):
                continue
            if re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*:", target):
                continue
            path_part = unquote(target.split("#", 1)[0])
            if not path_part:
                continue
            if path_part.startswith("/"):
                resolved = ROOT / path_part.lstrip("/")
            else:
                resolved = (path.parent / path_part).resolve()
            if not resolved.exists():
                errors.append(f"{path.relative_to(ROOT)}:{lineno}: missing link target {target}")
    return errors


def check_index() -> list[str]:
    errors: list[str] = []
    if not INDEX.exists():
        return ["docs/Summary.md is missing"]
    index_text = strip_code_fences(INDEX.read_text(encoding="utf-8", errors="replace"))
    for path in sorted((ROOT / "docs").glob("*.md")):
        if path == INDEX:
            continue
        rel = path.name
        if rel not in index_text:
            errors.append(f"docs/Summary.md does not link {rel}")
    return errors


def main() -> int:
    errors: list[str] = []
    for path in markdown_files():
        errors.extend(check_links(path))
    errors.extend(check_index())
    if errors:
        print("\n".join(errors), file=sys.stderr)
        print(f"{len(errors)} documentation link error(s)", file=sys.stderr)
        return 1
    print("documentation links ok")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
