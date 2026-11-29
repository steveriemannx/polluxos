#include "SpaceForm.h"

#include "PolluxDiskUsage.h"
#include "PolluxPaths.h"

#include <sys/param.h>
#include <sys/mount.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

const U8String kTransparent = "#00000000";

const int kSidebarWidth = 208;
const int kRowHeight    = 34;
const int kHeaderHeight = 32;
const int kSizeW        = 108;
const int kShareW       = 190;
const int kDateW        = 150;
const int kBarW         = 110;

// The walk is polled faster than the settings file: the table is filled in
// this tick, so a slower one would make a fast scan arrive in one lump.
const int kScanTickMs   = 120;

// One sweep of the "still reading" strip, in radians-per-tick: 2.5 seconds.
const float kScanPhaseStep = 0.04f;

U8String Num(long long value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%lld", value);
    return U8String(buffer);
}

U8String PercentText(double fraction)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.0f%%", fraction * 100.0);
    return U8String(buffer);
}

U8String ShareText(double fraction)
{
    char buffer[32];
    if (fraction > 0.0 && fraction < 0.095) {
        std::snprintf(buffer, sizeof(buffer), "%.1f%%", fraction * 100.0);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%.0f%%", fraction * 100.0);
    }
    return U8String(buffer);
}

std::string TimeText(long long seconds)
{
    if (seconds <= 0) {
        return "—";
    }
    const std::time_t when = static_cast<std::time_t>(seconds);
    struct tm local;
    if (localtime_r(&when, &local) == nullptr) {
        return "—";
    }
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M", &local);
    return buffer;
}

/** Keep the tail of a long path, cut at a component boundary: the deepest
 *  directory is the part that identifies the entry. */
std::string ElideHead(const std::string& path, size_t bytes)
{
    if (path.size() <= bytes || bytes == 0) {
        return path;
    }
    size_t cut = path.size() - bytes;
    const size_t slash = path.find('/', cut);
    if (slash != std::string::npos && slash + 1 < path.size()) {
        cut = slash + 1;
    }
    return "…" + path.substr(cut);
}

/** A mounted filesystem, as the sidebar lists it. */
struct MountPoint
{
    std::string path;
    std::string fs;
    double      capacity = 0.0;
};

std::vector<MountPoint> ReadMounts()
{
    std::vector<MountPoint> out;
    int count = getfsstat(nullptr, 0, MNT_NOWAIT);
    if (count <= 0) {
        return out;
    }
    std::vector<struct statfs> table(static_cast<size_t>(count));
    count = getfsstat(table.data(),
                      static_cast<long>(table.size() * sizeof(struct statfs)),
                      MNT_NOWAIT);
    if (count <= 0) {
        return out;
    }
    for (int i = 0; i < count; ++i) {
        const struct statfs& fs = table[static_cast<size_t>(i)];
        // Same predicate as the disk manager and the activity monitor.
        if (pollux::IsPseudoFilesystem(fs.f_fstypename)) {
            continue;
        }
        if (fs.f_mntonname[0] != '/') {
            continue;
        }
        MountPoint point;
        point.path = fs.f_mntonname;
        point.fs = fs.f_fstypename;
        point.capacity = pollux::DiskSpaceOf(fs).capacity;
        out.push_back(std::move(point));
    }
    std::sort(out.begin(), out.end(), [](const MountPoint& a,
                                         const MountPoint& b) {
        return a.path < b.path;
    });
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------
SpaceForm::SpaceForm() = default;

SpaceForm::~SpaceForm()
{
    if (m_timerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_timerId);
        m_timerId = 0;
    }
    StopScanTimer();
    m_scanner.Shutdown();
}

U8String SpaceForm::GetSkinFolder()
{
    return "";
}

U8String SpaceForm::GetSkinFile()
{
    // Pure code mode: no layout XML is loaded.
    return "";
}

void SpaceForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 1040;
    attrs.m_szInitSize.cy = 680;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    // No caption and no resize border: the wlroots compositor draws the title
    // bar and the traffic lights above this surface.
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void SpaceForm::OnInitWindow()
{
    SetShadowAttached(false);

    m_settings = pollux::Load();
    m_settingsMtime = pollux::MtimeNs(pollux::ConfigPath());
    ApplyAppearance();

    if (!m_startPath.empty()) {
        m_path = space::NormalizePath(std::string(m_startPath.c_str()));
    } else if (const char* home = std::getenv("HOME");
               home != nullptr && home[0] != '\0') {
        m_path = space::NormalizePath(home);
    } else {
        m_path = "/";
    }
    RefreshPlaces();

    BuildUi();
    BaseClass::OnInitWindow();

    // The scrollbars: the theme's bar starts hidden and only comes back when it
    // is not auto-hiding, so the range change can show it.
    for (ui::VScrollBox* box : { m_pSidebarScroll, m_pTable }) {
        if (box != nullptr) {
            ui::ScrollBar* bar = box->GetVScrollBar();
            if (bar != nullptr) {
                bar->SetClass("vscrollbar");
                bar->SetAutoHideScroll(false);
            }
        }
    }

    StartScan(m_path);

    // Rows added before the first layout pass have no rectangle yet, so their
    // scroll range is still zero.  One deferred pass, once the window has been
    // laid out, is what shows the bars for the opening inventory.
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        SyncScrollRange(m_pSidebarScroll);
        SyncScrollRange(m_pTable);
    }, 200, 1);

    constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
    m_timerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { OnTick(); }, 1000, kRepeatForSession);
}

void SpaceForm::OnTick()
{
    const unsigned long long mtime = pollux::MtimeNs(pollux::ConfigPath());
    if (mtime != m_settingsMtime) {
        m_settingsMtime = mtime;
        m_settings = pollux::Load();
        m_settingsDirty = true;
    }
    if (m_settingsDirty) {
        m_settingsDirty = false;
        // Between ticks, never inside an event handler: AttachBox deletes the
        // previous control tree synchronously.
        RebuildUi();
    }
}

