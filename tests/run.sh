#!/bin/sh
# Run portable regression tests from any POSIX host with a C++20 compiler.
# FreeBSD-only desktop and image checks remain manual (see docs/Testing.md).
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/pollux-tests.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT INT TERM HUP

CXX="${CXX:-c++}"
command -v "$CXX" >/dev/null 2>&1 || { echo "error: C++ compiler not found (set CXX)" >&2; exit 1; }

"$CXX" -std=c++20 -Wall -Wextra -Werror \
    -I"$ROOT/userland/polluxdesk/common" \
    "$ROOT/tests/cpp_tests.cpp" -o "$TMP/cpp_tests"
"$TMP/cpp_tests"
echo "header tests passed"

sh "$ROOT/tests/service_tests.sh"
