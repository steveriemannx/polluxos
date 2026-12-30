#include "PolluxOSForm.h"
#include "PolluxAppIcons.h"
#include "PolluxDesktopApps.h"
#include "PolluxPaths.h"
#include "PolluxPower.h"
#include "WifiData.h"

#include <memory>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <csignal>
#include <fcntl.h>
#include <string>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/user.h>
#include <unistd.h>

namespace {

// ---------------------------------------------------------------------------
// Appearance palette.
//
// These were compile-time constants. They are now filled in by
// ApplyAppearance() before each build so the shell can follow the light/dark
// setting and the accent colour -- dui has no runtime theme switching, so the
// shell carries its own small palette instead of relying on the theme layer
// (and the macos26 theme in particular would drop the CJK font fallback and
// turn every Chinese label into boxes).
//
// Colours are #AARRGGBB. The translucent ones let the wallpaper show through
// so the bar and dock read as frosted glass rather than flat grey.
// ---------------------------------------------------------------------------
struct Palette
{
    U8String barBg;          // frosted menu bar
    U8String barBorder;      // hairline under the menu bar
    U8String barHot;         // hovered menu-bar button
    U8String menuPanelBg;    // frosted dropdown panel
    U8String menuPanelLine;
    U8String menuItemHot;
    U8String dockBorder;
    U8String dockSeparator;  // hairline before the trash
    U8String dockDot;        // running-application indicator
    U8String chipBg;         // minimized-window chip
    U8String chipBorder;
    U8String chipHot;
    U8String textDark;
    U8String textBody;
    U8String textHint;
    U8String accent;
    U8String danger;
    U8String sliderTrack;    // the volume slider's unfilled capsule
    U8String transparent;
    // Which status-glyph set to load. dui cannot tint an SVG, so each glyph
    // ships in a dark and a light version and the shell picks one.
    U8String glyphVariant;
    U8String dockCanBody;    // trash-can fill, translucent like the reference
    U8String dockCanEdge;
    // The hover name above the dock: a light pill in both appearances, because
    // its text is black on purpose (macOS' tooltip reads that way over every
    // wallpaper, and a dark pill would need white text instead).
    U8String dockTipBg;
    U8String dockTipLine;
    U8String dockTipText;
};

Palette g_pal;

// The accent at a lower alpha, for hover and selection washes. The settings
// module hands the accent over as "#AARRGGBB", so only the alpha pair moves.
U8String AccentWash(const U8String& accent, const char* alpha)
{
    if (accent.size() != 9 || accent[0] != '#') {
        return accent;
    }
    return U8String("#") + U8String(alpha) + accent.substr(3);
}

void BuildPalette(const pollux::Settings& settings)
{
    const bool dark = pollux::IsDark(settings);
    const U8String accent(pollux::AccentHex(settings));

    g_pal.transparent  = "#00000000";
    g_pal.accent       = accent;
    g_pal.glyphVariant = dark ? "white" : "black";
    // A light can would vanish on the light dock and a dark one on the dark
    // dock, so the can follows the appearance the way macOS's does.
    g_pal.dockCanBody  = dark ? "#D9F2F2F5" : "#E6F7F7FA";
    g_pal.dockCanEdge  = dark ? "#8CFFFFFF" : "#5E000000";
    g_pal.danger       = "#FFFF453A";
    // Same accent, washed out -- one source of truth for the highlight colour.
    // The 文件/编辑 buttons, the status items and the app menu all use it, so
    // the whole bar lights up with the same wash.
    g_pal.barHot       = AccentWash(accent, "22");
    g_pal.menuItemHot  = AccentWash(accent, "33");
    g_pal.chipHot      = AccentWash(accent, "33");
    // The dock's hover name: a translucent light pill with black text, the way
    // macOS draws it, over the wallpaper in either appearance.
    g_pal.dockTipBg    = "#F2F7F7FA";
    g_pal.dockTipLine  = "#26000000";
    g_pal.dockTipText  = "#FF000000";

    if (dark) {
        g_pal.barBg        = "#D91C1C1E";
        g_pal.barBorder    = "#26FFFFFF";
        g_pal.menuPanelBg  = "#F21C1C1E";
        g_pal.menuPanelLine= "#26FFFFFF";
        g_pal.dockBorder   = "#66FFFFFF";
        g_pal.dockSeparator= "#59FFFFFF";
        g_pal.dockDot      = "#B3FFFFFF";
        g_pal.chipBg       = "#26FFFFFF";
        g_pal.chipBorder   = "#33FFFFFF";
        g_pal.textDark     = "#FFF5F5F7";
        g_pal.textBody     = "#FFD8D8DC";
        g_pal.textHint     = "#FF98989D";
        g_pal.sliderTrack  = "#FF3A3A3D";
    } else {
        g_pal.barBg        = "#F2FFFFFF";
        g_pal.barBorder    = "#33000000";
        g_pal.menuPanelBg  = "#F5FFFFFF";
        g_pal.menuPanelLine= "#33000000";
        g_pal.dockBorder   = "#A0C7E8FF";
        g_pal.dockSeparator= "#3D000000";
        g_pal.dockDot      = "#99000000";
        g_pal.chipBg       = "#1A000000";
        g_pal.chipBorder   = "#26000000";
        g_pal.textDark     = "#FF1D1D1F";
        g_pal.textBody     = "#FF3A3A3C";
        g_pal.textHint     = "#FF8E8E93";
        g_pal.sliderTrack  = "#FFDDE5EC";
    }
}

// Number of fixed menu buttons: 文件 / 编辑 / 显示 / 前往 / 窗口 / 帮助.
const int kMenuButtonCount = 6;
const U8String kMenuButtonText[kMenuButtonCount] = {
    "文件", "编辑", "显示", "前往", "窗口", "帮助"
};

// Layout attributes are strings; this keeps the derived sizes readable.
static U8String Num(int value)
{
    return ui::StringUtil::Printf("%d", value);
}

const int kPopoverWidth = 300;
const int kPopoverPad   = 10;
const int kPopoverRowH  = 26;

// Menu-bar status glyphs: the SVGs are 44x28, so 19 px tall means 30 px wide.
// The glyph *updaters* (Wi-Fi, volume) rewrite the image later, so they use
// these same numbers -- when they had their own (36), the bar changed shape
// the first time the Wi-Fi state was polled.
//
// Every status glyph uses this one size, Wi-Fi and the control centre
// included. Those two used to be drawn smaller (26x16 and 27x17) because their
// artwork fills more of the 44x28 box, but a row of icons with different widths
// reads as hand-spaced; the glyphs are equal-sized now and the button centres
// them.
const int kStatusGlyphImageW = 30;
const int kStatusGlyphImageH = 19;
// One width for every status button, so the cluster's spacing is even: the
// glyphs are centred inside the button, and a 36/38/34 mix left the gaps
// visibly uneven next to each other.
const int kStatusButtonW = 36;

// Width of a menu-bar dropdown. The panel and the status popovers share the
// same floating control, so this has to be set explicitly every time a menu
// opens -- otherwise the menu inherits the width the last popover left behind.
const int kMenuPanelWidth = 230;
const int kMenuPanelPadding = 6;

// "left,top,right,bottom" with equal horizontal margins.
static U8String MarginH(int px)
{
    return ui::StringUtil::Printf("%d,0,%d,0", px, px);
}

// ---------------------------------------------------------------------------
// Battery status glyphs.
//
// The theme carries one full-battery SVG. The menu bar draws its fill from the
// charge level and adds a bolt while charging, so each state is written as an
// SVG into the user's cache. dui can load a bk_image from an absolute file
// path, so this needs neither a per-percent asset in the theme nor a change to
// the read-only embedded resource set.
// ---------------------------------------------------------------------------
static std::string BatteryGlyphDir()
{
    const char* home = std::getenv("HOME");
    std::string dir = (home != nullptr && home[0] != '\0') ? home : "/tmp";
    dir += "/.cache";
    mkdir(dir.c_str(), 0700);
    dir += "/polluxdesk";
    mkdir(dir.c_str(), 0700);
    dir += "/battery-glyphs";
    mkdir(dir.c_str(), 0700);
    return dir;
}

static std::string BatteryGlyphSvg(int life, BatteryGlyphMark mark,
                                   const char* variant)
{
    // "white" is the glyph set for the dark appearance, "black" for the light
    // one.  The bolt and the plug are cut out of the fill: their inside takes
    // the menu bar's colour and their outline the glyph's, so they read
    // against the empty interior and against a solid fill alike.
    const bool lightGlyph = std::strcmp(variant, "white") == 0;
    const char* ink = lightGlyph ? "#F5F5F7" : "#1D1D1F";
    const char* hole = lightGlyph ? "#1C1C1E" : "#FFFFFF";
    const int pct = std::max(0, std::min(100, life));

    std::string svg =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"44\" height=\"28\" "
        "viewBox=\"0 0 44 28\">\n"
        "  <rect x=\"4\" y=\"7\" width=\"30\" height=\"14\" rx=\"4.5\" "
        "fill=\"none\" stroke=\"";
    svg += ink;
    svg += "\" stroke-width=\"2\" opacity=\"0.55\"/>\n";
    if (pct > 0) {
        // The 25 px interior (6.5..31.5). Keep the height and corner radius
        // of the theme's full-battery glyph so only the filled length moves.
        char width[16];
        std::snprintf(width, sizeof(width), "%.2f", 25.0 * pct / 100.0);
        svg += "  <rect x=\"6.5\" y=\"9.5\" width=\"";
        svg += width;
        svg += "\" height=\"9\" rx=\"3\" fill=\"";
        svg += ink;
        svg += "\"/>\n";
    }
    svg += "  <path d=\"M36.5 11.5 h1.6 a2.4 2.4 0 0 1 2.4 2.4 v0.2 "
           "a2.4 2.4 0 0 1 -2.4 2.4 h-1.6 z\" fill=\"";
    svg += ink;
    svg += "\" opacity=\"0.55\"/>\n";
    if (mark == BatteryGlyphMark::Bolt) {
        svg += "  <path d=\"M22.6 5.6 L14.6 15.1 H19.8 L17.5 22.8 "
               "L25.8 12.7 H20.5 Z\" fill=\"";
        svg += hole;
        svg += "\" stroke=\"";
        svg += ink;
        svg += "\" stroke-width=\"1.3\" stroke-linejoin=\"round\"/>\n";
    } else if (mark == BatteryGlyphMark::Plug) {
        // A plug: two pins, the plug body and the cable.  The first stroke is
        // the "hole" halo, the second the ink outline (same idea as the bolt).
        static const char kPlug[] =
            "M18.2 5.4 V10.2 M25.0 5.4 V10.2 "
            "M16.2 10.2 H27.0 V14.7 A5.4 5.4 0 0 1 21.6 20.1 "
            "A5.4 5.4 0 0 1 16.2 14.7 Z M21.6 20.1 V24.2";
        svg += "  <path d=\"";
        svg += kPlug;
        svg += "\" fill=\"none\" stroke=\"";
        svg += hole;
        svg += "\" stroke-width=\"2.6\" stroke-linecap=\"round\" "
               "stroke-linejoin=\"round\"/>\n";
        svg += "  <path d=\"";
        svg += kPlug;
        svg += "\" fill=\"none\" stroke=\"";
        svg += ink;
        svg += "\" stroke-width=\"1.4\" stroke-linecap=\"round\" "
               "stroke-linejoin=\"round\"/>\n";
    }
    svg += "</svg>\n";
    return svg;
}

static bool WriteBatteryGlyphSvg(const std::string& path,
                                 const std::string& text)
{
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (fp == nullptr) {
        return false;
    }
    const size_t written = std::fwrite(text.data(), 1, text.size(), fp);
    const bool closed = std::fclose(fp) == 0;
    return written == text.size() && closed;
}

// devd forwards every kernel devctl event to any client connected to its
// SOCK_SEQPACKET socket (devd(8)).  The ACPI battery and AC adapter notify
// handlers send ACAD and CMBAT records, so listening on this socket gives the
// shell the charger transitions without repeated hw.acpi sysctl reads.
static const char kBatteryEventSocket[] = "/var/run/devd.seqpacket.pipe";

static bool IsBatteryPowerEvent(const char* message)
{
    if (std::strstr(message, "system=ACPI") == nullptr) {
        return false;
    }
    return std::strstr(message, "subsystem=ACAD") != nullptr ||
           std::strstr(message, "subsystem=CMBAT") != nullptr;
}

static int OpenBatteryEventSocket()
{
    const int fd = ::socket(AF_UNIX, SOCK_SEQPACKET, 0);
    if (fd < 0) {
        return -1;
    }
    struct sockaddr_un sun;
    std::memset(&sun, 0, sizeof(sun));
    sun.sun_family = AF_UNIX;
    std::snprintf(sun.sun_path, sizeof(sun.sun_path), "%s",
                  kBatteryEventSocket);
    if (::connect(fd, reinterpret_cast<struct sockaddr*>(&sun),
                  SUN_LEN(&sun)) != 0) {
        ::close(fd);
        return -1;
    }
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

} // namespace

// ---------------------------------------------------------------------------
// Menu bar entries. Disabled items (cmd == nullptr, enabled == false) are
// rendered grayed-out like their macOS counterparts; separators are hairlines.
// ---------------------------------------------------------------------------
const PolluxOSForm::MenuItem PolluxOSForm::kAppMenu[] = {
    { "关于 PolluxOS",  "--about", false, true },
    { "系统设置",       "\"" POLLUX_BIN "/polluxdesk_settings\"", false, true },
    { "键盘快捷键",     "--shortcuts", false, true },
    { nullptr,          nullptr, true, false },
    { "锁定屏幕",       nullptr, false, false },
    { "退出登录",       "--logout", false, true },
    { "重新启动",       "/sbin/shutdown -r now", false, true },
    { "关机",           "/sbin/shutdown -p now", false, true },
};

const PolluxOSForm::MenuItem PolluxOSForm::kFileMenu[] = {
    { "新建终端",       "wayst", false, true },
    { "新建编辑器",     "wayst -e vim", false, true },
    { "文件管理器",     "\"" POLLUX_BIN "/polluxdesk_files\" 2>/dev/null || wayst -e sh -c 'echo 未安装 polluxdesk_files; read _'", false, true },
    { "磁盘管理器",       "\"" POLLUX_BIN "/polluxdesk_disks\" 2>/dev/null || wayst -e sh -c 'echo 未安装 polluxdesk_disks; read _'", false, true },
    { "文件扫描",         "\"" POLLUX_BIN "/polluxdesk_space\" 2>/dev/null || wayst -e sh -c 'echo 未安装 polluxdesk_space; read _'", false, true },
    { "白板",           "\"" POLLUX_BIN "/polluxdesk_whiteboard\" 2>/dev/null || wayst -e sh -c 'echo 未安装 polluxdesk_whiteboard; read _'", false, true },
    { "主目录",         "wayst -e sh -c 'cd \"$HOME\" && exec bash'", false, true },
    { "文稿",           "wayst -e sh -c 'mkdir -p \"$HOME/Documents\"; cd \"$HOME/Documents\" && exec bash'", false, true },
    { nullptr,          nullptr, true, false },
    { "截屏（全屏）",   "--screenshot-full", false, true },
    { "截屏（区域）",   "--screenshot-region", false, true },
    { nullptr,          nullptr, true, false },
    { "关闭窗口",       nullptr, false, false },
};

const PolluxOSForm::MenuItem PolluxOSForm::kEditMenu[] = {
    { "剪切",           nullptr, false, false },
    { "复制",           nullptr, false, false },
    { "粘贴",           nullptr, false, false },
    { nullptr,          nullptr, true, false },
    { "全选",           nullptr, false, false },
};

const PolluxOSForm::MenuItem PolluxOSForm::kViewMenu[] = {
    /* Window geometry is now handled by the compositor titlebar buttons
     * (green = fullscreen, titlebar drag = move). */
    { "切换全屏",       nullptr, false, false },
    { "切换浮动窗口",   nullptr, false, false },
    { "水平分屏",       nullptr, false, false },
    { "垂直分屏",       nullptr, false, false },
    { nullptr,          nullptr, true, false },
};

const PolluxOSForm::MenuItem PolluxOSForm::kGoMenu[] = {
    { "主目录",         "wayst -e sh -c 'cd \"$HOME\" && exec bash'", false, true },
    { "文稿",           "wayst -e sh -c 'mkdir -p \"$HOME/Documents\"; cd \"$HOME/Documents\" && exec bash'", false, true },
};

const PolluxOSForm::MenuItem PolluxOSForm::kWindowMenu[] = {
    { "最小化",         nullptr, false, false },
    { "最大化",         nullptr, false, false },
    { "关闭窗口",       nullptr, false, false },
};

const PolluxOSForm::MenuItem PolluxOSForm::kHelpMenu[] = {
    // The documentation opens in its own window (polluxdesk_docs), not by
    // running `cat` in a terminal: a README is a formatted document, and the
    // window renders it as one.  The wayst fallback only runs on an install
    // that predates the browser and has no binary to start.
    { "PolluxOS 说明",  "\"" POLLUX_BIN "/polluxdesk_docs\"", false, true },
    { "dui 文档",       "\"" POLLUX_BIN "/polluxdesk_docs\" \"docs/Summary.md\"", false, true },
};

const PolluxOSForm::MenuItem* PolluxOSForm::kMenuBarMenus[] = {
    kAppMenu, kFileMenu, kEditMenu, kViewMenu, kGoMenu, kWindowMenu, kHelpMenu,
};

const int PolluxOSForm::kMenuBarMenuCounts[] = {
    static_cast<int>(sizeof(kAppMenu) / sizeof(kAppMenu[0])),
    static_cast<int>(sizeof(kFileMenu) / sizeof(kFileMenu[0])),
    static_cast<int>(sizeof(kEditMenu) / sizeof(kEditMenu[0])),
    static_cast<int>(sizeof(kViewMenu) / sizeof(kViewMenu[0])),
    static_cast<int>(sizeof(kGoMenu) / sizeof(kGoMenu[0])),
    static_cast<int>(sizeof(kWindowMenu) / sizeof(kWindowMenu[0])),
    static_cast<int>(sizeof(kHelpMenu) / sizeof(kHelpMenu[0])),
};

const PolluxOSForm::MenuItem PolluxOSForm::kQuickMenu[] = {
    { "聚焦搜索",       "--spotlight", false, true },
    { nullptr,          nullptr, true, false },
    { "新建终端",       "wayst", false, true },
    { "新建白板",       "\"" POLLUX_BIN "/polluxdesk_whiteboard\"", false, true },
    { "应用菜单",       "wayst -e sh -c 'ls /usr/local/share/applications \"$HOME/.local/share/applications\" 2>/dev/null | sed s/.desktop// | head -40; read _'", false, true },
    { "系统设置",       "\"" POLLUX_BIN "/polluxdesk_settings\"", false, true },
    { nullptr,          nullptr, true, false },
    { "截屏（区域）",   "--screenshot-region", false, true },
    { nullptr,          nullptr, true, false },
    { "退出登录",       "--logout", false, true },
};

const int PolluxOSForm::kQuickMenuCount =
    static_cast<int>(sizeof(kQuickMenu) / sizeof(kQuickMenu[0]));

// Dock launchers: macOS-style colored app tiles (wayst / vim available
// on the FreeBSD test host); everything is launched with fork/exec via /bin/sh.
// Like macOS, the dock shows icons only - names are tooltips.
// An empty `cmd` is the Launchpad tile: clicking opens the in-shell app grid.
const PolluxOSForm::DockApp PolluxOSForm::kDockApps[] = {
    { "终端",   ">_",  "polluxdesk/icons/terminal.svg", "#FF4C9FDB", "#FF2E6FA3", "wayst", "wayst", 0 },
    { "启动台", "⊞",   "polluxdesk/icons/apps.svg", "#FF8E7CC3", "#FF5F4B8B", "", "", 0 },
    { "文件",   "~",   "polluxdesk/icons/files.svg", "#FFF0A35C", "#FFC97A2B", "\"" POLLUX_BIN "/polluxdesk_files\" 2>/dev/null || wayst -e sh -c 'echo 未安装 polluxdesk_files; read _'", "polluxdesk_files", 0 },
    { "Chromium", "@", "polluxdesk/icons/chromium.png", "#FF5AA9E6", "#FF2F6FAB", "$HOME/.local/bin/chrome-wayland 2>/dev/null || wayst -e sh -c 'echo 未安装 Chromium; read _'", "chromium|chrome", 0 },
    { "设置",   "*",   "polluxdesk/icons/settings.svg", "#FF9AA4B0", "#FF6B7580", "\"" POLLUX_BIN "/polluxdesk_settings\"", "polluxdesk_settings", 1 },
};

// Icons for programs that are running without a pinned tile -- the Wi-Fi
// window and Activity among them. Same embedded SVGs the launchpad uses; the
// fallback is the generic one, so a program nobody thought of still gets a
// tile rather than a gap in the dock.
struct RunningIcon
{
    const char* exe;
    const char* icon;
    const char* color;
    const char* color2;
};
const RunningIcon kRunningIcons[] = {
    { "polluxdesk_wifi",     "polluxdesk/icons/wifi.svg",     "#FF5AA9E6", "#FF2F6FAB" },
    { "polluxdesk_activity", "polluxdesk/icons/activity.svg", "#FF8E7CC3", "#FF5F4B8B" },
    { "polluxdesk_settings", "polluxdesk/icons/settings.svg", "#FF9AA4B0", "#FF6B7580" },
    { "polluxdesk_files",    "polluxdesk/icons/files.svg",    "#FFF0A35C", "#FFC97A2B" },
    // The launchpad paints the disk manager yellow; the running tile must not
    // turn it blue when the app opens (see PolluxAppIcons.h).
    { "polluxdesk_disks",    "public/filesystem/drive-harddisk.svg",
                             pollux::kDiskTileColor, pollux::kDiskTileColor2 },
    { "polluxdesk_space",    "public/filesystem/folder.svg",         "#FF4FB3A6", "#FF2F7D74" },
    { "polluxdesk_whiteboard", "polluxdesk/icons/app-generic.svg",
                             "#FF4FA8E6", "#FF2C6DB5" },
    { "polluxdesk_apps",     "polluxdesk/icons/apps.svg",     "#FF8E7CC3", "#FF5F4B8B" },
    { "wayst",               "polluxdesk/icons/terminal.svg", "#FF4C9FDB", "#FF2E6FA3" },
    { "vim",                 "polluxdesk/icons/editor.svg",   "#FF7FB069", "#FF4E7A3F" },
};
const int kRunningIconCount =
    static_cast<int>(sizeof(kRunningIcons) / sizeof(kRunningIcons[0]));

PolluxOSForm::PolluxOSForm(bool dockOverlay, PolluxOSForm* desktopOwner,
                           bool menuOverlay)
    : m_dockOverlay(dockOverlay), m_desktopOwner(desktopOwner),
      m_menuOverlay(menuOverlay)
{
    // Dock-launched apps are forked and never waited on; ignore SIGCHLD so
    // exited children are auto-reaped instead of accumulating as zombies.
    signal(SIGCHLD, SIG_IGN);
}

PolluxOSForm::~PolluxOSForm()
{
    if (m_clockTimerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_clockTimerId);
        m_clockTimerId = 0;
    }
    if (m_batteryGlyphTimerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(
            m_batteryGlyphTimerId);
        m_batteryGlyphTimerId = 0;
    }
    StopDockAnimationTimer();
    // The sampler lambda refers to this form; finish it before the members
    // it writes are destroyed. A worker blocked on an SSAM ACK just delays
    // teardown by that ACK's timeout.
    if (m_batteryGlyphThread.joinable()) {
        m_batteryGlyphThread.join();
    }
    if (m_batteryGlyphEventFd >= 0) {
        ::close(m_batteryGlyphEventFd);
        m_batteryGlyphEventFd = -1;
    }
}