void SpaceForm::RebuildUi()
{
    ApplyAppearance();
    BuildUi();

    for (ui::VScrollBox* box : { m_pSidebarScroll, m_pTable }) {
        if (box != nullptr) {
            ui::ScrollBar* bar = box->GetVScrollBar();
            if (bar != nullptr) {
                bar->SetClass("vscrollbar");
                bar->SetAutoHideScroll(false);
            }
        }
    }

    RefreshPlaces();
    ReloadSidebar();
    UpdatePathRow();
    RebuildTable();
    UpdateStats();
    UpdateLive();
    UpdateStatus();
    InvalidateAll();

    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        SyncScrollRange(m_pSidebarScroll);
        SyncScrollRange(m_pTable);
    }, 200, 1);
}

// ---------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------
void SpaceForm::ApplyAppearance()
{
    const bool dark = pollux::IsDark(m_settings);
    m_pal.accent = U8String(pollux::AccentHex(m_settings));
    m_pal.onAccent = "#FFFFFFFF";
    m_pal.selection = "#00000000";
    m_pal.selectionStrong = "#00000000";
    {
        // The accent with an alpha, the same way the disk manager tints a
        // selected row.
        std::string accent(m_pal.accent.c_str());
        if (accent.size() == 9 && accent[0] == '#') {
            m_pal.selection = "#33" + accent.substr(3);
            m_pal.selectionStrong = "#4D" + accent.substr(3);
        }
    }

    if (dark) {
        m_pal.windowBg          = "#FF1C1C1E";
        m_pal.cardBg            = "#FF2C2C2E";
        m_pal.cardBorder        = "#26FFFFFF";
        m_pal.sidebarBg         = "#FF232325";
        m_pal.headerBg          = "#FF1C1C1E";
        m_pal.hairline          = "#26FFFFFF";
        m_pal.textStrong        = "#FFF5F5F7";
        m_pal.textBody          = "#FFD8D8DC";
        m_pal.textHint          = "#FF98989D";
        m_pal.track             = "#33FFFFFF";
        m_pal.barQuiet          = "#FF7C7C82";
        m_pal.secondaryBg       = "#1FFFFFFF";
        m_pal.secondaryBgDisabled = "#0FFFFFFF";
        m_pal.success           = "#FF32D74B";
        m_pal.danger            = "#FFFF6961";
    } else {
        m_pal.windowBg          = "#FFF2F2F7";
        m_pal.cardBg            = "#FFFFFFFF";
        m_pal.cardBorder        = "#1F000000";
        m_pal.sidebarBg         = "#FFF7F7F9";
        m_pal.headerBg          = "#FFF2F2F7";
        m_pal.hairline          = "#22000000";
        m_pal.textStrong        = "#FF1D1D1F";
        m_pal.textBody          = "#FF3A3A3C";
        m_pal.textHint          = "#FF8E8E93";
        m_pal.track             = "#1F000000";
        m_pal.barQuiet          = "#FFB8B8C0";
        m_pal.secondaryBg       = "#14000000";
        m_pal.secondaryBgDisabled = "#0A000000";
        m_pal.success           = "#FF248A3D";
        m_pal.danger            = "#FFD70015";
    }
}

// ---------------------------------------------------------------------------
// Shared control helpers
// ---------------------------------------------------------------------------
void SpaceForm::SetRadius(ui::Control* control, int radius, bool interactive)
{
    const ui::UiSize size(radius, radius);
    control->SetStateColorRound(ui::kControlStateNormal, size, false);
    if (interactive) {
        control->SetStateColorRound(ui::kControlStateHot, size, false);
        control->SetStateColorRound(ui::kControlStatePushed, size, false);
        control->SetStateColorRound(ui::kControlStateDisabled, size, false);
    }
    control->SetAttribute("border_round",
                          ui::StringUtil::Printf("%d,%d", radius, radius));
}

void SpaceForm::SetAllStateColors(ui::Control* control, const U8String& colour)
{
    control->SetStateColor(ui::kControlStateNormal, colour);
    control->SetStateColor(ui::kControlStateHot, colour);
    control->SetStateColor(ui::kControlStatePushed, colour);
    control->SetStateColor(ui::kControlStateDisabled, colour);
}

void SpaceForm::SyncScrollRange(ui::VScrollBox* box)
{
    if (box == nullptr) {
        return;
    }
    box->SetPos(box->GetPos());
    ui::ScrollBar* bar = box->GetVScrollBar();
    if (bar != nullptr) {
        bar->SetAlpha(255);
    }
}

void SpaceForm::PrepareScrollBox(ui::VScrollBox* box)
{
    box->EnableScrollBar(true, false);
    box->SetVerScrollUnitPixels(48, true);
    box->SetBkColor(kTransparent);
    box->SetBorderColor(kTransparent);
}

void SpaceForm::ShellQuote(U8String& arg)
{
    U8String quoted = "'";
    for (U8String::value_type ch : arg) {
        if (ch == '\'') {
            quoted += "'\\''";
        } else {
            quoted.push_back(ch);
        }
    }
    quoted += "'";
    arg = quoted;
}

ui::Label* SpaceForm::MakeLabel(ui::Box* parent, const U8String& text,
                                const U8String& font, const U8String& colour,
                                const U8String& align, const U8String& width,
                                const U8String& height, const U8String& margin)
{
    ui::Label* label = new ui::Label(this);
    label->SetText(text);
    label->SetAttribute("font", font);
    label->SetStateTextColor(ui::kControlStateNormal, colour);
    label->SetStateTextColor(ui::kControlStateDisabled, colour);
    label->SetAttribute("text_align", align);
    label->SetMouseEnabled(false);
    // The size attributes have to be in place before AddItem(): dui arranges a
    // child when it is added, not when it is later resized.
    if (!width.empty()) {
        label->SetAttribute("width", width);
    }
    if (!height.empty()) {
        label->SetAttribute("height", height);
    }
    if (!margin.empty()) {
        label->SetAttribute("margin", margin);
    }
    parent->AddItem(label);
    return label;
}

