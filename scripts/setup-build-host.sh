#!/bin/sh
# Prepare a FreeBSD 15.x host for base and userland builds. Run as root.
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
export PATH
umask 022

if [ "$(id -u)" -ne 0 ]; then
    echo "error: run this script as root (for example doas sh scripts/setup-build-host.sh)" >&2
    exit 1
fi

case "$(uname -s)" in
    FreeBSD) ;;
    *) echo "error: FreeBSD host required (current: $(uname -s))" >&2; exit 1 ;;
esac

PKGS="git cmake ninja pkgconf python3 wayland wayland-protocols mesa-libs"
pkg install -y $PKGS

echo
echo "dui dependency check (optional):"
echo "  pkg-config --exists wayland-client wayland-egl wayland-cursor && echo ok"
echo
echo "Build host ready. Next: clone polluxos and run make."
