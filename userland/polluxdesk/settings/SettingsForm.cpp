#include "SettingsForm.h"

#include "PolluxI18n.h"
#include "PolluxIme.h"
#include "PolluxPaths.h"
#include "PolluxSettings.h"

#include <memory>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace {

unsigned long long NowMs()
{
    struct timespec ts;
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<unsigned long long>(ts.tv_sec) * 1000ULL +
           static_cast<unsigned long long>(ts.tv_nsec) / 1000000ULL;
}

// A transparent colour: the sidebar and the rows paint their own background.
const char* kClear = "#00000000";

std::vector<std::string> SplitWords(const std::string& text)
{
    std::vector<std::string> words;
    size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() &&
               (text[at] == ' ' || text[at] == '\t' || text[at] == '\n')) {
            ++at;
        }
        const size_t start = at;
        while (at < text.size() &&
               text[at] != ' ' && text[at] != '\t' && text[at] != '\n') {
            ++at;
        }
        if (at > start) {
            words.push_back(text.substr(start, at - start));
        }
    }
    return words;
}

// "0xffffff00" -> "255.255.255.0"; anything else is returned untouched.
std::string NetmaskFromHex(const std::string& value)
{
    if (value.size() != 10 || value.compare(0, 2, "0x") != 0) {
        return value;
    }
    const unsigned long mask = std::strtoul(value.c_str() + 2, nullptr, 16);
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%lu.%lu.%lu.%lu",
                  (mask >> 24) & 0xFF, (mask >> 16) & 0xFF,
                  (mask >> 8) & 0xFF, mask & 0xFF);
    return std::string(buffer);
}

int DaysInMonth(int year, int month)
{
    static const int kDays[] = { 31, 28, 31, 30, 31, 30,
                                 31, 31, 30, 31, 30, 31 };
    if (month < 1 || month > 12) {
        return 30;
    }
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (month == 2 && leap) {
        return 29;
    }
    return kDays[month - 1];
}

// Column of the 1st in a Sunday-first calendar.  mktime normalises tm_wday
// in the panel's time zone; the date has no DST ambiguity at midnight enough
// to matter here.
int CalendarLead(int year, int month)
{
    struct tm first;
    std::memset(&first, 0, sizeof(first));
    first.tm_year = year - 1900;
    first.tm_mon = month - 1;
    first.tm_mday = 1;
    first.tm_isdst = -1;
    if (::mktime(&first) == static_cast<time_t>(-1)) {
        return 0;
    }
    return first.tm_wday;
}

// The time field is deliberately 24-hour and locale-free: "HH:MM:SS" reads
// the same in every language, and the parser has one format to accept.
std::string FormatTimeInput(const struct tm& t)
{
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d",
                  t.tm_hour, t.tm_min, t.tm_sec);
    return std::string(buffer);
}

// Accepts "H:MM", "HH:MM", "H:MM:SS" or "HH:MM:SS" with optional surrounding
// spaces.  Anything else is rejected rather than silently interpreted.
bool ParseTimeOfDay(const std::string& raw, int* hour, int* minute, int* second)
{
    std::string text;
    for (char ch : raw) {
        if (!std::isspace(static_cast<unsigned char>(ch))) {
            text.push_back(ch);
        }
    }
    if (text.empty()) {
        return false;
    }

    int parts[3] = { 0, 0, 0 };
    int count = 0;
    size_t at = 0;
    while (at < text.size() && count < 3) {
        const size_t start = at;
        int value = 0;
        while (at < text.size() &&
               std::isdigit(static_cast<unsigned char>(text[at])) &&
               at - start < 2) {
            value = value * 10 + (text[at] - '0');
            ++at;
        }
        if (at == start) {
            return false;
        }
        parts[count++] = value;
        if (at == text.size()) {
            break;
        }
        if (text[at] != ':') {
            return false;
        }
        ++at;
        if (at == text.size()) {
            return false;
        }
    }
    if (at != text.size() || count < 2) {
        return false;
    }
    if (parts[0] < 0 || parts[0] > 23 ||
        parts[1] < 0 || parts[1] > 59 ||
        parts[2] < 0 || parts[2] > 59) {
        return false;
    }
    *hour = parts[0];
    *minute = parts[1];
    *second = parts[2];
    return true;
}

struct NetworkInfo
{
    std::string name;
    bool        up = false;
    std::string address;
    std::string netmask;
    std::string mac;
};

NetworkInfo ReadNetwork()
{
    NetworkInfo info;
    const std::vector<std::string> interfaces = SplitWords(pollux::Run("ifconfig -l"));
    for (const std::string& name : interfaces) {
        if (name == "lo0") {
            continue;
        }
        const std::string config = pollux::Run(("ifconfig " + name + " 2>/dev/null").c_str());
        if (config.empty()) {
            continue;
        }
        const bool prefer = name.compare(0, 2, "em") == 0 ||
                            name.compare(0, 3, "igb") == 0 ||
                            name.compare(0, 2, "re") == 0 ||
                            name.compare(0, 3, "bge") == 0 ||
                            name.compare(0, 5, "vtnet") == 0 ||
                            name.compare(0, 4, "wlan") == 0;
        if (info.name.empty() || (prefer && info.address.empty())) {
            if (info.name.empty() || prefer) {
                info.name = name;
                // Wi-Fi reports "associated", Ethernet "active"; either means
                // the interface is usable.  A plain <UP,RUNNING> flag is the
                // fallback for drivers that print neither.
                info.up = config.find("status: active") != std::string::npos ||
                          config.find("status: associated") != std::string::npos ||
                          config.find("<UP,RUNNING") != std::string::npos;
                const size_t inet = config.find("inet ");
                if (inet != std::string::npos) {
                    size_t end = config.find_first_of(" \t\n", inet + 5);
                    info.address = config.substr(inet + 5, end - inet - 5);
                }
                const size_t netmask = config.find("netmask ");
                if (netmask != std::string::npos) {
                    size_t end = config.find_first_of(" \t\n", netmask + 8);
                    info.netmask = NetmaskFromHex(
                        config.substr(netmask + 8, end - netmask - 8));
                }
                const size_t ether = config.find("ether ");
                if (ether != std::string::npos) {
                    size_t end = config.find_first_of(" \t\n", ether + 6);
                    info.mac = config.substr(ether + 6, end - ether - 6);
                }
            }
        }
        if (prefer && !info.address.empty()) {
            break;
        }
    }
    return info;
}

} // namespace

SettingsForm::SettingsForm(const std::string& startSection)
    : m_startSection(startSection)
{
    BuildPalette();
}

SettingsForm::~SettingsForm()
{
    StopDateTimeTimer();
    StopPowerTimer();
}

U8String SettingsForm::GetSkinFolder() { return ""; }
U8String SettingsForm::GetSkinFile() { return ""; }

void SettingsForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 980;
    attrs.m_szInitSize.cy = 620;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void SettingsForm::OnInitWindow()
{
    SetShadowAttached(false);
    pollux::ApplyLanguage();
    pollux::ApplySavedTimezone();
    pollux::ApplySavedInputSource();
    BuildUi();
    BaseClass::OnInitWindow();
}

void SettingsForm::BuildPalette()
{
    const pollux::Settings settings = pollux::Load();
    const bool dark = pollux::IsDark(settings);
    m_pal.accent = pollux::AccentHex(settings);
    if (dark) {
        m_pal.windowBg    = "#FF1E1E1F";
        m_pal.sidebarBg   = "#FF252527";
        m_pal.cardBg      = "#FF2C2C2E";
        m_pal.cardBorder  = "#FF3A3A3C";
        m_pal.text        = "#FFF5F5F7";
        m_pal.hint        = "#FF98989D";
        m_pal.accentSoft  = "#33" + m_pal.accent.substr(3);
        m_pal.selection   = "#FF3A3A3C";
        m_pal.fieldBg     = "#FF3A3A3C";
        m_pal.danger      = "#FFFF6961";
    } else {
        m_pal.windowBg    = "#FFF5F5F7";
        m_pal.sidebarBg   = "#FFEFEFF2";
        m_pal.cardBg      = "#FFFFFFFF";
        m_pal.cardBorder  = "#FFE2E2E7";
        m_pal.text        = "#FF1D1D1F";
        m_pal.hint        = "#FF6E6E73";
        m_pal.accentSoft  = "#1A" + m_pal.accent.substr(3);
        m_pal.selection   = "#FFE3E3E8";
        m_pal.fieldBg     = "#FFF2F2F7";
        m_pal.danger      = "#FFD70015";
    }
}

std::unique_ptr<ui::Label> SettingsForm::MakeLabel(const char* text, const char* font,
                                                   const char* color)
{
    auto labelOwner = std::make_unique<ui::Label>(this);
    ui::Label* label = labelOwner.get();
    label->SetText(U8String(text));
    label->SetAttribute("font", font);
    label->SetStateTextColor(ui::kControlStateNormal, color);
    label->SetAttribute("text_align", "left,vcenter");
    label->SetAttribute("valign", "center");
    label->SetMouseEnabled(false);
    return labelOwner;
}

std::unique_ptr<ui::Button> SettingsForm::MakeSidebarItem(const char* label, int section)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(U8String(pollux::T(label)));
    button->SetAttribute("font", "system_14");
    button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
    button->SetAttribute("height", "34");
    button->SetAttribute("width", "stretch");
    button->SetAttribute("margin", "2,1,2,1");
    button->SetAttribute("text_padding", "12,0,0,0");
    button->SetAttribute("text_align", "left,vcenter");
    button->SetAttribute("valign", "center");
    button->SetAttribute("border_round", "7,7");
    button->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(7, 7), false);
    button->SetStateColorRound(ui::kControlStateHot, ui::UiSize(7, 7), false);
    button->SetStateColor(ui::kControlStateNormal, kClear);
    button->SetStateColor(ui::kControlStateHot, m_pal.accentSoft);
    button->SetAttribute("cursor_type", "hand");
    button->AttachClick([this, section](const ui::EventArgs&) {
        ShowSection(section);
        return true;
    });
    if (section >= 0 && section < kSectionCount) {
        m_sidebarButtons[section] = button;
    }
    return buttonOwner;
}

void SettingsForm::BuildUi()
{
    BuildPalette();
    m_showLanguagePicker = false;

    auto rootOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* root = rootOwner.get();
    root->SetBkColor(m_pal.windowBg);
    root->SetAttribute("padding", "0,0,0,0");

    // Sidebar ---------------------------------------------------------------
    auto sidebarOwner = std::make_unique<ui::VBox>(this);
    m_pSidebar = sidebarOwner.get();
    m_pSidebar->SetBkColor(m_pal.sidebarBg);
    m_pSidebar->SetAttribute("width", "238");
    m_pSidebar->SetAttribute("padding", "14,18,14,14");
    root->AddOwnedItem(std::move(sidebarOwner));

    auto group = [this](const char* title) {
        auto labelOwner = std::make_unique<ui::Label>(this);
        ui::Label* label = labelOwner.get();
        label->SetText(U8String(pollux::T(title)));
        label->SetAttribute("font", "system_bold_12");
        label->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
        label->SetAttribute("height", "26");
        label->SetAttribute("margin", "12,10,0,2");
        label->SetAttribute("text_align", "left,bottom");
        label->SetMouseEnabled(false);
        m_pSidebar->AddOwnedItem(std::move(labelOwner));
    };

    group("个性化");
    m_pSidebar->AddOwnedItem(MakeSidebarItem("外观", kAppearance));
    m_pSidebar->AddOwnedItem(MakeSidebarItem("壁纸", kWallpaper));

    group("网络");
    m_pSidebar->AddOwnedItem(MakeSidebarItem("网络", kNetwork));
    m_pSidebar->AddOwnedItem(MakeSidebarItem("Wi-Fi", kWifi));

    group("通用");
    m_pSidebar->AddOwnedItem(MakeSidebarItem("语言与地区", kLanguage));
    m_pSidebar->AddOwnedItem(MakeSidebarItem("键盘", kKeyboard));
    m_pSidebar->AddOwnedItem(MakeSidebarItem("日期与时间", kDateTime));

    group("系统");
    m_pSidebar->AddOwnedItem(MakeSidebarItem("电源", kBattery));
    m_pSidebar->AddOwnedItem(MakeSidebarItem("关于本机", kAbout));

    // Content ---------------------------------------------------------------
    auto contentOwner = std::make_unique<ui::VBox>(this);
    m_pContent = contentOwner.get();
    m_pContent->SetAttribute("width", "stretch");
    m_pContent->SetBkColor(m_pal.windowBg);
    m_pContent->SetAttribute("padding", "30,22,30,20");
    root->AddOwnedItem(std::move(contentOwner));

    auto panelOwner = std::make_unique<ui::VBox>(this);
    m_pPanel = panelOwner.get();
    m_pPanel->SetAttribute("width", "stretch");
    m_pContent->AddOwnedItem(std::move(panelOwner));

    AttachBoxOwned(std::move(rootOwner));

    // argv[1] lets the shell's clock popover open Date & Time directly, and the
    // input-source menu open Keyboard, instead of leaving the user to hunt for
    // the item in the sidebar.
    int start = m_currentSection;
    const std::string& section = m_startSection;
    if (section == "time" || section == "datetime" || section == "date") start = kDateTime;
    else if (section == "network")    start = kNetwork;
    else if (section == "wifi")       start = kWifi;
    else if (section == "about")      start = kAbout;
    else if (section == "language" || section == "region") start = kLanguage;
    else if (section == "keyboard" || section == "input")  start = kKeyboard;
    else if (section == "wallpaper" || section == "display") start = kWallpaper;
    else if (section == "battery" || section == "power") start = kBattery;
    else if (section == "appearance") start = kAppearance;
    if (start < 0 || start >= kSectionCount) {
        start = kAppearance;
    }
    ShowSection(start);
}