ui::Button* SpaceForm::MakeToolButton(const U8String& text,
                                      const U8String& tip)
{
    ui::Button* button = new ui::Button(this);
    button->SetText(text);
    button->SetAttribute("font", "system_14");
    button->SetAttribute("width", "84");
    button->SetAttribute("height", "30");
    button->SetAttribute("text_align", "hcenter,vcenter");
    button->SetAttribute("cursor_type", "hand");
    SetAllStateColors(button, m_pal.secondaryBg);
    // Under the pointer the button takes the selection tint -- a soft shadow
    // of the accent colour rather than a solid fill -- and deepens it while
    // pressed.  The label stays black in every live state: the tints are pale,
    // so white text would only make the button harder to read.
    button->SetStateColor(ui::kControlStateHot, m_pal.selection);
    button->SetStateColor(ui::kControlStatePushed, m_pal.selectionStrong);
    button->SetStateTextColor(ui::kControlStateNormal, m_pal.textStrong);
    button->SetStateTextColor(ui::kControlStateHot, m_pal.textStrong);
    button->SetStateTextColor(ui::kControlStatePushed, m_pal.textStrong);
    button->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
    SetRadius(button, 7, true);
    button->SetToolTipText(tip);
    return button;
}

/** A fixed-width cell with the icon centred on the row's vertical centre.
 *
 *  The icon carries its own `valign="center"`.  The cell's
 *  `child_align="vcenter"` is not enough: dui applies a container's vertical
 *  child alignment only when the children were measured smaller than the
 *  container, which is not the case while a stretch-height cell is being laid
 *  out -- the icon then sits against the top edge with a silent gap below it. */
ui::HBox* SpaceForm::MakeIconCell(bool isDir, int size, int rowHeight)
{
    ui::HBox* pCell = new ui::HBox(this);
    pCell->SetAttribute("width", "30");
    pCell->SetAttribute("height", Num(rowHeight));
    pCell->SetAttribute("child_align", "hcenter");
    pCell->SetMouseEnabled(false);

    ui::VBox* pGlyph = isDir ? MakeFolderGlyph(size) : MakeFileGlyph(size);
    pGlyph->SetAttribute("valign", "center");
    pCell->AddItem(pGlyph);
    return pCell;
}

ui::VBox* SpaceForm::MakeFolderGlyph(int size)
{
    ui::VBox* glyph = new ui::VBox(this);
    glyph->SetAttribute("width", Num(size * 13 / 10));
    glyph->SetAttribute("height", Num(size * 4 / 5));
    glyph->SetBkColor(m_pal.accent);
    SetRadius(glyph, (std::max)(2, size / 6), false);
    glyph->SetMouseEnabled(false);

    ui::Control* tab = new ui::Control(this);
    tab->SetAttribute("width", Num(size * 3 / 5));
    tab->SetAttribute("height", Num((std::max)(2, size / 5)));
    tab->SetAttribute("margin", "-1,-2,0,0");
    tab->SetAttribute("halign", "left");
    tab->SetBkColor("#66FFFFFF");
    SetRadius(tab, (std::max)(1, size / 12), false);
    tab->SetMouseEnabled(false);
    glyph->AddItem(tab);
    return glyph;
}

