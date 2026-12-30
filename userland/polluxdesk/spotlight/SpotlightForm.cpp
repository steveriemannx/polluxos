#include "SpotlightForm.h"
#include "PolluxDesktopApps.h"
#include "PolluxIme.h"
#include "PolluxPaths.h"
#include "PolluxSettings.h"

#include <memory>
#include <algorithm>
#include <functional>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
// Case-insensitive ASCII lowering. UTF-8 bytes above 0x7F are left alone, so
// Chinese titles compare correctly by byte equality.
static std::string Lower(const std::string& text)
{
    std::string out = text;
    for (char& ch : out) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 0x80) {
            ch = static_cast<char>(std::tolower(uc));
        }
    }
    return out;
}

// 0 = no match, 3 = prefix, 2 = word/path segment start, 1 = substring.
static int MatchScore(const std::string& text, const std::string& query)
{
    const std::string haystack = Lower(text);
    const std::string needle = Lower(query);
    if (needle.empty()) {
        return 0;
    }
    const size_t pos = haystack.find(needle);
    if (pos == std::string::npos) {
        return 0;
    }
    if (pos == 0) {
        return 3;
    }
    const char prev = haystack[pos - 1];
    return (prev == ' ' || prev == '/' || prev == '-' || prev == '_') ? 2 : 1;
}

// Single-quote a word for /bin/sh. The search field and the file names it
// produces can contain anything, and a command line that breaks on a quote is
// a bug that only shows up for the one user who has a quote in a file name.
static std::string Quote(const std::string& text)
{
    std::string out = "'";
    for (char ch : text) {
        if (ch == '\'') {
            out += "'\\''";
        } else {
            out += ch;
        }
    }
    out += '\'';
    return out;
}

static U8String AccentWash(const U8String& accent, const char* alpha)
{
    if (accent.size() != 9 || accent[0] != '#') {
        return accent;
    }
    return U8String("#") + U8String(alpha) + accent.substr(3);
}

// Same radius for every state colour and the border, or dui paints a square
// hover state over a rounded normal one.
static void SetRadius(ui::Control* control, int radius, bool interactive)
{
    const ui::UiSize size(radius, radius);
    control->SetStateColorRound(ui::kControlStateNormal, size, false);
    if (interactive) {
        control->SetStateColorRound(ui::kControlStateHot, size, false);
        control->SetStateColorRound(ui::kControlStatePushed, size, false);
    }
    control->SetAttribute("border_round",
                          ui::StringUtil::Printf("%d,%d", radius, radius));
}

struct RawApp
{
    std::string name;
    std::string exec;
};

// Minimal .desktop scanner: Spotlight only needs a display name and an Exec
// line. The Launchpad has its own richer scanner because it needs icons and
// category ordering; duplicating the last two hundred lines of icon mapping
// here would buy nothing.
static void ScanDesktopApps(std::vector<RawApp>& apps)
{
    const char* home = std::getenv("HOME");
    const std::string dirs[] = {
        "/usr/local/share/applications",
        std::string(home != nullptr ? home : "/tmp") + "/.local/share/applications",
        "/usr/share/applications",
    };

    for (const std::string& dir : dirs) {
        DIR* dp = ::opendir(dir.c_str());
        if (dp == nullptr) {
            continue;
        }
        struct dirent* ent = nullptr;
        while ((ent = ::readdir(dp)) != nullptr) {
            const size_t len = std::strlen(ent->d_name);
            if (len < 8 || std::strcmp(ent->d_name + len - 8, ".desktop") != 0) {
                continue;
            }
            const std::string path = dir + "/" + ent->d_name;
            FILE* file = std::fopen(path.c_str(), "r");
            if (file == nullptr) {
                continue;
            }

            std::string name;
            std::string exec;
            bool noDisplay = false;
            bool hidden = false;
            bool inMainSection = false;
            char line[1024];
            while (std::fgets(line, sizeof(line), file) != nullptr) {
                std::string text(line);
                while (!text.empty() &&
                       (text.back() == '\n' || text.back() == '\r')) {
                    text.pop_back();
                }
                if (text.empty() || text[0] == '#') {
                    continue;
                }
                if (text[0] == '[') {
                    inMainSection = text == "[Desktop Entry]";
                    continue;
                }
                if (!inMainSection) {
                    continue;
                }
                if (text.compare(0, 5, "Name=") == 0) {
                    if (name.empty()) {
                        name = text.substr(5);
                    }
                } else if (text.compare(0, 5, "Exec=") == 0) {
                    if (exec.empty()) {
                        exec = text.substr(5);
                    }
                } else if (text.compare(0, 10, "NoDisplay=") == 0) {
                    noDisplay = noDisplay || text.substr(10) == "true";
                } else if (text.compare(0, 7, "Hidden=") == 0) {
                    hidden = hidden || text.substr(7) == "true";
                }
            }
            std::fclose(file);

            if (noDisplay || hidden || name.empty() || exec.empty()) {
                continue;
            }
            // Same three rewrites the Launchpad applies (PolluxDesktopApps.h):
            // field codes out, foot -> wayst, and Chromium on the Wayland
            // ozone platform so a Spotlight launch gets the compositor's
            // system titlebar and input method like the Dock's browser tile.
            pollux::StripExecFieldCodes(exec);
            pollux::UseDefaultTerminal(exec);
            pollux::UseWaylandBrowser(exec);

            bool duplicate = false;
            for (const RawApp& existing : apps) {
                if (existing.name == name) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                apps.push_back({ name, exec });
            }
        }
        ::closedir(dp);
    }

    std::sort(apps.begin(), apps.end(),
              [](const RawApp& a, const RawApp& b) { return a.name < b.name; });
}