U8String PolluxOSForm::GetSkinFolder()
{
    return "";
}

U8String PolluxOSForm::GetSkinFile()
{
    // Pure code mode: no layout XML is loaded
    return "";
}

void PolluxOSForm::SetCompositorMenuOpen(bool open, int menuHeight)
{
    if (m_dockOverlay) {
        m_dockMenuOpen = open;
        SetDockCompositorTitle();
    } else if (m_menuOverlay) {
        if (open) {
            SetText("PolluxOS MenuBar (menu:" + Num(menuHeight) + ")");
        } else {
            SetText("PolluxOS MenuBar");
        }
    } else {
        SetText(open ? "PolluxOS Desktop (menu)" : "PolluxOS Desktop");
    }
}

void PolluxOSForm::SetDockCompositorTitle()
{
    if (!m_dockOverlay) {
        return;
    }
    if (m_dockHitAreaValid) {
        SetText(ui::StringUtil::Printf(
            "PolluxOS Dock (area:%d,%d,%d,%d,%d;menu:%d)",
            m_dockHitArea.left, m_dockHitArea.top,
            m_dockHitArea.Width(), m_dockHitArea.Height(), m_dockHitRadius,
            m_dockMenuOpen ? 1 : 0));
    } else {
        SetText(m_dockMenuOpen ? "PolluxOS Dock (menu)" : "PolluxOS Dock");
    }
}

void PolluxOSForm::UpdateDockHitArea()
{
    if (!m_dockOverlay || m_pDockBar == nullptr) {
        return;
    }
    // GetRect() is in window-client coordinates, which for the fullscreen
    // dock toplevel are also compositor output coordinates. Restrict the
    // dock's hit region to its actual frosted bar, not the full bottom band.
    const ui::UiRect rc = m_pDockBar->GetRect();
    if (rc.IsEmpty()) {
        return;
    }
    const int iconPx = pollux::DockIconPx(m_settings);
    const int barHeight = iconPx + 12;   // keep in sync with BuildDock()
    const int cornerRadius = barHeight * 3 / 10;
    // The client box carries transparent bounce headroom above the bar; the
    // compositor's glass plate and input region cover only the bottom band.
    ui::UiRect bar = rc;
    bar.top = rc.bottom - barHeight;
    if (bar.top < rc.top) {
        bar.top = rc.top;
    }
    if (m_dockHitAreaValid && bar.left == m_dockHitArea.left &&
            bar.top == m_dockHitArea.top && bar.right == m_dockHitArea.right &&
            bar.bottom == m_dockHitArea.bottom &&
            cornerRadius == m_dockHitRadius) {
        // The layout may have repositioned floating run indicators without
        // changing the dock's outer rectangle; align them below each icon too.
    } else {
        m_dockHitArea = bar;
        m_dockHitRadius = cornerRadius;
        m_dockHitAreaValid = true;
        SetDockCompositorTitle();
    }
    const int dotSize = std::max(3, iconPx / 14);
    for (size_t i = 0; i < m_dockDots.size() &&
            i < m_dockDotAnchors.size(); ++i) {
        ui::Control* dot = m_dockDots[i];
        ui::Control* anchor = m_dockDotAnchors[i];
        if (dot == nullptr || anchor == nullptr || anchor->GetRect().IsEmpty()) {
            continue;
        }
        const ui::UiRect icon = anchor->GetRect();
        const int x = (icon.left + icon.right - dotSize) / 2;
        const int y = m_dockHitArea.bottom - 6 + (6 - dotSize) / 2;
        const ui::UiRect current = dot->GetRect();
        if (current.left != x || current.top != y ||
                current.right != x + dotSize || current.bottom != y + dotSize) {
            dot->SetPos(ui::UiRect(x, y, x + dotSize, y + dotSize));
        }
    }
}

// Defined with the rest of the drawing helpers further down; the dock
// animation below runs before that definition and needs it.
static void SetRadius(ui::Control* pControl, int radius, bool interactive);

// ---------------------------------------------------------------------------
// Dock hover name
//
// macOS puts the application name in a small rounded label above the tile the
// pointer is over. The label lives in the dock's own surface rather than in
// dui's tooltip: that one is a separate native window, and the compositor
// would frame it with a system titlebar and list it in the dock as an open
// application -- a tooltip that behaves like a window.
// ---------------------------------------------------------------------------
void PolluxOSForm::ShowDockTip(ui::Control* pAnchor, const U8String& text)
{
    if (m_pDockTip == nullptr || pAnchor == nullptr || m_pDockBar == nullptr ||
            text.empty()) {
        HideDockTip();
        return;
    }
    m_dockTipAnchor = pAnchor;
    m_pDockTip->SetText(text);

    const int kTipHeight = 24;
    const int kTipPadX = 12;
    const int kTipMaxWidth = 420;
    // The label sizes itself to its text: a fixed width would clip the window
    // titles the running tiles show, and an auto width cannot be positioned
    // around its centre before the layout has run.
    int textWidth = 0;
    if (ui::IRender* pRender = GetRender()) {
        ui::MeasureStringParam measure = m_pDockTip->GetMeasureParam();
        if (measure.pFont != nullptr) {
            textWidth = pRender->MeasureString(text, measure).Width();
        }
    }
    if (textWidth <= 0) {
        // No renderer to ask (or a font id that did not resolve): estimate
        // wide enough for the text instead of drawing an unsized pill. A CJK
        // glyph is about one em wide at 13px, an ASCII glyph about half.
        for (size_t i = 0; i < text.size(); ++i) {
            textWidth += static_cast<unsigned char>(text[i]) < 0x80 ? 7 : 13;
        }
    }
    const int width = std::min(std::max(32, textWidth + kTipPadX * 2),
                               kTipMaxWidth);

    // The bar's rect carries the transparent bounce headroom at the top; the
    // plate the compositor draws is only its bottom strip (see BuildDock).
    const ui::UiRect bar = m_pDockBar->GetRect();
    const int barHeight = pollux::DockIconPx(m_settings) + 12;
    const int plateTop = bar.bottom - barHeight;
    const ui::UiRect icon = pAnchor->GetRect();
    ui::UiRect window;
    GetClientRect(window);

    int x = (icon.left + icon.right - width) / 2;
    const int kEdge = 4;
    const int maxX = std::max(kEdge, window.right - width - kEdge);
    x = std::clamp(x, kEdge, maxX);
    int y = std::max(kEdge, plateTop - kTipHeight - 6);

    m_pDockTip->SetAttribute("width", Num(width));
    m_pDockTip->SetAttribute("height", Num(kTipHeight));
    m_pDockTip->SetPos(ui::UiRect(x, y, x + width, y + kTipHeight));
    m_pDockTip->SetVisible(true);
}

void PolluxOSForm::HideDockTip(ui::Control* pAnchor)
{
    if (pAnchor != nullptr && pAnchor != m_dockTipAnchor) {
        // Moving from one tile to the next: the leave of the old tile arrives
        // before the enter of the new one, so only the tile that still owns
        // the pill may hide it.
        return;
    }
    m_dockTipAnchor = nullptr;
    if (m_pDockTip != nullptr) {
        m_pDockTip->SetVisible(false);
    }
}

// ---------------------------------------------------------------------------
// Dock launch bounce
//
// macOS bounces the icon that was just clicked. The dock reserves a strip of
// transparent headroom above its glass plate so the icon can hop above the
// bar without being clipped; the bar, the icons and the layout never change
// size. A short 60 Hz timer moves only the clicked tile's wrapper and stops
// as soon as the hop is over.
// ---------------------------------------------------------------------------
void PolluxOSForm::StopDockAnimationTimer()
{
    if (m_dockAnimTimerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_dockAnimTimerId);
        m_dockAnimTimerId = 0;
    }
    m_dockAnimating = false;
}

void PolluxOSForm::StartDockAnimation()
{
    if (m_dockAnimating) {
        return;
    }
    m_dockAnimating = true;
    if (m_dockAnimTimerId == 0) {
        constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
        m_dockAnimTimerId = ui::GlobalManager::Instance().Timer().AddTimer(
            GetWeakFlag(), [this]() { UpdateDockAnimation(); }, 16,
            kRepeatForSession);
    }
}

void PolluxOSForm::StartDockBounce(int index, bool evenIfRunning)
{
    if (m_settings.lowPowerMode) {
        // The bounce is pure decoration; Low Power Mode spends its animation
        // budget on nothing.
        return;
    }
    if (!m_dockOverlay || index < 0 ||
            index >= static_cast<int>(m_dockItems.size())) {
        return;
    }
    DockItem& requested = m_dockItems[index];
    const bool running = !requested.exe.empty() &&
                         IsAppRunning(requested.exe.c_str());
    if (!requested.bounce || (running && !evenIfRunning)) {
        // Already running: its black indicator dot is showing, so focus the
        // app instead of bouncing it again.
        return;
    }
    ui::Control* wrapper = m_dockItems[index].wrapper;
    if (wrapper == nullptr) {
        return;
    }

    // A second click retargets the bounce. Put the previously bouncing tile
    // back before forgetting its base rect, or it would stay stuck in the air.
    if (m_dockBounceIndex >= 0 &&
            m_dockBounceIndex < static_cast<int>(m_dockItems.size()) &&
            !m_dockBounceBase.IsEmpty()) {
        ui::Control* previous = m_dockItems[m_dockBounceIndex].wrapper;
        if (previous != nullptr) {
            previous->SetPos(m_dockBounceBase);
        }
    }
    StopDockAnimationTimer();
    m_dockBounceIndex = index;
    m_dockBounceTicks = 0;
    m_dockBounceTotal = 50;          // ~0.8 s at 16 ms per frame -- one quick hop
    m_dockBounceBase = wrapper->GetRect();
    if (m_dockBounceBase.IsEmpty()) {
        m_dockBounceIndex = -1;
        return;
    }
    StartDockAnimation();
}

void PolluxOSForm::UpdateDockAnimation()
{
    if (!m_dockAnimating) {
        return;
    }
    if (m_dockBounceIndex < 0 ||
            m_dockBounceIndex >= static_cast<int>(m_dockItems.size())) {
        m_dockAnimating = false;
        return;
    }

    DockItem& item = m_dockItems[m_dockBounceIndex];
    if (item.wrapper == nullptr) {
        m_dockAnimating = false;
        return;
    }

    if (m_dockBounceTicks >= m_dockBounceTotal) {
        // Put the tile back exactly where the layout put it.
        item.wrapper->SetPos(m_dockBounceBase);
        m_dockBounceIndex = -1;
        m_dockAnimating = false;
        return;
    }

    const float progress = static_cast<float>(m_dockBounceTicks) /
                           static_cast<float>(m_dockBounceTotal);
    // One short hop up and back down: just enough for the icon to clear the
    // glass plate by a few pixels, not a full-height jump.
    const float lift = std::sin(progress * 3.14159265f) * 12.0f;
    ui::UiRect rc = m_dockBounceBase;
    rc.top -= static_cast<int>(lift);
    rc.bottom -= static_cast<int>(lift);
    item.wrapper->SetPos(rc);
    ++m_dockBounceTicks;
}

void PolluxOSForm::RequestRestoreWindow(unsigned long id)
{
    PolluxOSForm* target = (m_dockOverlay || m_menuOverlay) &&
                           m_desktopOwner != nullptr
                               ? m_desktopOwner
                               : this;
    target->SetText(ui::StringUtil::Printf(
        "PolluxOS Desktop (restore:%lu)", id));
    target->m_titleMarkerPending = true;
}

void PolluxOSForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 1280;
    attrs.m_szInitSize.cy = m_menuOverlay ? 30 : 800;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    // No caption / resize border: a bare fullscreen desktop shell.
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void PolluxOSForm::OnInitWindow()
{
    // The wlroots compositor owns every shadow and titlebar; the shell
    // surface itself must stay borderless and shadowless.
    SetShadowAttached(false);
    // Thumbnails are named after window pointers, so a stale one from an
    // earlier session could be shown against an unrelated window. Start
    // clean; live windows re-grab as they are minimized.
    if (!m_dockOverlay && !m_menuOverlay) {
        const std::string thumbClean =
            "rm -f '" + pollux::ThumbDir() + "'/*.png 2>/dev/null";
        pollux::Run(thumbClean.c_str());
    }
    m_settings = pollux::Load();
    pollux::ApplyTimezone(m_settings.timezone);
    m_settingsMtime = pollux::MtimeNs(pollux::ConfigPath());
    ApplyLowPowerMode(m_settings.lowPowerMode);
    ApplyAppearance();
    BuildUi();

    BaseClass::OnInitWindow();

    // The shell fills the workspace as the single tiled window; apps launched
    // from the dock float above it (see the compositor titlebar management).
    // Deliberately NOT fullscreen: a fullscreen window would cover the apps.
    StartClock();
}

void PolluxOSForm::LaunchApp(const char* cmdline)
{
    if (cmdline == nullptr || cmdline[0] == '\0') {
        return;
    }
    printf("[polluxdesk] launch: %s\n", cmdline);
    fflush(stdout);

    // Logout swaps the shell client under the SAME compositor: start the
    // greeter first, then close this window. The greeter wrapper switches to
    // the new client, so the DRM output is never torn down (no flicker).
    // "--logout" is a sentinel, not a program: the launcher swap below is the
    // whole logout, so there is no script to run for it.
    if (std::strcmp(cmdline, "--logout") == 0) {
        const std::string launcher = PolluxResolveBinary("polluxdesk_launcher");
        pid_t pid = fork();
        if (pid < 0) {
            perror("[polluxdesk] logout fork");
            return;
        }
        if (pid == 0) {
            setsid();
            execl(launcher.c_str(), "polluxdesk_launcher",
                  static_cast<char*>(nullptr));
            perror("[polluxdesk] logout exec polluxdesk_launcher");
            _exit(127);
        }
        /* This call can come from the dock or the menu bar overlay, and those
         * windows do not quit the app: close the main desktop window instead,
         * so the shell (and its dock/menu bar) cannot linger over the login
         * screen.
         *
         * Wait for the compositor to report that the login page is on screen
         * (`polluxdesk-login-ready`, written when the compositor swaps it in).
         * The compositor keeps this session visible and takes it out of the
         * picture only in the same commit that shows the login page, so closing
         * this window earlier left a bare wallpaper flash between the two. The
         * timeout is a backstop for a login client that fails to start. */
        PolluxOSForm* pMain = (m_desktopOwner != nullptr) ? m_desktopOwner : this;
        const char* runtimeDir = std::getenv("XDG_RUNTIME_DIR");
        bool loginReady = false;
        if (runtimeDir != nullptr && runtimeDir[0] != '\0') {
            const std::string marker =
                std::string(runtimeDir) + "/polluxdesk-login-ready";
            for (int i = 0; i < 300 && !loginReady; ++i) {
                loginReady = access(marker.c_str(), F_OK) == 0;
                if (!loginReady) {
                    usleep(10 * 1000);
                }
            }
        } else {
            usleep(800 * 1000);
        }
        pMain->CloseWnd(ui::kWindowCloseNormal);
        return;
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("[polluxdesk] fork");
        return;
    }
    if (pid == 0) {
        setsid();
        execl("/bin/sh", "sh", "-c", cmdline, static_cast<char*>(nullptr));
        perror("[polluxdesk] execl");
        _exit(127);
    }
}

// ---------------------------------------------------------------------------
// Launchpad: a separate always-on-top overlay window (LaunchPadForm) titled
// "PolluxOS Launchpad". The compositor keeps that title centered, borderless
// and pinned above regular app windows, so the grid is never buried under
// terminals like the old in-shell panel was.
// ---------------------------------------------------------------------------

#include "LaunchPadForm.h"

void PolluxOSForm::ShowLaunchPad()
{
    // Run Apps as a separate Wayland client. dui's input routing is reliable
    // for one window per process; the old second-window implementation made
    // the panel's clicks, wheel and keyboard events disappear.
    LaunchApp("\"" POLLUX_BIN "/polluxdesk_apps\"");
}

void PolluxOSForm::HideAppPanel()
{
    if (!m_launchPadWeak.expired() && m_pLaunchPad != nullptr) {
        m_pLaunchPad->HidePad();
    }
}

bool PolluxOSForm::IsAppPanelVisible() const
{
    return !m_launchPadWeak.expired() && m_pLaunchPad->IsWindowVisible();
}

void PolluxOSForm::SetMenuButtonActive(int index, bool active)
{
    if (index < 0 || index >= kMenuButtonCount || m_menuButtons[index] == nullptr) {
        return;
    }
    m_menuButtons[index]->SetStateColor(ui::kControlStateNormal,
                                        active ? g_pal.barHot : g_pal.transparent);
}

void PolluxOSForm::HideMenuPanel()
{
    // Any menu interaction replaces the Launchpad overlay as well.
    HideAppPanel();
    m_toastTicks = 0;   // a toast that is being replaced stops its countdown
    if (m_pMenuPanel != nullptr) {
        // Capture the panel rect before hiding it. On the Wayland backend,
        // simply SetVisible(false) may not damage the previously painted
        // dropdown area; invalidating the full client guarantees the wallpaper /
        // desktop underneath is repainted and the menu does not linger on
        // screen after the pointer moves away or the user clicks elsewhere.
        const ui::UiRect rcMenu = m_pMenuPanel->GetPos();
        m_pMenuPanel->SetVisible(false);
        if (!rcMenu.IsEmpty()) {
            Invalidate(rcMenu);
        }
        InvalidateAll();
    }
    SetMenuButtonActive(m_openMenuIndex, false);
    m_openMenuIndex = -1;
    // Notify the compositor that the desktop dropdown is closed; it lowers the
    // shell back behind app windows and restores normal app interaction.
    SetCompositorMenuOpen(false);
}

void PolluxOSForm::ToggleMenu(int menuIndex)
{
    if (menuIndex < 0 || menuIndex >= kMenuButtonCount) {
        return;
    }
    if (m_openMenuIndex == menuIndex && m_pMenuPanel != nullptr && m_pMenuPanel->IsVisible()) {
        HideMenuPanel();
        return;
    }

    HideMenuPanel();

    ui::UiRect rc = m_menuButtons[menuIndex]->GetRect();
    if (rc.IsEmpty()) {
        // Layout not finished yet; fall back to a position under the bar.
        rc = ui::UiRect(120 + menuIndex * 64, 30, 120 + menuIndex * 64, 30);
    }
    ShowMenuPanel(kMenuBarMenus[menuIndex + 1], kMenuBarMenuCounts[menuIndex + 1],
                  rc.left, rc.bottom + 2);

    m_openMenuIndex = menuIndex;
    SetMenuButtonActive(menuIndex, true);
}

void PolluxOSForm::ShowMenuPanel(const MenuItem* items, int count, int x, int y)
{
    if (items == nullptr || count <= 0 || m_pMenuPanel == nullptr) {
        return;
    }

    m_pMenuPanel->RemoveAllItems();

    const int kItemHeight = 30;
    const int kPanelPadding = kMenuPanelPadding;
    int panelHeight = kPanelPadding * 2;

    for (int i = 0; i < count; ++i) {
        const MenuItem& entry = items[i];
        if (entry.separator) {
            panelHeight += 9;   // 1px hairline + 4px vertical margins
            auto pSepOwner = std::make_unique<ui::Control>(this);
            ui::Control* pSep = pSepOwner.get();
            pSep->SetAttribute("height", "1");
            pSep->SetAttribute("width", "stretch");
            pSep->SetAttribute("margin", "8,4,8,4");
            pSep->SetBkColor(g_pal.menuPanelLine);
            pSep->SetMouseEnabled(false);
            m_pMenuPanel->AddOwnedItem(std::move(pSepOwner));
            continue;
        }

        panelHeight += kItemHeight;
        auto pItemOwner = std::make_unique<ui::Button>(this);
        ui::Button* pItem = pItemOwner.get();
        pItem->SetText(U8String(pollux::T(entry.text)));
        pItem->SetAttribute("font", "system_14");
        pItem->SetAttribute("text_align", "left,vcenter");
        pItem->SetAttribute("text_padding", "10,0,10,0");
        pItem->SetAttribute("height", "30");
        // Stretch, not a fixed 218: the panel's 1px border and 6px padding
        // leave 216px for the rows, and a fixed width overflowed that by two
        // pixels, so the hover highlight ran under the panel border.
        pItem->SetAttribute("width", "stretch");
        pItem->SetAttribute("margin", "0,0,0,0");
        pItem->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
        pItem->SetStateColor(ui::kControlStateHot,
                             entry.enabled ? g_pal.menuItemHot : g_pal.transparent);
        pItem->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(6, 6), false);
        pItem->SetStateColorRound(ui::kControlStateHot, ui::UiSize(6, 6), false);
        pItem->SetEnabled(entry.enabled);
        // SetStateTextColor, not the "text_color" attribute: dui resolves a
        // label's colour from its per-state text colour map and falls back to
        // the *global* default, and no label control implements a text_color
        // attribute at all -- setting one is silently ignored. That went
        // unnoticed while the shell was light, because dui's default is black
        // and black on white looks deliberate. Disabled items also get their
        // state set, or they would fall back to the global disabled colour.
        pItem->SetStateTextColor(ui::kControlStateNormal,
                            entry.enabled ? g_pal.textBody : g_pal.textHint);
        pItem->SetStateTextColor(ui::kControlStateDisabled, g_pal.textHint);
        pItem->SetAttribute("cursor_type", entry.enabled ? "hand" : "arrow");

        const char* cmd = entry.cmd;
        pItem->AttachClick([this, cmd](const ui::EventArgs& /*args*/) {
            HideMenuPanel();
            if (cmd != nullptr && cmd[0] != '\0') {
                RunMenuCommand(cmd);
            }
            return true;
        });
        m_pMenuPanel->AddOwnedItem(std::move(pItemOwner));
    }

    // Same floating control as the status popovers, so restore the menu's own
    // width here: a popover opened earlier left its 300/340px width behind and
    // the next dropdown was drawn that wide, with the 216px rows stranded on
    // the left. Height is set below for the same reason.
    m_pMenuPanel->SetAttribute("width", Num(kMenuPanelWidth));
    m_pMenuPanel->SetAttribute("height",
                               ui::StringUtil::Printf("%d", panelHeight));

    ui::UiRect client;
    GetClientRect(client);
    const int kPanelWidth = kMenuPanelWidth;
    int px = x;
    int py = y;
    if (px + kPanelWidth > client.right) {
        px = client.right - kPanelWidth - 8;
    }
    if (py + panelHeight > client.bottom) {
        py = client.bottom - panelHeight - 8;
    }
    if (px < 4) {
        px = 4;
    }
    if (py < 30) {
        py = 30;
    }

    m_pMenuPanel->SetPos(ui::UiRect(px, py, px + kPanelWidth, py + panelHeight));
    m_pMenuPanel->SetPaintOrder(100);   // paint above bar / dock / desktop
    m_pMenuPanel->SetVisible(true);
    // Signal the compositor that a desktop dropdown is open so it can raise
    // the shell above app windows for the duration of the menu.
    SetCompositorMenuOpen(true, py + panelHeight + 8);
    Invalidate(m_pMenuPanel->GetPos());
}

void PolluxOSForm::ShowQuickMenu(int x, int y)
{
    // Opening the right-click menu replaces any open dropdown; clear the
    // previous menu-button highlight first.
    HideMenuPanel();
    ShowMenuPanel(kQuickMenu, kQuickMenuCount, x, y);
}

