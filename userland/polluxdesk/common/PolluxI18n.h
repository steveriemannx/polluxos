#pragma once

// Desktop language and region.
//
// macOS lets a user keep an ordered list of preferred languages and falls back
// down that list to the first language the system actually has.  PolluxOS does
// the same with two pieces of state:
//
//   settings.conf:  language=zh_CN,en
//   the environment: LANG / LC_ALL / LANGUAGE, used when the key is absent
//
// The first supported entry wins; everything else on the list is a fallback
// for strings the first language has not been translated for.  Strings are
// looked up by their Chinese source text (see PolluxTranslations.h), so an
// untranslated string stays readable instead of turning into an identifier.
//
// Header-only and free of dui types: the shell, the settings app, the file
// browser and the compositor-side helpers can all include it.

#include "PolluxSettings.h"
#include "PolluxTranslations.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace pollux {

// ---------------------------------------------------------------------------
// The languages PolluxOS ships
// ---------------------------------------------------------------------------
struct LanguageOption {
    const char* code;         // stable code stored in settings.conf
    const char* nativeName;   // shown in the list, in that language
    const char* englishName;  // shown in translations, for disambiguation
};

inline constexpr LanguageOption kLanguages[] = {
    { "zh_CN", "简体中文", "Chinese (Simplified)" },
    { "zh_TW", "繁體中文", "Chinese (Traditional)" },
    { "en",    "English",  "English" },
    { "ja",    "日本語",   "Japanese" },
};
inline constexpr int kLanguageCount =
    static_cast<int>(sizeof(kLanguages) / sizeof(kLanguages[0]));

// ---------------------------------------------------------------------------
// Codes
// ---------------------------------------------------------------------------
// Accepts what settings.conf, LANG or a person may reasonably write:
// "zh_CN", "zh-Hans-CN", "zh_TW.UTF-8", "en_US", "ja_JP", "C"...
inline std::string NormalizeLanguage(const std::string& raw) {
    std::string v = Trim(raw);
    if (v.empty()) {
        return std::string();
    }
    // Strip a codeset/modifier: "zh_CN.UTF-8@euro" -> "zh_CN"
    const size_t cut = v.find_first_of(".@");
    if (cut != std::string::npos) {
        v.resize(cut);
    }
    // Should/country separators are all equivalent here.
    for (char& ch : v) {
        if (ch == '-' || ch == ' ') {
            ch = '_';
        }
    }
    std::string lower = v;
    for (char& ch : lower) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }

    if (lower == "c" || lower == "posix") {
        return std::string();
    }
    if (lower.compare(0, 2, "zh") == 0) {
        // Traditional: zh_TW, zh_HK, zh_MO, zh_Hant*, and anything the caller
        // explicitly marked Hant.
        if (lower.find("tw") != std::string::npos ||
            lower.find("hk") != std::string::npos ||
            lower.find("mo") != std::string::npos ||
            lower.find("hant") != std::string::npos) {
            return "zh_TW";
        }
        return "zh_CN";
    }
    if (lower.compare(0, 2, "en") == 0) return "en";
    if (lower.compare(0, 2, "ja") == 0) return "ja";
    return std::string();   // unsupported
}

inline bool IsSupportedLanguage(const std::string& code) {
    for (const LanguageOption& option : kLanguages) {
        if (code == option.code) {
            return true;
        }
    }
    return false;
}

inline const LanguageOption* FindLanguage(const std::string& code) {
    for (const LanguageOption& option : kLanguages) {
        if (code == option.code) {
            return &option;
        }
    }
    return nullptr;
}

// The name to print in a language list: always in the language's own script.
inline std::string LanguageNativeName(const std::string& code) {
    const LanguageOption* option = FindLanguage(code);
    return option != nullptr ? std::string(option->nativeName) : code;
}