void SettingsForm::ShowSection(int index)
{
    if (index < 0 || index >= kSectionCount) {
        index = kAppearance;
    }
    m_currentSection = index;
    if (index != kLanguage) {
        m_showLanguagePicker = false;
    }

    StopDateTimeTimer();
    StopPowerTimer();
    // Every pointer below lives in the panel that RemoveAllItems() deletes.
    m_pStatus = nullptr;
    m_pEditTime = nullptr;
    m_pEditDate = nullptr;
    m_pNowLine = nullptr;
    m_pCalendarMonth = nullptr;
    m_pZoneLine = nullptr;
    m_pTimeStatus = nullptr;
    m_pTimeInput = nullptr;
    m_pImeTest = nullptr;
    m_pImeStatus = nullptr;
    m_pBatteryPercent = nullptr;
    m_pBatteryState = nullptr;
    m_pBatteryRemaining = nullptr;
    m_pBatteryHealthLine = nullptr;
    m_pBatteryCapacityLine = nullptr;
    m_pPowerService = nullptr;
    for (ui::Button*& button : m_calendarDays) button = nullptr;
    for (ui::Button*& button : m_pZoneButtons) button = nullptr;
    if (m_pPanel == nullptr) {
        return;
    }
    m_pPanel->RemoveAllItems();

    switch (index) {
    case kWallpaper:  BuildWallpaperPanel(m_pPanel);  break;
    case kNetwork:    BuildNetworkPanel(m_pPanel);    break;
    case kWifi:       BuildWifiPanel(m_pPanel);       break;
    case kLanguage:   BuildLanguagePanel(m_pPanel);   break;
    case kKeyboard:   BuildKeyboardPanel(m_pPanel);   break;
    case kDateTime:   BuildDateTimePanel(m_pPanel);   break;
    case kBattery:    BuildBatteryPanel(m_pPanel);    break;
    case kAbout:      BuildAboutPanel(m_pPanel);      break;
    case kAppearance:
    default:          BuildAppearancePanel(m_pPanel); break;
    }
    RefreshSidebar();
}

void SettingsForm::RefreshSidebar()
{
    for (int i = 0; i < kSectionCount; ++i) {
        ui::Button* button = m_sidebarButtons[i];
        if (button == nullptr) {
            continue;
        }
        const bool selected = (i == m_currentSection);
        button->SetStateColor(ui::kControlStateNormal,
                              selected ? m_pal.selection : kClear);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
    }
}

void SettingsForm::RebuildUi()
{
    StopDateTimeTimer();
    StopPowerTimer();
    m_rebuildTimerId = 0;
    // The tree is about to be replaced; nothing below may point into it.
    m_pSidebar = nullptr;
    m_pPanel = nullptr;
    m_pContent = nullptr;
    for (ui::Button*& button : m_sidebarButtons) button = nullptr;
    m_pStatus = nullptr;
    m_pImeTest = nullptr;
    m_pImeStatus = nullptr;
    m_pEditTime = nullptr;
    m_pEditDate = nullptr;
    m_pNowLine = nullptr;
    m_pCalendarMonth = nullptr;
    m_pZoneLine = nullptr;
    m_pTimeStatus = nullptr;
    m_pTimeInput = nullptr;
    m_pBatteryPercent = nullptr;
    m_pBatteryState = nullptr;
    m_pBatteryRemaining = nullptr;
    m_pBatteryHealthLine = nullptr;
    m_pBatteryCapacityLine = nullptr;
    m_pPowerService = nullptr;
    for (ui::Button*& button : m_calendarDays) button = nullptr;
    for (ui::Button*& button : m_pZoneButtons) button = nullptr;
    BuildUi();
}

void SettingsForm::ScheduleRebuild()
{
    if (m_rebuildTimerId != 0) {
        return;
    }
    // Deferred: AttachBoxOwned() deletes the control tree synchronously, which would
    // destroy the button whose click is still on the stack.
    m_rebuildTimerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() {
            m_rebuildTimerId = 0;
            RebuildUi();
        }, 10, 1);
}

// ---------------------------------------------------------------------------
// Shared builders
// ---------------------------------------------------------------------------
ui::Label* SettingsForm::AddTitle(ui::VBox* panel, const char* text)
{
    auto titleOwner = std::make_unique<ui::Label>(this);
    ui::Label* title = titleOwner.get();
    title->SetText(U8String(pollux::T(text)));
    title->SetAttribute("font", "system_bold_22");
    title->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
    title->SetAttribute("height", "40");
    title->SetAttribute("text_align", "left,vcenter");
    title->SetMouseEnabled(false);
    panel->AddOwnedItem(std::move(titleOwner));
    return title;
}

ui::VBox* SettingsForm::AddCard(ui::VBox* panel)
{
    auto cardOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* card = cardOwner.get();
    card->SetBkColor(m_pal.cardBg);
    card->SetAttribute("height", "auto");
    card->SetBorderColor(m_pal.cardBorder);
    card->SetAttribute("border_size", "1");
    card->SetAttribute("border_round", "12,12");
    card->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(12, 12), false);
    card->SetAttribute("padding", "16,4,16,4");
    card->SetAttribute("margin", "0,10,0,0");
    panel->AddOwnedItem(std::move(cardOwner));
    return card;
}

ui::HBox* SettingsForm::AddRow(ui::VBox* card, const char* label,
                               const char* detail, int height)
{
    auto rowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* row = rowOwner.get();
    row->SetAttribute("height", std::to_string(height));

    auto nameOwner = MakeLabel(pollux::T(label).c_str(), "system_14", m_pal.text.c_str());
    ui::Label* name = nameOwner.get();
    name->SetAttribute("width", "stretch");
    row->AddOwnedItem(std::move(nameOwner));

    if (detail != nullptr && detail[0] != '\0') {
        auto extraOwner = MakeLabel(pollux::T(detail).c_str(), "system_12",
                                     m_pal.hint.c_str());
        ui::Label* extra = extraOwner.get();
        extra->SetAttribute("text_align", "right,vcenter");
        extra->SetAttribute("margin", "0,0,10,0");
        row->AddOwnedItem(std::move(extraOwner));
    }
    card->AddOwnedItem(std::move(rowOwner));
    return row;
}

void SettingsForm::AddDivider(ui::VBox* card)
{
    auto lineOwner = std::make_unique<ui::Control>(this);
    ui::Control* line = lineOwner.get();
    line->SetBkColor(m_pal.cardBorder);
    line->SetAttribute("height", "1");
    line->SetAttribute("width", "stretch");
    line->SetMouseEnabled(false);
    card->AddOwnedItem(std::move(lineOwner));
}

ui::Label* SettingsForm::AddNote(ui::VBox* panel, const char* text)
{
    auto noteOwner = std::make_unique<ui::Label>(this);
    ui::Label* note = noteOwner.get();
    note->SetText(U8String(pollux::T(text)));
    note->SetAttribute("font", "system_12");
    note->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
    // Translated notes are longer than the Chinese ones: let the text wrap and
    // let the label grow instead of clipping at the window edge.
    note->SetAttribute("multi_line", "true");
    note->SetAttribute("width", "stretch");
    note->SetAttribute("height", "auto");
    note->SetAttribute("margin", "4,8,4,0");
    note->SetAttribute("text_align", "left,top");
    note->SetMouseEnabled(false);
    panel->AddOwnedItem(std::move(noteOwner));
    return note;
}

std::unique_ptr<ui::Button> SettingsForm::MakeChip(const char* text, bool selected, int width)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(U8String(pollux::T(text)));
    button->SetAttribute("font", "system_14");
    button->SetAttribute("text_align", "hcenter,vcenter");
    button->SetAttribute("valign", "center");
    button->SetAttribute("height", "30");
    button->SetAttribute("width", width > 0 ? std::to_string(width) : "auto");
    button->SetAttribute("text_padding", "12,0,12,0");
    button->SetAttribute("margin", "2,2,2,2");
    button->SetAttribute("border_round", "8,8");
    button->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(8, 8), false);
    button->SetStateColorRound(ui::kControlStateHot, ui::UiSize(8, 8), false);
    button->SetAttribute("cursor_type", "hand");
    if (selected) {
        button->SetStateColor(ui::kControlStateNormal, m_pal.accent);
        button->SetStateColor(ui::kControlStateHot, m_pal.accent);
        button->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        button->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
    } else {
        button->SetStateColor(ui::kControlStateNormal, m_pal.fieldBg);
        button->SetStateColor(ui::kControlStateHot, m_pal.accentSoft);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        button->SetStateTextColor(ui::kControlStateHot, m_pal.text);
    }
    return buttonOwner;
}

std::unique_ptr<ui::Button> SettingsForm::MakeAction(const char* text, bool primary)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(U8String(pollux::T(text)));
    button->SetAttribute("font", "system_14");
    button->SetAttribute("text_align", "hcenter,vcenter");
    button->SetAttribute("valign", "center");
    button->SetAttribute("height", "32");
    button->SetAttribute("width", "auto");
    button->SetAttribute("text_padding", "16,0,16,0");
    button->SetAttribute("margin", "0,2,0,2");
    button->SetAttribute("border_round", "8,8");
    button->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(8, 8), false);
    button->SetStateColorRound(ui::kControlStateHot, ui::UiSize(8, 8), false);
    button->SetAttribute("cursor_type", "hand");
    if (primary) {
        button->SetStateColor(ui::kControlStateNormal, m_pal.accent);
        button->SetStateColor(ui::kControlStateHot, m_pal.accent);
        button->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        button->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
    } else {
        button->SetStateColor(ui::kControlStateNormal, m_pal.fieldBg);
        button->SetStateColor(ui::kControlStateHot, m_pal.accentSoft);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        button->SetStateTextColor(ui::kControlStateHot, m_pal.text);
    }
    return buttonOwner;
}

std::unique_ptr<ui::Button> SettingsForm::MakeSwatch(const char* color, bool selected)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(selected ? U8String("\xE2\x9C\x93") : U8String());
    button->SetAttribute("font", "system_bold_14");
    button->SetAttribute("text_align", "hcenter,vcenter");
    button->SetAttribute("valign", "center");
    button->SetAttribute("height", "28");
    button->SetAttribute("width", "28");
    button->SetAttribute("margin", "4,2,4,2");
    button->SetAttribute("border_round", "14,14");
    button->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(14, 14), false);
    button->SetStateColorRound(ui::kControlStateHot, ui::UiSize(14, 14), false);
    button->SetStateColor(ui::kControlStateNormal, color);
    button->SetStateColor(ui::kControlStateHot, color);
    button->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
    button->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
    if (selected) {
        button->SetBorderColor(m_pal.accent);
        button->SetAttribute("border_size", "2");
    }
    button->SetAttribute("cursor_type", "hand");
    return buttonOwner;
}

