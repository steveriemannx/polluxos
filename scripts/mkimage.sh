#!/bin/sh
# Assemble the staged rootfs, kernel and loader into a dd-able UEFI image:
#   polluxos.img (GPT)
#     p1: EFI FAT (EFI/BOOT/BOOTX64.EFI <- loader.efi)
#     p2: freebsd-ufs (rootfs, UFS2)
# Requires FreeBSD base tools makefs and mkimg. This script stages files only;
# a successful invocation is not a boot test (see docs/Testing.md).
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$ROOT"

BUILD="${BUILD:-$ROOT/build}"
DESTDIR="$BUILD/root"
OBJPREFIX="$BUILD/obj"
PREFIX="$BUILD/prefix"
IMG="$BUILD/polluxos.img"
ESP_IMG="$BUILD/efiboot.img"
FS_IMG="$BUILD/rootfs.ufs"
ESP_SIZE="${ESP_SIZE:-260m}"
ESP_DIR="$BUILD/esp"

case "$DESTDIR" in
    ''|/) echo "error: refusing unsafe DESTDIR '$DESTDIR'" >&2; exit 1 ;;
esac
[ -d "$PREFIX/bin" ] || { echo "error: staged prefix not found: $PREFIX/bin (run make userland first)" >&2; exit 1; }
[ -d "$DESTDIR" ] || { echo "error: staged root not found: $DESTDIR (run make kernel world first)" >&2; exit 1; }
for tool in makefs mkimg; do
    command -v "$tool" >/dev/null 2>&1 || { echo "error: required FreeBSD tool missing: $tool" >&2; exit 1; }
done

# 1. Install userland from the staging prefix under /usr/local.
mkdir -p "$DESTDIR/usr/local"
cp -R "$PREFIX"/. "$DESTDIR/usr/local/"

# 2. Apply image defaults and configuration.
[ -d overlay ] && cp -R overlay/. "$DESTDIR/"
cp config/rc.conf "$DESTDIR/etc/rc.conf"

for path in \
    "$DESTDIR/usr/local/bin/polluxdesk" \
    "$DESTDIR/usr/local/bin/polluxdesk-compositor" \
    "$DESTDIR/usr/local/bin/polluxdesk_launcher" \
    "$DESTDIR/usr/local/bin/wayst"; do
    [ -x "$path" ] || { echo "error: staged image is missing $path" >&2; exit 1; }
done

# 3. Kernel and loader from the build object tree.
LOADER_EFI="$(find "$OBJPREFIX" -name loader.efi -path '*efi/loader/loader.efi' -print | head -1)"
[ -n "$LOADER_EFI" ] || { echo "error: loader.efi not found under $OBJPREFIX" >&2; exit 1; }
KERNDIR="$(find "$OBJPREFIX" -name kernel -type d -path '*amd64.*' -print | head -1)"
[ -n "$KERNDIR" ] || { echo "error: kernel build directory not found under $OBJPREFIX" >&2; exit 1; }
mkdir -p "$DESTDIR/boot/kernel"
cp "$KERNDIR/kernel" "$DESTDIR/boot/kernel/kernel"
cp "$KERNDIR"/*.ko "$DESTDIR/boot/kernel/" 2>/dev/null || true

# 4. ESP (FAT) and root (UFS2) partition images.
rm -f "$ESP_IMG" "$FS_IMG" "$IMG"
rm -rf "$ESP_DIR"
mkdir -p "$ESP_DIR/EFI/BOOT"
cp "$LOADER_EFI" "$ESP_DIR/EFI/BOOT/BOOTX64.EFI"
makefs -t msdos -s "$ESP_SIZE" -o volume_label=POLLUXOS "$ESP_IMG" "$ESP_DIR"
makefs -t ufs -o version=2 "$FS_IMG" "$DESTDIR"

# 5. GPT assembly.
mkimg -s gpt \
    -p efi:="$ESP_IMG" \
    -p freebsd-ufs:="$FS_IMG" \
    -o "$IMG"

echo "image: $IMG"
ls -lh "$IMG"