ui::VBox* SpaceForm::MakeFileGlyph(int size)
{
    ui::VBox* glyph = new ui::VBox(this);
    glyph->SetAttribute("width", Num(size * 9 / 10));
    glyph->SetAttribute("height", Num(size));
    glyph->SetBkColor(m_pal.cardBg);
    glyph->SetBorderColor(m_pal.cardBorder);
    glyph->SetAttribute("border_size", "1");
    glyph->SetAttribute("child_align", "vcenter");
    SetRadius(glyph, (std::max)(2, size / 8), false);
    glyph->SetMouseEnabled(false);
    for (int i = 0; i < 3; ++i) {
        if (i > 0) {
            ui::Control* gap = new ui::Control(this);
            gap->SetAttribute("height", "2");
            gap->SetMouseEnabled(false);
            glyph->AddItem(gap);
        }
        ui::Control* line = new ui::Control(this);
        line->SetAttribute("height", "1");
        line->SetAttribute("width", "stretch");
        line->SetAttribute("margin", "2,0,2,0");
        line->SetAttribute("halign", "center");
        line->SetBkColor(m_pal.textHint);
        line->SetMouseEnabled(false);
        glyph->AddItem(line);
    }
    return glyph;
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------
void SpaceForm::BuildUi()
{
    // Every pointer into the old tree dies with it.
    m_pHeader = nullptr;
    m_pSidebar = nullptr;
    m_pSidebarScroll = nullptr;
    m_pContent = nullptr;
    m_pPathLabel = nullptr;
    m_pUpButton = nullptr;
    m_pStatsLabel = nullptr;
    m_pLiveName = nullptr;
    m_pLiveDetail = nullptr;
    m_pLiveStrip = nullptr;
    m_pTable = nullptr;
    m_pStatusLabel = nullptr;
    m_pMessageLabel = nullptr;
    m_placeRows.clear();

    ui::VBox* pRoot = new ui::VBox(this);
    pRoot->SetAttribute("width", "stretch");
    pRoot->SetAttribute("height", "stretch");
    pRoot->SetBkColor(m_pal.windowBg);
    pRoot->SetAttribute("padding", "0,0,0,0");

    BuildHeader(pRoot);

    ui::Control* pHairline = new ui::Control(this);
    pHairline->SetAttribute("height", "1");
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pRoot->AddItem(pHairline);

    BuildBody(pRoot);
    BuildStatusBar(pRoot);

    AttachBox(pRoot);
}

void SpaceForm::BuildHeader(ui::VBox* pRoot)
{
    ui::HBox* pHeader = new ui::HBox(this);
    pHeader->SetAttribute("height", "56");
    pHeader->SetAttribute("width", "stretch");
    pHeader->SetAttribute("padding", "16,0,16,0");
    pHeader->SetAttribute("child_align", "vcenter");
    pHeader->SetBkColor(m_pal.headerBg);
    m_pHeader = pHeader;

    MakeLabel(pHeader, "文件扫描", "system_bold_20", m_pal.textStrong,
              "left,vcenter", "auto", "stretch");

    MakeLabel(pHeader, "找出是什么占满了这个文件夹", "system_12",
              m_pal.textHint, "left,vcenter", "auto", "stretch",
              "12,0,0,0");

    ui::Control* pSpacer = new ui::Control(this);
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetMouseEnabled(false);
    pHeader->AddItem(pSpacer);

    pRoot->AddItem(pHeader);
}

void SpaceForm::BuildBody(ui::VBox* pRoot)
{
    ui::HBox* pBody = new ui::HBox(this);
    pBody->SetAttribute("width", "stretch");
    pBody->SetAttribute("height", "stretch");
    BuildSidebar(pBody);

    ui::Control* pHairline = new ui::Control(this);
    pHairline->SetAttribute("width", "1");
    pHairline->SetAttribute("height", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pBody->AddItem(pHairline);

    BuildContent(pBody);
    pRoot->AddItem(pBody);
}

void SpaceForm::BuildSidebar(ui::HBox* pParent)
{
    ui::VBox* pSidebar = new ui::VBox(this);
    pSidebar->SetAttribute("width", Num(kSidebarWidth));
    pSidebar->SetAttribute("height", "stretch");
    pSidebar->SetAttribute("padding", "10,8,10,8");
    pSidebar->SetBkColor(m_pal.sidebarBg);
    m_pSidebar = pSidebar;

    m_pSidebarScroll = new ui::VScrollBox(this);
    m_pSidebarScroll->SetAttribute("width", "stretch");
    m_pSidebarScroll->SetAttribute("height", "stretch");
    PrepareScrollBox(m_pSidebarScroll);
    pSidebar->AddItem(m_pSidebarScroll);

    pParent->AddItem(pSidebar);

    ReloadSidebar();
}

void SpaceForm::BuildContent(ui::HBox* pParent)
{
    ui::VBox* pContent = new ui::VBox(this);
    pContent->SetAttribute("width", "stretch");
    pContent->SetAttribute("height", "stretch");
    pContent->SetAttribute("padding", "16,12,16,10");
    pContent->SetBkColor(m_pal.windowBg);
    m_pContent = pContent;

    BuildPathCard(pContent);
    BuildLiveCard(pContent);
    BuildTableCard(pContent);

    pParent->AddItem(pContent);
}

void SpaceForm::BuildPathCard(ui::VBox* pParent)
{
    ui::VBox* pPathCard = new ui::VBox(this);
    pPathCard->SetAttribute("width", "stretch");
    pPathCard->SetAttribute("height", "auto");
    pPathCard->SetAttribute("margin", "0,0,0,12");
    pPathCard->SetAttribute("padding", "14,12,14,12");
    pPathCard->SetBkColor(m_pal.cardBg);
    pPathCard->SetBorderColor(m_pal.cardBorder);
    pPathCard->SetAttribute("border_size", "1");
    SetRadius(pPathCard, 12, false);
    pParent->AddItem(pPathCard);

    ui::HBox* pRow = new ui::HBox(this);
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "30");
    pRow->SetAttribute("child_align", "vcenter");
    pPathCard->AddItem(pRow);

    m_pUpButton = new ui::Button(this);
    m_pUpButton->SetText("↑");
    m_pUpButton->SetAttribute("font", "system_14");
    m_pUpButton->SetAttribute("width", "34");
    m_pUpButton->SetAttribute("height", "28");
    m_pUpButton->SetAttribute("text_align", "hcenter,vcenter");
    m_pUpButton->SetAttribute("cursor_type", "hand");
    SetAllStateColors(m_pUpButton, m_pal.secondaryBg);
    // Same hover shadow as the tool buttons, black arrow throughout.
    m_pUpButton->SetStateColor(ui::kControlStateHot, m_pal.selection);
    m_pUpButton->SetStateColor(ui::kControlStatePushed, m_pal.selectionStrong);
    m_pUpButton->SetStateTextColor(ui::kControlStateNormal, m_pal.textStrong);
    m_pUpButton->SetStateTextColor(ui::kControlStateHot, m_pal.textStrong);
    m_pUpButton->SetStateTextColor(ui::kControlStatePushed, m_pal.textStrong);
    m_pUpButton->SetStateColor(ui::kControlStateDisabled,
                               m_pal.secondaryBgDisabled);
    m_pUpButton->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
    SetRadius(m_pUpButton, 7, true);
    m_pUpButton->SetToolTipText("上一级文件夹");
    m_pUpButton->AttachClick([this](const ui::EventArgs&) {
        GoUp();
        return true;
    });
    pRow->AddItem(m_pUpButton);

    m_pPathLabel = MakeLabel(pRow, "/", "system_bold_14", m_pal.textStrong,
                             "left,vcenter", "stretch", "stretch",
                             "0,0,10,0");
    m_pPathLabel->SetToolTipText("/");

    ui::Button* pRescan = MakeToolButton("重新扫描",
                                         "重新计算此文件夹下每一项占用的空间");
    pRescan->AttachClick([this](const ui::EventArgs&) {
        Rescan();
        return true;
    });
    pRow->AddItem(pRescan);

    m_pStatsLabel = MakeLabel(pPathCard, "正在扫描…", "system_12",
                              m_pal.textHint, "left,vcenter",
                              "stretch", "22", "0,6,0,0");
}

void SpaceForm::BuildLiveCard(ui::VBox* pParent)
{
    ui::HBox* pCard = new ui::HBox(this);
    pCard->SetAttribute("width", "stretch");
    pCard->SetAttribute("height", "38");
    pCard->SetAttribute("margin", "0,0,0,12");
    pCard->SetAttribute("padding", "12,0,12,0");
    pCard->SetAttribute("child_align", "vcenter");
    pCard->SetBkColor(m_pal.cardBg);
    pCard->SetBorderColor(m_pal.cardBorder);
    pCard->SetAttribute("border_size", "1");
    SetRadius(pCard, 10, false);
    pParent->AddItem(pCard);

    ui::Control* pDot = new ui::Control(this);
    pDot->SetAttribute("width", "7");
    pDot->SetAttribute("height", "7");
    pDot->SetAttribute("margin", "0,0,8,0");
    pDot->SetAttribute("valign", "center");
    pDot->SetBkColor(m_pal.accent);
    SetRadius(pDot, 4, false);
    pDot->SetMouseEnabled(false);
    pCard->AddItem(pDot);

    // "正在读取 <name>": the child whose subtree is being walked.  This is the
    // line that makes a long scan legible -- its size climbs while the table
    // gains a row only when that child is done.
    m_pLiveName = MakeLabel(pCard, "正在扫描…", "system_12", m_pal.textBody,
                            "left,vcenter", "stretch", "stretch");

    m_pLiveDetail = MakeLabel(pCard, "", "system_12", m_pal.textHint,
                              "right,vcenter", "auto", "stretch",
                              "0,0,10,0");

    m_pLiveStrip = new spaceui::ScanStrip(this);
    m_pLiveStrip->SetAttribute("width", "120");
    m_pLiveStrip->SetAttribute("height", "6");
    m_pLiveStrip->SetAttribute("margin", "0,6,0,0");
    m_pLiveStrip->SetAttribute("valign", "center");
    m_pLiveStrip->SetColours(m_pal.track, m_pal.accent);
    pCard->AddItem(m_pLiveStrip);
}

void SpaceForm::BuildTableCard(ui::VBox* pParent)
{
    ui::VBox* pCard = new ui::VBox(this);
    pCard->SetAttribute("width", "stretch");
    pCard->SetAttribute("height", "stretch");
    pCard->SetBkColor(m_pal.cardBg);
    pCard->SetBorderColor(m_pal.cardBorder);
    pCard->SetAttribute("border_size", "1");
    SetRadius(pCard, 12, false);
    pParent->AddItem(pCard);

    ui::HBox* pHeader = new ui::HBox(this);
    pHeader->SetAttribute("width", "stretch");
    pHeader->SetAttribute("height", Num(kHeaderHeight));
    pHeader->SetAttribute("padding", "12,0,12,0");
    pHeader->SetAttribute("child_align", "vcenter");
    pHeader->SetBkColor(m_pal.headerBg);
    pCard->AddItem(pHeader);

    auto addColumn = [this, pHeader](const char* text, int width,
                                     const char* align,
                                     const char* margin = "") {
        MakeLabel(pHeader, text, "system_12", m_pal.textHint, align,
                  width == 0 ? U8String("stretch") : Num(width),
                  "stretch", margin);
    };
    addColumn("名称", 0, "left,vcenter");
    addColumn("大小", kSizeW, "right,vcenter", "0,0,12,0");
    addColumn("占比", kShareW, "left,vcenter");
    addColumn("修改日期", kDateW, "right,vcenter");

    ui::Control* pHairline = new ui::Control(this);
    pHairline->SetAttribute("height", "1");
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pCard->AddItem(pHairline);

    m_pTable = new ui::VScrollBox(this);
    m_pTable->SetAttribute("width", "stretch");
    m_pTable->SetAttribute("height", "stretch");
    PrepareScrollBox(m_pTable);
    pCard->AddItem(m_pTable);

    ui::Control* pBottomLine = new ui::Control(this);
    pBottomLine->SetAttribute("height", "1");
    pBottomLine->SetAttribute("width", "stretch");
    pBottomLine->SetBkColor(m_pal.hairline);
    pBottomLine->SetMouseEnabled(false);
    pCard->AddItem(pBottomLine);
}

void SpaceForm::BuildStatusBar(ui::VBox* pRoot)
{
    ui::Control* pHairline = new ui::Control(this);
    pHairline->SetAttribute("height", "1");
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pRoot->AddItem(pHairline);

    ui::HBox* pStatus = new ui::HBox(this);
    pStatus->SetAttribute("width", "stretch");
    pStatus->SetAttribute("height", "30");
    pStatus->SetAttribute("padding", "12,0,12,0");
    pStatus->SetAttribute("child_align", "vcenter");
    pStatus->SetBkColor(m_pal.windowBg);
    pRoot->AddItem(pStatus);

    m_pStatusLabel = MakeLabel(pStatus, "", "system_12", m_pal.textBody,
                               "left,vcenter", "stretch", "stretch");

    m_pMessageLabel = MakeLabel(pStatus, "", "system_12", m_pal.textHint,
                                "right,vcenter", "460", "stretch");
}

// ---------------------------------------------------------------------------
// Places (sidebar)
// ---------------------------------------------------------------------------
void SpaceForm::RefreshPlaces()
{
    m_places.clear();

    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
        Place place;
        place.label = "主目录";
        place.path = space::NormalizePath(home);
        place.detail = "个人文件";
        m_places.push_back(std::move(place));
    }

    Place root;
    root.label = "文件系统";
    root.path = "/";
    root.detail = "/";
    m_places.push_back(std::move(root));

    for (const MountPoint& mount : ReadMounts()) {
        if (mount.path == "/") {
            m_places.back().detail = "已用 " + std::string(PercentText(
                                                 mount.capacity).c_str());
            continue;
        }
        Place place;
        place.label = mount.path;
        place.path = mount.path;
        place.detail = mount.fs + " · " +
                       std::string(PercentText(mount.capacity).c_str());
        m_places.push_back(std::move(place));
    }
}

