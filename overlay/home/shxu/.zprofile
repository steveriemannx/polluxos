# PolluxOS: on the auto-login tty (ttyv0) with no graphical session yet, start
# the wlroots + dui login screen once. A /tmp marker prevents restarting it in a
# loop after the login screen exits and getty auto-logs-in again.
#
# The session scripts are installed in /usr/local/bin on a running system (see
# overlay/usr/local/bin in the repository); a development machine keeps them in
# ~/.local/bin, which is the fallback below.

if [ "$(tty)" = "/dev/ttyv0" ] && [ -z "$DISPLAY" ] && [ -z "$WAYLAND_DISPLAY" ]; then
    BINDIR="${POLLUXDESK_BINDIR:-/usr/local/bin}"
    if [ ! -x "$BINDIR/polluxdesk-compositor-greeter" ] &&
       [ -x "$HOME/.local/bin/polluxdesk-compositor-greeter" ]; then
        BINDIR="$HOME/.local/bin"
    fi
    export POLLUXDESK_BINDIR="$BINDIR"
    export PATH="$BINDIR:$PATH"
    # VirtualBox's VMSVGA adapter has no FreeBSD DRM driver, so /dev/dri is
    # absent. Prefer a headless Wayland compositor served over VNC (wayvnc);
    # fall back to the X11 backend inside Xorg if that helper is not installed.
    if [ ! -c /dev/dri/card0 ] && [ ! -c /dev/dri/card1 ]; then
        if [ -x /usr/local/bin/polluxdesk-headless-session ]; then
            exec /usr/local/bin/polluxdesk-headless-session
        fi
        if [ -x /usr/local/bin/polluxdesk-x11-session ]; then
            exec /usr/local/bin/startx /usr/local/bin/polluxdesk-x11-session -- :0 -config xorg-polluxos.conf -nolisten tcp > "$HOME/polluxos-x11-start.log" 2>&1
        fi
    fi
    # /tmp is persistent on this installation, so a plain marker survives
    # reboot and would incorrectly suppress the login screen. Store the greeter
    # PID and only treat the marker as active while that process lives.
    greeted_pid=""
    if [ -f /tmp/polluxdesk-greeted ]; then
        read -r greeted_pid < /tmp/polluxdesk-greeted || greeted_pid=""
    fi
    # A PID alone is not proof: on reboot it may have been reused by an
    # unrelated early process, which sent the boot into wait-session for its
    # 12-second grace period (a black screen before the login screen appeared).
    if [ -n "$greeted_pid" ] && kill -0 "$greeted_pid" 2>/dev/null &&
       ps -o command= -p "$greeted_pid" 2>/dev/null | grep -q "polluxdesk-"; then
        exec "$BINDIR/polluxdesk-wait-session"
    fi
    if pgrep -f "polluxdesk-compositor-desktop" >/dev/null 2>&1 || \
       pgrep -f "session-switch" >/dev/null 2>&1 || \
       pgrep -x Xorg >/dev/null 2>&1; then
        exec "$BINDIR/polluxdesk-wait-session"
    fi
    printf '%s\n' "$$" > /tmp/polluxdesk-greeted
    exec "$BINDIR/polluxdesk-compositor-greeter"
fi