// ---------------------------------------------------------------------------
// The environment
// ---------------------------------------------------------------------------
inline std::string EnvironmentLanguage() {
    // LANGUAGE is the GNU preference list; LC_ALL and LANG follow.  FreeBSD
    // sets LC_ALL/LANG from the login class, so all three are worth a look.
    const char* const names[] = { "LANGUAGE", "LC_ALL", "LC_CTYPE", "LANG" };
    for (const char* name : names) {
        const char* value = std::getenv(name);
        if (value == nullptr || value[0] == '\0') {
            continue;
        }
        const std::string first = std::string(value).substr(0,
            std::string(value).find(':'));
        const std::string code = NormalizeLanguage(first);
        if (!code.empty()) {
            return code;
        }
    }
    return std::string();
}

// ---------------------------------------------------------------------------
// The preference list
// ---------------------------------------------------------------------------
inline std::vector<std::string> ParseLanguageList(const std::string& value) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= value.size()) {
        size_t end = value.find(',', at);
        if (end == std::string::npos) {
            end = value.size();
        }
        const std::string code = NormalizeLanguage(value.substr(at, end - at));
        if (!code.empty() && IsSupportedLanguage(code) &&
            std::find(out.begin(), out.end(), code) == out.end()) {
            out.push_back(code);
        }
        at = end + 1;
    }
    return out;
}

// The list the user has chosen, or -- with no choice recorded -- the language
// the login session asked for.  Never empty.
inline std::vector<std::string> PreferredLanguages() {
    std::vector<std::string> list = ParseLanguageList(Load().language);
    if (list.empty()) {
        const std::string system = EnvironmentLanguage();
        list.push_back(system.empty() ? "zh_CN" : system);
    }
    return list;
}

inline std::string EffectiveLanguage() {
    const std::vector<std::string> list = PreferredLanguages();
    return list.empty() ? std::string("zh_CN") : list.front();
}

// ---------------------------------------------------------------------------
// The current language of this process
// ---------------------------------------------------------------------------
inline std::string& CurrentLanguageStorage() {
    static std::string language;
    return language;
}

// The ordered preference list, cached next to the current language so a
// lookup does not re-read settings.conf for every string on the screen.
inline std::vector<std::string>& PreferenceStorage() {
    static std::vector<std::string> list;
    return list;
}

// Re-read the settings file and select the language this process displays.
// Apps call this once at startup; the settings app calls it again when the
// user changes the preference and then rebuilds its window.
inline std::string ApplyLanguage() {
    PreferenceStorage() = PreferredLanguages();
    std::string& language = CurrentLanguageStorage();
    language = PreferenceStorage().empty() ? std::string("zh_CN")
                                           : PreferenceStorage().front();
    return language;
}

inline const std::string& CurrentLanguage() {
    std::string& language = CurrentLanguageStorage();
    if (language.empty()) {
        ApplyLanguage();
    }
    return language;
}

// ---------------------------------------------------------------------------
// Translation lookup
// ---------------------------------------------------------------------------
inline const Translation* FindTranslation(
    const Translation* table, int count, const char* key) {
    // Linear search is right for a few hundred strings: the whole table is a
    // handful of cache lines and every lookup happens while building a window,
    // not in a paint loop.
    for (int i = 0; i < count; ++i) {
        if (std::strcmp(table[i].key, key) == 0) {
            return &table[i];
        }
    }
    return nullptr;
}

inline const Translation* TranslationTable(const std::string& language,
                                            int* count) {
    if (language == "zh_TW") { *count = kTrZhTWCount; return kTrZhTW; }
    if (language == "en")    { *count = kTrEnCount;   return kTrEn; }
    if (language == "ja")    { *count = kTrJaCount;   return kTrJa; }
    *count = 0;
    return nullptr;            // zh_CN is the source: the key is the text
}

