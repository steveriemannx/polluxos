#pragma once

// PolluxOS desktop settings.
//
// One small key=value file, $HOME/.config/polluxdesk/settings.conf, is the
// only channel between the settings app and everything that has to react to
// it.  The shell polls the file's mtime on the once-a-second timer it already
// runs, so a change made in the settings app -- or typed into the file by
// hand -- shows up within a second with no signals, no sockets and no private
// Wayland protocol.  The compositor reads the same file and prefix-matches the
// keys it knows, so keys added here are ignored by it rather than rejected.
//
// Header-only and deliberately free of dui types: the shell, the settings app,
// the file browser and the launchpad all include it, and the compositor
// (plain C) writes the same format from the other side.

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace pollux {

// ---------------------------------------------------------------------------
// Keys
// ---------------------------------------------------------------------------
inline constexpr const char* kKeyWallpaper    = "wallpaper";      // compositor
inline constexpr const char* kKeyResolution   = "resolution";     // compositor
inline constexpr const char* kKeyAppearance   = "appearance";     // light|dark|auto
inline constexpr const char* kKeyAccent       = "accent";
inline constexpr const char* kKeyDockIconPx   = "dock_icon_px";
inline constexpr const char* kKeyDockPosition = "dock_position";  // bottom|left|right
inline constexpr const char* kKeyTimezone     = "timezone";       // IANA name, empty = system
// Comma-separated language preference list, most preferred first ("en,zh_CN").
// Absent means "follow LANG"; see PolluxI18n.h.
inline constexpr const char* kKeyLanguage     = "language";
// Input source in use: "pinyin" (Chinese) or "en" (direct Latin input).
inline constexpr const char* kKeyInputSource  = "input_source";

// Touch two-finger-tap right click: 0=auto, 1=on, 2=off.
inline constexpr const char* kKeyTwoFingerTap = "two_finger_tap";
// Power policy.  Timeouts are in minutes and 0 means "never"; thresholds are
// percentages and battery_warn=0 turns the warning off.  The compositor reads
// the display keys for its idle blanking and the shell reads the rest for the
// low-battery toast and the critical action.
inline constexpr const char* kKeyDisplaySleepBattery = "display_sleep_battery";
inline constexpr const char* kKeyDisplaySleepAc      = "display_sleep_ac";
inline constexpr const char* kKeySleepBattery        = "sleep_battery";
inline constexpr const char* kKeySleepAc             = "sleep_ac";
inline constexpr const char* kKeyBatteryWarn         = "battery_warn";
inline constexpr const char* kKeyBatteryCritical     = "battery_critical";
// User-facing power saver.  The compositor caps the idle timeouts and the
// shell drops the dock launch animation while it is on; the exact caps live
// in the compositor so the panel does not have to duplicate them.
inline constexpr const char* kKeyLowPowerMode        = "low_power_mode";

// A circular dimming spot for a stuck bright pixel.  X/Y are the spot's
// centre in the output's logical pixels, diameter is in pixels, and
// brightness is a percentage where 100 means no dimming and 0 means black.
// The compositor draws it above every window, so these values are the only
// channel the settings app needs to change it live.
inline constexpr const char* kKeySpotFixEnabled    = "spot_fix_enabled";
inline constexpr const char* kKeySpotFixX          = "spot_fix_x";
inline constexpr const char* kKeySpotFixY          = "spot_fix_y";
inline constexpr const char* kKeySpotFixDiameter   = "spot_fix_diameter";
inline constexpr const char* kKeySpotFixBrightness = "spot_fix_brightness";
inline constexpr int kSpotFixMinDiameter = 0;
inline constexpr int kSpotFixMaxDiameter = 1024;

// Wallpapers the compositor knows how to paint.
inline constexpr const char* kWallpapers[] = { "blue", "purple", "dark", "green" };

// Icon sizes the dock is laid out for.  Anything else in the file is clamped
// to the nearest of these, so a hand-edited value cannot produce a dock whose
// hit targets and drawing disagree.
inline constexpr int kDockIconSizes[] = { 36, 44, 52, 56 };

struct Settings {
    std::string wallpaper    = "blue";
    std::string resolution;                    // "WxH"; empty leaves it alone
    std::string appearance   = "light";
    std::string accent       = "blue";
    // 52 = the macOS dock icon size (43pt) scaled 1.2x for the 1x desktop;
    // with the plate padding and gap below it the dock occupies 76px.
    int         dockIconPx   = 52;
    std::string dockPosition = "bottom";       // bottom | left | right
    std::string timezone;                      // IANA name; empty follows /etc/localtime
    std::string language;                      // "en,zh_CN"; empty follows LANG
    std::string inputSource = "pinyin";        // pinyin | en
    int         twoFingerTap = 0;              // 0 auto, 1 on, 2 off

    // Power policy.  Minutes; 0 = never.  Defaults suit a laptop: blank the
    // screen after five minutes on battery and sleep after fifteen, but never
    // sleep automatically while on mains.
    int displaySleepBatteryMin = 5;
    int displaySleepAcMin      = 10;
    int sleepBatteryMin        = 15;
    int sleepAcMin             = 0;
    int batteryWarnPercent     = 20;           // 0 = warning off
    int batteryCriticalPercent = 5;
    bool lowPowerMode          = false;

    // Stuck-pixel brightness spot.  The centre defaults to the middle of the
    // Surface's 1368x912 logical output; the settings panel replaces it with
    // the live output size and clamps the values.
    bool spotFixEnabled = false;
    int  spotFixX = 684;
    int  spotFixY = 456;
    int  spotFixDiameter = 120;
    int  spotFixBrightness = 60;
};

// ---------------------------------------------------------------------------
// Time zones
// ---------------------------------------------------------------------------
// The zones the settings panel offers as buttons.  A button cannot show the
// whole tz database, so this is the short list of places a desktop user is
// likely to be; any other zone still works by writing `timezone=Area/City`
// into the settings file, and `跟随系统` (the empty value) means "whatever
// /etc/localtime says", which is what the installer picked.
struct TimezoneOption {
    const char* zone;    // argument to TZ; empty = system default
    const char* label;   // what the button says
};

inline constexpr TimezoneOption kTimezones[] = {
    { "",                  "跟随系统" },
    { "Asia/Shanghai",     "北京" },
    { "Asia/Hong_Kong",    "香港" },
    { "Asia/Taipei",       "台北" },
    { "Asia/Tokyo",        "东京" },
    { "Asia/Seoul",        "首尔" },
    { "Asia/Singapore",    "新加坡" },
    { "Asia/Dubai",        "迪拜" },
    { "Australia/Sydney",  "悉尼" },
    { "Europe/Moscow",     "莫斯科" },
    { "Europe/London",     "伦敦" },
    { "Europe/Paris",      "巴黎" },
    { "America/New_York",  "纽约" },
    { "America/Los_Angeles", "洛杉矶" },
    { "UTC",               "UTC" },
};
inline constexpr int kTimezoneCount =
    static_cast<int>(sizeof(kTimezones) / sizeof(kTimezones[0]));

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------
inline std::string HomeDir() {
    const char* home = std::getenv("HOME");
    return home != nullptr ? std::string(home) : std::string("/tmp");
}

inline std::string ConfigDir()  { return HomeDir() + "/.config/polluxdesk"; }
inline std::string ConfigPath() { return ConfigDir() + "/settings.conf"; }
// Written by the compositor: the window list the dock draws indicators from.
inline std::string StatePath()  { return ConfigDir() + "/state.conf"; }
// Written by the compositor: the output modes the display panel lists.
inline std::string OutputsPath(){ return ConfigDir() + "/outputs.conf"; }
// Window thumbnails for the dock's minimized shelf, one PNG per window id.
inline std::string ThumbDir()   { return ConfigDir() + "/thumbs"; }
inline std::string ThumbPath(unsigned long id) {
    return ThumbDir() + "/" + std::to_string(id) + ".png";
}

// The compositor writes its process id here at startup.
inline std::string PidPath() { return ConfigDir() + "/compositor.pid"; }

inline std::string ReadFileText(const std::string& path) {
    std::string out;
    FILE* file = std::fopen(path.c_str(), "r");
    if (file == nullptr) return out;
    char buf[256];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), file)) > 0) {
        out.append(buf, n);
    }
    std::fclose(file);
    return out;
}

