#!/bin/sh
# Boot a built image in QEMU for development checks. Supply UEFI firmware
# explicitly (for example with -bios or -drive if=pflash) or pass additional
# QEMU arguments after the script name.
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
IMG="${IMG:-$ROOT/build/polluxos.img}"

[ -f "$IMG" ] || { echo "error: $IMG does not exist; run make image first" >&2; exit 1; }
command -v qemu-system-x86_64 >/dev/null 2>&1 || {
    echo "error: qemu-system-x86_64 not found in PATH" >&2
    exit 1
}

M="${M:-4096}"
SMP="${SMP:-4}"

exec qemu-system-x86_64 \
    -m "$M" -smp "$SMP" \
    -drive file="$IMG",format=raw,if=virtio \
    -netdev user,id=net0 -device virtio-net-pci,netdev=net0 \
    -serial mon:stdio \
    "$@"
