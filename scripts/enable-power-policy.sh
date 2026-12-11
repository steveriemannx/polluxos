#!/bin/sh
# Apply the system power policy on a development machine.
#
# The image gets this from config/rc.conf; a machine that runs the desktop
# straight out of the build tree has neither powerd nor the C-state settings
# enabled, so the CPU stays at its top frequency and only enters C1.  On the
# Ryzen build host that is the difference between a quiet fan and one that
# never spins down, even with the session idle.
#
# Run this once as root:
#
#     doas sh scripts/enable-power-policy.sh
#
# It enables powerd (frequency scaling), allows the deep idle states, loads
# amdtemp so the package temperature is readable, and prints what it did.
set -e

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
echo "Give it a minute at idle: the fan should spin down once the package"
echo "gets cold.  Anything that keeps two cores busy still keeps it warm --"
echo "the compositor using the pixman renderer is the other half."