inline bool FileExists(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

// Defined with the other small helpers below; the time-zone helpers below
// need it before that definition.
inline std::string Trim(const std::string& s);

// ---------------------------------------------------------------------------
// Time zone helpers
// ---------------------------------------------------------------------------
// tzsetup records the name it installed in /var/db/zoneinfo; that is the
// authoritative answer.  A symlink into /usr/share/zoneinfo is the other way
// a machine can be set up, so it is read as a fallback, and a rootfs with a
// plain copied /etc/localtime and no /var/db/zoneinfo is reported as UTC --
// which is exactly how such a machine behaves.
inline std::string SystemTimezoneName() {
    std::string name = Trim(ReadFileText("/var/db/zoneinfo"));
    if (!name.empty()) {
        return name;
    }
    char buf[256];
    const ssize_t n = ::readlink("/etc/localtime", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        const std::string path(buf);
        const std::string prefix = "/usr/share/zoneinfo/";
        if (path.compare(0, prefix.size(), prefix) == 0) {
            return path.substr(prefix.size());
        }
    }
    return "UTC";
}

// The zone a settings value asks for: the user's choice, or the system zone
// when the key is absent.
inline std::string EffectiveTimezone(const Settings& s) {
    return s.timezone.empty() ? SystemTimezoneName() : s.timezone;
}

inline bool TimezoneExists(const std::string& zone) {
    if (zone.empty()) {
        return true;
    }
    if (zone[0] == '/' || zone.find("..") != std::string::npos) {
        return false;
    }
    struct stat st;
    return ::stat(("/usr/share/zoneinfo/" + zone).c_str(), &st) == 0 &&
           S_ISREG(st.st_mode);
}

// Put the chosen zone in this process's environment.  TZ takes precedence
// over /etc/localtime, so the desktop follows the user's choice without root
// and without touching the machine's own configuration.  Every app calls this
// before it formats a time.
inline void ApplyTimezone(const std::string& zone) {
    if (zone.empty()) {
        ::unsetenv("TZ");
    } else {
        ::setenv("TZ", zone.c_str(), 1);
    }
    ::tzset();
}

// ---------------------------------------------------------------------------
// The pollux-timed service
// ---------------------------------------------------------------------------
// Changing the clock and /etc/localtime needs root, and a Wayland window has
// no terminal to ask for a password on.  The image therefore runs a small
// root daemon (overlay/usr/local/sbin/pollux-timed) that accepts one-line
// requests on a world-writable FIFO and answers into a status file.  These
// helpers are the client half: no paths come from the caller, so a request
// can never steer the daemon's file writes.
inline std::string TimedDir() {
    const char* dir = std::getenv("POLLUX_TIMED_DIR");
    return dir != nullptr && dir[0] != '\0' ? std::string(dir)
                                            : std::string("/var/run/pollux-timed");
}
inline std::string TimedRequestPath() { return TimedDir() + "/request"; }
inline std::string TimedStatusPath()  { return TimedDir() + "/status"; }

inline bool TimedServiceRunning() {
    struct stat st;
    return ::stat(TimedRequestPath().c_str(), &st) == 0 && S_ISFIFO(st.st_mode);
}

// Send one request; returns the token to poll TimedAnswer() with, or an empty
// string when the service is not running.  The reply is deliberately not
// waited for here: the caller is the UI thread, and an NTP sync takes seconds.
inline std::string TimedSend(const std::string& op, const std::string& arg) {
    char token[64];
    std::snprintf(token, sizeof(token), "%ld.%lld.%u",
                  static_cast<long>(::getpid()),
                  static_cast<long long>(std::time(nullptr)),
                  static_cast<unsigned>(::arc4random()));

    const std::string line = std::string(token) + "|" + op + "|" + arg + "\n";
    int fd = -1;
    // The daemon holds the FIFO open read-write, so a reader is normally
    // present and the first attempt succeeds; the retries cover the instant
    // while it is being restarted.
    for (int attempt = 0; attempt < 20 && fd < 0; ++attempt) {
        fd = ::open(TimedRequestPath().c_str(), O_WRONLY | O_NONBLOCK);
        if (fd < 0) {
            ::usleep(10000);
        }
    }
    if (fd < 0) {
        return std::string();
    }
    const ssize_t written = ::write(fd, line.data(), line.size());
    ::close(fd);
    if (written != static_cast<ssize_t>(line.size())) {
        return std::string();
    }
    return token;
}

// True once the daemon has answered this token; fills ok/message.
inline bool TimedAnswer(const std::string& token, bool* ok, std::string* message) {
    const std::string line = Trim(ReadFileText(TimedStatusPath()));
    if (line.empty()) {
        return false;
    }
    const size_t first = line.find('|');
    if (first == std::string::npos || line.substr(0, first) != token) {
        return false;
    }
    const size_t second = line.find('|', first + 1);
    const std::string state = line.substr(
        first + 1, second == std::string::npos ? std::string::npos : second - first - 1);
    if (ok != nullptr) {
        *ok = state == "ok";
    }
    if (message != nullptr) {
        *message = second == std::string::npos ? std::string() : line.substr(second + 1);
    }
    return true;
}


// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
inline std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Run a command and capture its standard output.  Every hardware reading in
// the settings app (mixer, ifconfig, sysctl, df) goes through here.
inline std::string Run(const char* cmd) {
    std::string out;
    FILE* pipe = ::popen(cmd, "r");
    if (pipe == nullptr) return out;
    char buf[512];
    size_t n;
    while ((n = ::fread(buf, 1, sizeof(buf), pipe)) > 0) {
        out.append(buf, n);
    }
    ::pclose(pipe);
    return out;
}

// Modification time in nanoseconds, or 0 when the file does not exist.  Used
// as a change token: cheaper and more reliable than watching the contents.
inline unsigned long long MtimeNs(const std::string& path) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return 0;
#if defined(__APPLE__)
    const struct timespec ts = st.st_mtimespec;
#else
    const struct timespec ts = st.st_mtim;
#endif
    return static_cast<unsigned long long>(ts.tv_sec) * 1000000000ULL +
           static_cast<unsigned long long>(ts.tv_nsec);
}