void PolluxOSForm::AttachMenuDismissHandlers()
{
    // Moving the pointer out of the menu bar and the open dropdown dismisses
    // the menu (macOS-style "mouse away" behavior).
    AttachWindowMouseMoveMsg([this](const ui::EventArgs& args) {
        if (m_pMenuPanel == nullptr || !m_pMenuPanel->IsVisible()) {
            return true;
        }

        // macOS menu tracking: after the first click opens a menu, hovering
        // another menu title switches to that menu without another click.
        if (m_pAppButton != nullptr &&
            m_pAppButton->GetPos().ContainsPt(args.ptMouse)) {
            if (m_openMenuIndex != -1) {
                HideMenuPanel();
                ui::UiRect rc = m_pAppButton->GetRect();
                ShowMenuPanel(kAppMenu, kMenuBarMenuCounts[0],
                              rc.IsEmpty() ? 12 : rc.left, rc.bottom + 2);
                m_openMenuIndex = -1;
            }
            return true;
        }
        for (int mi = 0; mi < kMenuButtonCount; ++mi) {
            if (m_menuButtons[mi] != nullptr &&
                m_menuButtons[mi]->GetPos().ContainsPt(args.ptMouse)) {
                if (m_openMenuIndex != mi) {
                    ToggleMenu(mi);
                }
                return true;
            }
        }

        if (!ShouldMenuStayOpenForMove(args.ptMouse)) {
            HideMenuPanel();
        }
        return true;
    });

    // Pressing anywhere outside the dropdown and the menu-bar buttons closes
    // it too. The desktop already does this, but this also covers the empty
    // menu-bar area and the dock row. (The Launchpad is its own overlay
    // window now and dismisses itself on focus loss.)
    AttachWindowLButtonDownMsg([this](const ui::EventArgs& args) {
        if (m_pMenuPanel != nullptr && m_pMenuPanel->IsVisible() &&
            !ShouldMenuStayOpenForPress(args.ptMouse)) {
            HideMenuPanel();
        }
        return true;
    });

    // If the shell is ever run in a smaller/nested window, leaving the window
    // should also close the menus.
    AttachWindowMouseLeaveMsg([this](const ui::EventArgs& /*args*/) {
        HideMenuPanel();
        HideAppPanel();
        return true;
    });
}

bool PolluxOSForm::IsPointInMenuButton(const ui::UiPoint& pt) const
{
    if (m_pAppButton != nullptr && m_pAppButton->GetPos().ContainsPt(pt)) {
        return true;
    }
    for (int i = 0; i < kMenuButtonCount; ++i) {
        if (m_menuButtons[i] != nullptr && m_menuButtons[i]->GetPos().ContainsPt(pt)) {
            return true;
        }
    }
    return false;
}

bool PolluxOSForm::ShouldMenuStayOpenForMove(const ui::UiPoint& pt) const
{
    if (m_pMenuPanel == nullptr || !m_pMenuPanel->IsVisible()) {
        return true;
    }
    // Moving along the top bar (between menu buttons) should not close the
    // dropdown; only leaving both the bar and the panel closes it.
    if (m_pMenuBar != nullptr && m_pMenuBar->GetPos().ContainsPt(pt)) {
        return true;
    }
    const ui::UiRect panelRect = m_pMenuPanel->GetPos();
    if (panelRect.ContainsPt(pt)) {
        return true;
    }
    // Keep the small vertical gap between the menu bar and the dropdown part
    // of the same "menu zone", so moving from a menu button into the panel
    // (or back) does not dismiss it while crossing that 1-2px gap.
    if (m_pMenuBar != nullptr) {
        const ui::UiRect barRect = m_pMenuBar->GetPos();
        if (pt.y >= barRect.bottom && pt.y <= panelRect.top) {
            ui::UiRect bridge(panelRect.left, barRect.bottom,
                              panelRect.right, panelRect.top);
            if (bridge.ContainsPt(pt)) {
                return true;
            }
        }
    }
    return false;
}

bool PolluxOSForm::ShouldMenuStayOpenForPress(const ui::UiPoint& pt) const
{
    if (m_pMenuPanel == nullptr || !m_pMenuPanel->IsVisible()) {
        return true;
    }
    // Clicks inside the dropdown must reach the menu items. Clicks on the
    // menu-bar buttons are handled by ToggleMenu(), so let that run instead of
    // hiding the panel here (otherwise clicking the open button could not
    // close it).
    if (m_pMenuPanel->GetPos().ContainsPt(pt) || IsPointInMenuButton(pt)) {
        return true;
    }
    return false;
}

void PolluxOSForm::BuildUi()
{
    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    /* The wlroots compositor owns the Big Sur wallpaper, every app-window
     * titlebar and every drop shadow. The dui shell paints the macOS-style
     * desktop menu bar, dock and native dropdowns, so its surface is
     * transparent elsewhere; the shell never draws client-side window chrome
     * or shadows. */
    pRoot->SetBkColor(g_pal.transparent);
    pRoot->SetBorderColor(g_pal.transparent);
    pRoot->SetAttribute("border_size", "0");
    pRoot->SetAttribute("padding", "0,0,0,0");

    if (m_menuOverlay) {
        // Keep the menu in its own short surface so fullscreen apps remain
        // visible underneath it when the compositor reveals the top edge.
        BuildMenuBar(pRoot);
    } else if (m_dockOverlay) {
        // The desktop shell is opaque on some Skia/Wayland buffer paths, so
        // keep the dock in its own transparent, always-on-top toplevel.
        BuildDesktopArea(pRoot);
        BuildDock(pRoot);
    } else {
        BuildDesktopArea(pRoot);
    }

    // Native in-window dropdown panel (shared by the desktop right-click
    // quick menu). It is created once, rebuilt per menu and positioned at the
    // click point.
    auto menuPanelOwner = std::make_unique<ui::VBox>(this);
    m_pMenuPanel = menuPanelOwner.get();
    m_pMenuPanel->SetFloat(true);
    // Keep the explicitly positioned dropdown where ShowMenuPanel() put it.
    m_pMenuPanel->SetKeepFloatPos(true);
    m_pMenuPanel->SetBkColor(g_pal.menuPanelBg);
    m_pMenuPanel->SetBorderColor(g_pal.menuPanelLine);
    m_pMenuPanel->SetAttribute("border_size", "1");
    m_pMenuPanel->SetAttribute("width", Num(kMenuPanelWidth));
    m_pMenuPanel->SetAttribute("padding",
                               ui::StringUtil::Printf("%d,%d,%d,%d",
                                   kMenuPanelPadding, kMenuPanelPadding,
                                   kMenuPanelPadding, kMenuPanelPadding));
    m_pMenuPanel->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(10, 10), false);
    m_pMenuPanel->SetAttribute("border_round", "10,10");
    m_pMenuPanel->SetVisible(false);
    pRoot->AddOwnedItem(std::move(menuPanelOwner));

    if (!m_handlersAttached) {
        // One-shot: the callbacks below are appended to the window's event
        // list, so attaching them again on every rebuild would stack
        // duplicates and make a menu close the moment it opened.
        m_handlersAttached = true;
        AttachMenuDismissHandlers();
    }

    AttachBoxOwned(std::move(pRootOwner));

    // The dots and chips all live in the tree that has just been replaced.
    ApplyRunningIndicators();
}

void PolluxOSForm::ApplyAppearance()
{
    BuildPalette(m_settings);
}

void PolluxOSForm::PollSettings()
{
    const unsigned long long mtime = pollux::MtimeNs(pollux::ConfigPath());
    if (mtime == m_settingsMtime) {
        return;
    }
    m_settingsMtime = mtime;
    const pollux::Settings before = m_settings;
    m_settings = pollux::Load();
    // A new zone applies to the clock immediately: this process is the one
    // that draws both the menu-bar clock and the desktop date.
    pollux::ApplyTimezone(m_settings.timezone);
    ApplyAppearance();
    // Appearance is baked into the controls as they are built, so a change to
    // one of those keys has to rebuild the tree.  A zone change does not:
    // the clock labels pick it up on their own tick, and rebuilding the whole
    // shell for it would flash the desktop every time a timezone button is
    // pressed in Settings.
    if (before.inputSource != m_settings.inputSource) {
        // Ctrl+Space in any window writes the same key; pick it up here
        // without rebuilding the menu bar for it.
        UpdateInputButton();
    }
    if (before.language != m_settings.language) {
        // The labels were translated when the tree was built, so a language
        // change is one of the things that needs a rebuild.
        pollux::ApplyLanguage();
        m_uiDirty = true;
    }
    if (before.lowPowerMode != m_settings.lowPowerMode) {
        ApplyLowPowerMode(m_settings.lowPowerMode);
    }
    if (before.appearance   != m_settings.appearance ||
        before.accent       != m_settings.accent ||
        before.dockPosition != m_settings.dockPosition ||
        before.dockIconPx   != m_settings.dockIconPx ||
        m_settings.appearance == "auto") {
        // "auto" also depends on the local hour, which a zone change moves.
        m_uiDirty = true;
    }
}

LRESULT PolluxOSForm::OnPaintMsg(const ui::UiRect& rcPaint, const ui::NativeMsg& nativeMsg,
                                 bool& bHandled)
{
    LRESULT lResult = BaseClass::OnPaintMsg(rcPaint, nativeMsg, bHandled);
    // The dock area travels to the compositor in the window title; publishing it
    // as soon as the first layout has run means the compositor's frosted plate is
    // part of the dock's first visible frame. That plate is what the login
    // transition's desktop-ready marker waits for.
    if (m_dockOverlay && !m_dockHitAreaValid) {
        UpdateDockHitArea();
    }
    return lResult;
}

LRESULT PolluxOSForm::OnMouseLeaveMsg(const ui::NativeMsg& nativeMsg,
                                      bool& bHandled)
{
    /* The dock's window covers the whole screen, so the base class's "is the
     * pointer really outside this window" test can never pass and the hover
     * state is deliberately left alone. The hover name is not left alone: a
     * leave means the compositor handed the pointer to another surface, which
     * is exactly when the name above the tile has to go. */
    HideDockTip();
    return BaseClass::OnMouseLeaveMsg(nativeMsg, bHandled);
}

void PolluxOSForm::RebuildUi()
{
    HideMenuPanel();

    // AttachBoxOwned() destroys the old tree synchronously, so every pointer into
    // it is dangling the moment BuildUi() runs again. Drop them first; the
    // ones BuildUi() and BuildDock() recreate are reassigned there.
    m_pMenuPanel = nullptr;
    m_pDockBar = nullptr;
    // The hover name and the tile it named go with the tree.
    m_pDockTip = nullptr;
    m_dockTipAnchor = nullptr;
    StopDockAnimationTimer();
    m_dockItems.clear();
    m_dockBounceIndex = -1;
    m_dockBounceBase = ui::UiRect();
    m_dockBounceTicks = 0;
    m_dockAnimating = false;
    m_dockHitAreaValid = false;
    m_pAppButton = nullptr;
    for (int i = 0; i < kMenuButtonCount; ++i) {
        m_menuButtons[i] = nullptr;
    }
    m_pClockButton = nullptr;
    m_pInputButton = nullptr;
    m_pWifiButton = nullptr;
    m_pVolumeButton = nullptr;
    m_pBatteryButton = nullptr;
    m_pBatteryLabel = nullptr;
    m_pDesktopClockLabel = nullptr;
    m_pDesktopDateLabel = nullptr;
    m_pCalendarHeading = nullptr;
    m_pCalendarMonth = nullptr;
    m_calendarDays.clear();
    m_dockDots.clear();
    m_dockDotAnchors.clear();
    m_minimizedSlots.clear();
    m_minimizedIds.clear();

    BuildUi();
}

void PolluxOSForm::BuildMenuBar(ui::VBox* pRoot)
{
    auto pTopBarOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pTopBar = pTopBarOwner.get();
    // The native macOS menu bar is 30pt; 36px is that height scaled 1.2x for
    // this 1x 1080p desktop (matches the compositor's MENU bar reservation).
    pTopBar->SetAttribute("height", "36");
    pTopBar->SetBkColor(g_pal.barBg);
    pTopBar->SetBorderColor(g_pal.barBorder);
    pTopBar->SetAttribute("bottom_border_size", "1");
    pTopBar->SetAttribute("padding", "12,0,6,0");
    pRoot->AddOwnedItem(std::move(pTopBarOwner));
    m_pMenuBar = pTopBar;

    // Bold app menu, macOS style (the Apple-menu slot).
    auto pAppButtonOwner = std::make_unique<ui::Button>(this);
    ui::Button* pAppButton = pAppButtonOwner.get();
    pAppButton->SetText("PolluxOS");
    m_pAppButton = pAppButton;
    pAppButton->SetAttribute("font", "system_bold_14");
    pAppButton->SetStateTextColor(ui::kControlStateNormal, g_pal.textDark);
    pAppButton->SetAttribute("text_align", "hcenter,vcenter");
    pAppButton->SetAttribute("height", "28");
    pAppButton->SetAttribute("width", "auto");
    pAppButton->SetAttribute("margin", "0,4,4,4");
    pAppButton->SetAttribute("text_padding", "6,0,6,0");
    pAppButton->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
    pAppButton->SetStateColor(ui::kControlStateHot, g_pal.barHot);
    pAppButton->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(5, 5), false);
    pAppButton->SetStateColorRound(ui::kControlStateHot, ui::UiSize(5, 5), false);
    pAppButton->SetAttribute("cursor_type", "hand");
    // Hover switches menus only after a click has entered menu tracking.
    pAppButton->AttachMouseEnter([this, pAppButton](const ui::EventArgs& /*args*/) {
        if (m_pMenuPanel != nullptr && m_pMenuPanel->IsVisible() &&
            m_openMenuIndex != -1) {
            HideMenuPanel();
            ui::UiRect rc = pAppButton->GetRect();
            ShowMenuPanel(kAppMenu, kMenuBarMenuCounts[0],
                          rc.IsEmpty() ? 12 : rc.left, rc.bottom + 2);
        }
        return true;
    });
    pAppButton->AttachClick([this, pAppButton](const ui::EventArgs& /*args*/) {
        if (m_pMenuPanel != nullptr && m_pMenuPanel->IsVisible() &&
            m_openMenuIndex == -1) {
            HideMenuPanel();
            return true;
        }
        HideMenuPanel();
        ui::UiRect rc = pAppButton->GetRect();
        ShowMenuPanel(kAppMenu, kMenuBarMenuCounts[0],
                      rc.IsEmpty() ? 12 : rc.left, rc.bottom + 2);
        return true;
    });
    pTopBar->AddOwnedItem(std::move(pAppButtonOwner));

    // 文件 / 编辑 / 显示 / 前往 / 窗口 / 帮助.
    for (int mi = 0; mi < kMenuButtonCount; ++mi) {
        auto pBtnOwner = std::make_unique<ui::Button>(this);
        ui::Button* pBtn = pBtnOwner.get();
        pBtn->SetText(U8String(pollux::T(kMenuButtonText[mi].c_str())));
        pBtn->SetAttribute("font", "system_14");
        pBtn->SetStateTextColor(ui::kControlStateNormal, g_pal.textDark);
        pBtn->SetAttribute("text_align", "hcenter,vcenter");
        pBtn->SetAttribute("height", "28");
        pBtn->SetAttribute("width", "auto");
        pBtn->SetAttribute("margin", "0,3,2,3");
        pBtn->SetAttribute("text_padding", "6,0,6,0");
        pBtn->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
        pBtn->SetStateColor(ui::kControlStateHot, g_pal.barHot);
        pBtn->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(5, 5), false);
        pBtn->SetStateColorRound(ui::kControlStateHot, ui::UiSize(5, 5), false);
        pBtn->SetAttribute("cursor_type", "hand");
        // Once a click opens a menu, moving across the menu bar switches the
        // active dropdown; idle hovering never opens one.
        pBtn->AttachMouseEnter([this, mi](const ui::EventArgs& /*args*/) {
            if (m_pMenuPanel != nullptr && m_pMenuPanel->IsVisible() &&
                    m_openMenuIndex != mi) {
                ToggleMenu(mi);
            }
            return true;
        });
        pBtn->AttachClick([this, mi](const ui::EventArgs& /*args*/) {
            ToggleMenu(mi);
            return true;
        });
        pTopBar->AddOwnedItem(std::move(pBtnOwner));
        m_menuButtons[mi] = pBtn;
    }

    // Right side: spacer pushes the window controls + clock to the right edge.
    auto pTopSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pTopSpacer = pTopSpacerOwner.get();
    pTopSpacer->SetAttribute("width", "stretch");
    pTopSpacer->SetAttribute("mouse_enabled", "false");
    pTopBar->AddOwnedItem(std::move(pTopSpacerOwner));

    // Status glyphs, as macOS has them: small monochrome icons rather than
    // words. dui cannot tint an SVG, so each ships in a light and a dark
    // version and the palette says which to load.
    // Every clickable item in the bar - glyph, input indicator, control centre,
    // clock - is styled here: transparent at rest, the accent wash while
    // hovered or pressed, and the same rounding in all three states.  The clock
    // used to skip the state rounding (its wash came out square) and nothing
    // forced the input indicator and the clock to look like the glyph buttons.
    auto StyleBarItem = [this](ui::Button* pButton, int radius) {
        pButton->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
        pButton->SetStateColor(ui::kControlStateHot, g_pal.barHot);
        pButton->SetStateColor(ui::kControlStatePushed, g_pal.barHot);
        const ui::UiSize round(radius, radius);
        pButton->SetStateColorRound(ui::kControlStateNormal, round, false);
        pButton->SetStateColorRound(ui::kControlStateHot, round, false);
        pButton->SetStateColorRound(ui::kControlStatePushed, round, false);
        pButton->SetAttribute("border_round",
                              ui::StringUtil::Printf("%d,%d", radius, radius));
        pButton->SetAttribute("cursor_type", "hand");
        // No fade on hover: 文件/编辑 switch to the wash instantly, and a
        // fading item must look the same.  dui's fade-hot animation also
        // paints the state colour with its own alpha as the *opacity* (see
        // StateColorMap::PaintStateColor()), so a translucent wash ramps up to
        // fully opaque accent before snapping back to the 13% wash -- a dark
        // blue flash.  Setting a Hot text colour anywhere on the button
        // switches that animation on, hence the explicit off.
        pButton->SetFadeHot(false);
    };

    auto AddStatusGlyph = [this, pTopBar, &StyleBarItem](
                              const char* glyph, int buttonWidth,
                              int imageWidth,
                              int imageHeight = kStatusGlyphImageH) {
        auto pButtonOwner = std::make_unique<ui::Button>(this);
        ui::Button* pButton = pButtonOwner.get();
        pButton->SetAttribute("width", Num(buttonWidth));
        pButton->SetAttribute("height", "28");
        // 24px tall in a 30px bar: without the 3px top/bottom margin the
        // HBox top-aligns the glyph and the whole status cluster sits three
        // pixels above the text items next to it.
        pButton->SetAttribute("margin", "0,3,0,3");
        pButton->SetBkImage(U8String("file='polluxdesk/icons/status_") + glyph +
                            "_" + g_pal.glyphVariant +
                            ".svg' width='" + Num(imageWidth) +
                            "' height='" + Num(imageHeight) +
                            "' halign='center' valign='center'");
        StyleBarItem(pButton, 5);
        pTopBar->AddOwnedItem(std::move(pButtonOwner));
        return pButton;
    };

    // The status items are buttons, not decoration: each one opens a panel of
    // real controls, as on macOS.
    //
    // The Wi-Fi glyph is the one that is not a constant: the arcs are the
    // radio, and a machine whose interface never joined an access point used
    // to draw them exactly like a working connection. UpdateWifiGlyph() keeps
    // the slashed variant for that case; starting from the last reading means
    // a rebuild does not flash the wrong one.
    // The glyphs are 44x28 SVGs drawn at 19 px tall and 30 px wide, the same
    // size for every status item, so the row reads as one evenly spaced set.
    ui::Button* pWifi = AddStatusGlyph(m_wifiUp ? "wifi" : "wifi_off",
                                       kStatusButtonW, kStatusGlyphImageW,
                                       kStatusGlyphImageH);
    m_pWifiButton = pWifi;
    ui::Button* pVolume = AddStatusGlyph("volume", kStatusButtonW,
                                         kStatusGlyphImageW);
    m_pVolumeButton = pVolume;
    UpdateVolumeGlyph();
    ui::Button* pBattery = AddStatusGlyph("battery", kStatusButtonW,
                                          kStatusGlyphImageW);
    m_pBatteryButton = pBattery;
    // RebuildUi created a new button: put the last sampled level on it
    // instead of leaving the theme's full-battery fallback in place.
    ApplyBatteryGlyph();
    // Each handler opens its panel directly rather than through a shared
    // helper: the click callbacks outlive this function, so anything they
    // captured by reference would dangle the moment it returned.
    pWifi->AttachClick([this, pWifi](const ui::EventArgs&) {
        const ui::UiRect rc = pWifi->GetRect();
        HideMenuPanel();
        ShowWifiPanel(rc.right - kPopoverWidth, rc.bottom + 4);
        return true;
    });
    pVolume->AttachClick([this, pVolume](const ui::EventArgs&) {
        const ui::UiRect rc = pVolume->GetRect();
        HideMenuPanel();
        ShowVolumePanel(rc.right - kPopoverWidth, rc.bottom + 4);
        return true;
    });
    pBattery->AttachClick([this, pBattery](const ui::EventArgs&) {
        const ui::UiRect rc = pBattery->GetRect();
        HideMenuPanel();
        ShowBatteryPanel(rc.right - kPopoverWidth, rc.bottom + 4);
        return true;
    });

    // Percentage and charging state are shown in the popover opened by this
    // battery glyph; do not put the percentage back in the top bar.
    // Do not read the battery here either: an SSAM sysctl can block on UART.
    m_pBatteryLabel = nullptr;

    // The magnifier is Spotlight, not the Launchpad: macOS keeps the two
    // separate, and the app grid already has its own Dock tile. Spotlight is
    // its own window because the shell never receives the keyboard.
    ui::Button* pSearch = AddStatusGlyph("search", kStatusButtonW,
                                         kStatusGlyphImageW);
    pSearch->SetToolTipText("聚焦搜索（Alt+Space）");
    pSearch->AttachClick([this](const ui::EventArgs&) {
        HideMenuPanel();
        LaunchApp("\"" POLLUX_BIN "/polluxdesk_spotlight\"");
        return true;
    });

    // Input source, where macOS keeps it: a small 拼 / A indicator that opens
    // the list of input sources.  Ctrl+Space switches from inside any
    // PolluxOS text field; this button writes the same settings.conf key, so
    // the two always agree.
    auto pInputOwner = std::make_unique<ui::Button>(this);
    ui::Button* pInput = pInputOwner.get();
    m_pInputButton = pInput;
    pInput->SetAttribute("font", "system_bold_14");
    pInput->SetAttribute("text_align", "hcenter,vcenter");
    pInput->SetAttribute("height", "24");
    // Same slot width and margins as the glyph buttons: the 拼/A indicator is
    // one item in the status row, not a narrow exception to it.
    pInput->SetAttribute("width", Num(kStatusButtonW));
    pInput->SetAttribute("margin", "0,3,0,3");
    StyleBarItem(pInput, 5);
    pInput->SetToolTipText("输入源");
    pInput->AttachClick([this, pInput](const ui::EventArgs&) {
        const ui::UiRect rc = pInput->GetRect();
        HideMenuPanel();
        ShowInputPanel(rc.right - 230, rc.bottom + 4);
        return true;
    });
    pTopBar->AddOwnedItem(std::move(pInputOwner));
    UpdateInputButton();

    auto controlCenterOwner = std::make_unique<ui::Button>(this);
    ui::Button* controlCenter = controlCenterOwner.get();
    controlCenter->SetAttribute("height", "24");
    // The control-centre glyphs ship in the same 44x28 box as the rest, so it
    // gets the same slot and the same drawn size; it only used to be a wider
    // 40 px button with a 27x17 image, which left one gap in the row larger
    // than the others.
    controlCenter->SetAttribute("width", Num(kStatusButtonW));
    controlCenter->SetAttribute("margin", "0,3,0,3");
    controlCenter->SetBkImage(U8String("file='polluxdesk/icons/status_controlcenter_") +
                              g_pal.glyphVariant + ".svg' width='" +
                              Num(kStatusGlyphImageW) + "' height='" +
                              Num(kStatusGlyphImageH) +
                              "' halign='center' valign='center'");
    StyleBarItem(controlCenter, 5);
    controlCenter->SetToolTipText("控制中心");
    controlCenter->AttachClick([this, controlCenter](const ui::EventArgs&) {
        const ui::UiRect rc = controlCenter->GetRect();
        HideMenuPanel();
        ShowControlCentre(rc.right - kPopoverWidth, rc.bottom + 4);
        return true;
    });
    pTopBar->AddOwnedItem(std::move(controlCenterOwner));

    // The clock is last, at the very right edge, as on macOS -- and it is a
    // button, because clicking it opens Notification Centre there too.
    // Its width follows its text (like the 文件/编辑 buttons) and it carries
    // the same 6 px text padding, so its hover wash hugs the label instead of
    // painting a 200 px block across the bar.  The right edge stays put either
    // way because the HBox spacer takes up the slack.
    auto pClockOwner = std::make_unique<ui::Button>(this);
    ui::Button* pClock = pClockOwner.get();
    m_pClockButton = pClock;
    pClock->SetAttribute("font", "system_14");
    pClock->SetStateTextColor(ui::kControlStateNormal, g_pal.textDark);
    pClock->SetStateTextColor(ui::kControlStateHot, g_pal.textDark);
    pClock->SetAttribute("text_align", "hcenter,vcenter");
    pClock->SetAttribute("width", "auto");
    pClock->SetAttribute("text_padding", "6,0,6,0");
    pClock->SetAttribute("height", "24");
    pClock->SetAttribute("margin", "0,3,0,3");
    pClock->SetText("--月--日 周- --:--");
    StyleBarItem(pClock, 5);
    pClock->AttachClick([this, pClock](const ui::EventArgs&) {
        const ui::UiRect rc = pClock->GetRect();
        HideMenuPanel();
        ShowClockPanel(rc.right - 340, rc.bottom + 4);
        return true;
    });
    pTopBar->AddOwnedItem(std::move(pClockOwner));
}