// The text field, with Up/Down lifted out of RichEdit's own arrow handling so
// they can move the result selection instead of the caret.
class SearchEdit : public pollux::ImeRichEdit
{
public:
    explicit SearchEdit(ui::Window* pWindow) : pollux::ImeRichEdit(pWindow) {}

    std::function<void(int)> onNavigate;

protected:
    virtual bool OnKeyDown(const ui::EventArgs& msg) override
    {
        if (msg.vkCode == ui::kVK_UP || msg.vkCode == ui::kVK_DOWN) {
            if (onNavigate) {
                onNavigate(msg.vkCode == ui::kVK_UP ? -1 : 1);
            }
            return true;
        }
        return pollux::ImeRichEdit::OnKeyDown(msg);
    }
};

} // namespace

SpotlightForm::SpotlightForm()
{
    // Launched commands are forked and never waited on.
    ::signal(SIGCHLD, SIG_IGN);
}

SpotlightForm::~SpotlightForm()
{
    if (m_timerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_timerId);
        m_timerId = 0;
    }
}

U8String SpotlightForm::GetSkinFolder()
{
    return "";
}

U8String SpotlightForm::GetSkinFile()
{
    return "";
}

void SpotlightForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 720;
    attrs.m_szInitSize.cy = 452;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    // Borderless overlay: the compositor centres it and keeps it above apps.
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void SpotlightForm::OnInitWindow()
{
    SetShadowAttached(false);
    pollux::ApplySavedTimezone();

    const pollux::Settings settings = pollux::Load();
    const bool dark = pollux::IsDark(settings);
    m_dark = dark;
    m_accent   = pollux::AccentHex(settings);
    m_bg       = dark ? "#F21C1C1E" : "#F7FFFFFF";
    m_border   = dark ? "#33FFFFFF" : "#26000000";
    m_textDark = dark ? "#FFF5F5F7" : "#FF1D1D1F";
    m_textBody = dark ? "#FFD8D8DC" : "#FF3A3A3C";
    m_textHint = dark ? "#FF98989D" : "#FF8E8E93";
    m_fieldBg  = dark ? "#1AFFFFFF" : "#0F000000";
    m_rowHot   = AccentWash(m_accent, "2E");

    LoadApps();
    BuildUi();
    BaseClass::OnInitWindow();

    // Losing activation (clicking another window) dismisses the overlay; the
    // compositor already closes overlays when another toplevel is focused, but
    // a nested/embedded compositor may only send the focus event.
    AttachWindowKillFocusMsg([this](const ui::EventArgs& /*args*/) {
        if (m_armed && !m_closing) {
            CloseSpotlight();
        }
        return true;
    });
    AttachWindowKeyDownMsg([this](const ui::EventArgs& args) {
        if (args.vkCode == ui::kVK_ESCAPE) {
            CloseSpotlight();
            return true;
        }
        return false;
    });

    constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
    m_timerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { OnTick(); }, 80, kRepeatForSession);
}

void SpotlightForm::LoadApps()
{
    std::vector<RawApp> raw;
    ScanDesktopApps(raw);
    m_apps.clear();
    for (RawApp& app : raw) {
        m_apps.push_back({ app.name, app.exec });
    }
}