// Ask the compositor to re-read its settings.
//
// By pid, never by name: the process is called polluxdesk-compositor, but BSD
// keeps only the first 19 characters of that in the process table, so
// `pkill -x polluxdesk-compositor` matches nothing at all. That is what the
// settings app used to do, which is why its wallpaper and resolution buttons
// had never once reached the compositor.
inline bool NotifyCompositor() {
    const std::string pidText = Trim(ReadFileText(PidPath()));
    if (pidText.empty()) {
        return false;
    }
    const long pid = std::atol(pidText.c_str());
    if (pid <= 0) {
        return false;
    }
    return ::kill(static_cast<pid_t>(pid), SIGUSR1) == 0;
}

// Write a whole file so that a reader either sees the previous contents or the
// new ones, never a half-written line.  The temporary lives in the target
// directory because rename() is only atomic within one filesystem.
inline bool WriteFileAtomic(const std::string& path, const std::string& data) {
    // A unique temporary in the target directory: concurrent writers cannot
    // overwrite each other's temporary and rename() stays on one filesystem.
    std::string tmp = path + ".tmp.XXXXXX";
    const int fd = ::mkstemp(&tmp[0]);
    if (fd < 0) return false;
    if (::fchmod(fd, 0644) != 0) {
        ::close(fd);
        ::unlink(tmp.c_str());
        return false;
    }
    const char* p = data.data();
    size_t left = data.size();
    while (left > 0) {
        ssize_t written = ::write(fd, p, left);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            ::close(fd);
            ::unlink(tmp.c_str());
            return false;
        }
        p += written;
        left -= static_cast<size_t>(written);
    }
    // Flush to disk before the rename publishes it: otherwise a crash can
    // leave the new name pointing at blocks that were never written.
    if (::fsync(fd) != 0 || ::close(fd) != 0) {
        ::unlink(tmp.c_str());
        return false;
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        return false;
    }
    // Persist the directory entry too where the platform supports it. A
    // failure here does not invalidate the already completed rename.
    const size_t slash = path.find_last_of('/');
    const std::string dir = slash == std::string::npos
                                ? std::string(".")
                                : (slash == 0 ? std::string("/") : path.substr(0, slash));
    const int dirfd = ::open(dir.c_str(), O_RDONLY);
    if (dirfd >= 0) {
        (void)::fsync(dirfd);
        ::close(dirfd);
    }
    return true;
}