void PolluxOSForm::BuildDesktopArea(ui::VBox* pRoot)
{
    // The desktop area is just the wallpaper: no top bar, no clock/date in the
    // middle. It only provides the desktop right-click quick menu and dismisses
    // any open dropdown on a plain left click.
    auto pDesktopOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pDesktop = pDesktopOwner.get();
    pDesktop->SetAttribute("height", "stretch");
    pDesktop->SetAttribute("mouse_enabled", "true");
    pRoot->AddOwnedItem(std::move(pDesktopOwner));

    // A plain left click on the wallpaper dismisses any open dropdown,
    // exactly like clicking the macOS desktop. AttachButtonDown is used
    // because generic Box controls do not synthesize kEventClick.
    pDesktop->AttachButtonDown([this](const ui::EventArgs& /*args*/) {
        HideMenuPanel();
        HideAppPanel();
        return true;
    });
    pDesktop->AttachRClick([this](const ui::EventArgs& args) {
        ShowQuickMenu(args.ptMouse.x, args.ptMouse.y);
        return true;
    });
}

// The compositor identifies a window's program by the client's process id:
// dui hard-codes its app_id to one value for every window it opens, and the
// title follows the document rather than the program.
static std::string ExeNameForPid(long pid)
{
    if (pid <= 0) {
        return std::string();
    }
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid) };
    struct kinfo_proc info;
    size_t size = sizeof(info);
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0 || size == 0) {
        return std::string();
    }
    return std::string(info.ki_comm);
}

static std::vector<std::string> SplitFields(const std::string& line, char sep)
{
    std::vector<std::string> fields;
    size_t start = 0;
    while (true) {
        size_t end = line.find(sep, start);
        if (end == std::string::npos) {
            fields.push_back(line.substr(start));
            return fields;
        }
        fields.push_back(line.substr(start, end - start));
        start = end + 1;
    }
}

void PolluxOSForm::PollWindowState()
{
    const std::string path = pollux::StatePath();
    const unsigned long long mtime = pollux::MtimeNs(path);
    if (mtime == m_stateMtime) {
        return;   // nothing has been written since the last look
    }
    m_stateMtime = mtime;

    const std::vector<std::string> lines = pollux::ReadLines(path);
    m_windows.clear();

    // Trust the list only while the compositor that wrote it is alive. A
    // compositor restart leaves the file naming a process that no longer
    // exists, and its windows went with it.
    const std::string pidText = pollux::ValueOf(lines, "desktop_pid");
    const long compositorPid = pidText.empty() ? 0 : std::atol(pidText.c_str());
    if (compositorPid <= 0 || ::kill(static_cast<pid_t>(compositorPid), 0) != 0) {
        ApplyRunningIndicators();
        return;
    }

    m_thumbPending = false;
    for (const std::string& line : lines) {
        if (line.compare(0, 6, "thumb=") == 0) {
            // id|x|y|width|height -- a minimized window the compositor is
            // still showing while we take its picture.
            const std::vector<std::string> f = SplitFields(line.substr(6), '|');
            if (f.size() >= 5) {
                m_thumbId = std::strtoul(f[0].c_str(), nullptr, 10);
                m_thumbX = std::atoi(f[1].c_str());
                m_thumbY = std::atoi(f[2].c_str());
                m_thumbW = std::atoi(f[3].c_str());
                m_thumbH = std::atoi(f[4].c_str());
                m_thumbPending = m_thumbW > 0 && m_thumbH > 0;
            }
            continue;
        }
        if (line.compare(0, 4, "win=") != 0) {
            continue;
        }
        // id|app_id|title|minimized|focused|width|height|pid
        const std::vector<std::string> f = SplitFields(line.substr(4), '|');
        if (f.size() < 8) {
            continue;   // truncated or hand-edited; skip rather than guess
        }
        WindowInfo info;
        info.id        = std::strtoul(f[0].c_str(), nullptr, 10);
        info.appId     = f[1];
        info.title     = f[2];
        info.minimized = f[3] == "1";
        info.focused   = f[4] == "1";
        info.width     = std::atoi(f[5].c_str());
        info.height    = std::atoi(f[6].c_str());
        info.pid       = std::atol(f[7].c_str());
        info.exe       = ExeNameForPid(info.pid);
        m_windows.push_back(info);
    }

    // The compositor writes its toplevel list in stacking order -- the window
    // that was raised or focused last comes first.  Anything that reads this
    // list to *lay something out* (the Dock's running tiles, the minimized
    // shelf) wants launch order instead: the oldest application on the left,
    // a newly started one appended at the back, the way the Dock behaves on
    // macOS.  The pid is the only stable creation key the file carries (the
    // id is a pointer), so sort by it and keep the file order within one
    // process.
    std::stable_sort(m_windows.begin(), m_windows.end(),
                     [](const WindowInfo& a, const WindowInfo& b) {
                         return a.pid < b.pid;
                     });

    // A tile should hop when its application appears: the Dock cannot see a
    // click in the launchpad or in the menu, so it bounces the moment the
    // application's window shows up instead.  Only the Dock window does this
    // -- the desktop window has no tiles.
    if (m_dockOverlay) {
        std::set<std::string> running;
        for (const WindowInfo& info : m_windows) {
            if (!info.exe.empty()) {
                running.insert(info.exe);
            }
        }
        if (m_runningExesReady) {
            for (const std::string& exe : running) {
                if (m_runningExes.find(exe) == m_runningExes.end()) {
                    m_bounceExe = exe;
                }
            }
        }
        m_runningExesReady = true;
        m_runningExes = std::move(running);
    }

    ApplyRunningIndicators();
    UpdateMinimizedShelf();
    UpdateRunningApps();
}

void PolluxOSForm::UpdateMinimizedShelf()
{
    std::vector<unsigned long> ids;
    for (const WindowInfo& info : m_windows) {
        if (info.minimized &&
                ids.size() < static_cast<size_t>(kMinimizedSlots)) {
            ids.push_back(info.id);
        }
    }
    if (ids == m_shelfIds) {
        return;   // nothing moved
    }
    m_shelfIds = ids;

    // The shelf is built by BuildDock(), so a change to it means the dock has
    // to be built again -- dui will not recompute a laid-out rect just
    // because a control was resized afterwards. Rebuilding here would be a
    // use-after-free (AttachBoxOwned deletes the tree synchronously and this runs
    // from a state poll), so it is deferred to the next timer tick.
    m_uiDirty = true;
}

void PolluxOSForm::UpdateRunningApps()
{
    std::vector<unsigned long> ids;
    for (const WindowInfo& info : m_windows) {
        if (info.exe.empty() || HasPinnedTile(info.exe)) {
            continue;   // it already has a tile, and a dot on it
        }
        if (ids.size() >= static_cast<size_t>(kRunningTileSlots)) {
            break;
        }
        ids.push_back(info.id);
    }
    if (ids == m_runningIds) {
        return;   // same programs as last time
    }
    m_runningIds = ids;
    m_uiDirty = true;   // BuildDock() is what draws these
}

// A dock tile's right-click menu.
//
// The commands are written into fixed buffers because MenuItem holds a
// `const char*` and the panel's click handler keeps that pointer: a
// std::string would move its storage on the next reassignment and leave the
// handler reading whatever landed in the old one.
void PolluxOSForm::ShowDockMenu(const std::string& title, const std::string& pids,
                                int x, int y)
{
    if (pids.empty()) {
        return;
    }
    static char s_heading[512];
    static char s_quitCmd[512];
    static char s_forceCmd[512];
    std::snprintf(s_heading, sizeof(s_heading), "%s", title.c_str());
    std::snprintf(s_quitCmd, sizeof(s_quitCmd), "kill %s", pids.c_str());
    std::snprintf(s_forceCmd, sizeof(s_forceCmd), "kill -9 %s", pids.c_str());

    static MenuItem items[4];
    items[0] = { s_heading,  nullptr,    false, false };   // what is being quit
    items[1] = { "",         nullptr,    true,  false };
    items[2] = { "退出",      s_quitCmd,  false, true };
    items[3] = { "强制退出",  s_forceCmd, false, true };

    HideMenuPanel();
    ShowMenuPanel(items, 4, x, y);
}

void PolluxOSForm::GrabPendingThumbnail()
{
    if (!m_thumbPending) {
        return;
    }
    // One attempt per request: if grim fails the window simply gets a plain
    // chip instead of a picture, which is better than retrying at it.
    m_thumbPending = false;

    const unsigned long id = m_thumbId;
    pollux::MkdirP(pollux::ThumbDir());
    const std::string path = pollux::ThumbPath(id);

    // grim reads the composited output, so the rectangle the compositor
    // published is exactly what it wants.
    const std::string cmd = "grim -g \"" + std::to_string(m_thumbX) + "," +
        std::to_string(m_thumbY) + " " + std::to_string(m_thumbW) + "x" +
        std::to_string(m_thumbH) + "\" '" + path + "' 2>/dev/null";
    // Deliberately synchronous: the compositor is holding the window on
    // screen until we answer, so the grab has to be finished first. It costs
    // a fraction of a second, once, on a click that was going to hide the
    // window anyway.
    pollux::Run(cmd.c_str());

    SetText(ui::StringUtil::Printf("PolluxOS Desktop (thumb-ready:%lu)", id));
    m_titleMarkerPending = true;
    m_uiDirty = true;   // the shelf can show the picture on the next build
}

// A tile's `exe` field is a "|"-separated list of program names, so one tile
// can stand for any of several programs -- the browser tile takes whichever
// Chromium the install names (chrome / chromium / chromium-browser), and its
// dot lights up for any of them.
static bool ExeListHas(const char* exeList, const std::string& exe)
{
    if (exeList == nullptr || exeList[0] == '\0' || exe.empty()) {
        return false;
    }
    const std::string list(exeList);
    size_t start = 0;
    while (start <= list.size()) {
        size_t end = list.find('|', start);
        if (end == std::string::npos) {
            end = list.size();
        }
        if (list.compare(start, end - start, exe) == 0) {
            return true;
        }
        start = end + 1;
    }
    return false;
}

bool PolluxOSForm::IsAppRunning(const char* exeList) const
{
    for (const WindowInfo& info : m_windows) {
        if (ExeListHas(exeList, info.exe)) {
            return true;
        }
    }
    return false;
}

bool PolluxOSForm::HasPinnedTile(const std::string& exe)
{
    const int count = static_cast<int>(sizeof(kDockApps) / sizeof(kDockApps[0]));
    for (int i = 0; i < count; ++i) {
        if (ExeListHas(kDockApps[i].exe, exe)) {
            return true;
        }
    }
    return false;
}

void PolluxOSForm::ApplyRunningIndicators()
{
    const int count = static_cast<int>(sizeof(kDockApps) / sizeof(kDockApps[0]));
    for (size_t i = 0; i < m_dockDots.size() && static_cast<int>(i) < count; ++i) {
        if (m_dockDots[i] == nullptr) {
            continue;
        }
        m_dockDots[i]->SetBkColor(IsAppRunning(kDockApps[i].exe) ? g_pal.dockDot
                                                                 : g_pal.transparent);
        m_dockDots[i]->Invalidate();
    }
}

// dui takes a corner radius through two independent APIs that have to agree:
// the state colours carry their own rounding, and border_round draws the
// border. Setting one and not the other silently paints two different
// corners, so every rounded control here goes through this helper.
//
// `interactive` covers the controls that also define hot/pushed states --
// those states round separately and would otherwise square off on hover.
static void SetRadius(ui::Control* pControl, int radius, bool interactive)
{
    const ui::UiSize size(radius, radius);
    pControl->SetStateColorRound(ui::kControlStateNormal, size, false);
    if (interactive) {
        pControl->SetStateColorRound(ui::kControlStateHot, size, false);
        pControl->SetStateColorRound(ui::kControlStatePushed, size, false);
    }
    pControl->SetAttribute("border_round",
        ui::StringUtil::Printf("%d,%d", radius, radius));
}

// The trash can, drawn out of dui primitives. The resource root is pinned to
// dui's own resources, so an extra icon file cannot be added; the tile has to
// be assembled from boxes the way the folder and document glyphs in the file
// browser are.
//
// Its gradient is the one the Settings icon uses, so the two "system" tiles
// read as a pair, with the can itself drawn light against it.
static std::unique_ptr<ui::ButtonVBox> MakeTrashTile(ui::Window* pWindow, int size)
{
    // Every part is a fraction of the tile so the can scales with it.
    const auto scale = [size](int num, int den) { return size * num / den; };

    // macOS draws the trash as a translucent can standing on the dock, with
    // no tile behind it -- so this one follows the appearance instead of
    // carrying the Settings tile's grey.
    const U8String canBody   = g_pal.dockCanBody;
    const U8String canEdge   = g_pal.dockCanEdge;

    auto pTileOwner = std::make_unique<ui::ButtonVBox>(pWindow);
    ui::ButtonVBox* pTile = pTileOwner.get();
    pTile->SetAttribute("height", Num(size));
    pTile->SetAttribute("width", Num(size));
    pTile->SetBkColor(g_pal.transparent);
    pTile->SetBorderColor(ui::kControlStateNormal, g_pal.transparent);
    pTile->SetBorderColor(ui::kControlStateHot, g_pal.accent);
    pTile->SetAttribute("cursor_type", "hand");
    // The hover name is attached in BuildDock, where the dock's pill lives.
    SetRadius(pTile, scale(14, 56), true);

    // dui splits centring in a VBox between the layout and the child:
    // child_align="vcenter" offsets the whole run of children vertically, but
    // there is no horizontal equivalent, so each part carries its own
    // halign="center". With only the layout attribute the can sits against
    // the tile's left edge.
    pTile->SetAttribute("child_align", "vcenter");

    // Lid handle, lid, then the body: stacked vertically so the can grows
    // from the top down as the icon size changes.
    const int handleH = std::max(2, scale(3, 56));
    const int lidH    = std::max(3, scale(4, 56));
    const int bodyW   = scale(22, 56);
    const int bodyH   = scale(26, 56);

    auto pHandleOwner = std::make_unique<ui::Control>(pWindow);
    ui::Control* pHandle = pHandleOwner.get();
    pHandle->SetAttribute("halign", "center");
    pHandle->SetAttribute("width", Num(scale(10, 56)));
    pHandle->SetAttribute("height", Num(handleH));
    pHandle->SetBkColor(canBody);
    pHandle->SetMouseEnabled(false);
    SetRadius(pHandle, std::max(1, handleH / 2), false);
    pTile->AddOwnedItem(std::move(pHandleOwner));

    auto pLidOwner = std::make_unique<ui::Control>(pWindow);
    ui::Control* pLid = pLidOwner.get();
    pLid->SetAttribute("halign", "center");
    pLid->SetAttribute("width", Num(scale(26, 56)));
    pLid->SetAttribute("height", Num(lidH));
    pLid->SetBkColor(canBody);
    pLid->SetBorderColor(canEdge);
    pLid->SetAttribute("border_size", "1");
    pLid->SetMouseEnabled(false);
    SetRadius(pLid, std::max(1, lidH / 2), false);
    pTile->AddOwnedItem(std::move(pLidOwner));

    auto pGapOwner = std::make_unique<ui::Control>(pWindow);
    ui::Control* pGap = pGapOwner.get();
    pGap->SetAttribute("halign", "center");
    pGap->SetAttribute("height", Num(std::max(1, scale(2, 56))));
    pGap->SetMouseEnabled(false);
    pTile->AddOwnedItem(std::move(pGapOwner));

    // HBox so the three ribs stand upright.
    auto pBodyOwner = std::make_unique<ui::HBox>(pWindow);
    ui::HBox* pBody = pBodyOwner.get();
    pBody->SetAttribute("halign", "center");
    pBody->SetAttribute("width", Num(bodyW));
    pBody->SetAttribute("height", Num(bodyH));
    pBody->SetBkColor(canBody);
    pBody->SetBkColor2(canEdge);
    pBody->SetBkColor2Direction("1");
    pBody->SetBorderColor(canEdge);
    pBody->SetAttribute("border_size", "1");
    pBody->SetAttribute("child_align", "hcenter,vcenter");
    pBody->SetMouseEnabled(false);
    SetRadius(pBody, std::max(2, scale(4, 56)), false);

    for (int i = 0; i < 3; ++i) {
        auto pRibOwner = std::make_unique<ui::Control>(pWindow);
        ui::Control* pRib = pRibOwner.get();
        pRib->SetAttribute("width", "1");
        pRib->SetAttribute("height", Num(std::max(4, bodyH - scale(8, 56))));
        pRib->SetAttribute("margin", MarginH(std::max(1, scale(2, 56))));
        pRib->SetBkColor(canEdge);
        pRib->SetMouseEnabled(false);
        pBody->AddOwnedItem(std::move(pRibOwner));
    }
    pTile->AddOwnedItem(std::move(pBodyOwner));

    return pTileOwner;
}

// ---------------------------------------------------------------------------
// Status popovers
//
// Everything on the right of the menu bar reads real hardware: the same mixer,
// ifconfig and sysctl the settings app uses. Nothing here is a mock toggle --
// where a control would need root (bringing a wireless interface up, for
// instance) it is not offered rather than being faked.
// ---------------------------------------------------------------------------
// Left-aligned line of text inside a popover.
static ui::Label* AddPopoverText(ui::Window* pWindow, ui::VBox* pPanel,
                                 const U8String& text, const U8String& colour,
                                 const U8String& font)
{
    auto pLabelOwner = std::make_unique<ui::Label>(pWindow);
    ui::Label* pLabel = pLabelOwner.get();
    pLabel->SetText(U8String(pollux::T(text.c_str())));
    pLabel->SetAttribute("font", font);
    pLabel->SetStateTextColor(ui::kControlStateNormal, colour);
    pLabel->SetAttribute("text_align", "left,vcenter");
    pLabel->SetAttribute("width", "stretch");
    pLabel->SetAttribute("height", Num(kPopoverRowH));
    pLabel->SetMouseEnabled(false);
    pPanel->AddOwnedItem(std::move(pLabelOwner));
    return pLabel;
}

// A section divider with a dim heading, which is how macOS groups a popover.
static void AddPopoverSection(ui::Window* pWindow, ui::VBox* pPanel,
                              const U8String& text)
{
    auto pLineOwner = std::make_unique<ui::Control>(pWindow);
    ui::Control* pLine = pLineOwner.get();
    pLine->SetAttribute("height", "1");
    pLine->SetAttribute("width", "stretch");
    pLine->SetAttribute("margin", "0,8,0,4");
    pLine->SetBkColor(g_pal.menuPanelLine);
    pLine->SetMouseEnabled(false);
    pPanel->AddOwnedItem(std::move(pLineOwner));

    ui::Label* pTitle = AddPopoverText(pWindow, pPanel, text, g_pal.textHint,
                                       "system_12");
    pTitle->SetAttribute("height", "20");
}

// A round-ish chip used for the accent and wallpaper swatches.
static std::unique_ptr<ui::Button> MakeSwatch(ui::Window* pWindow, const U8String& colour,
                                              bool selected)
{
    auto pSwatchOwner = std::make_unique<ui::Button>(pWindow);
    ui::Button* pSwatch = pSwatchOwner.get();
    pSwatch->SetAttribute("width", "34");
    pSwatch->SetAttribute("height", "24");
    pSwatch->SetAttribute("margin", "0,0,8,0");
    pSwatch->SetAttribute("cursor_type", "hand");
    pSwatch->SetStateColor(ui::kControlStateNormal, colour);
    pSwatch->SetStateColor(ui::kControlStateHot, colour);
    pSwatch->SetBorderColor(ui::kControlStateNormal,
                            selected ? g_pal.accent : g_pal.chipBorder);
    pSwatch->SetBorderColor(ui::kControlStateHot, g_pal.accent);
    pSwatch->SetAttribute("border_size", "2");
    SetRadius(pSwatch, 6, true);
    return pSwatchOwner;
}

// The sound slider is a capsule. The theme's track is a 3px image, which
// cannot be rounded, so the track and the filled part are drawn as rounded
// rectangles instead: the bar's left and right ends are round (Progress
// honours border_round for the fill). Both sound panels share this so the
// volume popover and Control Centre never disagree about how the bar looks.
static std::unique_ptr<ui::Slider> MakeVolumeSlider(ui::Window* pWindow, int percent)
{
    auto pSliderOwner = std::make_unique<ui::Slider>(pWindow);
    ui::Slider* pSlider = pSliderOwner.get();
    pSlider->SetClass("slider_horizontal_green");
    pSlider->SetBkImage(U8String());   // drop the theme's 3px track image
    pSlider->SetAttribute("width", "stretch");
    pSlider->SetAttribute("height", "26");
    pSlider->SetAttribute("progress_bar_padding", "0,11,0,11");
    pSlider->SetAttribute("border_round", "2,2");
    pSlider->SetAttribute("bkcolor", g_pal.sliderTrack);
    pSlider->SetAttribute("thumb_size", "16,16");
    pSlider->SetAttribute("progress_color", g_pal.accent);
    pSlider->SetAttribute("cursor_type", "hand");
    pSlider->SetMinValue(0);
    pSlider->SetMaxValue(100);
    pSlider->SetValue(percent);
    return pSliderOwner;
}

