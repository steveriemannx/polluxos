#!/bin/sh
# Compatibility wrapper for environments that invoke scripts/build.sh directly.
# The supported build path is the top-level Makefile; this delegates to it so
# the base, userland and image stages cannot drift apart.
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$ROOT"
exec "${MAKE:-make}" image "$@"
