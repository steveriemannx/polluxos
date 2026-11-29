#pragma once

#include <cstdlib>
#include <string>

// Single source of truth for where polluxdesk's own binaries are installed.
//
// Adjacent string literal concatenation means POLLUX_BIN "/polluxdesk_files"
// is a compile-time constant, so it can be used inside the static const
// command tables that the dock and menu are built from.
//
// Keep this in step with the session scripts in ~/.local/bin if the build
// tree ever moves again: the shell, the launchpad and every menu entry that
// starts a PolluxOS app all resolve through here.
#define POLLUX_BIN "$HOME/projects-main/polluxos/build/polluxdesk/bin"

// The login screen. The shell starts it on logout: the greeter compositor stays
// up and adopts it as the next client, so this is the login session's client,
// not a program to run inside the desktop.
#define POLLUX_LAUNCHER POLLUX_BIN "/polluxdesk_launcher"

// A few call sites exec() a PolluxOS binary directly instead of handing the
// command line to a shell, so the literal "$HOME" above has to be expanded
// here. Only the leading home directory ever needs expanding.
inline std::string PolluxHomePath(const char* path)
{
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') {
        home = "/home/shxu";
    }
    const std::string text(path);
    const std::string prefix("$HOME");
    if (text.compare(0, prefix.size(), prefix) == 0) {
        return std::string(home) + text.substr(prefix.size());
    }
    return text;
}

// The one-time, root-run script that lets the Wi-Fi window change networks
// without a password.  The window prints this path when the control interface
// is missing, because a hint that says "see the documentation" helps nobody.
#define POLLUX_WIFI_SETUP \
    "$HOME/projects-main/polluxos/userland/polluxdesk/wifi/enable-control-interface.sh"
