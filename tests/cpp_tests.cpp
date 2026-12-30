// Portable regression tests for PolluxDesk header-only logic.
// Build and run with tests/run.sh; no dui or Skia dependency is required.

#include "PolluxDiskUsage.h"
#include "PolluxPaths.h"
#include "PolluxSettings.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

int failures = 0;

void Check(bool condition, const char* expression, int line)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        ++failures;
    }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

std::string ReadAll(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

void WriteAll(const std::string& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

}  // namespace

int main()
{
    char templ[] = "/tmp/pollux-header-tests.XXXXXX";
    char* dir = ::mkdtemp(templ);
    CHECK(dir != nullptr);
    if (dir == nullptr) {
        return 1;
    }
    ::setenv("HOME", dir, 1);

    // PolluxSettings: atomic writes, unknown keys preserved, invalid values
    // bounded on load, and no temporary files left behind.
    CHECK(pollux::SaveKey("unknown_key", "keep-me"));
    CHECK(pollux::SaveKey(pollux::kKeyWallpaper, "green"));
    CHECK(pollux::SaveKey(pollux::kKeyWallpaper, "blue"));
    {
        const std::string text = ReadAll(pollux::ConfigPath());
        const size_t first = text.find("wallpaper=");
        CHECK(first != std::string::npos);
        CHECK(text.find("wallpaper=", first + 1) == std::string::npos);
        CHECK(text.find("unknown_key=keep-me") != std::string::npos);
        CHECK(text.find("wallpaper=blue") != std::string::npos);
    }
    {
        WriteAll(pollux::ConfigPath(),
                 "unknown=1\n"
                 "appearance=dark\n"
                 "dock_icon_px=57\n"
                 "sleep_battery=-5\n"
                 "battery_warn=250\n"
                 "battery_critical=not-a-number\n"
                 "two_finger_tap=9\n"
                 "timezone=../etc/passwd\n"
                 "spot_fix_diameter=5000\n"
                 "spot_fix_brightness=101\n");
        pollux::Settings s = pollux::Load();
        CHECK(s.appearance == "dark");
        CHECK(s.dockIconPx == 56);
        CHECK(s.sleepBatteryMin == 0);
        CHECK(s.batteryWarnPercent == 100);
        CHECK(s.batteryCriticalPercent == 0);
        CHECK(s.twoFingerTap == 0);
        CHECK(s.timezone.empty());
        CHECK(s.spotFixDiameter == 120);
        CHECK(s.spotFixBrightness == 60);
    }
    {
        const std::string path = pollux::ConfigDir() + "/atomic-test.conf";
        CHECK(pollux::WriteFileAtomic(path, "first\n"));
        CHECK(pollux::WriteFileAtomic(path, "second\n"));
        CHECK(ReadAll(path) == "second\n");
        struct stat st;
        CHECK(::stat(path.c_str(), &st) == 0);
        CHECK((st.st_mode & 0777) == 0644);
        const std::string dirPath = pollux::ConfigDir();
        // No .tmp files should remain after successful saves.
        const std::string check = "ls -a '" + dirPath + "' 2>/dev/null";
        FILE* pipe = ::popen(check.c_str(), "r");
        CHECK(pipe != nullptr);
        if (pipe != nullptr) {
            char line[512];
            while (std::fgets(line, sizeof(line), pipe) != nullptr) {
                CHECK(std::strstr(line, ".tmp.") == nullptr);
            }
            ::pclose(pipe);
        }
    }

    // PolluxDiskUsage: df-style arithmetic and formatting.
    {
        struct statfs fs;
        std::memset(&fs, 0, sizeof(fs));
        fs.f_bsize = 4096;
        fs.f_blocks = 1000;
        fs.f_bfree = 200;
        fs.f_bavail = 120;
        pollux::DiskSpace space = pollux::DiskSpaceOf(fs);
        CHECK(space.total == 4096ULL * 1000);
        CHECK(space.used == 4096ULL * 800);
        CHECK(space.avail == 4096ULL * 120);
        CHECK(space.reserved == 4096ULL * 80);
        CHECK(space.capacity > 0.86 && space.capacity < 0.88);
        CHECK(pollux::IsPseudoFilesystem("tmpfs"));
        CHECK(!pollux::IsPseudoFilesystem("ufs"));
        CHECK(pollux::FormatSize(512) == "512 B");
        CHECK(pollux::FormatSize(1024ULL * 1024ULL) == "1.0 MB");
        CHECK(pollux::FormatSize(20ULL * 1024ULL * 1024ULL * 1024ULL) == "20 GB");
    }

    // PolluxPaths: home expansion uses HOME and portable defaults.
    {
        CHECK(PolluxHomePath("$HOME/file") == std::string(dir) + "/file");
        CHECK(PolluxHomeDir() == dir);
        CHECK(PolluxResolveBinary("definitely-not-a-pollux-binary").find(
                  "definitely-not-a-pollux-binary") != std::string::npos);
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    return 0;
}