void SpotlightForm::BuildUi()
{
    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    pRoot->SetBkColor(m_bg);
    pRoot->SetBorderColor(m_border);
    pRoot->SetAttribute("border_size", "1");
    pRoot->SetAttribute("padding", "18,14,18,12");
    pRoot->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(16, 16), false);
    pRoot->SetAttribute("border_round", "16,16");

    // --- search field ------------------------------------------------------
    // HLayout centres a child by its own valign, not by the row's child_align
    // (that one only steers the horizontal axis), so every child of this row
    // has to ask for vertical centring itself.
    auto pSearchRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pSearchRow = pSearchRowOwner.get();
    pSearchRow->SetAttribute("width", "stretch");
    pSearchRow->SetAttribute("height", "52");

    auto pIconOwner = std::make_unique<ui::Button>(this);
    ui::Button* pIcon = pIconOwner.get();
    pIcon->SetAttribute("width", "30");
    pIcon->SetAttribute("height", "30");
    pIcon->SetAttribute("margin", "0,0,10,0");
    pIcon->SetAttribute("valign", "center");
    // 30x19 is the size the menu bar decodes this glyph at. The SVG canvas is
    // 44x28 with the magnifier in the middle, so decoding it into a square box
    // letterboxes it and the magnifier came out smaller than anywhere else.
    pIcon->SetBkImage(U8String("file='polluxdesk/icons/status_search_") +
                      (m_dark ? "white" : "black") +
                      ".svg' width='30' height='19' halign='center' valign='center'");
    pIcon->SetStateColor(ui::kControlStateNormal, "#00000000");
    pIcon->SetStateColor(ui::kControlStateHot, "#00000000");
    pIcon->SetMouseEnabled(false);
    pIcon->SetNoFocus();
    pSearchRow->AddOwnedItem(std::move(pIconOwner));

    auto pEditOwner = std::make_unique<SearchEdit>(this);
    SearchEdit* pEdit = pEditOwner.get();
    m_pSearch = pEdit;
    pEdit->SetAttribute("width", "stretch");
    pEdit->SetAttribute("height", "44");
    pEdit->SetAttribute("valign", "center");
    pEdit->SetFontId("system_20");
    pEdit->SetTextColor(m_textDark);
    pEdit->SetBkColor("#00000000");
    pEdit->SetBorderColor("#00000000");
    pEdit->SetAttribute("border_size", "0");
    pEdit->SetLimitText(80);
    pEdit->onNavigate = [this](int delta) {
        if (m_results.empty()) {
            return;
        }
        int next = m_selected + delta;
        if (next < 0) {
            next = static_cast<int>(m_results.size()) - 1;
        } else if (next >= static_cast<int>(m_results.size())) {
            next = 0;
        }
        SelectRow(next);
    };
    pEdit->AttachTextChanged([this](const ui::EventArgs& /*args*/) {
        if (m_pSearch != nullptr) {
            m_query = m_pSearch->GetText();
            m_dirty = true;
        }
        return true;
    });
    pEdit->AttachReturn([this](const ui::EventArgs& /*args*/) {
        LaunchSelected();
        return true;
    });
    pEdit->AttachEsc([this](const ui::EventArgs& /*args*/) {
        CloseSpotlight();
        return true;
    });
    pSearchRow->AddOwnedItem(std::move(pEditOwner));

    auto pEscOwner = std::make_unique<ui::Label>(this);
    ui::Label* pEsc = pEscOwner.get();
    pEsc->SetText("esc");
    pEsc->SetAttribute("font", "system_12");
    pEsc->SetStateTextColor(ui::kControlStateNormal, m_textHint);
    pEsc->SetAttribute("text_align", "hcenter,vcenter");
    pEsc->SetAttribute("width", "40");
    pEsc->SetAttribute("height", "22");
    pEsc->SetAttribute("margin", "10,0,0,0");
    pEsc->SetAttribute("valign", "center");
    pEsc->SetMouseEnabled(false);
    pSearchRow->AddOwnedItem(std::move(pEscOwner));

    pRoot->AddOwnedItem(std::move(pSearchRowOwner));

    auto pDividerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pDivider = pDividerOwner.get();
    pDivider->SetAttribute("height", "1");
    pDivider->SetAttribute("width", "stretch");
    pDivider->SetAttribute("margin", "0,4,0,4");
    pDivider->SetBkColor(m_border);
    pDivider->SetMouseEnabled(false);
    pRoot->AddOwnedItem(std::move(pDividerOwner));

    auto m_pHintOwner = std::make_unique<ui::Label>(this);
    m_pHint = m_pHintOwner.get();
    m_pHint->SetText("搜索应用程序、文件和操作");
    m_pHint->SetAttribute("font", "system_12");
    m_pHint->SetStateTextColor(ui::kControlStateNormal, m_textHint);
    m_pHint->SetAttribute("text_align", "left,vcenter");
    m_pHint->SetAttribute("height", "20");
    m_pHint->SetAttribute("width", "stretch");
    m_pHint->SetAttribute("margin", "2,2,2,6");
    m_pHint->SetMouseEnabled(false);
    pRoot->AddOwnedItem(std::move(m_pHintOwner));

    // --- fixed rows --------------------------------------------------------
    auto m_pResultsOwner = std::make_unique<ui::VBox>(this);
    m_pResults = m_pResultsOwner.get();
    m_pResults->SetAttribute("width", "stretch");
    m_pResults->SetAttribute("height", "288");
    m_rows.clear();
    for (int i = 0; i < kMaxRows; ++i) {
        auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
        ui::ButtonHBox* pRow = pRowOwner.get();
        pRow->SetAttribute("width", "stretch");
        pRow->SetAttribute("height", "34");
        pRow->SetAttribute("padding", "12,0,12,0");
        pRow->SetAttribute("child_align", "vcenter");
        pRow->SetAttribute("cursor_type", "hand");
        pRow->SetAttribute("margin", "0,1,0,1");
        pRow->SetStateColor(ui::kControlStateNormal, "#00000000");
        pRow->SetStateColor(ui::kControlStateHot, m_rowHot);
        pRow->SetNoFocus();
        SetRadius(pRow, 8, true);

        auto pTitleOwner = std::make_unique<ui::Label>(this);
        ui::Label* pTitle = pTitleOwner.get();
        pTitle->SetAttribute("font", "system_14");
        pTitle->SetStateTextColor(ui::kControlStateNormal, m_textDark);
        pTitle->SetStateTextColor(ui::kControlStateHot, m_textDark);
        pTitle->SetAttribute("text_align", "left,vcenter");
        pTitle->SetAttribute("width", "stretch");
        // HLayout only honours a child's own valign; the row's child_align
        // leaves the title and the kind hugging the top of the 34px row.
        pTitle->SetAttribute("valign", "center");
        pTitle->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pTitleOwner));

        auto pKindOwner = std::make_unique<ui::Label>(this);
        ui::Label* pKind = pKindOwner.get();
        pKind->SetAttribute("font", "system_12");
        pKind->SetStateTextColor(ui::kControlStateNormal, m_textHint);
        pKind->SetStateTextColor(ui::kControlStateHot, m_textHint);
        pKind->SetAttribute("text_align", "right,vcenter");
        pKind->SetAttribute("width", "88");
        pKind->SetAttribute("valign", "center");
        pKind->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pKindOwner));

        pRow->AttachMouseEnter([this, i](const ui::EventArgs& /*args*/) {
            if (i < static_cast<int>(m_results.size())) {
                SelectRow(i);
            }
            return true;
        });
        pRow->AttachClick([this, i](const ui::EventArgs& /*args*/) {
            if (i < static_cast<int>(m_results.size())) {
                SelectRow(i);
                LaunchSelected();
            }
            return true;
        });

        m_pResults->AddOwnedItem(std::move(pRowOwner));
        m_rows.push_back({ pRow, pTitle, pKind });
    }
    pRoot->AddOwnedItem(std::move(m_pResultsOwner));

    // --- footer ------------------------------------------------------------
    auto pFooterOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pFooter = pFooterOwner.get();
    pFooter->SetAttribute("width", "stretch");
    pFooter->SetAttribute("height", "22");
    pFooter->SetAttribute("margin", "2,8,2,0");
    auto pKeysOwner = std::make_unique<ui::Label>(this);
    ui::Label* pKeys = pKeysOwner.get();
    pKeys->SetText("↑↓ 选择    Enter 打开");
    pKeys->SetAttribute("font", "system_12");
    pKeys->SetStateTextColor(ui::kControlStateNormal, m_textHint);
    pKeys->SetAttribute("text_align", "left,vcenter");
    pKeys->SetAttribute("width", "stretch");
    pKeys->SetMouseEnabled(false);
    pFooter->AddOwnedItem(std::move(pKeysOwner));
    auto pEscHintOwner = std::make_unique<ui::Label>(this);
    ui::Label* pEscHint = pEscHintOwner.get();
    pEscHint->SetText("esc 关闭");
    pEscHint->SetAttribute("font", "system_12");
    pEscHint->SetStateTextColor(ui::kControlStateNormal, m_textHint);
    pEscHint->SetAttribute("text_align", "right,vcenter");
    pEscHint->SetAttribute("width", "80");
    pEscHint->SetMouseEnabled(false);
    pFooter->AddOwnedItem(std::move(pEscHintOwner));
    pRoot->AddOwnedItem(std::move(pFooterOwner));

    AttachBoxOwned(std::move(pRootOwner));
    RefreshResults();
}