// ---------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------
void SettingsForm::BuildAppearancePanel(ui::VBox* panel)
{
    const pollux::Settings settings = pollux::Load();

    AddTitle(panel, "外观");

    ui::VBox* mode = AddCard(panel);
    ui::HBox* modeRow = AddRow(mode, "外观模式", nullptr, 50);
    const char* modes[] = { "亮色", "深色", "自动" };
    const char* modeValues[] = { "light", "dark", "auto" };
    for (int i = 0; i < 3; ++i) {
        const std::string value = modeValues[i];
        auto chipOwner = MakeChip(modes[i], settings.appearance == value);
        ui::Button* chip = chipOwner.get();
        chip->AttachClick([this, value](const ui::EventArgs&) {
            SetAppearance(value.c_str());
            return true;
        });
        modeRow->AddOwnedItem(std::move(chipOwner));
    }

    ui::VBox* accents = AddCard(panel);
    ui::HBox* accentRow = AddRow(accents, "强调色", nullptr, 48);
    struct Accent { const char* name; const char* light; const char* dark; };
    const Accent accentList[] = {
        { "blue",     "#FF0A84FF", "#FF0A84FF" },
        { "purple",   "#FFAF52DE", "#FFBF5AF2" },
        { "pink",     "#FFFF2D55", "#FFFF375F" },
        { "red",      "#FFFF3B30", "#FFFF453A" },
        { "orange",   "#FFFF9500", "#FFFF9F0A" },
        { "yellow",   "#FFFFCC00", "#FFFFD60A" },
        { "green",    "#FF34C759", "#FF32D74B" },
        { "graphite", "#FF8E8E93", "#FF98989D" },
    };
    const bool dark = pollux::IsDark(settings);
    for (const Accent& accent : accentList) {
        const std::string value = accent.name;
        auto swatchOwner = MakeSwatch(dark ? accent.dark : accent.light,
                                        settings.accent == value);
        ui::Button* swatch = swatchOwner.get();
        swatch->AttachClick([this, value](const ui::EventArgs&) {
            SetAccent(value.c_str());
            return true;
        });
        accentRow->AddOwnedItem(std::move(swatchOwner));
    }

    ui::VBox* dock = AddCard(panel);
    ui::HBox* sizeRow = AddRow(dock, "程序坞大小", nullptr, 50);
    const int sizes[] = { 36, 44, 56 };
    const char* sizeNames[] = { "小", "中", "大" };
    for (int i = 0; i < 3; ++i) {
        const int size = sizes[i];
        auto chipOwner = MakeChip(sizeNames[i],
                                    pollux::DockIconPx(settings) == size);
        ui::Button* chip = chipOwner.get();
        chip->AttachClick([this, size](const ui::EventArgs&) {
            SetDockSize(size);
            return true;
        });
        sizeRow->AddOwnedItem(std::move(chipOwner));
    }
    AddDivider(dock);
    ui::HBox* positionRow = AddRow(dock, "程序坞位置", nullptr, 50);
    const char* positions[] = { "底部", "左侧", "右侧" };
    const char* positionValues[] = { "bottom", "left", "right" };
    for (int i = 0; i < 3; ++i) {
        const std::string value = positionValues[i];
        auto chipOwner = MakeChip(positions[i], settings.dockPosition == value);
        ui::Button* chip = chipOwner.get();
        chip->AttachClick([this, value](const ui::EventArgs&) {
            SetDockPosition(value.c_str());
            return true;
        });
        positionRow->AddOwnedItem(std::move(chipOwner));
    }

    AddNote(panel, "更改会立即应用到桌面。");
}

void SettingsForm::SetAppearance(const char* value)
{
    pollux::SaveKey(pollux::kKeyAppearance, value);
    ScheduleRebuild();
}

void SettingsForm::SetAccent(const char* value)
{
    pollux::SaveKey(pollux::kKeyAccent, value);
    ScheduleRebuild();
}

void SettingsForm::SetDockSize(int px)
{
    pollux::SaveKey(pollux::kKeyDockIconPx, std::to_string(px));
    ScheduleRebuild();
}

void SettingsForm::SetDockPosition(const char* value)
{
    pollux::SaveKey(pollux::kKeyDockPosition, value);
    ScheduleRebuild();
}

// ---------------------------------------------------------------------------
// Wallpaper & display
// ---------------------------------------------------------------------------
void SettingsForm::BuildWallpaperPanel(ui::VBox* panel)
{
    const pollux::Settings settings = pollux::Load();
    AddTitle(panel, "壁纸");

    ui::VBox* card = AddCard(panel);
    auto tilesOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* tiles = tilesOwner.get();
    tiles->SetAttribute("height", "96");
    tiles->SetAttribute("margin", "0,4,0,4");

    struct Wallpaper { const char* label; const char* value; const char* color; };
    const Wallpaper wallpapers[] = {
        { "海蓝", "blue",   "#FF6FA8DC" },
        { "紫霞", "purple", "#FF9B7CD8" },
        { "深夜", "dark",   "#FF3A3A46" },
        { "森林", "green",  "#FF6FAE8B" },
    };
    for (const Wallpaper& item : wallpapers) {
        const std::string value = item.value;
        const bool selected = settings.wallpaper == value;
        auto tileOwner = std::make_unique<ui::Button>(this);
        ui::Button* tile = tileOwner.get();
        tile->SetText(U8String(pollux::T(item.label)));
        tile->SetAttribute("font", "system_bold_14");
        tile->SetAttribute("text_align", "hcenter,vcenter");
        tile->SetAttribute("valign", "center");
        tile->SetAttribute("width", "128");
        tile->SetAttribute("height", "76");
        tile->SetAttribute("margin", "5,0,5,0");
        tile->SetAttribute("border_round", "10,10");
        tile->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(10, 10), false);
        tile->SetStateColorRound(ui::kControlStateHot, ui::UiSize(10, 10), false);
        tile->SetStateColor(ui::kControlStateNormal, item.color);
        tile->SetStateColor(ui::kControlStateHot, item.color);
        tile->SetStateTextColor(ui::kControlStateNormal, "#FFFFFFFF");
        tile->SetStateTextColor(ui::kControlStateHot, "#FFFFFFFF");
        if (selected) {
            tile->SetBorderColor(m_pal.accent);
            tile->SetAttribute("border_size", "3");
        }
        tile->SetAttribute("cursor_type", "hand");
        tile->AttachClick([this, value](const ui::EventArgs&) {
            ApplyWallpaper(value.c_str());
            return true;
        });
        tiles->AddOwnedItem(std::move(tileOwner));
    }
    card->AddOwnedItem(std::move(tilesOwner));

    ui::VBox* resolution = AddCard(panel);
    ui::HBox* row = AddRow(resolution, "分辨率", nullptr, 50);
    const char* resolutions[] = { "1920x1080", "1600x900", "1280x720" };
    for (const char* value : resolutions) {
        const std::string chosen = value;
        auto chipOwner = MakeChip(value, settings.resolution == chosen);
        ui::Button* chip = chipOwner.get();
        chip->AttachClick([this, chosen](const ui::EventArgs&) {
            ApplyResolution(chosen.c_str());
            return true;
        });
        row->AddOwnedItem(std::move(chipOwner));
    }

    AddNote(panel, "壁纸与分辨率由合成器绘制，切换时桌面立即更新。");
}

void SettingsForm::ApplyWallpaper(const char* name)
{
    pollux::SaveKey(pollux::kKeyWallpaper, name);
    NotifyCompositor();
    ScheduleRebuild();
}

void SettingsForm::ApplyResolution(const char* value)
{
    pollux::SaveKey(pollux::kKeyResolution, value);
    NotifyCompositor();
    ScheduleRebuild();
}

void SettingsForm::NotifyCompositor()
{
    pollux::NotifyCompositor();
}

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------
void SettingsForm::BuildNetworkPanel(ui::VBox* panel)
{
    AddTitle(panel, "网络");
    const NetworkInfo info = ReadNetwork();
    const bool wireless = info.name.compare(0, 4, "wlan") == 0;

    ui::VBox* card = AddCard(panel);
    ui::HBox* state = AddRow(card, wireless ? "Wi-Fi" : "以太网",
                             info.up ? "已连接" : "未连接", 50);
    auto dotOwner = std::make_unique<ui::Label>(this);
    ui::Label* dot = dotOwner.get();
    dot->SetText(U8String(info.up ? "●" : "○"));
    dot->SetAttribute("font", "system_16");
    dot->SetStateTextColor(ui::kControlStateNormal, info.up ? "#FF34C759" : m_pal.hint);
    dot->SetAttribute("width", "24");
    dot->SetAttribute("text_align", "hcenter,vcenter");
    dot->SetAttribute("valign", "center");
    dot->SetMouseEnabled(false);
    state->AddOwnedItem(std::move(dotOwner));

    AddDivider(card);
    AddRow(card, "接口", info.name.empty() ? "—" : info.name.c_str());
    AddDivider(card);
    AddRow(card, "IP 地址", info.address.empty() ? "—" : info.address.c_str());
    AddDivider(card);
    AddRow(card, "子网掩码", info.netmask.empty() ? "—" : info.netmask.c_str());
    AddDivider(card);
    AddRow(card, "MAC 地址", info.mac.empty() ? "—" : info.mac.c_str());

    auto actionsOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* actions = actionsOwner.get();
    actions->SetAttribute("height", "44");
    actions->SetAttribute("margin", "0,4,0,0");
    auto refreshOwner = MakeAction("刷新", true);
    ui::Button* refresh = refreshOwner.get();
    refresh->AttachClick([this](const ui::EventArgs&) {
        ShowSection(kNetwork);
        return true;
    });
    actions->AddOwnedItem(std::move(refreshOwner));
    auto wifiOwner = MakeAction("打开 Wi-Fi 设置…");
    ui::Button* wifi = wifiOwner.get();
    wifi->AttachClick([this](const ui::EventArgs&) {
        std::system("\"" POLLUX_BIN "/polluxdesk_wifi\" >/dev/null 2>&1 &");
        return true;
    });
    actions->AddOwnedItem(std::move(wifiOwner));
    panel->AddOwnedItem(std::move(actionsOwner));

    auto* proxy = AddCard(panel);
    const bool enabled = std::system("test -f \"$HOME/.config/polluxdesk/clash-enabled\"") == 0;
    const bool listening = std::system("nc -z -w 1 127.0.0.1 7897 >/dev/null 2>&1") == 0;
    AddRow(proxy, "Clash · 127.0.0.1:7897", listening ? "正在监听" : "未监听");
    AddDivider(proxy);
    AddRow(proxy, "应用代理", enabled ? "已开启" : "已关闭");
    AddDivider(proxy);
    AddRow(proxy, "TUN 接口", std::system("ifconfig -l | tr ' ' '\\n' | grep -Eq '^tun[0-9]+$'") == 0
        ? "已检测到" : "未检测到");
    auto toggleOwner = MakeAction(enabled ? "关闭代理" : "开启代理", true);
    auto* toggle = toggleOwner.get();
    toggle->SetEnabled(enabled || listening);
    toggle->AttachClick([this, enabled](const ui::EventArgs&) {
        const int result = std::system(enabled
            ? "rm -f \"$HOME/.config/polluxdesk/clash-enabled\""
            : "mkdir -p \"$HOME/.config/polluxdesk\" && touch \"$HOME/.config/polluxdesk/clash-enabled\"");
        ShowSection(kNetwork);
        if (result != 0) AddNote(m_pPanel, "无法保存代理设置，请检查配置目录权限。");
        return true;
    });
    panel->AddOwnedItem(std::move(toggleOwner));
    AddNote(panel, "更改后请新开终端，并完全退出再启动 Chromium。");

    auto* vpn = AddCard(panel);
    for (const std::string service : {"wireguard", "openvpn"}) {
        const std::string script = "/usr/local/etc/rc.d/" + service;
        struct stat st{};
        const bool installed = ::stat(script.c_str(), &st) == 0;
        const bool running = installed && std::system((script + " onestatus >/dev/null 2>&1").c_str()) == 0;
        if (service == "openvpn") AddDivider(vpn);
        AddRow(vpn, service == "wireguard" ? "WireGuard" : "OpenVPN",
               !installed ? "未安装" : running ? "服务运行中" : "未运行或状态未知");
        if (!installed) continue;
        for (const bool start : {true, false}) {
            auto buttonOwner = MakeAction(start ? "启动服务" : "停止服务");
            auto* button = buttonOwner.get();
            button->AttachClick([script, start](const ui::EventArgs&) {
                const std::string command = "wayst -e sh -c 'sudo " + script +
                    (start ? " onestart" : " onestop") + "; echo 按回车关闭; read answer' &";
                std::system(command.c_str());
                return true;
            });
            vpn->AddOwnedItem(std::move(buttonOwner));
        }
    }
    AddNote(panel, "VPN 使用系统已有配置。操作后点击刷新查看服务状态。");
}

