#!/bin/sh
# Portable review gate: run from any POSIX host with sh, Python 3 and a C++20
# compiler. It checks interpreter syntax, Markdown links, personal-path
# hygiene and the portable regression tests. FreeBSD builds, boot tests and
# hardware checks remain manual (see docs/Testing.md).
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$ROOT"

echo "== shell syntax =="
list=""
for path in scripts/*.sh tests/*.sh overlay/usr/local/bin/* overlay/usr/local/sbin/* \
    overlay/etc/rc.d/* userland/polluxdesk/wifi/*.sh; do
    [ -f "$path" ] || continue
    case "$path" in
        *.sh) ;;
        *)
            head -n 1 "$path" 2>/dev/null | grep -q '^#!/bin/sh' || continue
            ;;
    esac
    sh -n "$path" || { echo "syntax error: $path" >&2; exit 1; }
    list="$list $path"
done
if command -v zsh >/dev/null 2>&1; then
    zsh -n overlay/home/shxu/.zprofile
    zsh -n overlay/home/shxu/.zshrc
fi
echo "shell syntax ok"

echo "== shellcheck =="
if command -v shellcheck >/dev/null 2>&1; then
    # Only fail on real errors; style warnings are reviewed in context.
    # shellcheck disable=SC2086
    shellcheck --severity=error --shell=sh $list
    echo "shellcheck ok"
else
    echo "shellcheck not installed; skipped (optional host tool)"
fi

echo "== documentation and hygiene =="
python3 scripts/check_docs.py
if grep -RInE '/Users/|/home/riemannx|projects-main' \
    Makefile scripts overlay userland/polluxdesk config \
    --exclude-dir=docs --exclude='*.md' --exclude=check.sh 2>/dev/null; then
    echo "error: personal or stale source path found" >&2
    exit 1
fi
echo "path hygiene ok"

echo "== portable tests =="
sh tests/run.sh

echo "all portable checks passed"