void SpotlightForm::OnTick()
{
    if (!m_armed && m_pSearch != nullptr) {
        ++m_focusTicks;
        // The window has to be mapped before a child can take focus; two
        // ticks (160 ms) is after the first frame and still imperceptible.
        if (m_focusTicks >= 2) {
            m_pSearch->SetFocus();
            m_armed = true;
        }
    }
    if (m_dirty) {
        m_dirty = false;
        RefreshResults();
    }
}

void SpotlightForm::RefreshResults()
{
    const std::string query = pollux::Trim(m_query);
    std::vector<Item> items;

    struct Candidate
    {
        Item item;
        int score;
    };
    std::vector<Candidate> candidates;

    // System actions first. They are few and always available, so they are
    // also the suggestion list when the field is empty.
    std::vector<Item> actions;
    actions.push_back({ "系统设置", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_settings\"" });
    actions.push_back({ "活动监视器", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_activity\"" });
    actions.push_back({ "Wi-Fi", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_wifi\"" });
    actions.push_back({ "文件", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_files\"" });
    actions.push_back({ "磁盘管理器", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_disks\"" });
    actions.push_back({ "文件扫描", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_space\"" });
    actions.push_back({ "白板", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_whiteboard\"" });
    actions.push_back({ "终端", "操作", "wayst" });
    actions.push_back({ "启动台", "操作",
                        "\"" POLLUX_BIN "/polluxdesk_apps\"" });
    actions.push_back({ "截屏（全屏）", "操作",
                        "mkdir -p \"$HOME/Desktop\" && grim "
                        "\"$HOME/Desktop/截屏 $(date +'%Y-%m-%d %H.%M.%S').png\"" });
    actions.push_back({ "截屏（区域）", "操作",
                        "mkdir -p \"$HOME/Desktop\" && grim -g \"$(slurp)\" "
                        "\"$HOME/Desktop/截屏 $(date +'%Y-%m-%d %H.%M.%S').png\"" });

    if (query.empty()) {
        items = actions;
    } else {
        for (const Item& action : actions) {
            const int score = MatchScore(action.title, query);
            if (score > 0) {
                candidates.push_back({ action, score });
            }
        }
        for (const AppEntry& app : m_apps) {
            const int score = MatchScore(app.name, query);
            if (score > 0) {
                candidates.push_back({ { app.name, "应用程序", app.exec }, score });
            }
        }
        // Stable by score only: actions were inserted first, so they win ties
        // against an app with the same match quality, as macOS does.
        std::stable_sort(candidates.begin(), candidates.end(),
                         [](const Candidate& a, const Candidate& b) {
                             return a.score > b.score;
                         });
        for (const Candidate& candidate : candidates) {
            if (static_cast<int>(items.size()) >= kMaxRows) {
                break;
            }
            items.push_back(candidate.item);
        }

        // Files are slower to find and less likely to be the intended hit, so
        // they fill the remaining rows only. A one-letter query would match
        // half the home directory; wait for the second character.
        if (query.size() >= 2 && static_cast<int>(items.size()) < kMaxRows) {
            const std::vector<Item> files = SearchFiles(query);
            for (const Item& file : files) {
                if (static_cast<int>(items.size()) >= kMaxRows) {
                    break;
                }
                items.push_back(file);
            }
        }
    }

    m_results = items;
    // A changed query starts again at the best match, as Spotlight does.
    m_selected = 0;

    for (int i = 0; i < kMaxRows; ++i) {
        Row& row = m_rows[i];
        const bool has = i < static_cast<int>(m_results.size());
        row.title->SetText(has ? U8String(m_results[i].title.c_str()) : U8String(""));
        row.kind->SetText(has ? U8String(m_results[i].kind.c_str()) : U8String(""));
        row.row->SetMouseEnabled(has);
        row.row->SetAttribute("cursor_type", has ? "hand" : "arrow");
    }

    if (query.empty()) {
        m_pHint->SetText("搜索应用程序、文件和操作");
    } else if (m_results.empty()) {
        m_pHint->SetText("没有匹配结果");
    } else {
        m_pHint->SetText("");
    }
    ApplySelection();
}