void SpaceForm::ReloadSidebar()
{
    if (m_pSidebarScroll == nullptr) {
        return;
    }
    m_pSidebarScroll->RemoveAllItems();
    m_placeRows.clear();

    MakeLabel(m_pSidebarScroll, "位置", "system_12", m_pal.textHint,
              "left,vcenter", "stretch", "24");

    for (const Place& place : m_places) {
        ui::ButtonHBox* pRow = MakePlaceRow(place, place.path == m_path);
        const std::string path = place.path;
        pRow->AttachClick([this, path](const ui::EventArgs&) {
            // Not deferred: replacing the table does not touch the sidebar
            // row that is handling this click.
            Navigate(path);
            return true;
        });
        m_pSidebarScroll->AddItem(pRow);
        m_placeRows.push_back({ pRow, place.path });
    }
    SyncScrollRange(m_pSidebarScroll);
}

void SpaceForm::UpdateSidebarSelection()
{
    for (const auto& entry : m_placeRows) {
        SetAllStateColors(entry.first,
                          entry.second == m_path ? m_pal.selectionStrong
                                                 : kTransparent);
    }
}

ui::ButtonHBox* SpaceForm::MakePlaceRow(const Place& place, bool selected)
{
    ui::ButtonHBox* pRow = new ui::ButtonHBox(this);
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "40");
    pRow->SetAttribute("padding", "10,0,8,0");
    pRow->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pRow, selected ? m_pal.selectionStrong : kTransparent);
    SetRadius(pRow, 7, true);
    pRow->SetToolTipText(place.path);

    pRow->AddItem(MakeIconCell(true, 16, 40));

    ui::VBox* pText = new ui::VBox(this);
    pText->SetAttribute("width", "stretch");
    pText->SetAttribute("height", "40");
    pText->SetAttribute("padding", "0,2,0,0");
    pText->SetMouseEnabled(false);
    pRow->AddItem(pText);

    // 20 + 16 px of text in a 40 px row: the detail line used to be 12 px
    // high with a font that is really 14 px (system_10 does not exist in the
    // theme, so dui falls back to the default), which cut the bottom of the
    // glyphs off.
    MakeLabel(pText, U8String(place.label.c_str()), "system_14",
              m_pal.textBody, "left,vcenter", "stretch", "20");
    MakeLabel(pText, U8String(place.detail.c_str()), "system_12",
              m_pal.textHint, "left,vcenter", "stretch", "16");
    return pRow;
}