// ---------------------------------------------------------------------------
// Wi-Fi
// ---------------------------------------------------------------------------
void SettingsForm::BuildWifiPanel(ui::VBox* panel)
{
    AddTitle(panel, "Wi-Fi");

    // The real state of the interface, not a switch that pretends.
    std::string ssid, address;
    const std::string interfaces = pollux::Run("ifconfig -l");
    size_t at = 0;
    while (at < interfaces.size()) {
        size_t end = interfaces.find_first_of(" \t\n", at);
        if (end == std::string::npos) {
            end = interfaces.size();
        }
        const std::string name = interfaces.substr(at, end - at);
        if (name.compare(0, 4, "wlan") == 0) {
            const std::string config = pollux::Run(("ifconfig " + name).c_str());
            const size_t ssidAt = config.find("ssid ");
            const size_t ssidEnd = config.find(" channel ", ssidAt);
            if (ssidAt != std::string::npos && ssidEnd != std::string::npos) {
                ssid = config.substr(ssidAt + 5, ssidEnd - ssidAt - 5);
            }
            const size_t inetAt = config.find("inet ");
            if (inetAt != std::string::npos) {
                const size_t ipEnd = config.find_first_of(" \t\n", inetAt + 5);
                address = config.substr(inetAt + 5, ipEnd - inetAt - 5);
            }
            break;
        }
        at = end + 1;
    }

    ui::VBox* card = AddCard(panel);
    ui::HBox* statusRow = AddRow(card, "Wi-Fi",
                                 ssid.empty() ? "未连接" : ssid.c_str(), 50);
    auto dotOwner = std::make_unique<ui::Label>(this);
    ui::Label* dot = dotOwner.get();
    dot->SetText(U8String(ssid.empty() ? "○" : "●"));
    dot->SetAttribute("font", "system_16");
    dot->SetStateTextColor(ui::kControlStateNormal, ssid.empty() ? m_pal.hint : "#FF34C759");
    dot->SetAttribute("width", "24");
    dot->SetAttribute("text_align", "hcenter,vcenter");
    dot->SetAttribute("valign", "center");
    dot->SetMouseEnabled(false);
    statusRow->AddOwnedItem(std::move(dotOwner));
    AddDivider(card);
    AddRow(card, "IP 地址", address.empty() ? "没有分配地址" : address.c_str());
    AddDivider(card);
    AddRow(card, "网络名称", ssid.empty() ? "—" : ssid.c_str());

    auto actionsOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* actions = actionsOwner.get();
    actions->SetAttribute("height", "44");
    actions->SetAttribute("margin", "0,4,0,0");
    auto openOwner = MakeAction("打开 Wi-Fi 设置…", true);
    ui::Button* open = openOwner.get();
    open->AttachClick([this](const ui::EventArgs&) {
        std::system("\"" POLLUX_BIN "/polluxdesk_wifi\" >/dev/null 2>&1 &");
        return true;
    });
    actions->AddOwnedItem(std::move(openOwner));
    auto refreshOwner = MakeAction("刷新");
    ui::Button* refresh = refreshOwner.get();
    refresh->AttachClick([this](const ui::EventArgs&) {
        ShowSection(kWifi);
        return true;
    });
    actions->AddOwnedItem(std::move(refreshOwner));
    panel->AddOwnedItem(std::move(actionsOwner));

    AddNote(panel, "扫描、选择网络和输入密码在「Wi-Fi」窗口里。");
}

// ---------------------------------------------------------------------------
// Language & Region
// ---------------------------------------------------------------------------
void SettingsForm::BuildLanguagePanel(ui::VBox* panel)
{
    AddTitle(panel, "语言与地区");
    const std::vector<std::string> preferred = pollux::PreferredLanguages();
    const std::string effective = pollux::EffectiveLanguage();

    ui::VBox* list = AddCard(panel);
    for (size_t i = 0; i < preferred.size(); ++i) {
        const std::string code = preferred[i];
        auto rowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* row = rowOwner.get();
        row->SetAttribute("height", "52");
    
        auto nameOwner = std::make_unique<ui::Button>(this);
        ui::Button* name = nameOwner.get();
        name->SetText(U8String(pollux::LanguageNativeName(code)));
        name->SetAttribute("font", "system_14");
        name->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        name->SetAttribute("text_align", "left,vcenter");
        name->SetAttribute("valign", "center");
        name->SetAttribute("width", "stretch");
        name->SetAttribute("height", "44");
        name->SetAttribute("text_padding", "2,0,0,0");
        name->SetStateColor(ui::kControlStateNormal, kClear);
        name->SetStateColor(ui::kControlStateHot, kClear);
        name->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        name->SetAttribute("cursor_type", "hand");
        name->AttachClick([this, code](const ui::EventArgs&) {
            SetPreferredLanguage(code);
            return true;
        });
        row->AddOwnedItem(std::move(nameOwner));

        if (code == effective) {
            auto checkOwner = MakeLabel("\xE2\x9C\x93", "system_bold_14",
                                         m_pal.accent.c_str());
            ui::Label* check = checkOwner.get();
            check->SetAttribute("width", "24");
            check->SetAttribute("text_align", "hcenter,vcenter");
            row->AddOwnedItem(std::move(checkOwner));
        } else {
            auto spacerOwner = MakeLabel("", "system_12", m_pal.hint.c_str());
            ui::Label* spacer = spacerOwner.get();
            spacer->SetAttribute("width", "24");
            row->AddOwnedItem(std::move(spacerOwner));
        }

        auto smallButton = [this](const char* glyph) {
            auto buttonOwner = std::make_unique<ui::Button>(this);
            ui::Button* button = buttonOwner.get();
            button->SetText(U8String(glyph));
            button->SetAttribute("font", "system_14");
            button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
            button->SetAttribute("text_align", "hcenter,vcenter");
            button->SetAttribute("valign", "center");
            button->SetAttribute("width", "28");
            button->SetAttribute("height", "26");
            button->SetAttribute("margin", "2,0,2,0");
            button->SetAttribute("border_round", "6,6");
            button->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(6, 6), false);
            button->SetStateColorRound(ui::kControlStateHot, ui::UiSize(6, 6), false);
            button->SetStateColor(ui::kControlStateNormal, kClear);
            button->SetStateColor(ui::kControlStateHot, m_pal.accentSoft);
            button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
            button->SetAttribute("cursor_type", "hand");
            return buttonOwner;
        };

        if (i > 0) {
            auto upOwner = smallButton("\xE2\x86\x91");
            ui::Button* up = upOwner.get();
            up->AttachClick([this, code](const ui::EventArgs&) {
                MoveLanguage(code, -1);
                return true;
            });
            row->AddOwnedItem(std::move(upOwner));
        }
        if (i + 1 < preferred.size()) {
            auto downOwner = smallButton("\xE2\x86\x93");
            ui::Button* down = downOwner.get();
            down->AttachClick([this, code](const ui::EventArgs&) {
                MoveLanguage(code, 1);
                return true;
            });
            row->AddOwnedItem(std::move(downOwner));
        }
        if (preferred.size() > 1) {
            auto removeOwner = smallButton("\xC3\x97");
            ui::Button* remove = removeOwner.get();
            remove->AttachClick([this, code](const ui::EventArgs&) {
                RemoveLanguage(code);
                return true;
            });
            row->AddOwnedItem(std::move(removeOwner));
        }

        list->AddOwnedItem(std::move(rowOwner));
        if (i + 1 < preferred.size()) {
            AddDivider(list);
        }
    }

    auto addRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* addRow = addRowOwner.get();
    addRow->SetAttribute("height", "44");
    auto addOwner = MakeAction(m_showLanguagePicker ? "完成" : "+ 添加语言…");
    ui::Button* add = addOwner.get();
    add->AttachClick([this](const ui::EventArgs&) {
        m_showLanguagePicker = !m_showLanguagePicker;
        ShowSection(kLanguage);
        return true;
    });
    addRow->AddOwnedItem(std::move(addOwner));
    list->AddOwnedItem(std::move(addRowOwner));

    AddNote(panel, "首选语言用于菜单与设置；更改后立即生效。");

    if (m_showLanguagePicker) {
        ui::VBox* picker = AddCard(panel);
        auto headingOwner = MakeLabel(pollux::T("添加语言").c_str(),
                                       "system_bold_12", m_pal.hint.c_str());
        ui::Label* heading = headingOwner.get();
        heading->SetAttribute("height", "28");
        picker->AddOwnedItem(std::move(headingOwner));
        bool any = false;
        for (const pollux::LanguageOption& option : pollux::kLanguages) {
            const std::string code = option.code;
            bool already = false;
            for (const std::string& existing : preferred) {
                if (existing == code) {
                    already = true;
                    break;
                }
            }
            if (already) {
                continue;
            }
            any = true;
            auto rowOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* row = rowOwner.get();
            row->SetAttribute("height", "44");
                    auto nameOwner = MakeLabel(option.nativeName, "system_14",
                                        m_pal.text.c_str());
                    ui::Label* name = nameOwner.get();
            name->SetAttribute("width", "stretch");
            row->AddOwnedItem(std::move(nameOwner));
            auto addButtonOwner = MakeAction("添加");
            ui::Button* addButton = addButtonOwner.get();
            addButton->AttachClick([this, code](const ui::EventArgs&) {
                AddLanguage(code);
                return true;
            });
            row->AddOwnedItem(std::move(addButtonOwner));
            picker->AddOwnedItem(std::move(rowOwner));
            AddDivider(picker);
        }
        if (!any) {
            auto noneOwner = MakeLabel("所有语言都已添加。", "system_12",
                                        m_pal.hint.c_str());
            ui::Label* none = noneOwner.get();
            none->SetAttribute("height", "32");
            picker->AddOwnedItem(std::move(noneOwner));
        }
    }

    // Region & time zone.
    ui::VBox* region = AddCard(panel);
    auto headingOwner = MakeLabel(pollux::T("地区").c_str(),
                                   "system_bold_12", m_pal.hint.c_str());
    ui::Label* heading = headingOwner.get();
    heading->SetAttribute("height", "30");
    region->AddOwnedItem(std::move(headingOwner));
    ui::HBox* zoneRow = AddRow(region, "时区",
                               pollux::EffectiveTimezone(pollux::Load()).c_str(), 46);
    auto timeOwner = MakeAction("日期与时间…");
    ui::Button* time = timeOwner.get();
    time->AttachClick([this](const ui::EventArgs&) {
        ShowSection(kDateTime);
        return true;
    });
    zoneRow->AddOwnedItem(std::move(timeOwner));

    AddNote(panel, "界面文字随首选语言切换；其他应用在下次打开时使用新的语言。");
}

void SettingsForm::SetPreferredLanguage(const std::string& code)
{
    std::vector<std::string> list = pollux::PreferredLanguages();
    list.erase(std::remove(list.begin(), list.end(), code), list.end());
    list.insert(list.begin(), code);
    pollux::SaveLanguagePreference(list);
    pollux::ApplyLanguage();
    ScheduleRebuild();
}