// mkdir -p.  Creating only the leaf is not enough: a home directory that does
// not exist yet, or has no .config, would make the mkdir fail and every save
// silently do nothing.
inline void MkdirP(const std::string& path) {
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i != path.size() && path[i] != '/') continue;
        const std::string part = path.substr(0, i);
        ::mkdir(part.c_str(), 0755);   // EEXIST included, deliberately ignored
    }
}

inline void EnsureConfigDir() { MkdirP(ConfigDir()); }

// ---------------------------------------------------------------------------
// Derived values
// ---------------------------------------------------------------------------
// Clamp to the sizes the dock is laid out for.  Ties go to the larger size so
// the result rounds up towards the default rather than away from it.
inline int DockIconPx(const Settings& s) {
    int best = kDockIconSizes[0];
    int bestDelta = std::abs(s.dockIconPx - best);
    for (int size : kDockIconSizes) {
        int delta = std::abs(s.dockIconPx - size);
        if (delta <= bestDelta) {
            bestDelta = delta;
            best = size;
        }
    }
    return best;
}

// "auto" follows the local clock rather than the real sunrise: there is no
// geolocation here, and an evening switch is what people actually notice.
inline bool IsDark(const Settings& s) {
    if (s.appearance == "dark")  return true;
    if (s.appearance == "light") return false;
    std::time_t now = std::time(nullptr);
    struct tm local;
    if (::localtime_r(&now, &local) == nullptr) return false;
    return local.tm_hour < 7 || local.tm_hour >= 19;
}