// ---------------------------------------------------------------------------
// Walking
// ---------------------------------------------------------------------------
void SpaceForm::StartScan(const std::string& path)
{
    m_path = space::NormalizePath(path);
    m_result.reset();
    m_displayed.clear();
    m_found = 0;
    m_total = 0;
    m_truncated = false;
    m_phase = 0.0f;

    m_scanner.Start(m_path);
    StartScanTimer();

    UpdatePathRow();
    UpdateSidebarSelection();
    ClearTable();
    AddMessageRow("正在扫描…");
    UpdateStats();
    UpdateLive();
    UpdateStatus();
    InvalidateAll();
}

void SpaceForm::Rescan()
{
    if (m_path.empty()) {
        return;
    }
    StartScan(m_path);
}

void SpaceForm::Navigate(const std::string& path)
{
    const std::string normalized = space::NormalizePath(path);
    if (normalized == m_path &&
        (m_result != nullptr || m_scanner.Running())) {
        UpdatePathRow();
        UpdateStats();
        UpdateLive();
        UpdateStatus();
        return;
    }
    StartScan(normalized);
}

void SpaceForm::GoUp()
{
    if (m_path.empty() || m_path == "/") {
        return;
    }
    const size_t slash = m_path.find_last_of('/');
    Navigate(slash == 0 || slash == std::string::npos
                 ? "/"
                 : m_path.substr(0, slash));
}

void SpaceForm::StartScanTimer()
{
    if (m_scanTimerId > 0) {
        return;
    }
    constexpr int32_t kRepeatForScan = 0x7FFFFFFF;
    m_scanTimerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { Poll(); }, kScanTickMs, kRepeatForScan);
}

void SpaceForm::StopScanTimer()
{
    if (m_scanTimerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_scanTimerId);
        m_scanTimerId = 0;
    }
}

void SpaceForm::Poll()
{
    // Rows first: everything the walk finished since the last tick goes into
    // the table now, so a long scan fills it while it runs.
    DrainCompleted();

    space::Result result;
    const bool finished = m_scanner.TakeResult(result);
    if (finished) {
        StopScanTimer();
        if (!result.cancelled && result.path == m_path) {
            m_result = std::make_unique<space::Result>(std::move(result));
            m_displayed = m_result->items;
            m_found = m_result->found;
            m_truncated = m_result->truncated;
            m_total = m_result->total;
            // The final table is in size order, which is the ranking the
            // window exists to show.
            RebuildTable();
        }
    } else if (m_scanner.Running()) {
        m_phase += kScanPhaseStep;
        if (m_phase >= 1.0f) {
            m_phase -= 1.0f;
        }
        if (m_pLiveStrip != nullptr) {
            m_pLiveStrip->SetActive(true);
            m_pLiveStrip->SetPhase(m_phase);
        }
    }

    UpdateLive();
    UpdateStats();
    UpdateStatus();
    SyncScrollRange(m_pTable);
    if (const char* trace = std::getenv("POLLUX_SPACE_TRACE"); trace != nullptr) {
        fprintf(stderr, "[space] rows=%zu found=%zu running=%d\n",
                m_displayed.size(), m_found, m_scanner.Running() ? 1 : 0);
        fflush(stderr);
    }
}