void SettingsForm::AddLanguage(const std::string& code)
{
    std::vector<std::string> list = pollux::PreferredLanguages();
    if (std::find(list.begin(), list.end(), code) == list.end()) {
        list.push_back(code);
        pollux::SaveLanguagePreference(list);
        pollux::ApplyLanguage();
    }
    m_showLanguagePicker = false;
    ScheduleRebuild();
}

void SettingsForm::RemoveLanguage(const std::string& code)
{
    std::vector<std::string> list = pollux::PreferredLanguages();
    if (list.size() <= 1) {
        return;
    }
    list.erase(std::remove(list.begin(), list.end(), code), list.end());
    pollux::SaveLanguagePreference(list);
    pollux::ApplyLanguage();
    ScheduleRebuild();
}

void SettingsForm::MoveLanguage(const std::string& code, int delta)
{
    std::vector<std::string> list = pollux::PreferredLanguages();
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i] != code) {
            continue;
        }
        const int target = static_cast<int>(i) + delta;
        if (target < 0 || target >= static_cast<int>(list.size())) {
            return;
        }
        std::swap(list[i], list[target]);
        break;
    }
    pollux::SaveLanguagePreference(list);
    pollux::ApplyLanguage();
    ScheduleRebuild();
}

// ---------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------
void SettingsForm::BuildKeyboardPanel(ui::VBox* panel)
{
    AddTitle(panel, "键盘");
    const std::string source = pollux::EffectiveInputSource();

    ui::VBox* sources = AddCard(panel);
    auto headingOwner = MakeLabel(pollux::T("输入源").c_str(),
                                   "system_bold_12", m_pal.hint.c_str());
    ui::Label* heading = headingOwner.get();
    heading->SetAttribute("height", "30");
    sources->AddOwnedItem(std::move(headingOwner));

    struct SourceRow { const char* label; const char* code; const char* detail; };
    const SourceRow rows[] = {
        { "English (ABC)", "en", "英语" },
        { "简体中文 · 拼音", "pinyin", "拼音" },
    };
    for (int i = 0; i < 2; ++i) {
        const std::string code = rows[i].code;
        const bool selected = source == code;
        auto rowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* row = rowOwner.get();
        row->SetAttribute("height", "48");
            auto nameOwner = std::make_unique<ui::Button>(this);
            ui::Button* name = nameOwner.get();
        name->SetText(U8String(pollux::T(rows[i].label)));
        name->SetAttribute("font", "system_14");
        name->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        name->SetAttribute("text_align", "left,vcenter");
        name->SetAttribute("valign", "center");
        name->SetAttribute("width", "stretch");
        name->SetAttribute("height", "40");
        name->SetStateColor(ui::kControlStateNormal, kClear);
        name->SetStateColor(ui::kControlStateHot, kClear);
        name->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        name->SetAttribute("cursor_type", "hand");
        name->AttachClick([this, code](const ui::EventArgs&) {
            SetInputSource(code.c_str());
            return true;
        });
        row->AddOwnedItem(std::move(nameOwner));
        auto checkOwner = MakeLabel(selected ? "\xE2\x9C\x93" : "",
                                     "system_bold_14", m_pal.accent.c_str());
        ui::Label* check = checkOwner.get();
        check->SetAttribute("width", "24");
        check->SetAttribute("text_align", "hcenter,vcenter");
        row->AddOwnedItem(std::move(checkOwner));
        sources->AddOwnedItem(std::move(rowOwner));
        if (i == 0) {
            AddDivider(sources);
        }
    }
    AddDivider(sources);
    ui::HBox* shortcut = AddRow(sources, "切换输入源", "Control + Space", 42);

    ui::VBox* test = AddCard(panel);
    auto testHeadingOwner = MakeLabel(pollux::T("试打").c_str(),
                                       "system_bold_12", m_pal.hint.c_str());
    ui::Label* testHeading = testHeadingOwner.get();
    testHeading->SetAttribute("height", "30");
    test->AddOwnedItem(std::move(testHeadingOwner));

    auto m_pImeTestOwner = std::make_unique<pollux::ImeRichEdit>(this);
    m_pImeTest = m_pImeTestOwner.get();
    m_pImeTest->SetAttribute("width", "stretch");
    m_pImeTest->SetAttribute("height", "40");
    m_pImeTest->SetAttribute("valign", "center");
    m_pImeTest->SetAttribute("border_round", "8,8");
    m_pImeTest->SetAttribute("border_size", "1");
    m_pImeTest->SetAttribute("text_padding", "10,0,10,0");
    m_pImeTest->SetFontId("system_14");
    m_pImeTest->SetBkColor(m_pal.fieldBg);
    m_pImeTest->SetBorderColor(m_pal.cardBorder);
    m_pImeTest->SetTextColor(m_pal.text);
    m_pImeTest->onSourceChanged = [this](bool) {
        ScheduleRebuild();
    };
    auto fieldRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* fieldRow = fieldRowOwner.get();
    fieldRow->SetAttribute("height", "52");
    auto fieldNameOwner = MakeLabel(pollux::T("在这里输入").c_str(),
                                     "system_14", m_pal.text.c_str());
    ui::Label* fieldName = fieldNameOwner.get();
    fieldName->SetAttribute("width", "110");
    fieldRow->AddOwnedItem(std::move(fieldNameOwner));
    m_pImeTest->SetAttribute("width", "stretch");
    fieldRow->AddOwnedItem(std::move(m_pImeTestOwner));
    test->AddOwnedItem(std::move(fieldRowOwner));

    auto m_pImeStatusOwner = MakeLabel("", "system_12", m_pal.hint.c_str());
    m_pImeStatus = m_pImeStatusOwner.get();
    m_pImeStatus->SetAttribute("height", "30");
    test->AddOwnedItem(std::move(m_pImeStatusOwner));
    RefreshKeyboardStatus();
    // Opening the panel to try the input method should not require hunting for
    // the field first: the try-here box takes the caret immediately.
    m_pImeTest->SetFocus();

    AddNote(panel, "输入拼音后按空格选字，数字键选候选，Esc 取消。拼音输入在所有 PolluxOS 窗口内生效；终端等自绘窗口暂不支持。");

    ui::VBox* gesture = AddCard(panel);
    auto gestureTitleOwner = MakeLabel("触屏手势", "system_bold_12",
                                        m_pal.hint.c_str());
    ui::Label* gestureTitle = gestureTitleOwner.get();
    gestureTitle->SetAttribute("height", "30");
    gesture->AddOwnedItem(std::move(gestureTitleOwner));
    const int twoFingerValues[] = { 0, 1, 2 };
    const char* twoFingerNames[] = { "自动", "开启", "关闭" };
    AddPowerChoice(gesture, "双指轻点 = 右键", "two_finger_tap",
                   pollux::Load().twoFingerTap, twoFingerValues,
                   twoFingerNames, 3);
    AddNote(panel, "自动：连接键盘时关闭，无键盘时开启；也可强制开启或关闭。");
}

void SettingsForm::SetInputSource(const char* code)
{
    if (code == nullptr || code[0] == '\0') {
        return;
    }
    pollux::SetImeInputEnabled(std::string(code) != "en");
    ScheduleRebuild();
}

void SettingsForm::RefreshKeyboardStatus()
{
    if (m_pImeStatus == nullptr) {
        return;
    }
    const bool pinyin = pollux::ImeInputEnabled();
    m_pImeStatus->SetText(U8String(pollux::T("当前输入源：")) +
                          U8String(pollux::T(pinyin ? "简体中文 · 拼音"
                                                    : "English (ABC)")));
}

