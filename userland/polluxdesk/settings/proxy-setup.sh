#!/bin/sh
# Install per-user integration for the Network panel on FreeBSD.
set -eu
dir=$HOME/.config/polluxdesk
mkdir -p "$dir"
touch "$HOME/.shrc"
if ! grep -Fq '# PolluxDesk network proxy' "$HOME/.shrc"; then
    cat >> "$HOME/.shrc" <<'EOF'

# PolluxDesk network proxy
if [ -f "$HOME/.config/polluxdesk/clash-enabled" ]; then
    export http_proxy=http://127.0.0.1:7897 https_proxy=http://127.0.0.1:7897
    export ALL_PROXY=socks5h://127.0.0.1:7897
    export no_proxy=localhost,127.0.0.1,::1
fi
EOF
fi
launcher=$HOME/.local/bin/chrome-wayland
if [ -f "$launcher" ] && ! grep -Fq 'polluxdesk/clash-enabled' "$launcher"; then
    grep -q '^exec /usr/local/bin/chrome ' "$launcher" || exit 1
    cp -p "$launcher" "$launcher.before-pollux-$(date +%s)"
    sed -i '' -e '/^[[:space:]]*--proxy-server=http:\/\/127\.0\.0\.1:7897 /d' \
        -e '/^exec \/usr\/local\/bin\/chrome /i\
if [ -f "$HOME/.config/polluxdesk/clash-enabled" ]; then\
    set -- --proxy-server=http://127.0.0.1:7897 "$@"\
fi
' "$launcher"
    sh -n "$launcher"
fi
