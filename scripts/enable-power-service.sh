#!/bin/sh
# Install and start pollux-powerd on a development machine. The image already
# carries the daemon and its rc.d script. Run once as root.
set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
export PATH
umask 022
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"

if [ "$(id -u)" -ne 0 ]; then
    echo "pollux-powerd needs root: rerun with doas or sudo" >&2
    exit 1
fi

install -m 755 "$ROOT/overlay/usr/local/sbin/pollux-powerd" /usr/local/sbin/pollux-powerd
install -m 755 "$ROOT/overlay/etc/rc.d/pollux_powerd" /etc/rc.d/pollux_powerd

sysrc pollux_powerd_enable=YES
service pollux_powerd restart 2>/dev/null || service pollux_powerd start

echo "pollux-powerd is running; sleep and power requests are available."
service pollux_powerd status || true