// mixer reports vol.volume as "vol.volume=1.00:1.00"; the first number is the
// level. Returns 0-100, or -1 when the machine has no mixer at all.
static int ReadVolumePercent()
{
    const std::string out = pollux::Run("mixer vol.volume 2>/dev/null");
    const size_t eq = out.find('=');
    if (eq == std::string::npos) {
        return -1;
    }
    double value = std::atof(out.c_str() + eq + 1);
    int percent = static_cast<int>(value * 100.0 + 0.5);
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    return percent;
}

static bool ReadVolumeMuted()
{
    const std::string out = pollux::Run("mixer vol.mute 2>/dev/null");
    return out.find("=on") != std::string::npos;
}

// The SSID the wireless interface is associated with, or empty.
static std::string CurrentSsid()
{
    wifi::Wifi wifi;
    wifi::Status status;
    wifi.ReadStatus(status);
    return status.ssid;
}

// Double-quote a word for `sh -c`, so an SSID can be passed to the Wi-Fi
// window as an argument whatever characters it contains.
static std::string ShellQuote(const std::string& text)
{
    std::string out = "\"";
    for (char ch : text) {
        if (ch == '"' || ch == '\\' || ch == '$' || ch == '`') {
            out += '\\';
        }
        out += ch;
    }
    out += '"';
    return out;
}

void PolluxOSForm::ShowPopover(int x, int y, int width,
                               const std::function<int(ui::VBox* panel)>& build)
{
    if (m_pMenuPanel == nullptr) {
        return;
    }
    m_pMenuPanel->RemoveAllItems();
    const int height = build(m_pMenuPanel);

    ui::UiRect client;
    GetClientRect(client);
    int px = x;
    int py = y;
    if (px + width > client.right) {
        px = client.right - width - 8;
    }
    if (py + height > client.bottom) {
        py = client.bottom - height - 8;
    }
    if (px < 4) {
        px = 4;
    }
    if (py < 30) {
        py = 30;
    }

    m_pMenuPanel->SetAttribute("width", Num(width));
    m_pMenuPanel->SetAttribute("height", Num(height));
    m_pMenuPanel->SetPos(ui::UiRect(px, py, px + width, py + height));
    m_pMenuPanel->SetPaintOrder(100);
    m_pMenuPanel->SetVisible(true);
    // Raise the shell above app windows for as long as the panel is open.
    SetCompositorMenuOpen(true, py + height + 8);
    Invalidate(m_pMenuPanel->GetPos());
}

void PolluxOSForm::ShowVolumePanel(int x, int y)
{
    UpdateVolumeGlyph();
    ShowPopover(x, y, kPopoverWidth, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "声音", g_pal.textDark, "system_15");
        h += kPopoverRowH;

        int percent = ReadVolumePercent();
        if (percent < 0) {
            AddPopoverText(this, pPanel, "这台机器没有可用的混音器",
                           g_pal.textHint, "system_13");
            return h + kPopoverRowH;
        }

        // A slider and its reading, side by side.
        auto pRowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pRow = pRowOwner.get();
        pRow->SetAttribute("width", "stretch");
        pRow->SetAttribute("height", "26");

        auto pSliderOwner = MakeVolumeSlider(this, percent);
        ui::Slider* pSlider = pSliderOwner.get();
        auto pValueOwner = std::make_unique<ui::Label>(this);
        ui::Label* pValue = pValueOwner.get();
        pValue->SetAttribute("font", "system_12");
        pValue->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
        pValue->SetAttribute("text_align", "right,vcenter");
        pValue->SetAttribute("width", "44");
        pValue->SetText(Num(percent) + "%");

        pSlider->AttachValueChanged([this, pValue](const ui::EventArgs& args) {
            int value = static_cast<int>(args.wParam);
            if (value < 0) value = 0;
            if (value > 100) value = 100;
            pValue->SetText(Num(value) + "%");
            pollux::Run(("mixer vol=" + std::to_string(value) + "%").c_str());
            return true;
        });

        pRow->AddOwnedItem(std::move(pSliderOwner));
        pRow->AddOwnedItem(std::move(pValueOwner));
        pPanel->AddOwnedItem(std::move(pRowOwner));
        h += 26;

        // The mute control is a blue action button; the label says what the
        // click will do and the menu-bar glyph mirrors the mixer state.
        const bool muted = ReadVolumeMuted();
        auto pMuteOwner = std::make_unique<ui::Button>(this);
        ui::Button* pMute = pMuteOwner.get();
        pMute->SetText(U8String(pollux::T(muted ? "取消静音" : "静音")));
        pMute->SetAttribute("font", "system_13");
        pMute->SetAttribute("width", "stretch");
        pMute->SetAttribute("height", "28");
        pMute->SetAttribute("margin", "0,4,0,0");
        pMute->SetAttribute("text_align", "hcenter,vcenter");
        pMute->SetAttribute("cursor_type", "hand");
        pMute->SetStateColor(ui::kControlStateNormal, g_pal.accent);
        pMute->SetStateColor(ui::kControlStateHot, g_pal.accent);
        pMute->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        pMute->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
        SetRadius(pMute, 7, true);
        pMute->AttachClick([this, pMute](const ui::EventArgs&) {
            const bool nowMuted = !ReadVolumeMuted();
            pollux::Run(nowMuted ? "mixer vol.mute=on" : "mixer vol.mute=off");
            pMute->SetText(U8String(pollux::T(nowMuted ? "取消静音" : "静音")));
            UpdateVolumeGlyph();
            return true;
        });
        pPanel->AddOwnedItem(std::move(pMuteOwner));
        return h + 32;
    });
}

void PolluxOSForm::UpdateInputButton()
{
    if (m_pInputButton == nullptr) {
        return;
    }
    const bool pinyin = pollux::EffectiveInputSource() == "pinyin";
    const U8String label = pinyin ? U8String("拼") : U8String("A");
    if (m_pInputButton->GetText() != label) {
        m_pInputButton->SetText(label);
        m_pInputButton->SetStateTextColor(ui::kControlStateNormal,
                                          g_pal.textDark);
        m_pInputButton->SetStateTextColor(ui::kControlStateHot,
                                          g_pal.textDark);
        // SetStateTextColor(Hot) switches on dui's fade-hot animation as a
        // side effect; the bar must hover instantly (and the fade would paint
        // the wash opaque first), so turn it straight back off.  StyleBarItem()
        // does the same for the buttons it styles; this path runs after it.
        m_pInputButton->SetFadeHot(false);
    }
}

void PolluxOSForm::ShowInputPanel(int x, int y)
{
    ShowPopover(x, y, 230, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "输入源", g_pal.textHint, "system_12");
        h += kPopoverRowH;

        const std::string current = pollux::EffectiveInputSource();
        struct SourceRow { const char* label; const char* code; };
        const SourceRow rows[] = {
            { "English (ABC)", "en" },
            { "简体中文 · 拼音", "pinyin" },
        };
        for (const SourceRow& row : rows) {
            const std::string code = row.code;
            const bool selected = current == code;
            auto pItemOwner = std::make_unique<ui::Button>(this);
            ui::Button* pItem = pItemOwner.get();
            pItem->SetText(U8String(selected ? "\xE2\x9C\x93  " : "     ") +
                           U8String(row.label));
            pItem->SetAttribute("font", "system_14");
            pItem->SetAttribute("text_align", "left,vcenter");
            pItem->SetAttribute("text_padding", "8,0,8,0");
            pItem->SetAttribute("height", Num(kPopoverRowH));
            pItem->SetAttribute("width", "stretch");
            pItem->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
            pItem->SetStateColor(ui::kControlStateHot, g_pal.menuItemHot);
            pItem->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
            pItem->SetAttribute("cursor_type", "hand");
            pItem->AttachClick([this, code](const ui::EventArgs&) {
                pollux::SetImeInputEnabled(code != "en");
                UpdateInputButton();
                HideMenuPanel();
                return true;
            });
            pPanel->AddOwnedItem(std::move(pItemOwner));
            h += kPopoverRowH;
        }

        ui::Label* pHint = AddPopoverText(this, pPanel, "Control + Space 切换",
                                          g_pal.textHint, "system_12");
        pHint->SetAttribute("height", "20");
        return h + 20;
    });
}

void PolluxOSForm::ShowWifiPanel(int x, int y)
{
    ShowPopover(x, y, kPopoverWidth, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "Wi-Fi", g_pal.textDark, "system_15");
        h += kPopoverRowH;

        // The same data layer the Wi-Fi window uses, so the two always agree
        // on the interface, the networks around it and which of them are
        // saved.  This is what makes the panel able to switch networks: the
        // readings and the join go through one implementation.
        wifi::Wifi wifi;
        wifi::Status status;
        wifi.ReadStatus(status);
        AddPopoverText(this, pPanel,
                       status.ssid.empty() ? U8String("未连接") : U8String(status.ssid.c_str()),
                       status.ssid.empty() ? g_pal.textHint : g_pal.textBody,
                       "system_13");
        h += kPopoverRowH;

        if (wifi.IsExternal()) {
            const std::string address = status.ipAddress.empty()
                ? std::string("未连接") : status.ipAddress;
            AddPopoverText(this, pPanel,
                           U8String(("Wifibox 热点地址：" + address).c_str()),
                           g_pal.textBody, "system_13");
            h += kPopoverRowH;
        }

        std::vector<wifi::Network> networks;
        std::string scanError;
        // Do not block the whole shell waiting for a fresh scan: the Wifibox
        // wpa_supplicant event is not delivered through its socket proxy and
        // Scan() would wait the full 8 s timeout.  Read the cached results now;
        // the full Wi-Fi window's "重新扫描" still runs a fresh scan async.
        const bool scanned = wifi.Scan(networks, scanError, false);
        AddPopoverSection(this, pPanel, "网络");
        h += 1 + 8 + 4 + 20;   // the divider and its margins, then the heading

        if (!scanned) {
            AddPopoverText(this, pPanel, U8String(scanError.c_str()), g_pal.textHint,
                           "system_13");
            h += kPopoverRowH;
        } else if (networks.empty()) {
            AddPopoverText(this, pPanel, "没有扫描到网络", g_pal.textHint,
                           "system_13");
            h += kPopoverRowH;
        }

        const size_t kMaxRows = 8;
        for (size_t i = 0; i < networks.size() && i < kMaxRows; ++i) {
            const wifi::Network& network = networks[i];
            const bool current = !status.ssid.empty() && network.ssid == status.ssid;

            // Without the control socket nothing can be changed from here
            // either, so the list stays plain text with the reason below.
            if (!status.haveControl) {
                AddPopoverText(this, pPanel, U8String(network.ssid.c_str()),
                               current ? g_pal.textBody : g_pal.textHint,
                               "system_13");
                h += kPopoverRowH;
                continue;
            }

            // A click is all a switch takes for anything that needs no
            // password: open networks, and saved ones whose key is already
            // stored.  A new secured network is handed to the Wi-Fi window,
            // because a password needs the keyboard and this panel is part of
            // the shell, which the compositor never gives one.
            auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
            ui::ButtonHBox* pRow = pRowOwner.get();
            pRow->SetAttribute("height", "30");
            pRow->SetAttribute("width", "stretch");
            pRow->SetAttribute("padding", "8,0,8,0");
            pRow->SetAttribute("cursor_type", "hand");
            pRow->SetStateColor(ui::kControlStateNormal,
                                current ? g_pal.barHot : g_pal.transparent);
            pRow->SetStateColor(ui::kControlStateHot, g_pal.menuItemHot);
            SetRadius(pRow, 7, true);
            pPanel->AddOwnedItem(std::move(pRowOwner));
            h += 30;

            auto pNameOwner = std::make_unique<ui::Label>(this);
            ui::Label* pName = pNameOwner.get();
            pName->SetText(U8String(network.ssid.c_str()));
            pName->SetAttribute("font", "system_13");
            pName->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
            pName->SetAttribute("text_align", "left,vcenter");
            pName->SetAttribute("width", "stretch");
            pName->SetMouseEnabled(false);
            pRow->AddOwnedItem(std::move(pNameOwner));

            auto pStateOwner = std::make_unique<ui::Label>(this);
            ui::Label* pState = pStateOwner.get();
            pState->SetText(current ? "已连接"
                                    : (network.saved
                                           ? "已保存"
                                           : (network.secured ? "需密码" : "")));
            pState->SetAttribute("font", "system_12");
            pState->SetStateTextColor(ui::kControlStateNormal,
                                      current ? g_pal.accent : g_pal.textHint);
            pState->SetAttribute("text_align", "right,vcenter");
            pState->SetAttribute("width", "60");
            pState->SetMouseEnabled(false);
            pRow->AddOwnedItem(std::move(pStateOwner));

            const std::string ssid = network.ssid;
            const bool saved = network.saved;
            const bool secured = network.secured;
            pRow->AttachClick([this, ssid, saved, secured, current](const ui::EventArgs&) {
                if (current) {
                    HideMenuPanel();
                    return true;
                }
                if (saved || !secured) {
                    // No keyboard needed: the stored key (or none at all)
                    // joins the network, and the menu bar shows the new one
                    // on its next status tick.  The association lands a
                    // second or two after select_network, so ask for a
                    // close watch: the glyph then follows the link as it
                    // comes up instead of a whole sample interval later.
                    HideMenuPanel();
                    wifi::Wifi wifi;
                    std::string error;
                    if (wifi.Connect(ssid, std::string(), secured, error)) {
                        m_wifiWatch = 24;   // 6 s at the 250 ms clock tick
                    }
                    return true;
                }
                // The password has to be typed where the keyboard goes, and
                // the window opens with this network already picked.
                const std::string command = std::string("\"") + POLLUX_BIN +
                                            "/polluxdesk_wifi\" " + ShellQuote(ssid);
                LaunchApp(command.c_str());
                return true;
            });
        }

        AddPopoverSection(this, pPanel, "");
        h += 1 + 8 + 4 + 20;
        // The keyboard, not privilege, is what this panel lacks: the shell is
        // the bottom-most surface and the compositor never focuses it, so a
        // password can only be typed into a window of its own.
        AddPopoverText(this, pPanel,
                       status.haveControl
                           ? "需密码的网络会打开 Wi-Fi 窗口输入"
                           : "只读：无法在此更改网络，原因见 Wi-Fi 窗口",
                       g_pal.textHint, "system_12");
        h += kPopoverRowH;

        auto pOpenOwner = std::make_unique<ui::Button>(this);
        ui::Button* pOpen = pOpenOwner.get();
        pOpen->SetText("打开 Wi-Fi 设置…");
        pOpen->SetAttribute("font", "system_13");
        pOpen->SetAttribute("width", "stretch");
        pOpen->SetAttribute("height", "30");
        pOpen->SetAttribute("margin", "0,10,0,0");
        pOpen->SetAttribute("cursor_type", "hand");
        pOpen->SetStateColor(ui::kControlStateNormal, g_pal.accent);
        pOpen->SetStateColor(ui::kControlStateHot, g_pal.accent);
        pOpen->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        SetRadius(pOpen, 7, true);
        pOpen->AttachClick([this](const ui::EventArgs&) {
            HideMenuPanel();
            LaunchApp("\"" POLLUX_BIN "/polluxdesk_wifi\"");
            return true;
        });
        pPanel->AddOwnedItem(std::move(pOpenOwner));
        h += 40;
        return h;
    });
}

void PolluxOSForm::ShowBatteryPanel(int x, int y)
{
    ShowPopover(x, y, kPopoverWidth, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "电源", g_pal.textDark, "system_15");
        h += kPopoverRowH;

        const pollux::BatteryStatus battery = pollux::ReadBatteryStatus();
        if (!battery.present) {
            AddPopoverText(this, pPanel, "这台机器没有电池", g_pal.textHint,
                           "system_13");
            h += kPopoverRowH;
        } else {
            AddPopoverText(this, pPanel,
                           U8String(std::to_string(battery.life).c_str()) + "%",
                           g_pal.textDark, "system_20");
            h += kPopoverRowH + 6;

            if (battery.timeMinutes > 0) {
                AddPopoverText(this, pPanel,
                               U8String(battery.acOnline ? "充满还需 " : "剩余 ") +
                                   U8String(pollux::FormatBatteryMinutes(
                                       battery.timeMinutes).c_str()),
                               g_pal.textBody, "system_13");
                h += kPopoverRowH;
            }

            std::string state;
            if (battery.acOnline) {
                if (battery.Charging()) {
                    state = "已接通电源，正在充电";
                } else if (battery.life >= 99) {
                    state = "已接通电源，已充满";
                } else {
                    state = "已接通电源";
                }
            } else {
                state = "使用电池供电";
            }
            AddPopoverText(this, pPanel, U8String(state.c_str()),
                           g_pal.textHint, "system_13");
            h += kPopoverRowH;

            const pollux::BatteryHealth health = pollux::ReadBatteryHealth();
            if (health.valid) {
                std::string detail = "健康度 " + std::to_string(health.Percent()) + "%";
                if (health.cycles >= 0) {
                    detail += " · 循环 " + std::to_string(health.cycles) + " 次";
                }
                AddPopoverText(this, pPanel, U8String(detail.c_str()),
                               g_pal.textHint, "system_12");
                h += kPopoverRowH;
            }
        }

        auto pOpenOwner = std::make_unique<ui::Button>(this);
        ui::Button* pOpen = pOpenOwner.get();
        pOpen->SetText(U8String(pollux::T("电源设置…")));
        pOpen->SetAttribute("font", "system_13");
        pOpen->SetAttribute("width", "stretch");
        pOpen->SetAttribute("height", "30");
        pOpen->SetAttribute("margin", "0,8,0,0");
        pOpen->SetAttribute("text_align", "hcenter,vcenter");
        pOpen->SetAttribute("cursor_type", "hand");
        pOpen->SetStateColor(ui::kControlStateNormal, g_pal.accent);
        pOpen->SetStateColor(ui::kControlStateHot, g_pal.accent);
        pOpen->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        SetRadius(pOpen, 7, true);
        pOpen->AttachClick([this](const ui::EventArgs&) {
            HideMenuPanel();
            LaunchApp("\"" POLLUX_BIN "/polluxdesk_settings\" battery");
            return true;
        });
        pPanel->AddOwnedItem(std::move(pOpenOwner));
        return h + 40;
    });
}

// ---------------------------------------------------------------------------
// Notification Centre / calendar
// ---------------------------------------------------------------------------
namespace {

int DaysInMonth(int year, int month)
{
    static const int kDays[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (month == 2) {
        const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        return leap ? 29 : 28;
    }
    return kDays[month - 1];
}

// The month being drawn, normalised out of `monthOffset` months relative to
// today. Sunday-first weekday index and length are returned with it.
struct MonthContext
{
    int year = 0;
    int month = 0;      // 1-12
    int lead = 0;       // weekday of the 1st, 0 = Sunday
    int days = 0;
};

MonthContext ContextForOffset(int monthOffset)
{
    time_t now = std::time(nullptr);
    struct tm today;
    ::localtime_r(&now, &today);

    MonthContext ctx;
    ctx.year = today.tm_year + 1900;
    ctx.month = today.tm_mon + 1 + monthOffset;
    while (ctx.month > 12) {
        ctx.month -= 12;
        ++ctx.year;
    }
    while (ctx.month < 1) {
        ctx.month += 12;
        --ctx.year;
    }

    struct tm first;
    std::memset(&first, 0, sizeof(first));
    first.tm_year = ctx.year - 1900;
    first.tm_mon = ctx.month - 1;
    first.tm_mday = 1;
    first.tm_isdst = -1;
    ::mktime(&first);          // normalises tm_wday for this locale/timezone
    ctx.lead = first.tm_wday;
    ctx.days = DaysInMonth(ctx.year, ctx.month);
    return ctx;
}

} // namespace

void PolluxOSForm::ShowClockPanel(int x, int y)
{
    // Opening from the clock always starts at today's month, with today
    // selected -- the month arrows and day clicks change it from there.
    time_t now = std::time(nullptr);
    struct tm local;
    ::localtime_r(&now, &local);
    m_calendarMonthOffset = 0;
    m_calendarSelYear = local.tm_year + 1900;
    m_calendarSelMonth = local.tm_mon + 1;
    m_calendarSelDay = local.tm_mday;
    m_pCalendarHeading = nullptr;
    m_pCalendarMonth = nullptr;
    m_calendarDays.clear();

    ShowPopover(x, y, 330, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;

        auto pHeaderOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pHeader = pHeaderOwner.get();
        pHeader->SetAttribute("width", "stretch");
        pHeader->SetAttribute("height", "30");
        auto pTitleOwner = std::make_unique<ui::Label>(this);
        ui::Label* pTitle = pTitleOwner.get();
        pTitle->SetAttribute("font", "system_20");
        pTitle->SetStateTextColor(ui::kControlStateNormal, g_pal.textDark);
        pTitle->SetAttribute("text_align", "left,vcenter");
        pTitle->SetAttribute("width", "stretch");
        pTitle->SetMouseEnabled(false);
        pHeader->AddOwnedItem(std::move(pTitleOwner));
        m_pCalendarHeading = pTitle;
        pPanel->AddOwnedItem(std::move(pHeaderOwner));
        h += 34;

        // Month switcher: arrows and a "今天" escape hatch, as in the real
        // Notification Centre calendar.
        auto pNavOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pNav = pNavOwner.get();
        pNav->SetAttribute("width", "stretch");
        pNav->SetAttribute("height", "30");
        auto MakeNavButton = [this](const U8String& text, int width) {
            auto pButtonOwner = std::make_unique<ui::Button>(this);
            ui::Button* pButton = pButtonOwner.get();
            pButton->SetText(text);
            pButton->SetAttribute("font", "system_14");
            pButton->SetAttribute("text_align", "hcenter,vcenter");
            pButton->SetAttribute("width", Num(width));
            pButton->SetAttribute("height", "28");
            pButton->SetAttribute("margin", "0,0,4,0");
            pButton->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
            pButton->SetStateColor(ui::kControlStateHot, g_pal.chipHot);
            pButton->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
            pButton->SetAttribute("cursor_type", "hand");
            SetRadius(pButton, 6, true);
            return pButtonOwner;
        };
        auto pPrevOwner = MakeNavButton("<", 30);
        ui::Button* pPrev = pPrevOwner.get();
        pPrev->AttachClick([this](const ui::EventArgs&) {
            StepCalendarMonth(-1);
            return true;
        });
        pNav->AddOwnedItem(std::move(pPrevOwner));

        auto m_pCalendarMonthOwner = std::make_unique<ui::Label>(this);
        m_pCalendarMonth = m_pCalendarMonthOwner.get();
        m_pCalendarMonth->SetAttribute("font", "system_13");
        m_pCalendarMonth->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
        m_pCalendarMonth->SetAttribute("text_align", "hcenter,vcenter");
        m_pCalendarMonth->SetAttribute("width", "stretch");
        m_pCalendarMonth->SetMouseEnabled(false);
        pNav->AddOwnedItem(std::move(m_pCalendarMonthOwner));

        auto pNextOwner = MakeNavButton(">", 30);
        ui::Button* pNext = pNextOwner.get();
        pNext->AttachClick([this](const ui::EventArgs&) {
            StepCalendarMonth(1);
            return true;
        });
        pNav->AddOwnedItem(std::move(pNextOwner));

        auto pTodayOwner = MakeNavButton("今天", 48);
        ui::Button* pToday = pTodayOwner.get();
        pToday->SetAttribute("margin", "0,0,0,0");
        pToday->SetAttribute("font", "system_12");
        pToday->AttachClick([this](const ui::EventArgs&) {
            time_t now = std::time(nullptr);
            struct tm local;
            ::localtime_r(&now, &local);
            m_calendarMonthOffset = 0;
            m_calendarSelYear = local.tm_year + 1900;
            m_calendarSelMonth = local.tm_mon + 1;
            m_calendarSelDay = local.tm_mday;
            UpdateCalendarGrid();
            return true;
        });
        pNav->AddOwnedItem(std::move(pTodayOwner));
        pPanel->AddOwnedItem(std::move(pNavOwner));
        h += 30;

        auto pWeekdaysOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pWeekdays = pWeekdaysOwner.get();
        pWeekdays->SetAttribute("width", "stretch");
        pWeekdays->SetAttribute("height", "22");
        pWeekdays->SetAttribute("margin", "0,2,0,2");
        for (int i = 0; i < 7; ++i) {
            auto pNameOwner = std::make_unique<ui::Label>(this);
            ui::Label* pName = pNameOwner.get();
            pName->SetText(U8String(pollux::WeekdayNarrow(i)));
            pName->SetAttribute("font", "system_12");
            pName->SetStateTextColor(ui::kControlStateNormal, g_pal.textHint);
            pName->SetAttribute("text_align", "hcenter,vcenter");
            pName->SetAttribute("width", "40");
            pName->SetAttribute("height", "20");
            pName->SetAttribute("margin", "2,0,2,0");
            pName->SetMouseEnabled(false);
            pWeekdays->AddOwnedItem(std::move(pNameOwner));
        }
        pPanel->AddOwnedItem(std::move(pWeekdaysOwner));
        h += 22;

        for (int row = 0; row < 6; ++row) {
            auto pRowOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* pRow = pRowOwner.get();
            pRow->SetAttribute("width", "stretch");
            pRow->SetAttribute("height", "32");
            for (int col = 0; col < 7; ++col) {
                auto pDayOwner = std::make_unique<ui::Button>(this);
                ui::Button* pDay = pDayOwner.get();
                pDay->SetAttribute("font", "system_13");
                pDay->SetAttribute("text_align", "hcenter,vcenter");
                pDay->SetAttribute("width", "40");
                pDay->SetAttribute("height", "30");
                pDay->SetAttribute("margin", "2,1,2,1");
                pDay->SetAttribute("cursor_type", "hand");
                pDay->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
                pDay->SetStateColor(ui::kControlStateHot, g_pal.chipHot);
                pDay->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
                pDay->SetStateTextColor(ui::kControlStateHot, g_pal.textDark);
                SetRadius(pDay, 8, true);
                const int slot = row * 7 + col;
                pDay->AttachClick([this, slot](const ui::EventArgs&) {
                    SelectCalendarSlot(slot);
                    return true;
                });
                pRow->AddOwnedItem(std::move(pDayOwner));
                m_calendarDays.push_back(pDay);
            }
            pPanel->AddOwnedItem(std::move(pRowOwner));
            h += 32;
        }

        AddPopoverSection(this, pPanel, "通知中心");
        h += 1 + 8 + 4 + 20;
        AddPopoverText(this, pPanel, "没有新通知", g_pal.textHint, "system_13");
        h += kPopoverRowH;

        // The calendar knows the date but has no way to correct it.  The
        // cheap-looking thing here is the honest one: hand the correction to
        // the settings panel, which owns the time service conversation.
        auto pTimeSettingsOwner = std::make_unique<ui::Button>(this);
        ui::Button* pTimeSettings = pTimeSettingsOwner.get();
        pTimeSettings->SetText("日期与时间…");
        pTimeSettings->SetAttribute("font", "system_13");
        pTimeSettings->SetAttribute("text_align", "hcenter,vcenter");
        pTimeSettings->SetAttribute("width", "stretch");
        pTimeSettings->SetAttribute("height", "26");
        pTimeSettings->SetAttribute("margin", "0,6,0,0");
        pTimeSettings->SetStateColor(ui::kControlStateNormal, g_pal.chipBg);
        pTimeSettings->SetStateColor(ui::kControlStateHot, g_pal.chipHot);
        pTimeSettings->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
        pTimeSettings->SetStateTextColor(ui::kControlStateHot, g_pal.textDark);
        pTimeSettings->SetAttribute("cursor_type", "hand");
        SetRadius(pTimeSettings, 6, true);
        pTimeSettings->AttachClick([this](const ui::EventArgs&) {
            HideMenuPanel();
            LaunchApp("\"" POLLUX_BIN "/polluxdesk_settings\" time");
            return true;
        });
        pPanel->AddOwnedItem(std::move(pTimeSettingsOwner));
        h += 32;

        UpdateCalendarGrid();
        return h;
    });
}