void SpaceForm::DrainCompleted()
{
    std::vector<space::Item> done;
    if (m_scanner.TakeCompleted(done) == 0) {
        return;
    }
    if (m_displayed.empty()) {
        ClearTable();
    }
    const size_t cap = space::MaxRows();
    for (space::Item& item : done) {
        ++m_found;
        if (m_displayed.size() >= cap) {
            m_truncated = true;
            continue;
        }
        m_displayed.push_back(std::move(item));
        AppendRow(m_displayed.back(), false);
    }
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
void SpaceForm::ClearTable()
{
    if (m_pTable == nullptr) {
        return;
    }
    m_pTable->RemoveAllItems();
}

void SpaceForm::AddMessageRow(const U8String& text)
{
    if (m_pTable == nullptr) {
        return;
    }
    ui::HBox* pLine = new ui::HBox(this);
    pLine->SetAttribute("width", "stretch");
    pLine->SetAttribute("height", "48");
    pLine->SetAttribute("padding", "14,0,14,0");
    MakeLabel(pLine, text, "system_12", m_pal.textHint,
              "left,vcenter", "stretch", "stretch");
    m_pTable->AddItem(pLine);
    SyncScrollRange(m_pTable);
}

void SpaceForm::AppendRow(const space::Item& item, bool withShare)
{
    if (m_pTable == nullptr) {
        return;
    }
    ui::ButtonHBox* pRow = new ui::ButtonHBox(this);
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", Num(kRowHeight));
    pRow->SetAttribute("padding", "12,0,12,0");
    pRow->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pRow, kTransparent);
    SetRadius(pRow, 6, true);
    pRow->SetToolTipText(item.path);

    pRow->AddItem(MakeIconCell(item.isDir, item.isDir ? 16 : 14, kRowHeight));

    // One line per item: the name, then the reading columns.  The item count
    // used to be a second line under the name; a folder of a few thousand
    // entries reads much better with a row height of 34 than of 46, and the
    // count is still in the tooltip.
    MakeLabel(pRow, U8String(item.name.c_str()), "system_14",
              m_pal.textStrong, "left,vcenter", "stretch", "stretch");

    ui::Label* pSize = MakeLabel(pRow, U8String(pollux::FormatSize(item.size).c_str()),
                                 "system_12", m_pal.textHint, "right,vcenter",
                                 Num(kSizeW), "stretch", "0,0,12,0");
    pSize->SetToolTipText(
        std::string("占用 ") + pollux::FormatSize(item.size) +
        (item.apparent != item.size
             ? "  ·  表观 " + pollux::FormatSize(item.apparent)
             : std::string()));

    ui::HBox* pShare = new ui::HBox(this);
    pShare->SetAttribute("width", Num(kShareW));
    pShare->SetAttribute("height", "stretch");
    pShare->SetAttribute("child_align", "vcenter");
    pShare->SetMouseEnabled(false);
    pRow->AddItem(pShare);

    if (withShare && m_total > 0) {
        const double fraction = static_cast<double>(item.size) /
                                static_cast<double>(m_total);
        spaceui::ShareBar* pBar = new spaceui::ShareBar(this);
        pBar->SetAttribute("width", Num(kBarW));
        pBar->SetAttribute("height", "8");
        pBar->SetAttribute("margin", "8,0,0,0");
        pBar->SetAttribute("valign", "center");
        pBar->SetColours(m_pal.track,
                         item.isDir ? m_pal.accent : m_pal.barQuiet);
        pBar->SetFraction(static_cast<float>(fraction));
        pShare->AddItem(pBar);

        MakeLabel(pShare, ShareText(fraction), "system_12", m_pal.textHint,
                  "right,vcenter", "60", "stretch");
    } else {
        // Shares only mean something against the finished total; while the
        // walk runs the size column carries the reading and this column says
        // so instead of showing a fraction of a number that is still moving.
        MakeLabel(pShare, "—", "system_12", m_pal.textHint,
                  "left,vcenter", "stretch", "stretch");
    }

    MakeLabel(pRow, U8String(TimeText(item.mtime).c_str()), "system_12",
              m_pal.textHint, "right,vcenter", Num(kDateW), "stretch");

    pRow->SetToolTipText(
        item.path + (item.isDir
                         ? "\n" + Num(static_cast<long long>(item.items)) + " 项"
                         : std::string("\n文件")) +
        "  ·  " + pollux::FormatSize(item.size));

    const bool isDir = item.isDir;
    const std::string path = item.path;
    pRow->AttachDoubleClick([this, isDir, path](const ui::EventArgs&) {
        if (isDir) {
            // Deferred: navigating rebuilds this table, and the row whose
            // handler is running must not be deleted underneath it.
            ui::GlobalManager::Instance().Timer().AddTimer(
                GetWeakFlag(), [this, path]() { Navigate(path); }, 10, 1);
        } else if (!m_path.empty()) {
            LaunchFiles(m_path);
        }
        return true;
    });

    m_pTable->AddItem(pRow);
}

void SpaceForm::RebuildTable()
{
    if (m_pTable == nullptr) {
        return;
    }
    ClearTable();

    if (m_result != nullptr && !m_result->error.empty()) {
        AddMessageRow(U8String(m_result->error.c_str()));
        return;
    }
    if (m_displayed.empty()) {
        if (m_scanner.Running()) {
            AddMessageRow("正在扫描…");
        } else if (m_result != nullptr) {
            AddMessageRow("此文件夹为空。");
        } else {
            AddMessageRow("尚未扫描。");
        }
        return;
    }

    const bool withShare = !m_scanner.Running() && m_result != nullptr;
    for (const space::Item& item : m_displayed) {
        AppendRow(item, withShare);
    }
    SyncScrollRange(m_pTable);
}

