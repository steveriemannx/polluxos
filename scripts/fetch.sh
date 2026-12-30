#!/bin/sh
# Initialize or update the pinned submodules. base/freebsd-src is large, so a
# shallow checkout is used. config/base.sha optionally pins a full commit SHA.
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$ROOT"

git submodule update --init --depth 1 base/freebsd-src
if git config --file .gitmodules --get submodule.userland/dui.url >/dev/null 2>&1; then
    git submodule update --init --depth 1 userland/dui
fi

BASE="$ROOT/base/freebsd-src"
if [ -f config/base.sha ]; then
    SHA="$(tr -d '[:space:]' < config/base.sha)"
    case "$SHA" in
        ''|*[!0-9a-fA-F]*) echo "error: config/base.sha must contain one 40-character commit SHA" >&2; exit 1 ;;
    esac
    [ "${#SHA}" -eq 40 ] || { echo "error: config/base.sha must be 40 hex characters" >&2; exit 1; }
    git -C "$BASE" fetch --depth 1 origin "$SHA"
    git -C "$BASE" checkout "$SHA"
    echo "base pinned to $SHA (config/base.sha)"
fi

echo "fetch done:"
echo "  base:  $(git -C "$BASE" rev-parse --short HEAD) $(git -C "$BASE" describe --always 2>/dev/null || true)"
echo "  dui:   $(git -C "$ROOT/userland/dui" rev-parse --short HEAD)"
