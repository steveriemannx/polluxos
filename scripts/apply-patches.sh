#!/bin/sh
# Apply patches/*.patch in filename order to base/freebsd-src. Patches are
# produced by git format-patch with paths relative to the FreeBSD tree.
# An already-applied patch is detected with git apply --reverse --check and
# skipped, so repeated builds are safe. Refuse to overwrite local edits.
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
BASE="$ROOT/base/freebsd-src"

[ -d "$BASE/.git" ] || [ -f "$BASE/.git" ] || {
    echo "error: base/freebsd-src is not initialized (run sh scripts/fetch.sh)" >&2
    exit 1
}
cd "$BASE"
if ! git diff --quiet || ! git diff --cached --quiet; then
    echo "error: base/freebsd-src has uncommitted or staged changes; clean or inspect them before applying patches" >&2
    exit 1
fi

for p in "$ROOT"/patches/*.patch; do
    [ -e "$p" ] || continue
    if git apply --reverse --check "$p" 2>/dev/null; then
        echo "skip  $(basename "$p") (already applied)"
    else
        echo "apply $(basename "$p")"
        git apply "$p"
    fi
done
echo "patches applied"