// ---------------------------------------------------------------------------
// Date & Time
// ---------------------------------------------------------------------------
void SettingsForm::BuildDateTimePanel(ui::VBox* panel)
{
    m_editEpoch = std::time(nullptr);
    m_editDirty = false;
    m_zone = pollux::Load().timezone;
    m_pendingToken.clear();
    m_pendingKind = 0;

    struct tm now;
    ::localtime_r(&m_editEpoch, &now);
    m_calYear = now.tm_year + 1900;
    m_calMonth = now.tm_mon + 1;
    for (ui::Button*& day : m_calendarDays) {
        day = nullptr;
    }

    AddTitle(panel, "日期与时间");

    ui::VBox* clockCard = AddCard(panel);

    // Calendar on the left, editable time on the right.  The old arrow
    // stepper made a wrong year a two-click affair and a wrong day up to 31,
    // and nothing showed the weekday layout; a real month grid plus a typed
    // time is both faster and easier to read.
    auto bodyOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* body = bodyOwner.get();
    body->SetAttribute("height", "auto");
    body->SetAttribute("width", "stretch");
    clockCard->AddOwnedItem(std::move(bodyOwner));

    // --- calendar ---------------------------------------------------------
    auto calendarOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* calendar = calendarOwner.get();
    calendar->SetAttribute("width", "294");
    calendar->SetAttribute("height", "auto");
    body->AddOwnedItem(std::move(calendarOwner));

    auto navOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* nav = navOwner.get();
    nav->SetAttribute("height", "30");
    nav->SetAttribute("width", "stretch");
    calendar->AddOwnedItem(std::move(navOwner));

    auto makeNav = [this](const char* text, int width) {
        auto buttonOwner = std::make_unique<ui::Button>(this);
        ui::Button* button = buttonOwner.get();
        button->SetText(U8String(text));
        button->SetAttribute("font", "system_14");
        button->SetAttribute("text_align", "hcenter,vcenter");
        button->SetAttribute("valign", "center");
        button->SetAttribute("width", std::to_string(width));
        button->SetAttribute("height", "26");
        button->SetAttribute("margin", "0,0,4,0");
        button->SetAttribute("border_round", "7,7");
        button->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(7, 7), false);
        button->SetStateColorRound(ui::kControlStateHot, ui::UiSize(7, 7), false);
        button->SetStateColor(ui::kControlStateNormal, m_pal.fieldBg);
        button->SetStateColor(ui::kControlStateHot, m_pal.accentSoft);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
        button->SetAttribute("cursor_type", "hand");
        return buttonOwner;
    };

    auto prevOwner = makeNav("<", 28);
    ui::Button* prev = prevOwner.get();
    prev->AttachClick([this](const ui::EventArgs&) {
        StepCalendarMonth(-1);
        return true;
    });
    nav->AddOwnedItem(std::move(prevOwner));

    auto m_pCalendarMonthOwner = std::make_unique<ui::Label>(this);
    m_pCalendarMonth = m_pCalendarMonthOwner.get();
    m_pCalendarMonth->SetAttribute("font", "system_13");
    m_pCalendarMonth->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
    m_pCalendarMonth->SetAttribute("text_align", "hcenter,vcenter");
    m_pCalendarMonth->SetAttribute("width", "stretch");
    m_pCalendarMonth->SetAttribute("valign", "center");
    m_pCalendarMonth->SetMouseEnabled(false);
    nav->AddOwnedItem(std::move(m_pCalendarMonthOwner));

    auto nextOwner = makeNav(">", 28);
    ui::Button* next = nextOwner.get();
    next->AttachClick([this](const ui::EventArgs&) {
        StepCalendarMonth(1);
        return true;
    });
    nav->AddOwnedItem(std::move(nextOwner));

    auto todayOwner = makeNav("今天", 46);
    ui::Button* today = todayOwner.get();
    today->SetAttribute("margin", "0,0,0,0");
    today->SetAttribute("font", "system_12");
    today->AttachClick([this](const ui::EventArgs&) {
        JumpCalendarToToday();
        return true;
    });
    nav->AddOwnedItem(std::move(todayOwner));

    auto weekdaysOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* weekdays = weekdaysOwner.get();
    weekdays->SetAttribute("height", "22");
    weekdays->SetAttribute("width", "stretch");
    weekdays->SetAttribute("margin", "0,2,0,0");
    for (int i = 0; i < 7; ++i) {
        auto nameOwner = std::make_unique<ui::Label>(this);
        ui::Label* name = nameOwner.get();
        name->SetText(U8String(pollux::WeekdayNarrow(i)));
        name->SetAttribute("font", "system_12");
        name->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
        name->SetAttribute("text_align", "hcenter,vcenter");
        name->SetAttribute("width", "38");
        name->SetAttribute("height", "20");
        name->SetAttribute("margin", "2,0,2,0");
        name->SetMouseEnabled(false);
        weekdays->AddOwnedItem(std::move(nameOwner));
    }
    calendar->AddOwnedItem(std::move(weekdaysOwner));

    for (int row = 0; row < 6; ++row) {
        auto pRowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pRow = pRowOwner.get();
        pRow->SetAttribute("height", "30");
        pRow->SetAttribute("width", "stretch");
        for (int col = 0; col < 7; ++col) {
            auto dayOwner = std::make_unique<ui::Button>(this);
            ui::Button* day = dayOwner.get();
            day->SetAttribute("font", "system_13");
            day->SetAttribute("text_align", "hcenter,vcenter");
            day->SetAttribute("valign", "center");
            day->SetAttribute("width", "38");
            day->SetAttribute("height", "28");
            day->SetAttribute("margin", "2,1,2,1");
            day->SetAttribute("cursor_type", "hand");
            day->SetStateColor(ui::kControlStateNormal, kClear);
            day->SetStateColor(ui::kControlStateHot, m_pal.accentSoft);
            day->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
            day->SetStateTextColor(ui::kControlStateHot, m_pal.text);
            day->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(8, 8), false);
            day->SetStateColorRound(ui::kControlStateHot, ui::UiSize(8, 8), false);
            day->SetAttribute("border_round", "8,8");
            const int slot = row * 7 + col;
            day->AttachClick([this, slot](const ui::EventArgs&) {
                SelectCalendarDay(slot);
                return true;
            });
            pRow->AddOwnedItem(std::move(dayOwner));
            m_calendarDays[slot] = day;
        }
        calendar->AddOwnedItem(std::move(pRowOwner));
    }

    // --- editable time ----------------------------------------------------
    auto sideOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* side = sideOwner.get();
    side->SetAttribute("width", "stretch");
    side->SetAttribute("height", "auto");
    side->SetAttribute("margin", "18,0,0,0");
    body->AddOwnedItem(std::move(sideOwner));

    auto m_pEditTimeOwner = std::make_unique<ui::Label>(this);
    m_pEditTime = m_pEditTimeOwner.get();
    m_pEditTime->SetAttribute("font", "system_bold_22");
    m_pEditTime->SetAttribute("text_align", "left,vcenter");
    m_pEditTime->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
    m_pEditTime->SetAttribute("height", "36");
    m_pEditTime->SetMouseEnabled(false);
    side->AddOwnedItem(std::move(m_pEditTimeOwner));

    auto m_pEditDateOwner = std::make_unique<ui::Label>(this);
    m_pEditDate = m_pEditDateOwner.get();
    m_pEditDate->SetAttribute("font", "system_14");
    m_pEditDate->SetAttribute("text_align", "left,vcenter");
    m_pEditDate->SetStateTextColor(ui::kControlStateNormal, m_pal.text);
    m_pEditDate->SetAttribute("height", "24");
    m_pEditDate->SetMouseEnabled(false);
    side->AddOwnedItem(std::move(m_pEditDateOwner));

    auto m_pNowLineOwner = std::make_unique<ui::Label>(this);
    m_pNowLine = m_pNowLineOwner.get();
    m_pNowLine->SetAttribute("font", "system_12");
    m_pNowLine->SetAttribute("text_align", "left,vcenter");
    m_pNowLine->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
    m_pNowLine->SetAttribute("height", "22");
    m_pNowLine->SetMouseEnabled(false);
    side->AddOwnedItem(std::move(m_pNowLineOwner));

    auto timeHeadingOwner = MakeLabel(pollux::T("时间").c_str(),
                                       "system_bold_12", m_pal.hint.c_str());
    ui::Label* timeHeading = timeHeadingOwner.get();
    timeHeading->SetAttribute("height", "30");
    timeHeading->SetAttribute("margin", "0,8,0,0");
    side->AddOwnedItem(std::move(timeHeadingOwner));

    auto timeRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* timeRow = timeRowOwner.get();
    timeRow->SetAttribute("height", "42");
    timeRow->SetAttribute("width", "stretch");
    side->AddOwnedItem(std::move(timeRowOwner));

    auto m_pTimeInputOwner = std::make_unique<ui::RichEdit>(this);
    m_pTimeInput = m_pTimeInputOwner.get();
    m_pTimeInput->SetAttribute("width", "132");
    m_pTimeInput->SetAttribute("height", "38");
    m_pTimeInput->SetAttribute("valign", "center");
    m_pTimeInput->SetAttribute("single_line", "true");
    m_pTimeInput->SetAttribute("want_return", "false");
    m_pTimeInput->SetAttribute("limit_chars", "0123456789:");
    m_pTimeInput->SetAttribute("limit_text", "8");
    m_pTimeInput->SetAttribute("border_round", "8,8");
    m_pTimeInput->SetAttribute("border_size", "1");
    m_pTimeInput->SetAttribute("text_padding", "10,0,10,0");
    m_pTimeInput->SetFontId("system_16");
    m_pTimeInput->SetBkColor(m_pal.fieldBg);
    m_pTimeInput->SetBorderColor(m_pal.cardBorder);
    m_pTimeInput->SetTextColor(m_pal.text);
    m_pTimeInput->SetTextNoEvent(FormatTimeInput(now));
    m_pTimeInput->AttachTextChanged([this](const ui::EventArgs&) {
        m_editDirty = true;
        ApplyTimeInput(false);
        return true;
    });
    timeRow->AddOwnedItem(std::move(m_pTimeInputOwner));

    auto formatOwner = MakeLabel("HH:MM:SS", "system_12", m_pal.hint.c_str());
    ui::Label* format = formatOwner.get();
    format->SetAttribute("margin", "10,0,0,0");
    format->SetAttribute("valign", "center");
    timeRow->AddOwnedItem(std::move(formatOwner));

    auto timeActionsOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* timeActions = timeActionsOwner.get();
    timeActions->SetAttribute("height", "38");
    timeActions->SetAttribute("width", "stretch");
    timeActions->SetAttribute("margin", "0,4,0,0");
    auto nowButtonOwner = MakeChip("现在", false, 64);
    ui::Button* nowButton = nowButtonOwner.get();
    nowButton->AttachClick([this](const ui::EventArgs&) {
        SetEditNow("已回到当前时间");
        return true;
    });
    timeActions->AddOwnedItem(std::move(nowButtonOwner));
    side->AddOwnedItem(std::move(timeActionsOwner));

    // --- apply / sync / revert -------------------------------------------
    auto actionsOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* actions = actionsOwner.get();
    actions->SetAttribute("height", "42");
    actions->SetAttribute("margin", "2,8,0,0");
    clockCard->AddOwnedItem(std::move(actionsOwner));

    auto applyOwner = MakeAction("应用时间", true);
    ui::Button* apply = applyOwner.get();
    apply->AttachClick([this](const ui::EventArgs&) {
        ApplySystemTime();
        return true;
    });
    actions->AddOwnedItem(std::move(applyOwner));

    auto syncOwner = MakeAction("网络同步");
    ui::Button* sync = syncOwner.get();
    sync->AttachClick([this](const ui::EventArgs&) {
        SyncNetworkTime();
        return true;
    });
    actions->AddOwnedItem(std::move(syncOwner));

    auto revertOwner = MakeAction("还原");
    ui::Button* revert = revertOwner.get();
    revert->AttachClick([this](const ui::EventArgs&) {
        SetEditNow("已还原为当前时间");
        return true;
    });
    actions->AddOwnedItem(std::move(revertOwner));

    auto m_pTimeStatusOwner = std::make_unique<ui::Label>(this);
    m_pTimeStatus = m_pTimeStatusOwner.get();
    m_pTimeStatus->SetAttribute("font", "system_12");
    m_pTimeStatus->SetAttribute("text_align", "left,vcenter");
    m_pTimeStatus->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
    m_pTimeStatus->SetAttribute("height", "24");
    m_pTimeStatus->SetMouseEnabled(false);
    clockCard->AddOwnedItem(std::move(m_pTimeStatusOwner));

    // Time zone: the desktop's clock can follow this without root (TZ is a
    // per-process setting), which is what makes it work on a machine where
    // the time service has not been enabled.
    ui::VBox* zoneCard = AddCard(panel);
    auto zoneHeadOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* zoneHead = zoneHeadOwner.get();
    zoneHead->SetAttribute("height", "30");
    zoneHead->AddOwnedItem(MakeLabel(pollux::T("时区").c_str(), "system_bold_12",
                                m_pal.hint.c_str()));
    auto m_pZoneLineOwner = std::make_unique<ui::Label>(this);
    m_pZoneLine = m_pZoneLineOwner.get();
    m_pZoneLine->SetAttribute("font", "system_12");
    m_pZoneLine->SetAttribute("text_align", "right,vcenter");
    m_pZoneLine->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
    m_pZoneLine->SetAttribute("width", "stretch");
    m_pZoneLine->SetAttribute("valign", "center");
    m_pZoneLine->SetMouseEnabled(false);
    zoneHead->AddOwnedItem(std::move(m_pZoneLineOwner));
    zoneCard->AddOwnedItem(std::move(zoneHeadOwner));

    constexpr int kZoneColumns = 5;
    const int zoneRows = (pollux::kTimezoneCount + kZoneColumns - 1) / kZoneColumns;
    for (int row = 0; row < zoneRows; ++row) {
        auto pRowOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pRow = pRowOwner.get();
        pRow->SetAttribute("height", "36");
        for (int col = 0; col < kZoneColumns; ++col) {
            const int index = row * kZoneColumns + col;
            if (index >= pollux::kTimezoneCount) {
                break;
            }
            auto pZoneOwner = MakeChip(
                pollux::T(pollux::kTimezones[index].label).c_str(), false, 118);
            ui::Button* pZone = pZoneOwner.get();
            const std::string zone = pollux::kTimezones[index].zone;
            pZone->AttachClick([this, zone](const ui::EventArgs&) {
                SelectTimezone(zone);
                return true;
            });
            pRow->AddOwnedItem(std::move(pZoneOwner));
            m_pZoneButtons[index] = pZone;
        }
        zoneCard->AddOwnedItem(std::move(pRowOwner));
    }

    AddNote(panel, "点日历选择日期、输入时间后按「应用时间」；选时区立即改变桌面时钟，修改系统时间需要 pollux-timed 服务。");

    RefreshTimeEditor();
    SyncTimeInput();

    // Two ticks a second so the seconds line and any pending reply are fresh
    // without rebuilding the panel.
    constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
    m_timeTimerId = ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        UpdateDateTimeClock();
    }, 500, kRepeatForSession);
}

void SettingsForm::UpdateDateTimeClock()
{
    if (m_pNowLine == nullptr) {
        StopDateTimeTimer();
        return;
    }

    const time_t now = std::time(nullptr);
    if (!m_editDirty) {
        m_editEpoch = now;
        // Keep the typed field in step with the live clock, but never while
        // the caret is in it: rewriting the text under the cursor would eat
        // what the user is typing.
        if (m_pTimeInput != nullptr && !m_pTimeInput->IsFocused()) {
            SyncTimeInput();
        }
    }

    struct tm edit;
    ::localtime_r(&m_editEpoch, &edit);
    if (m_pEditTime != nullptr) {
        const std::string clock = pollux::FormatClock(edit, true);
        if (m_pEditTime->GetText() != U8String(clock)) {
            m_pEditTime->SetText(U8String(clock));
        }
    }
    if (m_pEditDate != nullptr) {
        const std::string date = pollux::FormatDateLine(edit);
        if (m_pEditDate->GetText() != U8String(date)) {
            m_pEditDate->SetText(U8String(date));
        }
    }

    struct tm real;
    ::localtime_r(&now, &real);
    const std::string line = pollux::T("系统当前 ") +
                             pollux::FormatDateLine(real) + " " +
                             pollux::FormatClock(real, true);
    m_pNowLine->SetText(U8String(line));

    PollTimedRequest();
}

