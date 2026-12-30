#!/bin/sh
# Apply the system power policy on a development machine. The image gets the
# same settings from config/rc.conf. Run once as root.
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
export PATH
umask 022

if [ "$(id -u)" -ne 0 ]; then
    echo "the power policy needs root: rerun with doas or sudo" >&2
    exit 1
fi

sysrc powerd_enable=YES
sysrc performance_cx_lowest=Cmax
sysrc economy_cx_lowest=Cmax
sysrc kld_list+=amdtemp

kldload amdtemp 2>/dev/null || true
service powerd restart 2>/dev/null || service powerd start

echo
echo "cpu frequency:"
sysctl dev.cpu.0.freq dev.cpu.0.freq_levels 2>/dev/null || true
echo "idle state:"
sysctl hw.acpi.cpu.cx_lowest 2>/dev/null || true
echo "temperatures:"
sysctl -a 2>/dev/null | grep -E '^dev\.cpu\.[0-9]+\.temperature' || \
    echo "  (amdtemp did not attach; check kldstat)"
echo
echo "powerd:"
service powerd status 2>&1 | tail -2 || true
echo
echo "Allow a minute at idle for the package to cool. The pixman renderer"
echo "and a permanently busy core keep the fan active even when idle."
