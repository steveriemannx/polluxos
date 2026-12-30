#pragma once

#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__FreeBSD__)
#include <sys/sysctl.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <cstdlib>
#include <cstring>
#include <string>

#ifndef POLLUX_DEFAULT_BINDIR
#define POLLUX_DEFAULT_BINDIR "/usr/local/bin"
#endif

// Portable discovery for PolluxOS desktop binaries and per-user files.
//
// Installed systems place every client in /usr/local/bin. A development build
// can select its binary directory with POLLUXDESK_BINDIR; otherwise the
// directory containing the running executable is used. POLLUX_BIN expands to
// a POSIX-shell parameter expansion, so command strings passed to /bin/sh
// resolve the same directory as direct exec calls.
#define POLLUX_BIN "${POLLUXDESK_BINDIR:-" POLLUX_DEFAULT_BINDIR "}"

#define POLLUX_WIFI_SETUP "/usr/local/sbin/enable-control-interface.sh"

inline std::string PolluxHomeDir()
{
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
        return std::string(home);
    }
    struct passwd pwd;
    struct passwd* result = nullptr;
    char buffer[4096];
    if (::getpwuid_r(::getuid(), &pwd, buffer, sizeof(buffer), &result) == 0 &&
        result != nullptr && result->pw_dir != nullptr &&
        result->pw_dir[0] != '\0') {
        return std::string(result->pw_dir);
    }
    return std::string("/tmp");
}

inline std::string PolluxExecutableDir()
{
    char raw[4096];
    raw[0] = '\0';
#if defined(__FreeBSD__)
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
    size_t size = sizeof(raw) - 1;
    if (::sysctl(mib, 4, raw, &size, nullptr, 0) != 0) {
        raw[0] = '\0';
    }
#elif defined(__linux__)
    const ssize_t n = ::readlink("/proc/self/exe", raw, sizeof(raw) - 1);
    if (n > 0) {
        raw[n] = '\0';
    }
#elif defined(__APPLE__)
    uint32_t size = sizeof(raw) - 1;
    if (_NSGetExecutablePath(raw, &size) != 0) {
        raw[0] = '\0';
    }
#endif
    if (raw[0] == '\0') {
        return std::string();
    }
    char resolved[4096];
    if (::realpath(raw, resolved) != nullptr) {
        std::memset(raw, 0, sizeof(raw));
        std::strncpy(raw, resolved, sizeof(raw) - 1);
    }
    char* slash = std::strrchr(raw, '/');
    if (slash == nullptr || slash == raw) {
        return std::string();
    }
    *slash = '\0';
    return std::string(raw);
}

inline bool PolluxIsExecutable(const std::string& path)
{
    struct stat st;
    return !path.empty() && ::stat(path.c_str(), &st) == 0 &&
           S_ISREG(st.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

inline std::string PolluxResolveBinary(const char* name)
{
    if (name == nullptr || name[0] == '\0') {
        return std::string();
    }
    const char* bindir = std::getenv("POLLUXDESK_BINDIR");
    if (bindir != nullptr && bindir[0] != '\0') {
        const std::string candidate = std::string(bindir) + "/" + name;
        if (PolluxIsExecutable(candidate)) {
            return candidate;
        }
    }
    const std::string exeDir = PolluxExecutableDir();
    if (!exeDir.empty()) {
        const std::string candidate = exeDir + "/" + name;
        if (PolluxIsExecutable(candidate)) {
            return candidate;
        }
    }
    const std::string installed = std::string(POLLUX_DEFAULT_BINDIR) + "/" + name;
    if (PolluxIsExecutable(installed)) {
        return installed;
    }
    const std::string user = PolluxHomeDir() + "/.local/bin/" + name;
    if (PolluxIsExecutable(user)) {
        return user;
    }
    return installed;
}

// Publish the directory that holds this process so shells and child clients
// launched from it resolve sibling PolluxOS binaries, whether installed or in
// a development build tree. An explicit POLLUXDESK_BINDIR always wins.
inline void PolluxEnsureBindirEnv()
{
    const char* existing = std::getenv("POLLUXDESK_BINDIR");
    if (existing != nullptr && existing[0] != '\0') {
        return;
    }
    const std::string exeDir = PolluxExecutableDir();
    if (!exeDir.empty() && PolluxIsExecutable(exeDir + "/polluxdesk")) {
        ::setenv("POLLUXDESK_BINDIR", exeDir.c_str(), 1);
    } else if (PolluxIsExecutable(std::string(POLLUX_DEFAULT_BINDIR) + "/polluxdesk")) {
        ::setenv("POLLUXDESK_BINDIR", POLLUX_DEFAULT_BINDIR, 1);
    }
}

// Compatibility helper for callers that only need to expand the legacy
// "$HOME" prefix in a configured path.
inline std::string PolluxHomePath(const char* path)
{
    const std::string text(path != nullptr ? path : "");
    const std::string prefix("$HOME");
    if (text.compare(0, prefix.size(), prefix) == 0) {
        return PolluxHomeDir() + text.substr(prefix.size());
    }
    return text;
}
