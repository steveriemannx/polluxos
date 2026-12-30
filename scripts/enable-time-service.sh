#!/bin/sh
# Install and start pollux-timed on a development machine. The image already
# carries the daemon and its rc.d script. Run once as root.
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
export PATH
umask 022
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"

if [ "$(id -u)" -ne 0 ]; then
    echo "pollux-timed needs root: rerun with doas or sudo" >&2
    exit 1
fi

install -m 755 "$ROOT/overlay/usr/local/sbin/pollux-timed" /usr/local/sbin/pollux-timed
install -m 755 "$ROOT/overlay/etc/rc.d/pollux_timed" /etc/rc.d/pollux_timed

sysrc pollux_timed_enable=YES
service pollux_timed restart 2>/dev/null || service pollux_timed start

echo
echo "pollux-timed is running; Settings > Date & Time can set the clock."
service pollux_timed status || true