// Parse the time field into m_editEpoch, keeping the calendar's date.  A
// half-typed value is ignored while typing (announce == false); Apply turns
// the same failure into a visible message instead of silently doing nothing.
bool SettingsForm::ApplyTimeInput(bool announce)
{
    if (m_pTimeInput == nullptr) {
        return false;
    }
    int hour = 0;
    int minute = 0;
    int second = 0;
    if (!ParseTimeOfDay(m_pTimeInput->GetText(), &hour, &minute, &second)) {
        if (announce) {
            SetTimeStatus(pollux::T("时间格式无效，请使用 HH:MM 或 HH:MM:SS").c_str(),
                          true);
        }
        return false;
    }

    struct tm edit;
    ::localtime_r(&m_editEpoch, &edit);
    if (edit.tm_hour == hour && edit.tm_min == minute && edit.tm_sec == second) {
        return true;
    }
    edit.tm_hour = hour;
    edit.tm_min = minute;
    edit.tm_sec = second;
    edit.tm_isdst = -1;           // let mktime decide around DST edges
    const time_t next = ::mktime(&edit);
    if (next == static_cast<time_t>(-1)) {
        if (announce) {
            SetTimeStatus(pollux::T("无法换算该时间").c_str(), true);
        }
        return false;
    }
    m_editEpoch = next;
    m_editDirty = true;
    RefreshTimeEditor();
    return true;
}

void SettingsForm::SyncTimeInput()
{
    if (m_pTimeInput == nullptr) {
        return;
    }
    struct tm edit;
    ::localtime_r(&m_editEpoch, &edit);
    const std::string text = FormatTimeInput(edit);
    if (m_pTimeInput->GetText() != text) {
        m_pTimeInput->SetTextNoEvent(text);
    }
}

void SettingsForm::SetEditNow(const char* statusKey)
{
    m_editDirty = false;
    m_editEpoch = std::time(nullptr);
    struct tm now;
    ::localtime_r(&m_editEpoch, &now);
    m_calYear = now.tm_year + 1900;
    m_calMonth = now.tm_mon + 1;
    RefreshTimeEditor();
    SyncTimeInput();
    if (statusKey != nullptr) {
        SetTimeStatus(pollux::T(statusKey).c_str(), false);
    }
}

void SettingsForm::RefreshTimeEditor()
{
    if (m_pEditTime == nullptr) {
        return;
    }

    struct tm edit;
    ::localtime_r(&m_editEpoch, &edit);
    m_pEditTime->SetText(U8String(pollux::FormatClock(edit, true)));
    m_pEditDate->SetText(U8String(pollux::FormatDateLine(edit)));

    for (int i = 0; i < pollux::kTimezoneCount; ++i) {
        ui::Button* button = m_pZoneButtons[i];
        if (button == nullptr) {
            continue;
        }
        const bool selected = m_zone == pollux::kTimezones[i].zone;
        button->SetStateColor(ui::kControlStateNormal,
                              selected ? m_pal.accent : m_pal.fieldBg);
        button->SetStateTextColor(ui::kControlStateNormal,
                                  selected ? "#FFFFFFFF" : m_pal.text);
    }
    if (m_pZoneLine != nullptr) {
        const std::string zone =
            m_zone.empty() ? pollux::SystemTimezoneName() : m_zone;
        m_pZoneLine->SetText(U8String(pollux::T("当前 ")) + U8String(zone));
    }
    UpdateCalendarGrid();
}

void SettingsForm::UpdateCalendarGrid()
{
    if (m_pCalendarMonth == nullptr || m_calendarDays[0] == nullptr) {
        return;
    }

    m_pCalendarMonth->SetText(U8String(
        pollux::FormatMonthLine(m_calYear, m_calMonth)));

    const int lead = CalendarLead(m_calYear, m_calMonth);
    const int days = DaysInMonth(m_calYear, m_calMonth);

    struct tm selected;
    ::localtime_r(&m_editEpoch, &selected);
    const int selYear = selected.tm_year + 1900;
    const int selMonth = selected.tm_mon + 1;
    const int selDay = selected.tm_mday;

    const time_t now = std::time(nullptr);
    struct tm today;
    ::localtime_r(&now, &today);
    const int todayYear = today.tm_year + 1900;
    const int todayMonth = today.tm_mon + 1;
    const int todayDay = today.tm_mday;

    for (int slot = 0; slot < 42; ++slot) {
        ui::Button* day = m_calendarDays[slot];
        if (day == nullptr) {
            continue;
        }
        const int number = slot - lead + 1;
        if (number < 1 || number > days) {
            day->SetText(U8String());
            day->SetEnabled(false);
            day->SetStateColor(ui::kControlStateNormal, kClear);
            day->SetStateColor(ui::kControlStateHot, kClear);
            day->SetAttribute("cursor_type", "arrow");
            continue;
        }

        day->SetEnabled(true);
        day->SetText(U8String(std::to_string(number)));
        day->SetAttribute("cursor_type", "hand");

        const bool isToday = m_calYear == todayYear &&
                             m_calMonth == todayMonth &&
                             number == todayDay;
        const bool isSelected = m_calYear == selYear &&
                                m_calMonth == selMonth &&
                                number == selDay;
        day->SetStateColor(ui::kControlStateNormal,
                           isSelected ? m_pal.accent : kClear);
        day->SetStateColor(ui::kControlStateHot,
                           isSelected ? m_pal.accent : m_pal.accentSoft);
        day->SetStateTextColor(ui::kControlStateNormal,
                               isSelected ? "#FFFFFFFF"
                                          : (isToday ? m_pal.accent : m_pal.text));
        day->SetStateTextColor(ui::kControlStateHot,
                               isSelected ? "#FFFFFFFF" : m_pal.text);
    }
}

void SettingsForm::SelectCalendarDay(int slot)
{
    const int lead = CalendarLead(m_calYear, m_calMonth);
    const int days = DaysInMonth(m_calYear, m_calMonth);
    const int number = slot - lead + 1;
    if (number < 1 || number > days) {
        return;
    }

    struct tm edit;
    ::localtime_r(&m_editEpoch, &edit);

    // A valid entry in the time field wins over the old hour, so choosing a
    // date keeps the time the user just typed; an unfinished one is replaced
    // by whatever the panel last had, so Apply cannot fail on stale text.
    int hour = edit.tm_hour;
    int minute = edit.tm_min;
    int second = edit.tm_sec;
    int parsedHour = 0;
    int parsedMinute = 0;
    int parsedSecond = 0;
    if (m_pTimeInput != nullptr &&
        ParseTimeOfDay(m_pTimeInput->GetText(), &parsedHour, &parsedMinute,
                       &parsedSecond)) {
        hour = parsedHour;
        minute = parsedMinute;
        second = parsedSecond;
    }

    edit.tm_year = m_calYear - 1900;
    edit.tm_mon = m_calMonth - 1;
    edit.tm_mday = number;
    edit.tm_hour = hour;
    edit.tm_min = minute;
    edit.tm_sec = second;
    edit.tm_isdst = -1;
    const time_t next = ::mktime(&edit);
    if (next == static_cast<time_t>(-1)) {
        return;
    }

    m_editEpoch = next;
    m_editDirty = true;
    RefreshTimeEditor();
    SyncTimeInput();
    SetTimeStatus(pollux::T("已选择日期，按「应用时间」写入系统时钟").c_str(), false);
}

void SettingsForm::StepCalendarMonth(int delta)
{
    int year = m_calYear;
    int month = m_calMonth + delta;
    while (month < 1) {
        month += 12;
        --year;
    }
    while (month > 12) {
        month -= 12;
        ++year;
    }
    m_calYear = year;
    m_calMonth = month;
    UpdateCalendarGrid();
}

void SettingsForm::JumpCalendarToToday()
{
    const time_t now = std::time(nullptr);
    struct tm today;
    ::localtime_r(&now, &today);

    // "今天" moves the date, not the clock: a time already typed stays.
    int hour = today.tm_hour;
    int minute = today.tm_min;
    int second = today.tm_sec;
    int parsedHour = 0;
    int parsedMinute = 0;
    int parsedSecond = 0;
    if (m_pTimeInput != nullptr &&
        ParseTimeOfDay(m_pTimeInput->GetText(), &parsedHour, &parsedMinute,
                       &parsedSecond)) {
        hour = parsedHour;
        minute = parsedMinute;
        second = parsedSecond;
    }

    today.tm_hour = hour;
    today.tm_min = minute;
    today.tm_sec = second;
    today.tm_isdst = -1;
    const time_t next = ::mktime(&today);
    if (next == static_cast<time_t>(-1)) {
        return;
    }
    m_editEpoch = next;
    m_editDirty = true;
    m_calYear = today.tm_year + 1900;
    m_calMonth = today.tm_mon + 1;
    RefreshTimeEditor();
    SyncTimeInput();
    SetTimeStatus(pollux::T("已选择日期，按「应用时间」写入系统时钟").c_str(), false);
}

void SettingsForm::SelectTimezone(const std::string& zone)
{
    if (zone == m_zone) {
        return;
    }
    m_zone = zone;
    pollux::SaveKey(pollux::kKeyTimezone, zone);
    pollux::ApplyTimezone(zone);
    if (!zone.empty() && pollux::TimedServiceRunning()) {
        pollux::TimedSend("zone", zone);
    }
    RefreshTimeEditor();
    SetTimeStatus(U8String(pollux::T("时区已切换为 ")) +
                      U8String(pollux::EffectiveTimezone(pollux::Load())),
                  false);
}

void SettingsForm::ApplySystemTime()
{
    if (m_pendingKind != 0) {
        return;
    }
    if (!ApplyTimeInput(true)) {
        return;
    }
    char epoch[32];
    std::snprintf(epoch, sizeof(epoch), "%lld",
                  static_cast<long long>(m_editEpoch));
    StartTimedRequest("set", epoch, 1);
}

void SettingsForm::SyncNetworkTime()
{
    if (m_pendingKind != 0) {
        return;
    }
    StartTimedRequest("ntp", "", 2);
}

bool SettingsForm::StartTimedRequest(const char* op, const std::string& arg, int kind)
{
    if (!pollux::TimedServiceRunning()) {
        SetTimeStatus(pollux::T("时间服务未运行：需要 root 启动一次 pollux-timed").c_str(), true);
        return false;
    }
    const std::string token = pollux::TimedSend(op, arg);
    if (token.empty()) {
        SetTimeStatus(pollux::T("无法连接 pollux-timed 服务").c_str(), true);
        return false;
    }
    m_pendingToken = token;
    m_pendingKind = kind;
    m_pendingDeadlineMs = NowMs() + (kind == 2 ? 40000ULL : 15000ULL);
    SetTimeStatus(kind == 2 ? pollux::T("正在与网络时间同步…").c_str()
                            : pollux::T("正在设置系统时间…").c_str(),
                  false);
    return true;
}

void SettingsForm::PollTimedRequest()
{
    if (m_pendingToken.empty()) {
        return;
    }
    bool ok = false;
    std::string message;
    if (pollux::TimedAnswer(m_pendingToken, &ok, &message)) {
        const int kind = m_pendingKind;
        m_pendingToken.clear();
        m_pendingKind = 0;
        if (!ok) {
            SetTimeStatus(U8String(pollux::T("失败：")) + U8String(message), true);
            return;
        }
        m_editDirty = false;
        m_editEpoch = std::time(nullptr);
        struct tm now;
        ::localtime_r(&m_editEpoch, &now);
        m_calYear = now.tm_year + 1900;
        m_calMonth = now.tm_mon + 1;
        RefreshTimeEditor();
        SyncTimeInput();
        SetTimeStatus(kind == 2 ? pollux::T("已与网络时间同步").c_str()
                                : pollux::T("系统时间已更新").c_str(),
                      false);
        return;
    }
    if (NowMs() > m_pendingDeadlineMs) {
        m_pendingToken.clear();
        m_pendingKind = 0;
        SetTimeStatus(pollux::T("时间服务没有响应").c_str(), true);
    }
}

