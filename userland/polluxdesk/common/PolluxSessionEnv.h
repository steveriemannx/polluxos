#pragma once

#include <pwd.h>
#include <unistd.h>

#include <cstdlib>
#include <string>

// The environment a login session hands to its children.
//
// A terminal prints the prompt of the shell it starts and nothing else: wayst
// execs $SHELL, and an interactive sh(1) that was not given ENV prints the
// bare "$ " sh(1) hard-codes.  zsh and bash read their own dotfiles, but only
// if $SHELL is the account's login shell.  The desktop's login client scrubs
// the environment it inherits, so the session ended up with SHELL=/bin/sh and
// no ENV: every terminal opened from the dock or the menu fell back to "$ "
// instead of the user's prompt (polluxos:/current/directory% for zsh).
//
// login(1) sets the session's shell from the password database and points
// sh(1) at its rc file.  Redo that once, before the desktop shell launches
// anything, so every child process (the terminal, vim, ssh, the file manager's
// "open terminal", ...) sees what a console login would.
inline void ApplyLoginSessionEnvironment() {
    // The account's shell, not whatever the parent process happened to
    // export: a scrubbed /bin/sh would make every terminal fall back to
    // sh(1)'s default prompt, no matter what the user configured in chsh(1).
    // A nologin(8) shell is left alone -- there is nothing to start a
    // terminal with.
    if (struct passwd* pw = ::getpwuid(::getuid());
        pw && pw->pw_shell && pw->pw_shell[0] == '/' &&
        ::access(pw->pw_shell, X_OK) == 0) {
        ::setenv("SHELL", pw->pw_shell, 1);
    }

    // sh(1) reads ~/.shrc for interactive shells only when ENV names it, and
    // only when it is readable; keep an ENV a login shell already provided.
    const char* env = ::getenv("ENV");
    if (!env || !*env) {
        const char* home = ::getenv("HOME");
        if (home && *home) {
            const std::string shrc = std::string(home) + "/.shrc";
            if (::access(shrc.c_str(), R_OK) == 0) {
                ::setenv("ENV", shrc.c_str(), 1);
            }
        }
    }
}
