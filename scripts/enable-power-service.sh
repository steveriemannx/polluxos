#!/bin/sh
# Install and start pollux-powerd on a development machine.
#
# The image does not need this: scripts/mkimage.sh copies overlay/ into the
# rootfs and config/rc.conf enables the service at boot.  A machine that runs
# the desktop straight out of the build tree has neither, so automatic sleep
# and the Battery settings panel's sleep buttons cannot do anything until the
# daemon exists.  Run this once as root to give that machine the privileged
# half:
#
#     doas sh scripts/enable-power-service.sh
#
# It copies the daemon and its rc.d script, enables the service and starts it.
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)

if [ "$(id -u)" -ne 0 ]; then
    echo "pollux-powerd needs root: rerun with doas or sudo" >&2
    exit 1
fi

install -m 755 "$ROOT/overlay/usr/local/sbin/pollux-powerd" \
    /usr/local/sbin/pollux-powerd
install -m 755 "$ROOT/overlay/etc/rc.d/pollux_powerd" \
    /etc/rc.d/pollux_powerd

sysrc pollux_powerd_enable=YES
service pollux_powerd restart 2>/dev/null || service pollux_powerd start

echo "pollux-powerd is running; automatic sleep and the Battery panel can"
echo "now suspend, hibernate and power off this machine."
service pollux_powerd status || true