inline std::string Translate(const char* key) {
    if (key == nullptr) {
        return std::string();
    }
    CurrentLanguage();   // makes sure the preference list is loaded
    // Walk the preference list: a string missing from the first language is
    // taken from the next one, exactly as macOS does, and only then falls back
    // to the Chinese source.
    for (const std::string& language : PreferenceStorage()) {
        int count = 0;
        const Translation* table = TranslationTable(language, &count);
        if (table == nullptr) {
            break;         // zh_CN: the source text is what this entry shows
        }
        if (const Translation* hit = FindTranslation(table, count, key)) {
            return std::string(hit->text);
        }
    }
    return std::string(key);
}

inline std::string T(const char* key) { return Translate(key); }
inline std::string T(const std::string& key) { return Translate(key.c_str()); }

// ---------------------------------------------------------------------------
// Dates, in the conventions of the current language
// ---------------------------------------------------------------------------
inline const char* WeekdayShort(int wday) {
    static constexpr const char* kZhCN[] = {
        "周日", "周一", "周二", "周三", "周四", "周五", "周六" };
    static constexpr const char* kZhTW[] = {
        "週日", "週一", "週二", "週三", "週四", "週五", "週六" };
    static constexpr const char* kEn[] = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static constexpr const char* kJa[] = {
        "日", "月", "火", "水", "木", "金", "土" };
    const int index = (wday % 7 + 7) % 7;
    const std::string& language = CurrentLanguage();
    if (language == "en") return kEn[index];
    if (language == "ja") return kJa[index];
    if (language == "zh_TW") return kZhTW[index];
    return kZhCN[index];
}

// Single-character weekday used as a calendar column header.
inline const char* WeekdayNarrow(int wday) {
    static constexpr const char* kZh[] = { "日", "一", "二", "三", "四", "五", "六" };
    static constexpr const char* kJa[] = { "日", "月", "火", "水", "木", "金", "土" };
    static constexpr const char* kEn[] = { "S", "M", "T", "W", "T", "F", "S" };
    const int index = (wday % 7 + 7) % 7;
    const std::string& language = CurrentLanguage();
    if (language == "en") return kEn[index];
    if (language == "ja") return kJa[index];
    return kZh[index];
}

inline const char* MonthNameShort(int month) {
    static constexpr const char* kEn[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const int index = (month % 12 + 12) % 12;
    if (CurrentLanguage() == "en") {
        return kEn[index];
    }
    return nullptr;
}

// "2026年11月28日 周六" / "2026年11月28日 週六" / "Sat, Nov 28, 2026" /
// "2026年11月28日（土）"
inline std::string FormatDateLine(const struct tm& t) {
    char buffer[128];
    const std::string& language = CurrentLanguage();
    if (language == "en") {
        std::snprintf(buffer, sizeof(buffer), "%s, %s %d, %d",
                      WeekdayShort(t.tm_wday), MonthNameShort(t.tm_mon),
                      t.tm_mday, t.tm_year + 1900);
    } else if (language == "ja") {
        std::snprintf(buffer, sizeof(buffer), "%04d年%02d月%02d日（%s）",
                      t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                      WeekdayShort(t.tm_wday));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%04d年%02d月%02d日 %s",
                      t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                      WeekdayShort(t.tm_wday));
    }
    return std::string(buffer);
}

// The compact form the menu-bar clock uses: "11月28日 周六" / "Sat, Nov 28" /
// "11月28日（土）".
inline std::string FormatShortDateLine(const struct tm& t) {
    char buffer[96];
    const std::string& language = CurrentLanguage();
    if (language == "en") {
        std::snprintf(buffer, sizeof(buffer), "%s, %s %d",
                      WeekdayShort(t.tm_wday), MonthNameShort(t.tm_mon),
                      t.tm_mday);
    } else if (language == "ja") {
        std::snprintf(buffer, sizeof(buffer), "%d月%d日（%s）",
                      t.tm_mon + 1, t.tm_mday, WeekdayShort(t.tm_wday));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%d月%d日 %s",
                      t.tm_mon + 1, t.tm_mday, WeekdayShort(t.tm_wday));
    }
    return std::string(buffer);
}