void SpaceForm::UpdatePathRow()
{
    if (m_pPathLabel != nullptr) {
        m_pPathLabel->SetText(U8String(m_path.c_str()));
        m_pPathLabel->SetToolTipText(m_path);
    }
    if (m_pUpButton != nullptr) {
        m_pUpButton->SetEnabled(m_path != "/" && !m_path.empty());
    }
}

void SpaceForm::UpdateStats()
{
    if (m_pStatsLabel == nullptr) {
        return;
    }

    if (m_result != nullptr && !m_result->error.empty()) {
        m_pStatsLabel->SetText(U8String(m_result->error.c_str()));
        return;
    }

    const space::Progress progress = m_scanner.GetProgress();
    const bool scanning = m_scanner.Running();

    U8String text;
    if (scanning) {
        text = "正在扫描…  " + Num(static_cast<long long>(progress.files)) +
               " 个文件 · " + Num(static_cast<long long>(progress.dirs)) +
               " 个文件夹 · " +
               U8String(pollux::FormatSize(progress.bytes).c_str());
    } else if (m_result != nullptr) {
        text = "共 " + Num(static_cast<long long>(m_result->files)) +
               " 个文件 · " + Num(static_cast<long long>(m_result->dirs)) +
               " 个文件夹 · " +
               U8String(pollux::FormatSize(m_result->total).c_str());
        char seconds[32];
        std::snprintf(seconds, sizeof(seconds), "%.1f 秒", m_result->seconds);
        text += U8String(" · 用时 ") + U8String(seconds);
        if (m_result->denied > 0) {
            text += " · " + Num(static_cast<long long>(m_result->denied)) +
                    " 项无法读取";
        }
        if (m_result->truncated) {
            text += " · 仅列出最大的 " + Num(static_cast<long long>(
                                               space::MaxRows())) + " 项";
        }
    } else {
        text = "尚未扫描。";
    }
    m_pStatsLabel->SetText(text);
}

void SpaceForm::UpdateLive()
{
    const space::Live live = m_scanner.GetLive();
    const bool scanning = m_scanner.Running();

    if (m_pLiveStrip != nullptr) {
        m_pLiveStrip->SetActive(scanning);
    }
    if (m_pLiveName == nullptr || m_pLiveDetail == nullptr) {
        return;
    }

    if (scanning) {
        if (live.active) {
            m_pLiveName->SetText("正在读取 " +
                                 U8String(live.name.c_str()) +
                                 (live.isDir ? U8String("/") : U8String()));
            m_pLiveDetail->SetText(
                U8String(pollux::FormatSize(live.size).c_str()) + " · " +
                Num(static_cast<long long>(live.files)) + " 个文件");
        } else {
            m_pLiveName->SetText("正在扫描…");
            m_pLiveDetail->SetText("");
        }
        return;
    }

    if (m_result != nullptr && !m_result->error.empty()) {
        m_pLiveName->SetText("扫描失败");
        m_pLiveDetail->SetText("");
        return;
    }
    if (m_result != nullptr) {
        m_pLiveName->SetText("扫描完成 · 共 " +
                             Num(static_cast<long long>(m_result->found)) +
                             " 项");
        m_pLiveDetail->SetText(
            U8String(pollux::FormatSize(m_result->total).c_str()));
        return;
    }
    m_pLiveName->SetText("尚未扫描");
    m_pLiveDetail->SetText("");
}

void SpaceForm::UpdateStatus()
{
    if (m_pStatusLabel == nullptr) {
        return;
    }
    const bool scanning = m_scanner.Running();

    U8String status;
    if (scanning) {
        status = "已列出 " + Num(static_cast<long long>(m_found)) + " 项";
    } else if (m_result != nullptr) {
        status = "共 " + Num(static_cast<long long>(m_found)) + " 项";
        if (m_truncated) {
            status += " · 仅显示最大的 " +
                      Num(static_cast<long long>(m_displayed.size())) + " 项";
        }
    } else {
        status = "尚未扫描。";
    }
    m_pStatusLabel->SetText(status);

    if (m_pMessageLabel != nullptr) {
        if (scanning) {
            const space::Progress progress = m_scanner.GetProgress();
            m_pMessageLabel->SetText(
                progress.current.empty()
                    ? U8String("正在读取目录…")
                    : U8String(ElideHead(progress.current, 72).c_str()));
            m_pMessageLabel->SetStateTextColor(ui::kControlStateNormal,
                                               m_pal.textHint);
            m_pMessageLabel->SetToolTipText(progress.current);
        } else {
            m_pMessageLabel->SetText(
                "双击文件夹查看其内部 · 双击文件在文件管理器中打开");
            m_pMessageLabel->SetStateTextColor(ui::kControlStateNormal,
                                               m_pal.textHint);
            m_pMessageLabel->SetToolTipText(std::string());
        }
    }
}

// ---------------------------------------------------------------------------
// Opening the file manager
// ---------------------------------------------------------------------------
void SpaceForm::LaunchFiles(const std::string& path)
{
    U8String quoted(path.c_str());
    ShellQuote(quoted);
    const std::string command =
        std::string("\"") + POLLUX_BIN + "/polluxdesk_files\" " +
        quoted.c_str();

    printf("[polluxdesk_space] launch: %s\n", command.c_str());
    fflush(stdout);

    // The intermediate child exits immediately, so the file manager is
    // reparented to init and reaped there: this process never calls waitpid()
    // for something that may outlive it.
    const pid_t pid = fork();
    if (pid < 0) {
        perror("[polluxdesk_space] fork");
        return;
    }
    if (pid == 0) {
        const pid_t grandchild = fork();
        if (grandchild == 0) {
            setsid();
            execl("/bin/sh", "sh", "-c", command.c_str(),
                  static_cast<char*>(nullptr));
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
}
