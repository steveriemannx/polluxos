#!/bin/sh
# Install and start pollux-timed on a development machine.
#
# The image does not need this: scripts/mkimage.sh copies overlay/ into the
# rootfs and config/rc.conf enables the service at boot.  A machine that runs
# the desktop straight out of the build tree has neither, and Settings >
# 日期与时间 can only change the desktop's own TZ (no root) until the daemon
# exists.  Run this once as root to give that machine the other half:
#
#     doas sh scripts/enable-time-service.sh
#
# It copies the daemon and its rc.d script, enables the service and starts it.
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)

if [ "$(id -u)" -ne 0 ]; then
    echo "pollux-timed needs root: rerun with doas or sudo" >&2
    exit 1
fi

install -m 755 "$ROOT/overlay/usr/local/sbin/pollux-timed" \
    /usr/local/sbin/pollux-timed
install -m 755 "$ROOT/overlay/etc/rc.d/pollux_timed" \
    /etc/rc.d/pollux_timed

sysrc pollux_timed_enable=YES
service pollux_timed restart 2>/dev/null || service pollux_timed start

echo
echo "pollux-timed is running; Settings > 日期与时间 can now set the clock."
service pollux_timed status || true