void SettingsForm::SetTimeStatus(const U8String& text, bool error)
{
    if (m_pTimeStatus == nullptr) {
        return;
    }
    m_pTimeStatus->SetText(text);
    m_pTimeStatus->SetStateTextColor(ui::kControlStateNormal,
                                     error ? m_pal.danger : m_pal.hint);
}

void SettingsForm::StopDateTimeTimer()
{
    if (m_timeTimerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_timeTimerId);
        m_timeTimerId = 0;
    }
}

// ---------------------------------------------------------------------------
// Battery & power
// ---------------------------------------------------------------------------
void SettingsForm::AddPowerChoice(ui::VBox* card, const char* label,
                                  const char* key, int current,
                                  const int* values,
                                  const char* const* names, int count)
{
    ui::HBox* row = AddRow(card, label, nullptr, 44);
    for (int i = 0; i < count; ++i) {
        const int value = values[i];
        auto chipOwner = MakeChip(names[i], current == value);
        ui::Button* chip = chipOwner.get();
        // Nine time choices share one row, so the default 12px side padding
        // would push them past the card edge in English.
        chip->SetAttribute("text_padding", "6,0,6,0");
        chip->AttachClick([this, key, value](const ui::EventArgs&) {
            pollux::SaveKey(key, std::to_string(value));
            pollux::NotifyCompositor();
            ScheduleRebuild();
            return true;
        });
        row->AddOwnedItem(std::move(chipOwner));
    }
}

void SettingsForm::StartPowerTimer()
{
    if (m_powerTimerId != 0) {
        return;
    }
    // The status card follows a charge/discharge, but the panel's choices do
    // not depend on it; two seconds is enough to feel live without reading
    // acpiconf every frame.
    m_powerTimerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { RefreshBatteryStatus(); },
        2000, 0x7FFFFFFF);
}

void SettingsForm::StopPowerTimer()
{
    if (m_powerTimerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_powerTimerId);
        m_powerTimerId = 0;
    }
}

void SettingsForm::BuildBatteryPanel(ui::VBox* panel)
{
    const pollux::Settings settings = pollux::Load();
    m_batteryHealth = pollux::ReadBatteryHealth();

    AddTitle(panel, "电源");

    ui::VBox* status = AddCard(panel);
    auto bodyOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* body = bodyOwner.get();
    body->SetAttribute("height", "auto");
    body->SetAttribute("width", "stretch");
    body->SetAttribute("padding", "0,6,0,6");
    status->AddOwnedItem(std::move(bodyOwner));

    auto leftOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* left = leftOwner.get();
    left->SetAttribute("width", "260");
    left->SetAttribute("height", "auto");
    body->AddOwnedItem(std::move(leftOwner));

    auto m_pBatteryPercentOwner = MakeLabel("--%", "system_bold_22", m_pal.text.c_str());
    m_pBatteryPercent = m_pBatteryPercentOwner.get();
    m_pBatteryPercent->SetAttribute("height", "48");
    left->AddOwnedItem(std::move(m_pBatteryPercentOwner));

    auto m_pBatteryStateOwner = MakeLabel("", "system_14", m_pal.text.c_str());
    m_pBatteryState = m_pBatteryStateOwner.get();
    m_pBatteryState->SetAttribute("height", "24");
    left->AddOwnedItem(std::move(m_pBatteryStateOwner));

    auto m_pBatteryRemainingOwner = MakeLabel("", "system_12", m_pal.hint.c_str());
    m_pBatteryRemaining = m_pBatteryRemainingOwner.get();
    m_pBatteryRemaining->SetAttribute("height", "22");
    left->AddOwnedItem(std::move(m_pBatteryRemainingOwner));

    auto rightOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* right = rightOwner.get();
    right->SetAttribute("width", "stretch");
    right->SetAttribute("height", "auto");
    right->SetAttribute("margin", "18,0,0,0");
    body->AddOwnedItem(std::move(rightOwner));

    auto m_pBatteryHealthLineOwner = MakeLabel("", "system_13", m_pal.text.c_str());
    m_pBatteryHealthLine = m_pBatteryHealthLineOwner.get();
    m_pBatteryHealthLine->SetAttribute("height", "24");
    right->AddOwnedItem(std::move(m_pBatteryHealthLineOwner));

    auto m_pBatteryCapacityLineOwner = MakeLabel("", "system_12", m_pal.hint.c_str());
    m_pBatteryCapacityLine = m_pBatteryCapacityLineOwner.get();
    m_pBatteryCapacityLine->SetAttribute("height", "22");
    right->AddOwnedItem(std::move(m_pBatteryCapacityLineOwner));

    auto m_pPowerServiceOwner = MakeLabel("", "system_12", m_pal.hint.c_str());
    m_pPowerService = m_pPowerServiceOwner.get();
    m_pPowerService->SetAttribute("height", "22");
    right->AddOwnedItem(std::move(m_pPowerServiceOwner));

    ui::VBox* policy = AddCard(panel);
    const int warnValues[] = { 0, 10, 20, 30 };
    const char* warnNames[] = { "关闭", "10%", "20%", "30%" };
    AddPowerChoice(policy, "低电量提醒", pollux::kKeyBatteryWarn,
                   settings.batteryWarnPercent, warnValues, warnNames, 4);
    AddDivider(policy);

    const int lowPowerValues[] = { 0, 1 };
    const char* lowPowerNames[] = { "关闭", "开启" };
    AddPowerChoice(policy, "低电量模式", pollux::kKeyLowPowerMode,
                   settings.lowPowerMode ? 1 : 0, lowPowerValues,
                   lowPowerNames, 2);
    AddDivider(policy);

    const int sleepAtValues[] = { 3, 5, 10, 15, 20 };
    const char* sleepAtNames[] = { "3%", "5%", "10%", "15%", "20%" };
    AddPowerChoice(policy, "自动睡眠电量", pollux::kKeyBatteryCritical,
                   settings.batteryCriticalPercent, sleepAtValues,
                   sleepAtNames, 5);

    ui::VBox* display = AddCard(panel);
    const int displayValues[] = { 0, 1, 2, 5, 10, 15, 30, 60, 120 };
    const char* displayNames[] = {
        "从不", "1 分", "2 分", "5 分", "10 分", "15 分",
        "30 分", "1 小时", "2 小时"
    };
    AddPowerChoice(display, "使用电池时关闭显示器",
                   pollux::kKeyDisplaySleepBattery,
                   settings.displaySleepBatteryMin, displayValues,
                   displayNames, 9);
    AddDivider(display);
    AddPowerChoice(display, "接通电源时关闭显示器",
                   pollux::kKeyDisplaySleepAc, settings.displaySleepAcMin,
                   displayValues, displayNames, 9);

    ui::VBox* sleep = AddCard(panel);
    const int sleepBatteryValues[] = { 0, 5, 10, 15, 30, 60, 120 };
    const char* sleepBatteryNames[] = {
        "从不", "5 分", "10 分", "15 分", "30 分",
        "1 小时", "2 小时"
    };
    AddPowerChoice(sleep, "使用电池时自动睡眠", pollux::kKeySleepBattery,
                   settings.sleepBatteryMin, sleepBatteryValues,
                   sleepBatteryNames, 7);
    AddDivider(sleep);
    const int sleepAcValues[] = { 0, 15, 30, 60, 120 };
    const char* sleepAcNames[] = {
        "从不", "15 分", "30 分", "1 小时", "2 小时"
    };
    AddPowerChoice(sleep, "接通电源时自动睡眠", pollux::kKeySleepAc,
                   settings.sleepAcMin, sleepAcValues, sleepAcNames, 5);

    AddNote(panel,
            "开启低电量模式会降低 CPU 频率和屏幕亮度，并缩短熄屏/睡眠时间"
            "（电池 2/10 分钟，电源 5/20 分钟）。达到「自动睡眠电量」后"
            "会提示 30 秒再进入睡眠。自动睡眠和低电量保护需要 "
            "pollux-powerd 服务。");

    StartPowerTimer();
    RefreshBatteryStatus();
}

void SettingsForm::RefreshBatteryStatus()
{
    if (m_pBatteryPercent == nullptr) {
        return;
    }
    const pollux::BatteryStatus battery = pollux::ReadBatteryStatus();

    if (!battery.present || battery.life < 0) {
        m_pBatteryPercent->SetText(U8String("—"));
        m_pBatteryPercent->SetStateTextColor(ui::kControlStateNormal, m_pal.hint);
        m_pBatteryState->SetText(U8String(pollux::T("这台机器没有电池")));
        m_pBatteryRemaining->SetText(U8String());
    } else {
        m_pBatteryPercent->SetText(
            U8String(std::to_string(battery.life).c_str()) + "%");
        const bool critical =
            battery.life <= pollux::Load().batteryCriticalPercent;
        m_pBatteryPercent->SetStateTextColor(
            ui::kControlStateNormal, critical ? m_pal.danger : m_pal.text);

        if (battery.acOnline) {
            m_pBatteryState->SetText(U8String(pollux::T(
                battery.Charging() ? "已接通电源，正在充电" : "已接通电源")));
        } else {
            m_pBatteryState->SetText(U8String(pollux::T("使用电池供电")));
        }

        if (battery.timeMinutes > 0) {
            const std::string text =
                pollux::T(battery.acOnline ? "充满还需 " : "剩余 ") +
                pollux::FormatBatteryMinutes(battery.timeMinutes);
            m_pBatteryRemaining->SetText(U8String(text.c_str()));
        } else if (battery.acOnline && !battery.Charging() && battery.life >= 99) {
            m_pBatteryRemaining->SetText(U8String(pollux::T("电池已充满")));
        } else {
            m_pBatteryRemaining->SetText(U8String(pollux::T("正在估算剩余时间")));
        }
    }

    if (m_batteryHealth.valid) {
        const std::string health =
            "健康度 " + std::to_string(m_batteryHealth.Percent()) + "%";
        m_pBatteryHealthLine->SetText(U8String(health.c_str()));

        std::string capacity =
            "设计 " + pollux::FormatWattHours(m_batteryHealth.designMWh) +
            " · 当前 " + pollux::FormatWattHours(m_batteryHealth.fullMWh);
        if (m_batteryHealth.cycles >= 0) {
            capacity += " · " + std::to_string(m_batteryHealth.cycles) + " 次循环";
        }
        m_pBatteryCapacityLine->SetText(U8String(capacity.c_str()));
    } else {
        m_pBatteryHealthLine->SetText(U8String(pollux::T("健康度不可用")));
        m_pBatteryCapacityLine->SetText(U8String());
    }

    m_pPowerService->SetText(U8String(pollux::T(
        pollux_power_service_running() ? "电源服务：运行中"
                                       : "电源服务：未运行")));
}

// ---------------------------------------------------------------------------
// About
// ---------------------------------------------------------------------------
void SettingsForm::BuildAboutPanel(ui::VBox* panel)
{
    AddTitle(panel, "关于本机");

    std::string version = pollux::Trim(pollux::Run("uname -sr"));
    if (version.empty()) {
        version = "FreeBSD";
    }
    std::string model = pollux::Trim(pollux::Run("sysctl -n hw.model"));
    if (model.empty()) {
        model = "—";
    }
    std::string cores = pollux::Trim(pollux::Run("sysctl -n hw.ncpu"));
    if (cores.empty()) {
        cores = "—";
    }
    const std::string memoryBytes = pollux::Trim(pollux::Run("sysctl -n hw.physmem"));
    std::string memory = "—";
    if (!memoryBytes.empty()) {
        const double gib = std::strtod(memoryBytes.c_str(), nullptr) / (1024.0 * 1024.0 * 1024.0);
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.0f GB", gib);
        memory = buffer;
    }

    ui::VBox* card = AddCard(panel);
    AddRow(card, "系统", "PolluxOS 0.1.0", 46);
    AddDivider(card);
    AddRow(card, "内核", version.c_str(), 46);
    AddDivider(card);
    AddRow(card, "处理器", model.c_str(), 46);
    AddDivider(card);
    AddRow(card, "核心数", cores.c_str(), 46);
    AddDivider(card);
    AddRow(card, "内存", memory.c_str(), 46);

    AddNote(panel, "PolluxOS 桌面建立在 FreeBSD 之上，界面由 dui 绘制。");
}
