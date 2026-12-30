#pragma once

// Desktop entries (.desktop) and the icons an app should show.
//
// One implementation, three users: the shell's Dock, the shell's launchpad
// overlay and the standalone launchpad.  They used to carry two copies of this
// scan, and the Dock carried none -- so a running application that has a
// desktop entry got its real icon in the launchpad and a generic one in the
// Dock.  Both now resolve through here, which is what "the Dock and the panel
// show the same icon" needs.
//
// A .desktop entry gives the launchpad a name, a command line and an icon
// *name*; the icon name has to be searched for in the hicolor themes (and
// pixmaps), and PolluxOS prefers its own embedded SVGs for the applications it
// ships with.  The rules are small but fiddly, and they belong in one place.

#include "dui/dui.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace pollux
{

/** One launchable desktop entry. */
struct DesktopApp
{
    U8String name;   // Name= (display name)
    U8String exec;   // Exec= with field codes stripped
    U8String icon;   // resolved resource path or file path
    U8String id;     // file name without ".desktop"; Wayland clients often
                     // use it as their app_id ("dsh-desktop", ...)
};

/** Parse one key=value line of a .desktop file into @p value. */
inline bool ParseDesktopKey(const std::string& line, const char* key,
                            U8String& value)
{
    const size_t keyLen = std::strlen(key);
    if (line.compare(0, keyLen, key) != 0 || line[keyLen] != '=') {
        return false;
    }
    value = U8String(line.substr(keyLen + 1));
    return true;
}

/** Strip freedesktop field codes (%f %F %u %U %d %D %n %N %i %c %k %v %m) that
 *  /bin/sh cannot interpret. */
inline void StripExecFieldCodes(U8String& exec)
{
    U8String out;
    out.reserve(exec.size());
    for (size_t i = 0; i < exec.size(); ++i) {
        if (exec[i] == '%' && i + 1 < exec.size()) {
            ++i;   // skip the code char
            continue;
        }
        out.push_back(exec[i]);
    }
    exec = out;
}

inline void UseDefaultTerminal(U8String& exec)
{
    if (exec == "foot") {
        exec = "wayst";
    } else if (exec.compare(0, 5, "foot ") == 0) {
        exec.replace(0, 4, "wayst");
    }
}

/** Chromium is started on the Wayland ozone platform from every launcher.
 *
 *  The package's .desktop entry is a bare `chrome %U`: Chromium then picks its
 *  platform from the environment, which on this desktop means X11 through
 *  Xwayland -- a window the compositor does not manage, so it gets no system
 *  titlebar and the compositor's pinyin input never reaches it. The flags are
 *  what the Dock passes (see PolluxOSForm's browser tile), so the launchpad and
 *  Spotlight produce the same window as the Dock does. */
inline void UseWaylandBrowser(U8String& exec)
{
    size_t begin = exec.find_first_not_of(" \t");
    if (begin == U8String::npos) {
        return;
    }
    size_t end = exec.find_first_of(" \t", begin);
    U8String program = exec.substr(begin, end == U8String::npos
                                            ? U8String::npos
                                            : end - begin);
    if (program.size() >= 2 && program.front() == '"' && program.back() == '"') {
        program = program.substr(1, program.size() - 2);
    }
    const size_t slash = program.find_last_of('/');
    if (slash != U8String::npos) {
        program = program.substr(slash + 1);
    }
    const U8String browsers[] = {
        "chrome", "chromium", "chromium-browser", "google-chrome",
    };
    bool browser = false;
    for (const U8String& name : browsers) {
        if (program == name) {
            browser = true;
            break;
        }
    }
    if (!browser || exec.find("--ozone-platform") != U8String::npos) {
        return;
    }
    exec += " --ozone-platform=wayland --enable-wayland-ime";
}

/** PolluxOS ships a small embedded icon set; the launchpad and the Dock prefer
 *  these polished SVGs over system icons for the apps we know. */
inline U8String MapKnownPolluxIcon(const U8String& name, const U8String& exec)
{
    const U8String iconNames[] = {
        "utilities-terminal", "x-terminal-emulator", "org.gnome.Terminal",
        "org.kde.konsole", "kitty", "alacritty", "foot",
        "org.gnome.Nautilus", "nautilus", "file-manager",
        "org.xfce.thunar", "thunar",
        "org.gnome.gedit", "gedit", "vim", "org.vim.vim",
        "org.gnome.gvim", "com.visualstudio.code", "code",
        "firefox", "firefox-esr", "org.mozilla.firefox",
        "chromium", "google-chrome", "brave-browser", "epiphany",
        "org.gnome.Settings", "gnome-control-center",
        "preferences-system", "xfce4-settings", "org.kde.systemsettings",
    };
    const U8String polluxdeskIcons[] = {
        "polluxdesk/icons/terminal.svg",
        "polluxdesk/icons/files.svg",
        "polluxdesk/icons/editor.svg",
        "polluxdesk/icons/browser.svg",
        "polluxdesk/icons/settings.svg",
    };
    const int kGroupStart[] = { 0, 7, 12, 19, 26 };
    const int kGroupCount[] = { 7, 5, 7, 7, 5 };

    if (name == "终端" || exec == "wayst" ||
        exec.compare(0, 6, "wayst ") == 0) {
        return "polluxdesk/icons/terminal.svg";
    }
    if (name == "文件" || name == "Files" ||
        name == "Nautilus" || name == "Thunar") {
        return "polluxdesk/icons/files.svg";
    }
    if (name == "编辑器" || name == "Vim" ||
        name == "Editor" || name == "Gedit") {
        return "polluxdesk/icons/editor.svg";
    }
    if (name == "Chromium" || name == "Google Chrome" ||
        exec == "chrome" || exec == "chromium") {
        return "polluxdesk/icons/chromium.png";
    }
    if (name == "浏览器" || name == "Firefox" ||
        name == "Browser") {
        return "polluxdesk/icons/browser.svg";
    }
    if (name == "设置" || name == "屏幕与外观" ||
        name == "Settings" || name == "System Settings") {
        return "polluxdesk/icons/settings.svg";
    }

    // Search the .desktop Icon= names as well.
    for (int g = 0; g < 5; ++g) {
        for (int i = 0; i < kGroupCount[g]; ++i) {
            if (iconNames[kGroupStart[g] + i] == exec ||
                iconNames[kGroupStart[g] + i] == name ||
                (!exec.empty() &&
                 exec.find(iconNames[kGroupStart[g] + i].c_str()) !=
                     U8String::npos)) {
                return polluxdeskIcons[g];
            }
        }
    }
    return U8String();
}

/** Resolve a .desktop Icon= value: a resource path, an absolute file, or a
 *  theme icon name looked up in hicolor/pixmaps. */
inline U8String ResolveDesktopIcon(const U8String& name, const U8String& exec,
                                   const U8String& icon)
{
    U8String known = MapKnownPolluxIcon(name, exec);
    if (!known.empty()) {
        return known;
    }

    if (icon.empty()) {
        return "polluxdesk/icons/app-generic.svg";
    }
    if (icon.find('/') != U8String::npos) {
        struct stat st;
        if (stat(icon.c_str(), &st) == 0) {
            return icon;
        }
    }
    const char* home = std::getenv("HOME");
    const U8String roots[] = {
        "/usr/local/share/icons/hicolor", "/usr/share/icons/hicolor",
        "/usr/local/share/pixmaps", "/usr/share/pixmaps",
        home != nullptr ? U8String(home) + "/.local/share/icons/hicolor"
                        : U8String(),
    };
    const char* sizes[] = { "256x256", "128x128", "64x64", "48x48", "32x32",
                            "scalable" };
    const char* exts[] = { ".png", ".svg" };
    for (const U8String& root : roots) {
        if (root.empty()) {
            continue;
        }
        for (const char* size : sizes) {
            for (const char* ext : exts) {
                U8String candidate = root + "/" + size + "/apps/" + icon + ext;
                if (access(candidate.c_str(), R_OK) == 0) {
                    return candidate;
                }
            }
        }
        for (const char* ext : exts) {
            U8String candidate = root + "/" + icon + ext;
            if (access(candidate.c_str(), R_OK) == 0) {
                return candidate;
            }
        }
    }
    return "polluxdesk/icons/app-generic.svg";
}

/** Every visible desktop entry, sorted by display name. */
inline void ScanDesktopApps(std::vector<DesktopApp>& apps)
{
    const char* home = std::getenv("HOME");
    std::vector<U8String> dirs;
    // User overrides first: a ~/.local/share/applications entry with the
    // same Name as a system one used to be discarded as a duplicate.
    // That made the Chromium panel tile run the system Exec (plain
    // `chrome`, no Wayland flag), which fails in PolluxDesk.
    if (home != nullptr && home[0] != '\0') {
        dirs.push_back(U8String(home) + "/.local/share/applications");
    }
    dirs.push_back("/usr/local/share/applications");
    dirs.push_back("/usr/share/applications");

    for (const U8String& dir : dirs) {
        DIR* dp = opendir(dir.c_str());
        if (dp == nullptr) {
            continue;
        }
        struct dirent* ent = nullptr;
        while ((ent = readdir(dp)) != nullptr) {
            const char* name = ent->d_name;
            const size_t len = std::strlen(name);
            if (len < 8 || std::strcmp(name + len - 8, ".desktop") != 0) {
                continue;
            }
            std::string path = dir.c_str();
            path += "/";
            path += name;

            FILE* fp = fopen(path.c_str(), "r");
            if (fp == nullptr) {
                continue;
            }
            U8String displayName, exec, icon;
            bool noDisplay = false;
            bool hidden = false;
            bool inMainSection = false;
            char line[1024];
            while (fgets(line, sizeof(line), fp) != nullptr) {
                size_t slen = std::strlen(line);
                while (slen > 0 &&
                       (line[slen - 1] == '\n' || line[slen - 1] == '\r')) {
                    line[--slen] = '\0';
                }
                const std::string strLine(line);
                if (strLine.empty() || strLine[0] == '#') {
                    continue;
                }
                if (strLine[0] == '[') {
                    inMainSection = (strLine == "[Desktop Entry]");
                    continue;
                }
                if (!inMainSection) {
                    continue;
                }
                U8String fieldValue;
                if (ParseDesktopKey(strLine, "Name", displayName) ||
                    ParseDesktopKey(strLine, "Exec", exec) ||
                    ParseDesktopKey(strLine, "Icon", icon)) {
                    // keep first (non-localized) value
                } else if (ParseDesktopKey(strLine, "NoDisplay", fieldValue)) {
                    noDisplay = noDisplay || fieldValue == "true";
                } else if (ParseDesktopKey(strLine, "Hidden", fieldValue)) {
                    hidden = hidden || fieldValue == "true";
                }
            }
            fclose(fp);

            if (noDisplay || hidden || displayName.empty() || exec.empty()) {
                continue;
            }
            bool dup = false;
            for (const DesktopApp& app : apps) {
                if (app.name == displayName) {
                    dup = true;
                    break;
                }
            }
            if (dup) {
                continue;
            }
            StripExecFieldCodes(exec);
            UseDefaultTerminal(exec);
            UseWaylandBrowser(exec);
            U8String appId(name, len - 8);   // drop ".desktop"
            apps.push_back({ displayName, exec,
                             ResolveDesktopIcon(displayName, exec, icon),
                             appId });
        }
        closedir(dp);
    }

    std::sort(apps.begin(), apps.end(),
              [](const DesktopApp& a, const DesktopApp& b) {
                  return a.name < b.name;
              });
}

/** The program name a desktop entry starts: its Exec's first token.
 *  "/usr/local/bin/firefox %u" -> "firefox". */
inline U8String DesktopExecProgram(const U8String& exec)
{
    size_t begin = exec.find_first_not_of(" \t");
    if (begin == U8String::npos) {
        return U8String();
    }
    size_t end = exec.find_first_of(" \t", begin);
    U8String token = exec.substr(begin, end == U8String::npos
                                            ? U8String::npos
                                            : end - begin);
    if (token.size() >= 2 && token.front() == '"' && token.back() == '"') {
        token = token.substr(1, token.size() - 2);
    } else if (token.size() >= 2 && token.front() == '\'' &&
               token.back() == '\'') {
        token = token.substr(1, token.size() - 2);
    }
    const size_t slash = token.find_last_of('/');
    return slash == U8String::npos ? token : token.substr(slash + 1);
}

/** The icon for a Wayland client's app_id, which for most toolkits is the
 *  .desktop file's name ("dsh-desktop", "firefox").  Empty when none matches. */
inline U8String DesktopIconForAppId(const std::string& appId)
{
    if (appId.empty()) {
        return U8String();
    }
    static const std::vector<DesktopApp> kApps = []() {
        std::vector<DesktopApp> apps;
        ScanDesktopApps(apps);
        return apps;
    }();
    for (const DesktopApp& app : kApps) {
        if (app.id == appId) {
            return app.icon;
        }
    }
    return U8String();
}

/** The icon a running program should show, matched on its executable name.
 *  Empty when no desktop entry matches (the caller falls back).  The scan is
 *  cached: the installed applications do not change while the session runs. */
inline U8String DesktopIconForExe(const std::string& exe)
{
    if (exe.empty()) {
        return U8String();
    }
    static const std::vector<DesktopApp> kApps = []() {
        std::vector<DesktopApp> apps;
        ScanDesktopApps(apps);
        return apps;
    }();
    for (const DesktopApp& app : kApps) {
        if (DesktopExecProgram(app.exec) == exe) {
            return app.icon;
        }
    }
    return U8String();
}

}  // namespace pollux
