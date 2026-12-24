#pragma once

// Battery state and power actions for the desktop.
//
// The compositor and the Settings window both need the same answers, but the
// compositor is C and only needs the raw readings (see PolluxPowerC.h).  This
// C++ layer adds the small amount of formatting and the acpiconf health
// report, which is too expensive to read on a timer and is therefore only
// opened when the Battery panel or the status popover is shown.

#include "PolluxPowerC.h"
#include "PolluxSettings.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace pollux {

struct BatteryStatus {
    bool present = false;
    bool acOnline = false;   // true only when ACPI says the adapter is connected
    int  life = -1;          // percent, -1 when unknown
    int  timeMinutes = -1;   // remaining minutes, <= 0 when unknown
    int  state = 0;          // ACPI bitmask: 1 discharging, 2 charging, 4 critical

    bool Charging() const    { return (state & 0x02) != 0; }
    bool Discharging() const { return (state & 0x01) != 0; }
    bool Critical() const    { return (state & 0x04) != 0; }
};

inline BatteryStatus ReadBatteryStatus()
{
    BatteryStatus status;
    status.life = pollux_acpi_battery_life();
    status.present = status.life >= 0;
    // Unknown (-1) is not "on mains": a laptop whose ACPI acline node is
    // missing should still warn and act on a low battery.  The compositor
    // makes the desktop-without-a-battery case explicit instead.
    status.acOnline = pollux_acpi_acline() == 1;
    status.timeMinutes = pollux_acpi_battery_time();
    status.state = pollux_acpi_battery_state();
    return status;
}

// The menu-bar glyph needs the level, the adapter state and the charging bit:
// the adapter state lights the bolt immediately, and the BST charging bit
// later decides whether it stays a bolt or becomes a plug.  Only the
// remaining-time estimate of ReadBatteryStatus() is skipped here.
inline BatteryStatus ReadBatteryGlyphStatus()
{
    BatteryStatus status;
    status.life = pollux_acpi_battery_life();
    status.present = status.life >= 0;
    status.acOnline = pollux_acpi_acline() == 1;
    status.state = pollux_acpi_battery_state();
    return status;
}

// The design/full capacity and cycle count come from acpiconf(8).  Failures
// are normal on desktops and on batteries that do not expose the fields, so
// `valid` is false rather than the caller having to inspect empty strings.
struct BatteryHealth {
    bool        valid = false;
    long        designMWh = 0;
    long        fullMWh = 0;
    int         cycles = -1;
    std::string model;

    // Percentage of the original design capacity the battery still holds.
    int Percent() const
    {
        if (designMWh <= 0 || fullMWh <= 0) {
            return -1;
        }
        const long percent =
            (fullMWh * 100 + designMWh / 2) / designMWh;
        return percent > 100 ? 100 : static_cast<int>(percent);
    }
};

namespace power_detail {

inline long LeadingLong(const std::string& text)
{
    const char* p = text.c_str();
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    return std::strtol(p, nullptr, 10);
}

inline std::string ValueAfterColon(const std::string& line)
{
    const size_t colon = line.find(':');
    return colon == std::string::npos ? std::string() : Trim(line.substr(colon + 1));
}

}  // namespace power_detail

inline BatteryHealth ReadBatteryHealth()
{
    BatteryHealth health;
    const std::string report = Run("acpiconf -i 0 2>/dev/null");
    if (report.empty()) {
        return health;
    }

    size_t at = 0;
    while (at < report.size()) {
        size_t end = report.find('\n', at);
        if (end == std::string::npos) {
            end = report.size();
        }
        const std::string line = Trim(report.substr(at, end - at));
        at = end + 1;
        if (line.empty()) {
            continue;
        }
        if (line.compare(0, 16, "Design capacity:") == 0) {
            health.designMWh = power_detail::LeadingLong(
                power_detail::ValueAfterColon(line));
        } else if (line.compare(0, 19, "Last full capacity:") == 0) {
            health.fullMWh = power_detail::LeadingLong(
                power_detail::ValueAfterColon(line));
        } else if (line.compare(0, 12, "Cycle Count:") == 0) {
            health.cycles = static_cast<int>(
                power_detail::LeadingLong(power_detail::ValueAfterColon(line)));
        } else if (line.compare(0, 13, "Model number:") == 0) {
            health.model = power_detail::ValueAfterColon(line);
        }
    }
    health.valid = health.designMWh > 0 && health.fullMWh > 0;
    return health;
}

// "2 小时 15 分钟"; empty when the battery cannot estimate the time.
inline std::string FormatBatteryMinutes(int minutes)
{
    if (minutes <= 0) {
        return std::string();
    }
    const int hours = minutes / 60;
    const int rest = minutes % 60;
    if (hours <= 0) {
        return std::to_string(rest) + " 分钟";
    }
    return std::to_string(hours) + " 小时 " + std::to_string(rest) + " 分钟";
}

inline std::string FormatWattHours(long mwh)
{
    if (mwh <= 0) {
        return std::string();
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.1f Wh", mwh / 1000.0);
    return std::string(buffer);
}

// The operation the root helper performs for an action name.
inline const char* PowerActionOperation(const std::string& action)
{
    if (action == "sleep")     return "suspend";
    if (action == "hibernate") return "hibernate";
    if (action == "shutdown")  return "shutdown";
    return nullptr;   // "none" and anything unknown
}

inline bool RequestPowerAction(const std::string& action)
{
    const char* operation = PowerActionOperation(action);
    if (operation == nullptr) {
        return true;   // "do nothing" cannot fail
    }
    return pollux_power_request(operation) != 0;
}

}  // namespace pollux