// Accent colours, in dui's #AARRGGBB form.  Dark mode uses the lighter tints,
// as macOS does: the light-mode blues and reds disappear against a dark
// surface.
inline const char* AccentHex(const Settings& s) {
    const bool dark = IsDark(s);
    const std::string& a = s.accent;
    if (a == "purple")   return dark ? "#FFBF5AF2" : "#FFAF52DE";
    if (a == "pink")     return dark ? "#FFFF375F" : "#FFFF2D55";
    if (a == "red")      return dark ? "#FFFF453A" : "#FFFF3B30";
    if (a == "orange")   return dark ? "#FFFF9F0A" : "#FFFF9500";
    if (a == "yellow")   return dark ? "#FFFFD60A" : "#FFFFCC00";
    if (a == "green")    return dark ? "#FF32D74B" : "#FF34C759";
    if (a == "graphite") return dark ? "#FF98989D" : "#FF8E8E93";
    return dark ? "#FF0A84FF" : "#FF007AFF";   // blue, the default
}

// ---------------------------------------------------------------------------
// Reading and writing
// ---------------------------------------------------------------------------
// Every line of the file, in order, so unknown keys and comments survive a
// write-back.  Keys are compared before the '=' only.
inline std::vector<std::string> ReadLines(const std::string& path) {
    std::vector<std::string> lines;
    FILE* file = std::fopen(path.c_str(), "r");
    if (file == nullptr) return lines;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), file) != nullptr) {
        lines.push_back(Trim(buf));
    }
    std::fclose(file);
    return lines;
}

inline std::string ValueOf(const std::vector<std::string>& lines, const char* key) {
    const size_t keyLen = std::strlen(key);
    for (const std::string& line : lines) {
        if (line.size() > keyLen && line.compare(0, keyLen, key) == 0 &&
            line[keyLen] == '=') {
            return line.substr(keyLen + 1);
        }
    }
    return std::string();
}

// Keep a hand-edited settings file from disabling the machine or scheduling a
// sleep a day out.  The upper bound is one day in minutes.
inline int ClampPowerMinutes(int value) {
    if (value < 0) return 0;
    if (value > 24 * 60) return 24 * 60;
    return value;
}

inline int ClampPercent(int value) {
    if (value < 0) return 0;
    if (value > 100) return 100;
    return value;
}