std::vector<SpotlightForm::Item> SpotlightForm::SearchFiles(
    const std::string& query) const
{
    std::vector<Item> files;
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') {
        return files;
    }
    const std::string homeText(home);

    const std::string command =
        "find \"$HOME\" -maxdepth 4 "
        "\\( -name .git -o -name node_modules -o -name .cache -o -name .venv \\) "
        "-prune -o -iname " + Quote("*" + query + "*") +
        " -print 2>/dev/null | head -4";
    const std::string output = pollux::Run(command.c_str());

    size_t start = 0;
    while (start < output.size() && static_cast<int>(files.size()) < 4) {
        size_t end = output.find('\n', start);
        if (end == std::string::npos) {
            end = output.size();
        }
        const std::string path = output.substr(start, end - start);
        start = end + 1;
        if (path.empty() || path.find('\r') != std::string::npos) {
            continue;
        }

        struct stat st;
        if (::stat(path.c_str(), &st) != 0) {
            continue;
        }
        const bool isDir = S_ISDIR(st.st_mode);
        const std::string quoted = Quote(path);

        // The title is relative to the home directory, which makes two files
        // with the same name in different folders distinguishable.
        std::string title = path;
        if (title.compare(0, homeText.size(), homeText) == 0) {
            title = "~" + title.substr(homeText.size());
        }

        std::string run;
        if (isDir) {
            run = "\"" POLLUX_BIN "/polluxdesk_files\" " + quoted;
        } else {
            std::string parent = path;
            const size_t slash = parent.find_last_of('/');
            if (slash != std::string::npos) {
                parent = parent.substr(0, slash);
            }
            run = "if command -v xdg-open >/dev/null 2>&1; then exec xdg-open " +
                  quoted + "; else exec \"" POLLUX_BIN "/polluxdesk_files\" " +
                  Quote(parent) + "; fi";
        }
        files.push_back({ title, isDir ? "文件夹" : "文件", run });
    }
    return files;
}