void PolluxOSForm::UpdateCalendarGrid()
{
    if (m_calendarDays.size() < 42) {
        return;
    }
    const MonthContext ctx = ContextForOffset(m_calendarMonthOffset);

    if (m_pCalendarMonth != nullptr) {
        m_pCalendarMonth->SetText(U8String(pollux::FormatMonthLine(ctx.year, ctx.month)));
    }

    time_t now = std::time(nullptr);
    struct tm today;
    ::localtime_r(&now, &today);
    const int todayYear = today.tm_year + 1900;
    const int todayMonth = today.tm_mon + 1;
    const int todayDay = today.tm_mday;

    for (int slot = 0; slot < 42; ++slot) {
        ui::Button* pDay = m_calendarDays[slot];
        const int day = slot - ctx.lead + 1;
        if (day < 1 || day > ctx.days) {
            pDay->SetText("");
            pDay->SetEnabled(false);
            pDay->SetStateColor(ui::kControlStateNormal, g_pal.transparent);
            pDay->SetStateColor(ui::kControlStateHot, g_pal.transparent);
            pDay->SetAttribute("cursor_type", "arrow");
            continue;
        }

        pDay->SetEnabled(true);
        pDay->SetText(Num(day));
        pDay->SetAttribute("cursor_type", "hand");

        const bool isToday = ctx.year == todayYear && ctx.month == todayMonth &&
                             day == todayDay;
        const bool isSelected = ctx.year == m_calendarSelYear &&
                                ctx.month == m_calendarSelMonth &&
                                day == m_calendarSelDay;
        // The selection is the accent-filled cell; today keeps accent text
        // when another day is selected, which is how the macOS widget reads.
        pDay->SetStateColor(ui::kControlStateNormal,
                            isSelected ? g_pal.accent : g_pal.transparent);
        pDay->SetStateColor(ui::kControlStateHot,
                            isSelected ? g_pal.accent : g_pal.chipHot);
        pDay->SetStateTextColor(ui::kControlStateNormal,
                                isSelected ? "#FFFFFFFF"
                                           : (isToday ? g_pal.accent : g_pal.textBody));
        pDay->SetStateTextColor(ui::kControlStateHot,
                                isSelected ? "#FFFFFFFF" : g_pal.textDark);
    }

    if (m_pCalendarHeading != nullptr) {
        struct tm selected;
        std::memset(&selected, 0, sizeof(selected));
        selected.tm_year = m_calendarSelYear - 1900;
        selected.tm_mon = m_calendarSelMonth - 1;
        selected.tm_mday = m_calendarSelDay;
        selected.tm_isdst = -1;
        ::mktime(&selected);
        m_pCalendarHeading->SetText(U8String(pollux::FormatDateLine(selected)));
    }
}

void PolluxOSForm::SelectCalendarSlot(int slot)
{
    const MonthContext ctx = ContextForOffset(m_calendarMonthOffset);
    const int day = slot - ctx.lead + 1;
    if (day < 1 || day > ctx.days) {
        return;
    }
    m_calendarSelYear = ctx.year;
    m_calendarSelMonth = ctx.month;
    m_calendarSelDay = day;
    UpdateCalendarGrid();
}

void PolluxOSForm::StepCalendarMonth(int delta)
{
    m_calendarMonthOffset += delta;
    const MonthContext ctx = ContextForOffset(m_calendarMonthOffset);
    m_calendarSelYear = ctx.year;
    m_calendarSelMonth = ctx.month;
    // Keep the day of month where the new month has it; otherwise land on its
    // last day (31 -> 30, 31 -> 28/29) rather than spilling into the next.
    if (m_calendarSelDay > ctx.days) {
        m_calendarSelDay = ctx.days;
    }
    UpdateCalendarGrid();
}

// ---------------------------------------------------------------------------
// Keyboard shortcuts / About
// ---------------------------------------------------------------------------
void PolluxOSForm::ShowShortcutsPanel(int x, int y)
{
    ShowPopover(x, y, 340, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "键盘快捷键", g_pal.textDark, "system_15");
        h += kPopoverRowH + 4;

        struct Shortcut { const char* keys; const char* action; };
        const Shortcut kShortcuts[] = {
            { "Alt+Tab",   "切换窗口 / 恢复最小化的窗口" },
            { "Alt+Space", "打开聚焦搜索" },
            { "F11",       "切换全屏" },
            { "Alt+F10",   "最大化 / 还原窗口" },
            { "Esc",       "关闭聚焦搜索、启动台和菜单" },
            { "右键",       "桌面菜单 / 程序坞菜单" },
        };

        for (const Shortcut& shortcut : kShortcuts) {
            auto pRowOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* pRow = pRowOwner.get();
            pRow->SetAttribute("width", "stretch");
            pRow->SetAttribute("height", "26");
            pRow->SetAttribute("child_align", "vcenter");

            auto pKeysOwner = std::make_unique<ui::Label>(this);
            ui::Label* pKeys = pKeysOwner.get();
            pKeys->SetText(U8String(shortcut.keys));
            pKeys->SetAttribute("font", "system_bold_12");
            pKeys->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
            pKeys->SetAttribute("text_align", "left,vcenter");
            pKeys->SetAttribute("width", "96");
            pKeys->SetMouseEnabled(false);
            pRow->AddOwnedItem(std::move(pKeysOwner));

            auto pActionOwner = std::make_unique<ui::Label>(this);
            ui::Label* pAction = pActionOwner.get();
            pAction->SetText(U8String(shortcut.action));
            pAction->SetAttribute("font", "system_12");
            pAction->SetStateTextColor(ui::kControlStateNormal, g_pal.textHint);
            pAction->SetAttribute("text_align", "left,vcenter");
            pAction->SetAttribute("width", "stretch");
            pAction->SetMouseEnabled(false);
            pRow->AddOwnedItem(std::move(pActionOwner));

            pPanel->AddOwnedItem(std::move(pRowOwner));
            h += 26;
        }
        return h;
    });
}

void PolluxOSForm::ShowAboutPanel(int x, int y)
{
    ShowPopover(x, y, 340, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;

        auto pHeaderOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pHeader = pHeaderOwner.get();
        pHeader->SetAttribute("width", "stretch");
        pHeader->SetAttribute("height", "46");
        pHeader->SetAttribute("child_align", "vcenter");

        // A small accent square stands in for the Apple logo.
        auto pMarkOwner = std::make_unique<ui::Control>(this);
        ui::Control* pMark = pMarkOwner.get();
        pMark->SetAttribute("width", "38");
        pMark->SetAttribute("height", "38");
        pMark->SetAttribute("margin", "0,0,12,0");
        pMark->SetBkColor(g_pal.accent);
        pMark->SetMouseEnabled(false);
        SetRadius(pMark, 9, false);
        pHeader->AddOwnedItem(std::move(pMarkOwner));

        auto pNamesOwner = std::make_unique<ui::VBox>(this);
        ui::VBox* pNames = pNamesOwner.get();
        pNames->SetAttribute("width", "stretch");
        pNames->SetAttribute("height", "46");
        pNames->SetAttribute("child_align", "vcenter");
        auto pNameOwner = std::make_unique<ui::Label>(this);
        ui::Label* pName = pNameOwner.get();
        pName->SetText("PolluxOS");
        pName->SetAttribute("font", "system_bold_18");
        pName->SetStateTextColor(ui::kControlStateNormal, g_pal.textDark);
        pName->SetAttribute("width", "stretch");
        pName->SetMouseEnabled(false);
        pNames->AddOwnedItem(std::move(pNameOwner));

        const std::string kernel = pollux::Trim(pollux::Run("uname -r 2>/dev/null"));
        auto pVersionOwner = std::make_unique<ui::Label>(this);
        ui::Label* pVersion = pVersionOwner.get();
        pVersion->SetText(U8String("FreeBSD ") + U8String(kernel.c_str()));
        pVersion->SetAttribute("font", "system_12");
        pVersion->SetStateTextColor(ui::kControlStateNormal, g_pal.textHint);
        pVersion->SetAttribute("width", "stretch");
        pVersion->SetMouseEnabled(false);
        pNames->AddOwnedItem(std::move(pVersionOwner));
        pHeader->AddOwnedItem(std::move(pNamesOwner));
        pPanel->AddOwnedItem(std::move(pHeaderOwner));
        h += 50;

        AddPopoverSection(this, pPanel, "硬件");
        h += 1 + 8 + 4 + 20;

        const std::string model =
            pollux::Trim(pollux::Run("sysctl -n hw.model 2>/dev/null"));
        AddPopoverText(this, pPanel,
                       model.empty() ? U8String("未知机型") : U8String(model.c_str()),
                       g_pal.textBody, "system_13");
        h += kPopoverRowH;

        const std::string physmem =
            pollux::Trim(pollux::Run("sysctl -n hw.physmem 2>/dev/null"));
        if (!physmem.empty()) {
            const unsigned long long bytes = std::strtoull(physmem.c_str(), nullptr, 10);
            char memory[64];
            std::snprintf(memory, sizeof(memory), "内存  %.1f GB",
                          static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
            AddPopoverText(this, pPanel, U8String(memory), g_pal.textHint,
                           "system_12");
            h += kPopoverRowH;
        }

        AddPopoverText(this, pPanel, "dui + wlroots · 原生 Wayland",
                       g_pal.textHint, "system_12");
        h += kPopoverRowH;
        return h;
    });
}

// ---------------------------------------------------------------------------
// Notifications, screenshots, trash
// ---------------------------------------------------------------------------
void PolluxOSForm::ShowToast(const std::string& text,
                             const std::string& actionLabel,
                             const std::string& actionCmd)
{
    ui::UiRect client;
    GetClientRect(client);
    const int width = 320;
    int x = client.right - width - 12;
    if (x < 8) {
        x = 8;
    }

    m_toastTicks = 20;   // about five seconds, macOS notification style
    ShowPopover(x, 42, width,
                [this, text, actionLabel, actionCmd](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "通知", g_pal.textHint, "system_12");
        h += 18;
        AddPopoverText(this, pPanel, U8String(text.c_str()), g_pal.textDark,
                       "system_13");
        h += kPopoverRowH;

        if (!actionLabel.empty()) {
            auto pActionOwner = std::make_unique<ui::Button>(this);
            ui::Button* pAction = pActionOwner.get();
            pAction->SetText(U8String(pollux::T(actionLabel.c_str())));
            pAction->SetAttribute("font", "system_13");
            pAction->SetAttribute("width", "stretch");
            pAction->SetAttribute("height", "30");
            pAction->SetAttribute("margin", "0,8,0,0");
            pAction->SetAttribute("text_align", "hcenter,vcenter");
            pAction->SetAttribute("cursor_type", "hand");
            pAction->SetStateColor(ui::kControlStateNormal, g_pal.accent);
            pAction->SetStateColor(ui::kControlStateHot, g_pal.accent);
            pAction->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
            pAction->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
            SetRadius(pAction, 7, true);
            pAction->AttachClick([this, actionCmd](const ui::EventArgs&) {
                HideMenuPanel();
                if (!actionCmd.empty()) {
                    // "--..." is a shell-implemented action (battery settings,
                    // immediate sleep, ...), not a program to launch.
                    if (actionCmd.size() > 2 &&
                        actionCmd.compare(0, 2, "--") == 0) {
                        RunMenuCommand(actionCmd.c_str());
                    } else {
                        LaunchApp(actionCmd.c_str());
                    }
                }
                return true;
            });
            pPanel->AddOwnedItem(std::move(pActionOwner));
            h += 38;
        }
        return h;
    });
}

void PolluxOSForm::QueueToast(const std::string& text,
                              const std::string& actionLabel,
                              const std::string& actionCmd)
{
    m_toastText = text;
    m_toastActionLabel = actionLabel;
    m_toastActionCmd = actionCmd;
    m_pendingPanel = PendingPanel::Toast;
}

void PolluxOSForm::TakeScreenshot(bool region)
{
    const char* home = std::getenv("HOME");
    if (home == nullptr) {
        return;
    }
    if (pollux::Trim(pollux::Run("command -v grim 2>/dev/null")).empty()) {
        QueueToast("未安装 grim，无法截屏", "", "");
        return;
    }

    const std::string dir = std::string(home) + "/Desktop";
    pollux::MkdirP(dir);

    time_t now = std::time(nullptr);
    struct tm local;
    ::localtime_r(&now, &local);
    char stamp[64];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H.%M.%S", &local);

    // Single quotes: the generated name has spaces but no quote of its own,
    // and a name the shell cannot reopen would be the one bug nobody notices
    // until they try it.
    const std::string path = dir + "/截屏 " + stamp + ".png";
    const std::string command = region
        ? "grim -g \"$(slurp)\" '" + path + "'"
        : "grim '" + path + "'";
    LaunchApp(command.c_str());
    QueueToast(region ? "区域截屏已保存到桌面" : "截屏已保存到桌面",
               "打开文件夹",
               std::string("mkdir -p \"$HOME/Desktop\"; exec \"") + POLLUX_BIN +
                   "/polluxdesk_files\" \"$HOME/Desktop\"");
}

void PolluxOSForm::ShowTrashMenu(int x, int y)
{
    // The command strings have to outlive this call: MenuItem carries a raw
    // pointer and the click handler runs after the menu has been built.
    static char s_open[512];
    std::snprintf(s_open, sizeof(s_open),
                  "mkdir -p \"$HOME/.Trash\"; exec \"%s/polluxdesk_files\" \"$HOME/.Trash\"",
                  POLLUX_BIN);

    static MenuItem items[3];
    items[0] = { "打开废纸篓", s_open, false, true };
    items[1] = { nullptr, nullptr, true, false };
    items[2] = { "清空废纸篓…", "--empty-trash", false, true };

    m_trashX = x;
    m_trashY = y;
    HideMenuPanel();
    ShowMenuPanel(items, 3, x, y);
}

void PolluxOSForm::ShowEmptyTrashPanel(int x, int y)
{
    ShowPopover(x, y, 330, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "清空废纸篓？", g_pal.textDark, "system_16");
        h += kPopoverRowH + 2;
        AddPopoverText(this, pPanel, "废纸篓中的项目将被永久删除，此操作无法撤销。",
                       g_pal.textHint, "system_12");
        h += kPopoverRowH + 4;

        auto pRowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pRow = pRowOwner.get();
        pRow->SetAttribute("width", "stretch");
        pRow->SetAttribute("height", "32");

        auto pCancelOwner = std::make_unique<ui::Button>(this);
        ui::Button* pCancel = pCancelOwner.get();
        pCancel->SetText("取消");
        pCancel->SetAttribute("font", "system_13");
        pCancel->SetAttribute("width", "stretch");
        pCancel->SetAttribute("height", "30");
        pCancel->SetAttribute("margin", "0,0,8,0");
        pCancel->SetAttribute("cursor_type", "hand");
        pCancel->SetStateColor(ui::kControlStateNormal, g_pal.chipBg);
        pCancel->SetStateColor(ui::kControlStateHot, g_pal.chipHot);
        pCancel->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
        SetRadius(pCancel, 7, true);
        pCancel->AttachClick([this](const ui::EventArgs&) {
            HideMenuPanel();
            return true;
        });
        pRow->AddOwnedItem(std::move(pCancelOwner));

        auto pEmptyOwner = std::make_unique<ui::Button>(this);
        ui::Button* pEmpty = pEmptyOwner.get();
        pEmpty->SetText("清空废纸篓");
        pEmpty->SetAttribute("font", "system_13");
        pEmpty->SetAttribute("width", "stretch");
        pEmpty->SetAttribute("height", "30");
        pEmpty->SetAttribute("cursor_type", "hand");
        pEmpty->SetStateColor(ui::kControlStateNormal, g_pal.danger);
        pEmpty->SetStateColor(ui::kControlStateHot, g_pal.danger);
        pEmpty->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        pEmpty->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
        SetRadius(pEmpty, 7, true);
        pEmpty->AttachClick([this](const ui::EventArgs&) {
            HideMenuPanel();
            pollux::Run("find \"$HOME/.Trash\" -mindepth 1 -delete 2>/dev/null || true");
            QueueToast("废纸篓已清空", "", "");
            return true;
        });
        pRow->AddOwnedItem(std::move(pEmptyOwner));

        pPanel->AddOwnedItem(std::move(pRowOwner));
        h += 40;
        return h;
    });
}

void PolluxOSForm::RunMenuCommand(const char* cmd)
{
    if (cmd == nullptr || cmd[0] == '\0') {
        return;
    }
    if (std::strcmp(cmd, "--about") == 0) {
        m_pendingPanel = PendingPanel::About;
        return;
    }
    if (std::strcmp(cmd, "--shortcuts") == 0) {
        m_pendingPanel = PendingPanel::Shortcuts;
        return;
    }
    if (std::strcmp(cmd, "--empty-trash") == 0) {
        m_pendingPanel = PendingPanel::TrashConfirm;
        return;
    }
    if (std::strcmp(cmd, "--screenshot-full") == 0) {
        TakeScreenshot(false);
        return;
    }
    if (std::strcmp(cmd, "--screenshot-region") == 0) {
        TakeScreenshot(true);
        return;
    }
    if (std::strcmp(cmd, "--spotlight") == 0) {
        LaunchApp("\"" POLLUX_BIN "/polluxdesk_spotlight\"");
        return;
    }
    if (std::strcmp(cmd, "--battery-settings") == 0) {
        LaunchApp("\"" POLLUX_BIN "/polluxdesk_settings\" battery");
        return;
    }
    if (std::strcmp(cmd, "--power-now") == 0) {
        // The toast button is an explicit request, so it bypasses the
        // "already acted" latch and sends the configured action again.
        m_batteryCriticalTicks = 0;
        m_batteryActed = false;
        PerformBatteryAction();
        return;
    }
    LaunchApp(cmd);
}