inline Settings Load() {
    const std::vector<std::string> lines = ReadLines(ConfigPath());
    Settings s;
    std::string v;

    if (!(v = ValueOf(lines, kKeyWallpaper)).empty())    s.wallpaper = v;
    if (!(v = ValueOf(lines, kKeyResolution)).empty())   s.resolution = v;
    if (!(v = ValueOf(lines, kKeyAppearance)).empty())   s.appearance = v;
    if (!(v = ValueOf(lines, kKeyAccent)).empty())       s.accent = v;
    if (!(v = ValueOf(lines, kKeyDockPosition)).empty()) s.dockPosition = v;
    if (!(v = ValueOf(lines, kKeyLanguage)).empty())     s.language = v;
    if (!(v = ValueOf(lines, kKeyInputSource)).empty())  s.inputSource = v;
    if (!(v = ValueOf(lines, kKeyTimezone)).empty() &&
        TimezoneExists(v)) {
        s.timezone = v;
    }
    if (!(v = ValueOf(lines, kKeyDockIconPx)).empty()) {
        int px = std::atoi(v.c_str());
        if (px > 0) s.dockIconPx = px;
    }

    auto loadMinutes = [&lines](const char* key, int fallback) {
        const std::string text = ValueOf(lines, key);
        if (text.empty()) return fallback;
        return ClampPowerMinutes(std::atoi(text.c_str()));
    };
    auto loadPercent = [&lines](const char* key, int fallback) {
        const std::string text = ValueOf(lines, key);
        if (text.empty()) return fallback;
        return ClampPercent(std::atoi(text.c_str()));
    };
    s.displaySleepBatteryMin = loadMinutes(kKeyDisplaySleepBattery,
                                           s.displaySleepBatteryMin);
    s.displaySleepAcMin      = loadMinutes(kKeyDisplaySleepAc,
                                           s.displaySleepAcMin);
    s.sleepBatteryMin        = loadMinutes(kKeySleepBattery,
                                           s.sleepBatteryMin);
    s.sleepAcMin             = loadMinutes(kKeySleepAc, s.sleepAcMin);
    s.batteryWarnPercent     = loadPercent(kKeyBatteryWarn,
                                           s.batteryWarnPercent);
    s.batteryCriticalPercent = loadPercent(kKeyBatteryCritical,
                                           s.batteryCriticalPercent);
    if (!(v = ValueOf(lines, kKeyLowPowerMode)).empty()) {
        s.lowPowerMode = std::atoi(v.c_str()) != 0;
    }

    if (!(v = ValueOf(lines, kKeyTwoFingerTap)).empty()) {
        int n = std::atoi(v.c_str());
        if (n >= 0 && n <= 2) s.twoFingerTap = n;
    }

    if (!(v = ValueOf(lines, kKeySpotFixEnabled)).empty()) {
        s.spotFixEnabled = std::atoi(v.c_str()) != 0;
    }
    if (!(v = ValueOf(lines, kKeySpotFixX)).empty()) {
        int n = std::atoi(v.c_str());
        if (n >= 0 && n <= 8192) s.spotFixX = n;
    }
    if (!(v = ValueOf(lines, kKeySpotFixY)).empty()) {
        int n = std::atoi(v.c_str());
        if (n >= 0 && n <= 8192) s.spotFixY = n;
    }
    if (!(v = ValueOf(lines, kKeySpotFixDiameter)).empty()) {
        int n = std::atoi(v.c_str());
        if (n >= kSpotFixMinDiameter && n <= kSpotFixMaxDiameter) {
            s.spotFixDiameter = n;
        }
    }
    if (!(v = ValueOf(lines, kKeySpotFixBrightness)).empty()) {
        int n = std::atoi(v.c_str());
        if (n >= 0 && n <= 100) s.spotFixBrightness = n;
    }

    s.dockIconPx = DockIconPx(s);
    return s;
}

// Change exactly one key: read the whole file, replace the matching line or
// append one, then swap the new file in atomically.  Appending a fresh line
// each time -- which is what this replaces -- left the file holding every
// value ever chosen, and the last one won only by luck of read order.
inline bool SaveKey(const char* key, const std::string& value) {
    EnsureConfigDir();
    const std::string path = ConfigPath();
    std::vector<std::string> lines = ReadLines(path);

    const size_t keyLen = std::strlen(key);
    bool replaced = false;
    for (std::string& line : lines) {
        if (line.size() > keyLen && line.compare(0, keyLen, key) == 0 &&
            line[keyLen] == '=') {
            line = std::string(key) + "=" + value;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        lines.push_back(std::string(key) + "=" + value);
    }

    std::string out;
    for (const std::string& line : lines) {
        if (line.empty()) continue;
        out += line;
        out += '\n';
    }
    return WriteFileAtomic(path, out);
}

// Load the saved zone into this process.  Called once at startup by every app
// that displays a time; the shell also re-applies it when the settings file
// changes, which is what makes a new zone show up within a second.
inline void ApplySavedTimezone() {
    ApplyTimezone(Load().timezone);
}

}  // namespace pollux