// "2026年11月" / "November 2026" / "2026年11月"
inline std::string FormatMonthLine(int year, int month) {
    char buffer[64];
    const std::string& language = CurrentLanguage();
    if (language == "en") {
        static constexpr const char* kFull[] = {
            "January", "February", "March", "April", "May", "June", "July",
            "August", "September", "October", "November", "December" };
        std::snprintf(buffer, sizeof(buffer), "%s %d",
                      kFull[(month % 12 + 12) % 12], year);
    } else if (language == "ja") {
        std::snprintf(buffer, sizeof(buffer), "%d年%d月", year, month);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%d年%d月", year, month);
    }
    return std::string(buffer);
}

// 24-hour in Chinese/Japanese, 12-hour with AM/PM in English, as macOS does
// per locale.
inline std::string FormatClock(const struct tm& t, bool withSeconds) {
    char buffer[32];
    if (CurrentLanguage() == "en") {
        int hour = t.tm_hour % 12;
        if (hour == 0) {
            hour = 12;
        }
        if (withSeconds) {
            std::snprintf(buffer, sizeof(buffer), "%d:%02d:%02d %s", hour,
                          t.tm_min, t.tm_sec, t.tm_hour < 12 ? "AM" : "PM");
        } else {
            std::snprintf(buffer, sizeof(buffer), "%d:%02d %s", hour,
                          t.tm_min, t.tm_hour < 12 ? "AM" : "PM");
        }
    } else if (withSeconds) {
        std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d", t.tm_hour,
                      t.tm_min, t.tm_sec);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%02d:%02d", t.tm_hour,
                      t.tm_min);
    }
    return std::string(buffer);
}

// The five fields the Date & Time stepper edits.
inline const char* TimeUnitLabel(int unit) {
    static constexpr const char* kZhCN[] = { "年", "月", "日", "时", "分" };
    static constexpr const char* kZhTW[] = { "年", "月", "日", "時", "分" };
    static constexpr const char* kEn[]   = { "Y", "M", "D", "H", "M" };
    static constexpr const char* kJa[]   = { "年", "月", "日", "時", "分" };
    if (unit < 0 || unit > 4) {
        return "";
    }
    const std::string& language = CurrentLanguage();
    if (language == "en") return kEn[unit];
    if (language == "ja") return kJa[unit];
    if (language == "zh_TW") return kZhTW[unit];
    return kZhCN[unit];
}

// Input sources.
inline const char* InputSourceName(const char* code) {
    if (code != nullptr && std::strcmp(code, "en") == 0) {
        return "English (ABC)";
    }
    return "简体中文 · 拼音";
}

inline std::string SaveLanguagePreference(const std::vector<std::string>& list) {
    std::string value;
    for (size_t i = 0; i < list.size(); ++i) {
        if (!IsSupportedLanguage(list[i])) {
            continue;
        }
        if (!value.empty()) {
            value += ',';
        }
        value += list[i];
    }
    SaveKey(kKeyLanguage, value);
    return value;
}

// Mode for new text: reading the settings file on each keystroke would be
// wasteful, so apps call this once and the IME keeps its own copy.
inline std::string EffectiveInputSource() {
    const std::string source = Load().inputSource;
    return source == "en" ? "en" : "pinyin";
}

// The input source, cached per process: a stat() per keystroke is cheap, and
// the setting written by Ctrl+Space or by the menu bar takes effect at once.
inline bool ImeInputEnabled() {
    static unsigned long long mtime = ~0ULL;
    static bool enabled = true;
    const unsigned long long now = MtimeNs(ConfigPath());
    if (now != mtime) {
        mtime = now;
        enabled = Load().inputSource != "en";
    }
    return enabled;
}

inline void SetImeInputEnabled(bool enabled) {
    SaveKey(kKeyInputSource, enabled ? "pinyin" : "en");
    ImeInputEnabled();   // refresh the cache now that the file moved
}

}  // namespace pollux