void SpotlightForm::ApplySelection()
{
    for (int i = 0; i < kMaxRows && i < static_cast<int>(m_rows.size()); ++i) {
        const bool selected = i == m_selected &&
                              i < static_cast<int>(m_results.size());
        Row& row = m_rows[i];
        row.row->SetStateColor(ui::kControlStateNormal,
                               selected ? m_accent : "#00000000");
        row.row->SetStateColor(ui::kControlStateHot,
                               selected ? m_accent : m_rowHot);
        row.title->SetStateTextColor(ui::kControlStateNormal,
                                     selected ? "#FFFFFFFF" : m_textDark);
        row.title->SetStateTextColor(ui::kControlStateHot,
                                     selected ? "#FFFFFFFF" : m_textDark);
        row.kind->SetStateTextColor(ui::kControlStateNormal,
                                    selected ? "#CCFFFFFF" : m_textHint);
        row.kind->SetStateTextColor(ui::kControlStateHot,
                                    selected ? "#CCFFFFFF" : m_textHint);
    }
}

void SpotlightForm::SelectRow(int index)
{
    if (index < 0 || index >= static_cast<int>(m_results.size())) {
        return;
    }
    m_selected = index;
    ApplySelection();
}

void SpotlightForm::LaunchSelected()
{
    if (m_selected < 0 || m_selected >= static_cast<int>(m_results.size())) {
        return;
    }
    LaunchCommand(m_results[m_selected].command);
}

void SpotlightForm::LaunchCommand(const std::string& command)
{
    if (command.empty()) {
        return;
    }
    printf("[spotlight] launch: %s\n", command.c_str());
    fflush(stdout);

    const pid_t pid = ::fork();
    if (pid < 0) {
        return;
    }
    if (pid == 0) {
        ::setsid();
        ::execl("/bin/sh", "sh", "-c", command.c_str(),
                static_cast<char*>(nullptr));
        _exit(127);
    }
    CloseSpotlight();
}

void SpotlightForm::CloseSpotlight()
{
    // Destroy the overlay rather than hide it; the compositor unmaps it and
    // the single-window app quits.
    if (m_closing) {
        return;
    }
    m_closing = true;
    if (m_timerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_timerId);
        m_timerId = 0;
    }
    CloseWnd(ui::kWindowCloseNormal);
}