void PolluxOSForm::ShowControlCentre(int x, int y)
{
    ShowPopover(x, y, kPopoverWidth, [this](ui::VBox* pPanel) -> int {
        int h = kPopoverPad * 2;
        AddPopoverText(this, pPanel, "控制中心", g_pal.textDark, "system_15");
        h += kPopoverRowH;

        // --- appearance ---------------------------------------------------
        AddPopoverSection(this, pPanel, "外观");
        h += 1 + 8 + 4 + 20;
        {
            auto pRowOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* pRow = pRowOwner.get();
            pRow->SetAttribute("width", "stretch");
            pRow->SetAttribute("height", "28");
            const char* kLabels[] = { "浅色", "深色", "自动" };
            const char* kValues[] = { "light", "dark", "auto" };
            for (int i = 0; i < 3; ++i) {
                auto pChoiceOwner = std::make_unique<ui::Button>(this);
                ui::Button* pChoice = pChoiceOwner.get();
                pChoice->SetText(U8String(kLabels[i]));
                pChoice->SetAttribute("font", "system_13");
                pChoice->SetAttribute("width", "stretch");
                pChoice->SetAttribute("height", "28");
                pChoice->SetAttribute("margin", "0,0,6,0");
                pChoice->SetAttribute("cursor_type", "hand");
                const bool active = m_settings.appearance == kValues[i];
                pChoice->SetStateColor(ui::kControlStateNormal,
                                       active ? g_pal.accent : g_pal.chipBg);
                pChoice->SetStateColor(ui::kControlStateHot, g_pal.chipHot);
                pChoice->SetStateTextColor(ui::kControlStateNormal,
                                           active ? "#FFFFFFFF" : g_pal.textBody);
                SetRadius(pChoice, 6, true);
                const std::string value = kValues[i];
                pChoice->AttachClick([this, value](const ui::EventArgs&) {
                    pollux::SaveKey(pollux::kKeyAppearance, value);
                    HideMenuPanel();
                    return true;
                });
                pRow->AddOwnedItem(std::move(pChoiceOwner));
            }
            pPanel->AddOwnedItem(std::move(pRowOwner));
            h += 26;
        }

        // --- wallpaper ----------------------------------------------------
        AddPopoverSection(this, pPanel, "壁纸");
        h += 1 + 8 + 4 + 20;
        {
            struct Wallpaper { const char* name; const char* colour; };
            const Wallpaper kWallpapers[] = {
                { "blue",   "#44A8F7" }, { "purple", "#7A5AC8" },
                { "dark",   "#1F2233" }, { "green",  "#35A87A" },
            };
            auto pRowOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* pRow = pRowOwner.get();
            pRow->SetAttribute("width", "stretch");
            pRow->SetAttribute("height", "24");
            for (const Wallpaper& w : kWallpapers) {
                auto pSwatchOwner = MakeSwatch(this, w.colour,
                                                 m_settings.wallpaper == w.name);
                const std::string name = w.name;
                ui::Button* pSwatch = pSwatchOwner.get();
                pSwatch->AttachClick([this, name](const ui::EventArgs&) {
                    pollux::SaveKey(pollux::kKeyWallpaper, name);
                    // The compositor paints the wallpaper, so it has to be told.
                    pollux::NotifyCompositor();
                    HideMenuPanel();
                    return true;
                });
                pRow->AddOwnedItem(std::move(pSwatchOwner));
            }
            pPanel->AddOwnedItem(std::move(pRowOwner));
            h += 24;
        }

        // --- sound --------------------------------------------------------
        AddPopoverSection(this, pPanel, "声音");
        h += 1 + 8 + 4 + 20;
        {
            int percent = ReadVolumePercent();
            if (percent < 0) {
                AddPopoverText(this, pPanel, "没有可用的混音器", g_pal.textHint,
                               "system_13");
            } else {
                auto pSliderOwner = MakeVolumeSlider(this, percent);
                ui::Slider* pSlider = pSliderOwner.get();
                pSlider->AttachValueChanged([](const ui::EventArgs& args) {
                    int value = static_cast<int>(args.wParam);
                    if (value < 0) value = 0;
                    if (value > 100) value = 100;
                    pollux::Run(("mixer vol=" + std::to_string(value) + "%").c_str());
                    return true;
                });
                pPanel->AddOwnedItem(std::move(pSliderOwner));
            }
            h += 26;
        }

        // --- quick actions -------------------------------------------------
        AddPopoverSection(this, pPanel, "快捷操作");
        h += 1 + 8 + 4 + 20;
        {
            auto MakeAction = [this](const U8String& text) {
                auto pButtonOwner = std::make_unique<ui::Button>(this);
                ui::Button* pButton = pButtonOwner.get();
                pButton->SetText(text);
                pButton->SetAttribute("font", "system_13");
                pButton->SetAttribute("width", "stretch");
                pButton->SetAttribute("height", "30");
                pButton->SetAttribute("cursor_type", "hand");
                pButton->SetStateColor(ui::kControlStateNormal, g_pal.chipBg);
                pButton->SetStateColor(ui::kControlStateHot, g_pal.chipHot);
                pButton->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
                SetRadius(pButton, 7, true);
                return pButtonOwner;
            };
            auto pRowOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* pRow = pRowOwner.get();
            pRow->SetAttribute("width", "stretch");
            pRow->SetAttribute("height", "30");

            auto pScreenshotOwner = MakeAction("截屏");
            ui::Button* pScreenshot = pScreenshotOwner.get();
            pScreenshot->SetAttribute("margin", "0,0,6,0");
            pScreenshot->AttachClick([this](const ui::EventArgs&) {
                HideMenuPanel();
                TakeScreenshot(false);
                return true;
            });
            pRow->AddOwnedItem(std::move(pScreenshotOwner));

            auto pSpotlightOwner = MakeAction("聚焦搜索");
            ui::Button* pSpotlight = pSpotlightOwner.get();
            pSpotlight->AttachClick([this](const ui::EventArgs&) {
                HideMenuPanel();
                LaunchApp("\"" POLLUX_BIN "/polluxdesk_spotlight\"");
                return true;
            });
            pRow->AddOwnedItem(std::move(pSpotlightOwner));

            pPanel->AddOwnedItem(std::move(pRowOwner));
            h += 34;
        }

        // --- status -------------------------------------------------------
        AddPopoverSection(this, pPanel, "状态");
        h += 1 + 8 + 4 + 20;
        {
            const std::string ssid = CurrentSsid();
            AddPopoverText(this, pPanel,
                           U8String("Wi-Fi  ") +
                               (ssid.empty() ? U8String("未连接") : U8String(ssid.c_str())),
                           g_pal.textBody, "system_13");
            h += kPopoverRowH;

            const pollux::BatteryStatus battery = pollux::ReadBatteryStatus();
            AddPopoverText(this, pPanel,
                           U8String("电池  ") +
                               (battery.present
                                    ? U8String(std::to_string(battery.life).c_str()) + "%"
                                    : U8String("无")) +
                               (battery.present
                                    ? (battery.acOnline ? U8String("  已接通电源")
                                                        : U8String("  使用电池"))
                                    : U8String()),
                           g_pal.textBody, "system_13");
            h += kPopoverRowH;
        }

        // --- footer -------------------------------------------------------
        auto pOpenOwner = std::make_unique<ui::Button>(this);
        ui::Button* pOpen = pOpenOwner.get();
        pOpen->SetText("打开系统设置…");
        pOpen->SetAttribute("font", "system_13");
        pOpen->SetAttribute("width", "stretch");
        pOpen->SetAttribute("height", "30");
        pOpen->SetAttribute("margin", "0,10,0,0");
        pOpen->SetAttribute("cursor_type", "hand");
        pOpen->SetStateColor(ui::kControlStateNormal, g_pal.accent);
        pOpen->SetStateColor(ui::kControlStateHot, g_pal.accent);
        pOpen->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        SetRadius(pOpen, 7, true);
        pOpen->AttachClick([this](const ui::EventArgs&) {
            HideMenuPanel();
            LaunchApp("\"" POLLUX_BIN "/polluxdesk_settings\"");
            return true;
        });
        pPanel->AddOwnedItem(std::move(pOpenOwner));
        h += 40;
        return h;
    });
}

void PolluxOSForm::BuildDock(ui::VBox* pRoot)
{
    // Everything is derived from the configured icon size so the bar, the
    // tiles and their corners stay in proportion; the divisors are chosen so
    // the 36px default keeps the compact dock balanced.
    const int iconPx     = pollux::DockIconPx(m_settings);
    const int dotSize    = std::max(3, iconPx / 14);
    // The macOS dock occupies 63pt of a 900pt screen (7%): scaled 1.2x for this
    // 1x 1080p desktop that is 76px - a 64px plate (the default 52px icon plus
    // 6px above/below) and the 12px gap under it.
    const int barHeight  = iconPx + 12;
    const int barRadius  = barHeight * 3 / 10;
    const int iconGap    = 6;
    const int iconRadius = iconPx * 14 / 56;   // 9
    const int svgSize    = std::max(1, iconPx - 12); // 24, with 6px inset
    // A transparent strip above the glass plate gives the clicked icon room
    // to bounce without being clipped. The plate itself stays barHeight tall.
    const int bounceHeadroom = 16;
    const int rowHeight = barHeight + bounceHeadroom;

    // macOS-style translucent icon dock (no labels), centered across the
    // bottom of the screen.
    auto pDockRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pDockRow = pDockRowOwner.get();
    // The macOS dock floats above the screen edge; 12px keeps the 76px total.
    pDockRow->SetAttribute("height", Num(rowHeight));
    pDockRow->SetAttribute("width", "stretch");
    pDockRow->SetAttribute("child_align", "hcenter,vbottom");
    pDockRow->SetAttribute("margin", "0,0,0,12");
    pRoot->AddOwnedItem(std::move(pDockRowOwner));

    auto pDockOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pDock = pDockOwner.get();
    m_pDockBar = pDock;
    pDock->SetAttribute("height", Num(rowHeight));
    pDock->SetAttribute("width", "auto");
    pDock->SetAttribute("padding", "6,6,6,6");
    pDock->SetAttribute("child_align", "hcenter,vbottom");
    pDock->SetAttribute("valign", "bottom");
    // The compositor supplies the translucent glass plate behind this client
    // surface so its alpha stays clear over every wallpaper/application.
    pDock->SetBkColor(g_pal.transparent);
    pDock->SetBkColor2(g_pal.transparent);
    pDock->SetBorderColor(g_pal.transparent);
    pDock->SetAttribute("border_size", "0");
    SetRadius(pDock, barRadius, false);
    pDockRow->AddOwnedItem(std::move(pDockOwner));

    // A hairline between dock sections. macOS shows two of them -- one
    // between the everyday apps and the rest, one before the minimized
    // windows and the trash -- which is what gives the Dock its three groups.
    auto AddDockDivider = [this, pDock, iconPx, iconGap]() {
        auto pDividerOwner = std::make_unique<ui::Control>(this);
        ui::Control* pDivider = pDividerOwner.get();
        pDivider->SetAttribute("width", "1");
        pDivider->SetAttribute("height", Num(iconPx * 62 / 100));
        pDivider->SetAttribute("margin",
            ui::StringUtil::Printf("%d,0,%d,0", iconGap + 3, iconGap + 3));
        pDivider->SetAttribute("valign", "bottom");
        pDivider->SetBkColor(g_pal.dockSeparator);
        pDivider->SetMouseEnabled(false);
        pDock->AddOwnedItem(std::move(pDividerOwner));
    };

    m_dockItems.clear();
    m_dockDots.clear();
    m_dockDotAnchors.clear();
    int lastGroup = -1;
    const int kDockCount = static_cast<int>(sizeof(kDockApps) / sizeof(kDockApps[0]));
    for (int i = 0; i < kDockCount; ++i) {
        if (kDockApps[i].group != lastGroup) {
            if (lastGroup >= 0) {
                AddDockDivider();
            }
            lastGroup = kDockApps[i].group;
        }

        const int dockItemIndex = static_cast<int>(m_dockItems.size());
        // One icon tile per app; the label is a tooltip, macOS style.
        auto pIconOwner = std::make_unique<ui::Button>(this);
        ui::Button* pIcon = pIconOwner.get();
        pIcon->SetText(U8String(kDockApps[i].glyph));
        if (kDockApps[i].icon != nullptr) {
            pIcon->SetText("");
            pIcon->SetBkImage(U8String(
                pollux::TileIconImage(kDockApps[i].icon, svgSize, iconPx).c_str()));
        }
        pIcon->SetAttribute("font", "system_bold_22");
        pIcon->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        pIcon->SetAttribute("text_align", "hcenter,vcenter");
        pIcon->SetAttribute("height", Num(iconPx));
        pIcon->SetAttribute("width", Num(iconPx));
        // The wrapper handles the spacing; the tile centres itself in it,
        // since a VBox only centres children that carry their own halign.
        pIcon->SetAttribute("halign", "center");
        pIcon->SetBkColor(U8String(kDockApps[i].color));
        pIcon->SetBkColor2(U8String(kDockApps[i].color2));
        pIcon->SetBkColor2Direction("1");   // left -> right gradient
        SetRadius(pIcon, iconRadius, true);
        pIcon->SetBorderColor(ui::kControlStateNormal, U8String(kDockApps[i].color2));
        pIcon->SetBorderColor(ui::kControlStateHot, g_pal.accent);
        pIcon->SetAttribute("cursor_type", "hand");
        // The name above the tile comes from the dock's own pill, not from
        // dui's tooltip (see ShowDockTip).
        pIcon->AttachMouseEnter([this, pIcon, i](const ui::EventArgs& /*args*/) {
            ShowDockTip(pIcon, U8String(kDockApps[i].label));
            return true;
        });
        pIcon->AttachMouseLeave([this, pIcon](const ui::EventArgs& /*args*/) {
            HideDockTip(pIcon);
            return true;
        });
        pIcon->AttachClick([this, i, dockItemIndex](const ui::EventArgs& /*args*/) {
            HideMenuPanel();
            StartDockBounce(dockItemIndex);
            if (kDockApps[i].cmd[0] == '\0') {
                ShowLaunchPad();   // the 启动台 tile opens the app grid
            } else {
                LaunchApp(kDockApps[i].cmd);
            }
            return true;
        });
        // Right-click: what is running under this tile, and the way to end it.
        pIcon->AttachRClick([this, i](const ui::EventArgs& args) {
            std::string pids;
            std::string title;
            for (const WindowInfo& info : m_windows) {
                if (!ExeListHas(kDockApps[i].exe, info.exe) || info.pid <= 0) {
                    continue;
                }
                if (!pids.empty()) {
                    pids += ' ';
                }
                pids += std::to_string(info.pid);
                if (title.empty()) {
                    title = info.title;
                }
            }
            if (title.empty()) {
                title = kDockApps[i].label;
            }
            ShowDockMenu(title, pids, args.ptMouse.x, args.ptMouse.y);
            return true;
        });

        auto pItemOwner = std::make_unique<ui::VBox>(this);
        ui::VBox* pItem = pItemOwner.get();
        pItem->SetAttribute("width", Num(iconPx));
        pItem->SetAttribute("height", Num(iconPx));
        pItem->SetAttribute("margin", MarginH(iconGap));
        pItem->SetAttribute("valign", "bottom");

        pItem->AddOwnedItem(std::move(pIconOwner));
        pDock->AddOwnedItem(std::move(pItemOwner));

        // The indicator sits in the Dock's white lower inset, centered below
        // the tile rather than painted over the colored icon background.
        auto pDotOwner = std::make_unique<ui::Control>(this);
        ui::Control* pDot = pDotOwner.get();
        pDot->SetFloat(true);
        pDot->SetKeepFloatPos(true);
        pDot->SetAttribute("width", Num(dotSize));
        pDot->SetAttribute("height", Num(dotSize));
        pDot->SetBkColor(g_pal.transparent);
        pDot->SetMouseEnabled(false);
        SetRadius(pDot, dotSize / 2, false);
        pDock->AddOwnedItem(std::move(pDotOwner));
        m_dockDots.push_back(pDot);
        m_dockDotAnchors.push_back(pIcon);

        DockItem item;
        item.wrapper = pItem;
        item.anchor = pIcon;
        item.dot = pDot;
        // The Launchpad is not an app. Whether the app is already running is
        // re-checked when the click happens, because the dot can appear after
        // this dock was built.
        item.bounce = kDockApps[i].cmd[0] != '\0';
        item.exe = kDockApps[i].exe;
        m_dockItems.push_back(item);
    }

    // Programs running without a launcher of their own -- the Wi-Fi window and
    // Activity among them -- get a tile each, the way the Dock grows an icon
    // for an app that is open. A click brings that window forward; a
    // right-click offers to end it. The set is decided in UpdateRunningApps()
    // and the dock is rebuilt when it changes, so the tiles can be built here
    // at their final size like every other control in the bar.
    {
        int shown = 0;
        for (const WindowInfo& info : m_windows) {
            if (info.exe.empty() || HasPinnedTile(info.exe) ||
                    shown >= kRunningTileSlots) {
                continue;
            }
            ++shown;

            const int dockItemIndex = static_cast<int>(m_dockItems.size());
            const RunningIcon* look = nullptr;
            for (int i = 0; i < kRunningIconCount; ++i) {
                if (info.exe == kRunningIcons[i].exe) {
                    look = &kRunningIcons[i];
                    break;
                }
            }
            // The icon falls back to the application's own desktop entry, so a
            // program shows the same artwork in the Dock as on its launchpad
            // tile.  The embedded PolluxOS icons win for our own apps.
            U8String desktopIcon;
            if (look == nullptr) {
                // The app_id names the .desktop file for most toolkits; the
                // executable name is the fallback (and the only thing a raw
                // client such as an Electron wrapper gives us).
                desktopIcon = pollux::DesktopIconForAppId(info.appId);
                if (desktopIcon.empty()) {
                    desktopIcon = pollux::DesktopIconForExe(info.exe);
                }
            }
            const U8String iconPath =
                look != nullptr
                    ? U8String(look->icon)
                    : (!desktopIcon.empty() ? desktopIcon
                                            : U8String("polluxdesk/icons/app-generic.svg"));
            const U8String colour(look != nullptr ? look->color : "#FF8E9AA6");
            const U8String colour2(look != nullptr ? look->color2 : "#FF6B7580");

            auto pIconOwner = std::make_unique<ui::Button>(this);
            ui::Button* pIcon = pIconOwner.get();
            pIcon->SetBkImage(U8String(
                pollux::TileIconImage(iconPath.c_str(), svgSize, iconPx).c_str()));
            pIcon->SetAttribute("height", Num(iconPx));
            pIcon->SetAttribute("width", Num(iconPx));
            pIcon->SetAttribute("halign", "center");
            pIcon->SetBkColor(colour);
            pIcon->SetBkColor2(colour2);
            pIcon->SetBkColor2Direction("1");
            SetRadius(pIcon, iconRadius, true);
            pIcon->SetBorderColor(ui::kControlStateNormal, colour2);
            pIcon->SetBorderColor(ui::kControlStateHot, g_pal.accent);
            pIcon->SetAttribute("cursor_type", "hand");
            // A running tile names its window (the title is what the user
            // recognises), falling back to the executable when the client has
            // not set one.
            const std::string tipText = info.title.empty() ? info.exe : info.title;
            pIcon->AttachMouseEnter([this, pIcon, tipText](const ui::EventArgs& /*args*/) {
                ShowDockTip(pIcon, U8String(tipText.c_str()));
                return true;
            });
            pIcon->AttachMouseLeave([this, pIcon](const ui::EventArgs& /*args*/) {
                HideDockTip(pIcon);
                return true;
            });

            const unsigned long id = info.id;
            pIcon->AttachClick([this, id, dockItemIndex](const ui::EventArgs& /*args*/) {
                HideMenuPanel();
                StartDockBounce(dockItemIndex);
                // Same channel the shelf uses to restore a minimized window:
                // the title is the only thing the compositor listens to, and
                // its one id-addressed command raises and focuses.
                RequestRestoreWindow(id);
                return true;
            });
            const std::string title = info.title.empty() ? info.exe : info.title;
            const std::string pids = std::to_string(info.pid);
            pIcon->AttachRClick([this, title, pids](const ui::EventArgs& args) {
                ShowDockMenu(title, pids, args.ptMouse.x, args.ptMouse.y);
                return true;
            });

            // Same-size wrapper as the pinned tiles; the running dot overlays
            // the lower edge so all tiles fit between the 6px bar insets.
            auto pItemOwner = std::make_unique<ui::VBox>(this);
            ui::VBox* pItem = pItemOwner.get();
            pItem->SetAttribute("width", Num(iconPx));
            pItem->SetAttribute("height", Num(iconPx));
            pItem->SetAttribute("margin", MarginH(iconGap));
            pItem->SetAttribute("valign", "bottom");
            pItem->AddOwnedItem(std::move(pIconOwner));
            pDock->AddOwnedItem(std::move(pItemOwner));

            auto pDotOwner = std::make_unique<ui::Control>(this);
            ui::Control* pDot = pDotOwner.get();
            pDot->SetFloat(true);
            pDot->SetKeepFloatPos(true);
            pDot->SetAttribute("width", Num(dotSize));
            pDot->SetAttribute("height", Num(dotSize));
            pDot->SetBkColor(g_pal.dockDot);
            pDot->SetMouseEnabled(false);
            SetRadius(pDot, dotSize / 2, false);
            pDock->AddOwnedItem(std::move(pDotOwner));
            m_dockDots.push_back(pDot);
            m_dockDotAnchors.push_back(pIcon);

            DockItem item;
            item.wrapper = pItem;
            item.anchor = pIcon;
            item.dot = pDot;
            // A tile that appears because the application started is exactly
            // the tile that should hop, so the launch is visible even when the
            // launchpad (not the Dock) was what started it.
            item.bounce = true;
            item.exe = info.exe;
            m_dockItems.push_back(item);
        }
    }

    // Right-hand side, inside the bar exactly as macOS has it: a hairline,
    // then the trash. The bar is centered by its full contents, so adding
    // these shifts the whole row half their width to the left -- which is
    // what the real Dock does too.
    AddDockDivider();

    // Minimized windows, between the separator and the trash as on macOS.
    // One chip per minimized window, created at its full size right here.
    // Resizing a control later does not make dui recompute its rect, and the
    // rect is what the hit-test uses -- a chip that was laid out at zero
    // width paints but can never be clicked. So the shelf is part of what a
    // rebuild produces rather than something patched afterwards.
    // Thumbnail-shaped, as the Dock's minimized windows are.
    const int chipH = iconPx;
    const int chipW = chipH * 8 / 5;
    m_minimizedSlots.clear();
    m_minimizedIds.clear();
    for (const WindowInfo& info : m_windows) {
        if (!info.minimized ||
                static_cast<int>(m_minimizedSlots.size()) >= kMinimizedSlots) {
            continue;
        }
        auto pChipOwner = std::make_unique<ui::Button>(this);
        ui::Button* pChip = pChipOwner.get();
        pChip->SetAttribute("width", Num(chipW));
        pChip->SetAttribute("height", Num(chipH));
        pChip->SetAttribute("margin", MarginH(iconGap));
        // The dock centres a child by its own valign, not by the bar's
        // child_align (that one only covers the horizontal axis in HLayout).
        // Without this the chip sits against the top edge of the dock.
        pChip->SetAttribute("valign", "bottom");
        pChip->SetAttribute("font", "system_12");
        pChip->SetStateTextColor(ui::kControlStateNormal, g_pal.textBody);
        pChip->SetAttribute("text_align", "hcenter,vcenter");
        pChip->SetAttribute("cursor_type", "hand");
        pChip->SetBkColor(g_pal.chipBg);
        pChip->SetBorderColor(ui::kControlStateNormal, g_pal.chipBorder);
        pChip->SetBorderColor(ui::kControlStateHot, g_pal.accent);
        pChip->SetAttribute("border_size", "1");
        SetRadius(pChip, std::max(4, iconPx / 8), true);
        const std::string chipTitle = info.title.empty() ? info.exe : info.title;
        pChip->AttachMouseEnter([this, pChip, chipTitle](const ui::EventArgs& /*args*/) {
            ShowDockTip(pChip, U8String(chipTitle.c_str()));
            return true;
        });
        pChip->AttachMouseLeave([this, pChip](const ui::EventArgs& /*args*/) {
            HideDockTip(pChip);
            return true;
        });

        const int dockItemIndex = static_cast<int>(m_dockItems.size());
        const std::string shot = pollux::ThumbPath(info.id);
        const bool hasShot = pollux::FileExists(shot);
        if (hasShot) {
            // A picture of the window, taken while the compositor was still
            // holding it on screen. Scaled to the chip, which keeps the
            // window's proportions because grim grabbed its real rectangle.
            U8String spec = U8String("file='") + U8String(shot.c_str()) +
                "' width='" + Num(chipW - 4) + "' height='" +
                Num(chipH - 4) + "' halign='center' valign='center'";
            pChip->SetBkImage(spec);
        } else {
            // No picture (the grab failed, or did not happen): the title is
            // still worth showing, and dui ellipsizes it if it does not fit.
            pChip->SetText(U8String(info.title.c_str()));
        }

        const size_t index = m_minimizedIds.size();
        m_minimizedIds.push_back(info.id);
        pChip->AttachClick([this, index](const ui::EventArgs& /*args*/) {
            HideMenuPanel();
            if (index < m_minimizedIds.size() && m_minimizedIds[index] != 0) {
                // The shell's window title is the only channel it has to the
                // compositor; see the restore handling there. The marker is
                // cleared on the next tick so the two title changes cannot
                // coalesce into one commit.
                RequestRestoreWindow(m_minimizedIds[index]);
            }
            return true;
        });
        pDock->AddOwnedItem(std::move(pChipOwner));
        m_minimizedSlots.push_back(pChip);

        DockItem item;
        item.wrapper = pChip;
        item.anchor = pChip;
        m_dockItems.push_back(item);
    }

    auto pTrashOwner = MakeTrashTile(this, iconPx);
    ui::ButtonVBox* pTrash = pTrashOwner.get();
    pTrash->SetAttribute("margin", MarginH(iconGap));
    pTrash->SetAttribute("valign", "bottom");
    pTrash->AttachClick([this](const ui::EventArgs& /*args*/) {
        HideMenuPanel();
        // The trash is an ordinary directory; the browser is simply pointed
        // at it. mkdir first so the very first open works on a fresh account.
        LaunchApp("mkdir -p \"$HOME/.Trash\"; exec \"" POLLUX_BIN
                  "/polluxdesk_files\" \"$HOME/.Trash\"");
        return true;
    });
    pTrash->AttachRClick([this](const ui::EventArgs& args) {
        ShowTrashMenu(args.ptMouse.x, args.ptMouse.y);
        return true;
    });
    pTrash->AttachMouseEnter([this, pTrash](const ui::EventArgs& /*args*/) {
        ShowDockTip(pTrash, U8String("废纸篓"));
        return true;
    });
    pTrash->AttachMouseLeave([this, pTrash](const ui::EventArgs& /*args*/) {
        HideDockTip(pTrash);
        return true;
    });
    pDock->AddOwnedItem(std::move(pTrashOwner));

    // The hover name. Created last so it sits on top of every tile in the
    // window's child order; it stays hidden until a tile under the pointer
    // asks for it (ShowDockTip).
    auto m_pDockTipOwner = std::make_unique<ui::Label>(this);
    m_pDockTip = m_pDockTipOwner.get();
    m_pDockTip->SetAttribute("font", "system_13");
    m_pDockTip->SetAttribute("text_align", "hcenter,vcenter");
    m_pDockTip->SetStateTextColor(ui::kControlStateNormal, g_pal.dockTipText);
    m_pDockTip->SetBkColor(g_pal.dockTipBg);
    m_pDockTip->SetBorderColor(ui::kControlStateNormal, g_pal.dockTipLine);
    m_pDockTip->SetAttribute("border_size", "1");
    SetRadius(m_pDockTip, 7, false);
    m_pDockTip->SetMouseEnabled(false);
    m_pDockTip->SetFloat(true);
    m_pDockTip->SetKeepFloatPos(true);
    m_pDockTip->SetVisible(false);
    pRoot->AddOwnedItem(std::move(m_pDockTipOwner));

    // The hop is decided by the poll but performed here: the tile it moves is
    // what BuildDock creates, so bouncing any earlier would move a control
    // that is about to be replaced.
    if (!m_bounceExe.empty()) {
        const std::string exe = m_bounceExe;
        m_bounceExe.clear();
        for (size_t i = 0; i < m_dockItems.size(); ++i) {
            if (!m_dockItems[i].exe.empty() &&
                ExeListHas(m_dockItems[i].exe.c_str(), exe)) {
                // Deferred by a frame or two: the tiles were just created and
                // have no rectangle yet, and StartDockBounce() refuses a tile
                // it cannot measure.  The executable is used rather than the
                // index so a rebuild in between cannot bounce the wrong tile.
                ui::GlobalManager::Instance().Timer().AddTimer(
                    GetWeakFlag(), [this, exe]() {
                        for (size_t j = 0; j < m_dockItems.size(); ++j) {
                            if (!m_dockItems[j].exe.empty() &&
                                ExeListHas(m_dockItems[j].exe.c_str(), exe)) {
                                StartDockBounce(static_cast<int>(j), true);
                                break;
                            }
                        }
                    }, 60, 1);
                break;
            }
        }
    }
}

void PolluxOSForm::StartClock()
{
    UpdateClock();
    // The repeat count matters: dui documents -1 as "repeat indefinitely", but
    // the test it re-arms on is `uRepeatTime > 0`, which -1 fails. Leaving the
    // default in place means the callback runs once and the timer is dropped --
    // which is why the menu-bar clock froze a second after startup and stayed
    // frozen. A large positive count is decremented once per fire and outlasts
    // any session.
    constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
    m_clockTimerId = ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        UpdateClock();
    }, 250, kRepeatForSession);

    if (m_menuOverlay) {
        // The clock tick stays at 250 ms (its labels, settings polling and
        // Wi-Fi sampling are tuned to it).  The charger glyph does not want
        // that latency, though: the menu-bar form drains the devd socket on
        // a 10 ms timer.  PollBatteryGlyph() keeps its own, time-based
        // one-minute battery sample cadence.
        m_batteryGlyphTimerId =
            ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(),
                [this]() { PollBatteryGlyph(); }, 10,
                kRepeatForSession);
    }
}

void PolluxOSForm::UpdateClock()
{
    // The dock's 60 Hz timer only exists while something is moving; once the
    // scales have settled, retire it here rather than removing a timer from
    // inside its own callback.
    if (!m_dockAnimating && m_dockAnimTimerId > 0) {
        StopDockAnimationTimer();
    }

    // Runs before the clock-label guard below so the dock keeps tracking
    // running apps even if no clock label was ever built.
    if (!m_menuOverlay) {
        PollWindowState();
    }

    if (m_titleMarkerPending) {
        // A tick after the request, so the compositor is certain to have seen
        // it as its own title change.
        m_titleMarkerPending = false;
        SetCompositorMenuOpen(false);
    }

    if (!m_dockOverlay && !m_menuOverlay) {
        GrabPendingThumbnail();
    }

    PollSettings();

    if (m_uiDirty) {
        m_uiDirty = false;
        RebuildUi();
    }

    // The battery glyph is also driven by the menu bar's 10 ms timer (see
    // StartClock); this tick path stays before the Wi-Fi sampler so its
    // `ifconfig` can never delay a charger event.
    PollBatteryGlyph();

    // The Wi-Fi glyph has to follow the link, not the radio. Sampling costs a
    // process spawn, so it rides the clock tick every few seconds rather than
    // every repaint; after a join requested from the panel it is watched tick
    // by tick for a few seconds, so the association is caught as it lands.
    if (m_pWifiButton != nullptr) {
        constexpr int kSampleTicks = 16;   // 4 s at the 250 ms tick
        const bool due = !m_wifiKnown || m_wifiWatch > 0 ||
                         ++m_wifiTicks >= kSampleTicks;
        if (due) {
            m_wifiTicks = 0;
            if (m_wifiWatch > 0) {
                --m_wifiWatch;
            }
            UpdateWifiGlyph();
        }
    }

    // A menu command that opens a panel cannot do it where the click landed:
    // ShowPopover() removes the item whose callback is still executing. Do it
    // here instead, before the panel is used by anything else.
    if (m_pendingPanel != PendingPanel::None && m_pMenuPanel != nullptr) {
        const PendingPanel pending = m_pendingPanel;
        m_pendingPanel = PendingPanel::None;
        HideMenuPanel();
        switch (pending) {
        case PendingPanel::Toast:
            ShowToast(m_toastText, m_toastActionLabel, m_toastActionCmd);
            break;
        case PendingPanel::TrashConfirm:
            ShowEmptyTrashPanel(m_trashX, m_trashY);
            break;
        case PendingPanel::Shortcuts:
            ShowShortcutsPanel(170, 44);
            break;
        case PendingPanel::About:
            ShowAboutPanel(120, 44);
            break;
        case PendingPanel::None:
            break;
        }
    }

    if (m_toastTicks > 0 && --m_toastTicks == 0) {
        HideMenuPanel();
    }

    UpdateDockHitArea();

    if (m_pClockButton == nullptr && m_pDesktopClockLabel == nullptr &&
        m_pDesktopDateLabel == nullptr) {
        return;
    }
    std::time_t now = std::time(nullptr);
    std::tm tm_now;
    localtime_r(&now, &tm_now);

    const std::string menuTime =
        pollux::FormatShortDateLine(tm_now) + " " +
        pollux::FormatClock(tm_now, false);
    const char* menuTimeBuf = menuTime.c_str();

    // The critical-battery grace period is counted in clock ticks rather than
    // in the five-second battery sample, so "30 seconds" means thirty seconds.
    if (m_batteryCriticalTicks > 0 && --m_batteryCriticalTicks == 0) {
        PerformBatteryAction();
    }

    // The menu-bar clock shows minutes: skip SetText when the string did not
    // change, otherwise the timer invalidates the shell every second even
    // though the rendered text is identical.
    if (m_pClockButton != nullptr &&
            m_pClockButton->GetText() != U8String(menuTimeBuf)) {
        m_pClockButton->SetText(U8String(menuTimeBuf));
    }

    if (m_pDesktopClockLabel != nullptr) {
        m_pDesktopClockLabel->SetText(
            U8String(pollux::FormatClock(tm_now, true)));
    }
    if (m_pDesktopDateLabel != nullptr) {
        m_pDesktopDateLabel->SetText(
            U8String(pollux::FormatDateLine(tm_now)));
    }
}

void PolluxOSForm::UpdateBatteryLabel()
{
    // The top bar only keeps the battery glyph now.  This still runs to drive
    // the low-battery warning/action policy; the percentage and charging
    // state are rendered by ShowBatteryPanel when the glyph is clicked.
    const pollux::BatteryStatus battery = pollux::ReadBatteryStatus();
    if (m_pBatteryLabel != nullptr) {
        U8String text;
        U8String color = g_pal.textDark;
        if (!battery.present || battery.life < 0) {
            text = U8String("--%");
            color = g_pal.textHint;
        } else {
            text = U8String(std::to_string(battery.life).c_str()) + "%";
            if (battery.life <= m_settings.batteryCriticalPercent) {
                color = g_pal.danger;
            } else if (m_settings.batteryWarnPercent > 0 &&
                       battery.life <= m_settings.batteryWarnPercent) {
                color = U8String("#FFFF9F0A");
            }
        }
        if (m_pBatteryLabel->GetText() != text) {
            m_pBatteryLabel->SetText(text);
        }
        m_pBatteryLabel->SetStateTextColor(ui::kControlStateNormal, color);
    }
    UpdateBatteryPolicy();
}

void PolluxOSForm::ResetBatteryPolicy()
{
    m_batteryWarned = false;
    m_batteryActed = false;
    m_batteryCriticalTicks = 0;
}

void PolluxOSForm::UpdateBatteryPolicy()
{
    const pollux::BatteryStatus battery = pollux::ReadBatteryStatus();
    if (!battery.present || battery.life < 0) {
        ResetBatteryPolicy();
        return;
    }

    // Plugging in the charger (or a charge in progress) ends the current
    // discharge cycle: the next warning should fire again after unplugging.
    if (battery.acOnline || battery.Charging()) {
        ResetBatteryPolicy();
        return;
    }

    const int warn = m_settings.batteryWarnPercent;
    const int critical = m_settings.batteryCriticalPercent;

    // Two points of hysteresis, so a reading that wobbles around the
    // threshold cannot re-arm the warning every sample.
    if (battery.life > warn + 2) {
        m_batteryWarned = false;
    }
    if (battery.life > critical + 2) {
        m_batteryActed = false;
        m_batteryCriticalTicks = 0;
    }

    if (warn > 0 && battery.life <= warn && !m_batteryWarned) {
        m_batteryWarned = true;
        QueueToast("电池电量低（" + std::to_string(battery.life) +
                       "%），请接通电源。",
                   "电源设置", "--battery-settings");
    }

    // The critical action is always sleep: the threshold is the only
    // policy the panel exposes, so "at this percentage, sleep".
    if (!m_batteryActed && m_batteryCriticalTicks == 0 &&
        battery.life <= critical) {
        m_batteryCriticalTicks = 120;   // 30 s at the 250 ms clock tick
        QueueToast("电池电量极低（" + std::to_string(battery.life) +
                       "%），30 秒后自动睡眠。",
                   "立即睡眠", "--power-now");
    }
}

void PolluxOSForm::PerformBatteryAction()
{
    if (m_batteryActed) {
        return;
    }
    m_batteryActed = true;
    m_batteryCriticalTicks = 0;
    if (!pollux_power_service_running()) {
        QueueToast("无法连接 pollux-powerd 服务", "电源设置",
                   "--battery-settings");
        return;
    }
    if (!pollux::RequestPowerAction("sleep")) {
        QueueToast("无法连接 pollux-powerd 服务", "电源设置",
                   "--battery-settings");
    }
}

void PolluxOSForm::ApplyLowPowerMode(bool enabled)
{
    // One request per session, from the wallpaper shell; the dock and menu-bar
    // overlays share settings but must not each hammer the FIFO.
    if (m_dockOverlay || m_menuOverlay) {
        return;
    }
    pollux_power_send("lowpower", enabled ? "on" : "off", nullptr, 0);
}

void PolluxOSForm::PollBatteryGlyph()
{
    if (m_pBatteryButton == nullptr) {
        return;   // only the menu-bar form owns a battery glyph
    }

    // devd forwards every kernel devctl record to its client socket. Reading
    // it here (the menu-bar form calls this on its 10 ms timer) is cheap, and
    // an ACAD/CMBAT record cancels the wait for the regular sample.
    if (m_batteryGlyphEventFd < 0) {
        if (m_batteryGlyphEventRetry > 0) {
            --m_batteryGlyphEventRetry;
        } else {
            m_batteryGlyphEventFd = OpenBatteryEventSocket();
            if (m_batteryGlyphEventFd < 0) {
                m_batteryGlyphEventRetry = 1000;   // retry in ~10 s
            }
        }
    }
    if (m_batteryGlyphEventFd >= 0) {
        for (;;) {
            char message[512];
            const ssize_t len = ::recv(m_batteryGlyphEventFd, message,
                                       sizeof(message) - 1, 0);
            if (len < 0) {
                if (errno == EINTR) {
                    continue;
                }
                if (errno != EAGAIN && errno != EWOULDBLOCK) {
                    ::close(m_batteryGlyphEventFd);
                    m_batteryGlyphEventFd = -1;
                    m_batteryGlyphEventRetry = 1000;
                }
                break;
            }
            if (len == 0) {
                // devd restarted: reconnect on a later tick.
                ::close(m_batteryGlyphEventFd);
                m_batteryGlyphEventFd = -1;
                m_batteryGlyphEventRetry = 1000;
                break;
            }
            message[len] = '\0';
            if (IsBatteryPowerEvent(message)) {
                // ACAD carries the new line state itself.  Act on that at
                // once: the worker's acline read would be another SAM round
                // trip, and the BST charging bit trails the event anyway.
                if (std::strstr(message, "subsystem=ACAD") != nullptr) {
                    const char* notify =
                        std::strstr(message, "notify=");
                    if (notify != nullptr) {
                        const bool ac =
                            std::strtol(notify + 7, nullptr, 0) != 0;
                        if (ac && !m_batteryGlyphAcOnline) {
                            m_batteryGlyphAcOnline = true;
                            StartBatteryGlyphAssumption();
                            ApplyBatteryGlyph();
                        } else if (!ac && m_batteryGlyphAcOnline) {
                            m_batteryGlyphAcOnline = false;
                            if (m_batteryGlyphAssumeCharging) {
                                // Keep the bolt for about a second after an
                                // unplug during the "assume charging" window
                                // (don't wait out the rest of the 2 s plug
                                // window, and don't drop it right now: the
                                // lagging BST bit would re-show it).
                                const auto deadline =
                                    std::chrono::steady_clock::now() +
                                    std::chrono::seconds(1);
                                if (m_batteryGlyphAssumeUntil > deadline) {
                                    m_batteryGlyphAssumeUntil = deadline;
                                    ui::GlobalManager::Instance().Timer()
                                        .AddTimer(GetWeakFlag(), [this]() {
                                            ExpireBatteryGlyphAssumption();
                                        }, 1000, 1);
                                }
                            }
                            ApplyBatteryGlyph();
                        }
                    }
                }
                m_batteryGlyphEventPending = true;
            }
        }
    }

    if (m_batteryGlyphThread.joinable()) {
        BatteryGlyphReading reading;
        {
            std::lock_guard<std::mutex> lock(m_batteryGlyphMutex);
            if (!m_batteryGlyphReading.done) {
                return;   // the worker is still waiting on the UART
            }
            reading = m_batteryGlyphReading;
        }
        m_batteryGlyphThread.join();
        const bool wasKnown = m_batteryGlyphKnown;
        const bool wasAcOnline = m_batteryGlyphAcOnline;
        const bool wasCharging = m_batteryGlyphCharging;
        const int oldLife = m_batteryGlyphLife;

        m_batteryGlyphKnown = true;
        m_batteryGlyphLife = reading.life;
        m_batteryGlyphAcOnline = reading.acOnline;
        m_batteryGlyphCharging = reading.charging;

        if (wasKnown && reading.acOnline && !wasAcOnline &&
            !reading.charging) {
            // The adapter just came on.  Show the bolt immediately; the BST
            // state may keep saying "discharging" for a second or two.
            StartBatteryGlyphAssumption();
        } else if (reading.charging) {
            // The BST state has confirmed charging.  (Do not end the
            // assumption merely because acOnline went false: a short
            // plug-then-unplug would otherwise drop and re-show the bolt
            // when the lagging BST bit arrives.)
            m_batteryGlyphAssumeCharging = false;
        }

        if (!wasKnown || oldLife != m_batteryGlyphLife ||
            wasAcOnline != m_batteryGlyphAcOnline ||
            wasCharging != m_batteryGlyphCharging) {
            ApplyBatteryGlyph();
        }
    }

    // AppleSmartBattery's user-visible values change about once a minute, so
    // a one-minute fallback sample matches that cadence. The devd events above
    // already cover the charger transitions without waiting for this timer.
    const bool due = m_batteryGlyphEventPending || !m_batteryGlyphKnown ||
                     std::chrono::steady_clock::now() >=
                         m_batteryGlyphNextSample;
    if (due) {
        m_batteryGlyphEventPending = false;
        m_batteryGlyphNextSample =
            std::chrono::steady_clock::now() + std::chrono::seconds(60);
        {
            std::lock_guard<std::mutex> lock(m_batteryGlyphMutex);
            m_batteryGlyphReading = BatteryGlyphReading();
        }
        m_batteryGlyphThread = std::thread([this]() {
            const pollux::BatteryStatus battery =
                pollux::ReadBatteryGlyphStatus();
            BatteryGlyphReading reading;
            reading.life = battery.present ? battery.life : -1;
            reading.acOnline = battery.present && battery.acOnline;
            reading.charging = battery.present && battery.Charging();
            reading.done = true;
            std::lock_guard<std::mutex> lock(m_batteryGlyphMutex);
            m_batteryGlyphReading = reading;
        });
    }
}

void PolluxOSForm::ApplyBatteryGlyph()
{
    if (m_pBatteryButton == nullptr) {
        return;
    }

    BatteryGlyphMark mark = BatteryGlyphMark::None;
    const bool assuming =
        m_batteryGlyphAssumeCharging &&
        std::chrono::steady_clock::now() < m_batteryGlyphAssumeUntil;
    if (m_batteryGlyphCharging || assuming) {
        mark = BatteryGlyphMark::Bolt;
    } else if (m_batteryGlyphAcOnline) {
        mark = BatteryGlyphMark::Plug;
    }

    U8String image;
    if (m_batteryGlyphKnown && m_batteryGlyphLife >= 0) {
        const std::string variant(g_pal.glyphVariant);
        const char* suffix =
            mark == BatteryGlyphMark::Bolt ? "_charging"
            : mark == BatteryGlyphMark::Plug ? "_plug" : "";
        const std::string path =
            BatteryGlyphDir() + "/status_battery_" + variant + "_" +
            std::to_string(m_batteryGlyphLife) + suffix + ".svg";
        if (WriteBatteryGlyphSvg(path,
                                 BatteryGlyphSvg(m_batteryGlyphLife,
                                                 mark,
                                                 variant.c_str()))) {
            image = "file='" + path + "'";
        }
    }

    if (image.empty()) {
        // No battery, or the cache could not be written: keep the full glyph
        // the theme ships, exactly as before.
        image = "file='polluxdesk/icons/status_battery_" +
                g_pal.glyphVariant + ".svg'";
    }
    image += " width='" + Num(kStatusGlyphImageW) + "' height='" +
             Num(kStatusGlyphImageH) + "' halign='center' valign='center'";
    m_pBatteryButton->SetBkImage(image);
}

void PolluxOSForm::StartBatteryGlyphAssumption()
{
    m_batteryGlyphAssumeCharging = true;
    m_batteryGlyphAssumeUntil =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(),
        [this]() { ExpireBatteryGlyphAssumption(); }, 2000, 1);
}

void PolluxOSForm::ExpireBatteryGlyphAssumption()
{
    if (!m_batteryGlyphAssumeCharging ||
        std::chrono::steady_clock::now() < m_batteryGlyphAssumeUntil) {
        return;   // a newer plug window owns the decision
    }
    m_batteryGlyphAssumeCharging = false;
    // The last sample may still have said "discharging" (the BST state
    // trails the adapter).  Without a charging confirmation show the plug,
    // then ask for a fresh sample for the final bit.
    ApplyBatteryGlyph();
    m_batteryGlyphEventPending = true;
    PollBatteryGlyph();
}

void PolluxOSForm::UpdateWifiGlyph()
{
    if (m_pWifiButton == nullptr) {
        return;
    }

    // The reading comes from the same data layer the Wi-Fi window uses, but
    // takes the cheap route: one `ifconfig`, no wpa_cli and no control
    // socket, so it works on a machine where wpa_supplicant was never given
    // one -- which is also the machine most likely to sit there disconnected
    // while the menu bar claims otherwise.
    wifi::Wifi wifi;
    const bool haveRadio = !wifi.Interface().empty();
    const bool up = wifi.LinkUp();

    const bool changed = !m_wifiKnown || up != m_wifiUp;
    m_wifiKnown = true;
    m_wifiUp = up;
    if (!changed) {
        return;   // the glyph already says this; do not repaint the bar
    }

    m_pWifiButton->SetBkImage(
        U8String("file='polluxdesk/icons/status_") +
        (up ? "wifi_" : "wifi_off_") + g_pal.glyphVariant +
        ".svg' width='" + Num(kStatusGlyphImageW) + "' height='" +
        Num(kStatusGlyphImageH) + "' halign='center' valign='center'");
    m_pWifiButton->SetToolTipText(
        !haveRadio ? "没有无线网卡"
                   : (up ? "Wi-Fi 已连接" : "Wi-Fi 未连接"));
}

void PolluxOSForm::UpdateVolumeGlyph()
{
    if (m_pVolumeButton == nullptr) {
        return;
    }

    const bool muted = ReadVolumeMuted();
    m_pVolumeButton->SetBkImage(
        U8String("file='polluxdesk/icons/status_") +
        (muted ? "volume_mute_" : "volume_") + g_pal.glyphVariant +
        ".svg' width='" + Num(kStatusGlyphImageW) + "' height='" +
        Num(kStatusGlyphImageH) + "' halign='center' valign='center'");
    m_pVolumeButton->SetToolTipText(
        U8String(pollux::T(muted ? "静音" : "声音")));
}
