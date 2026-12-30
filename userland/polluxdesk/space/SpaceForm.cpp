#include "SpaceForm.h"

#include "PolluxDiskUsage.h"
#include "PolluxPaths.h"

#include <memory>
#include <sys/param.h>
#include <sys/mount.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

const U8String kTransparent = "#00000000";

const int kSidebarWidth   = 200;
const int kColumnWidth    = 316;
const int kColumnHeader   = 32;
const int kRowHeight      = 34;
const int kSizeW          = 78;
const int kBarW           = 48;

// The walk is polled faster than the settings file: the first column is filled
// in this tick, so a slower one would make a fast scan arrive in one lump.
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
    // Never start the tail in the middle of a UTF-8 sequence: the path can
    // hold Chinese file names, and a split code point renders as garbage.
    while (cut < path.size() &&
           (static_cast<unsigned char>(path[cut]) & 0xC0) == 0x80) {
        ++cut;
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
    attrs.m_szInitSize.cx = 1120;
    attrs.m_szInitSize.cy = 620;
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
        m_rootPath = space::NormalizePath(std::string(m_startPath.c_str()));
    } else if (const char* home = std::getenv("HOME");
               home != nullptr && home[0] != '\0') {
        m_rootPath = space::NormalizePath(home);
    } else {
        m_rootPath = "/";
    }
    RefreshPlaces();

    BuildUi();
    BaseClass::OnInitWindow();
    ConfigureColumnsScroll();

    StartScan(m_rootPath);

    // Rows added before the first layout pass have no rectangle yet, so their
    // scroll range is still zero.  One deferred pass, once the window has been
    // laid out, is what shows the bars for the opening inventory.
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        SyncScrollRange(m_pSidebarScroll);
        for (ColumnWidgets& widgets : m_columnWidgets) {
            SyncScrollRange(widgets.list);
        }
    }, 200, 1);

    constexpr int32_t kRepeatForSession = 0x7FFFFFFF;
    m_timerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { OnTick(); }, 1000, kRepeatForSession);
}

LRESULT SpaceForm::OnKeyDownMsg(ui::VirtualKeyCode vkCode, uint32_t modifierKey,
                                const ui::NativeMsg& nativeMsg, bool& bHandled)
{
    const LRESULT result =
        BaseClass::OnKeyDownMsg(vkCode, modifierKey, nativeMsg, bHandled);
    switch (vkCode) {
        case ui::kVK_DOWN:
            MoveSelection(1);
            bHandled = true;
            break;
        case ui::kVK_UP:
            MoveSelection(-1);
            bHandled = true;
            break;
        case ui::kVK_RIGHT:
        case ui::kVK_RETURN:
            ActivateSelection();
            bHandled = true;
            break;
        case ui::kVK_LEFT:
            GoUp();
            bHandled = true;
            break;
        default:
            break;
    }
    return result;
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
        // Between ticks, never inside an event handler: AttachBoxOwned deletes the
        // previous control tree synchronously.
        RebuildUi();
    }
}

void SpaceForm::RebuildUi()
{
    ApplyAppearance();
    RefreshPlaces();
    BuildUi();
    ConfigureColumnsScroll();
    RebuildColumns();
    UpdateAll();
    InvalidateAll();

    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        SyncScrollRange(m_pSidebarScroll);
        for (ColumnWidgets& widgets : m_columnWidgets) {
            SyncScrollRange(widgets.list);
        }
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

void SpaceForm::ConfigureColumnsScroll()
{
    for (ui::VScrollBox* box : { m_pSidebarScroll }) {
        if (box == nullptr) {
            continue;
        }
        ui::ScrollBar* bar = box->GetVScrollBar();
        if (bar != nullptr) {
            bar->SetClass("vscrollbar");
            bar->SetAutoHideScroll(false);
        }
    }
    if (m_pColumns != nullptr) {
        ui::ScrollBar* bar = m_pColumns->GetHScrollBar();
        if (bar != nullptr) {
            bar->SetClass("hscrollbar");
            bar->SetAutoHideScroll(false);
        }
    }
    for (ColumnWidgets& widgets : m_columnWidgets) {
        if (widgets.list == nullptr) {
            continue;
        }
        ui::ScrollBar* bar = widgets.list->GetVScrollBar();
        if (bar != nullptr) {
            bar->SetClass("vscrollbar");
            bar->SetAutoHideScroll(false);
        }
    }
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
    auto labelOwner = std::make_unique<ui::Label>(this);
    ui::Label* label = labelOwner.get();
    label->SetText(text);
    label->SetAttribute("font", font);
    label->SetStateTextColor(ui::kControlStateNormal, colour);
    label->SetStateTextColor(ui::kControlStateDisabled, colour);
    label->SetAttribute("text_align", align);
    label->SetMouseEnabled(false);
    // The size attributes have to be in place before AddOwnedItem(): dui arranges a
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
    parent->AddOwnedItem(std::move(labelOwner));
    return label;
}

std::unique_ptr<ui::Button> SpaceForm::MakeToolButton(const U8String& text,
                                                      const U8String& tip)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(text);
    button->SetAttribute("font", "system_14");
    button->SetAttribute("width", "84");
    button->SetAttribute("height", "30");
    button->SetAttribute("text_align", "hcenter,vcenter");
    button->SetAttribute("valign", "center");
    button->SetAttribute("cursor_type", "hand");
    SetAllStateColors(button, m_pal.secondaryBg);
    // The selection look under the pointer and while pressed: accent fill,
    // white label.  At rest the label is black.
    button->SetStateColor(ui::kControlStateHot, m_pal.accent);
    button->SetStateColor(ui::kControlStatePushed, m_pal.accent);
    button->SetStateTextColor(ui::kControlStateNormal, m_pal.textStrong);
    button->SetStateTextColor(ui::kControlStateHot, m_pal.onAccent);
    button->SetStateTextColor(ui::kControlStatePushed, m_pal.onAccent);
    button->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
    SetRadius(button, 7, true);
    button->SetToolTipText(tip);
    return buttonOwner;
}

/** A fixed-width cell with the icon centred on the row's vertical centre.
 *
 *  The icon carries its own `valign="center"`.  The cell's
 *  `child_align="vcenter"` is not enough: dui applies a container's vertical
 *  child alignment only when the children were measured smaller than the
 *  container, which is not the case while a stretch-height cell is being laid
 *  out -- the icon then sits against the top edge with a silent gap below it. */
std::unique_ptr<ui::HBox> SpaceForm::MakeIconCell(bool isDir, int size, int rowHeight)
{
    auto pCellOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pCell = pCellOwner.get();
    pCell->SetAttribute("width", "24");
    pCell->SetAttribute("height", Num(rowHeight));
    pCell->SetAttribute("child_align", "hcenter");
    pCell->SetMouseEnabled(false);

    auto pGlyphOwner = isDir ? MakeFolderGlyph(size) : MakeFileGlyph(size);
    ui::VBox* pGlyph = pGlyphOwner.get();
    pGlyph->SetAttribute("valign", "center");
    pCell->AddOwnedItem(std::move(pGlyphOwner));
    return pCellOwner;
}

std::unique_ptr<ui::VBox> SpaceForm::MakeFolderGlyph(int size)
{
    auto glyphOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* glyph = glyphOwner.get();
    glyph->SetAttribute("width", Num(size * 13 / 10));
    glyph->SetAttribute("height", Num(size * 4 / 5));
    glyph->SetBkColor(m_pal.accent);
    SetRadius(glyph, (std::max)(2, size / 6), false);
    glyph->SetMouseEnabled(false);

    auto tabOwner = std::make_unique<ui::Control>(this);
    ui::Control* tab = tabOwner.get();
    tab->SetAttribute("width", Num(size * 3 / 5));
    tab->SetAttribute("height", Num((std::max)(2, size / 5)));
    tab->SetAttribute("margin", "-1,-2,0,0");
    tab->SetAttribute("halign", "left");
    tab->SetBkColor("#66FFFFFF");
    SetRadius(tab, (std::max)(1, size / 12), false);
    tab->SetMouseEnabled(false);
    glyph->AddOwnedItem(std::move(tabOwner));
    return glyphOwner;
}

std::unique_ptr<ui::VBox> SpaceForm::MakeFileGlyph(int size)
{
    auto glyphOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* glyph = glyphOwner.get();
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
            auto gapOwner = std::make_unique<ui::Control>(this);
            ui::Control* gap = gapOwner.get();
            gap->SetAttribute("height", "2");
            gap->SetMouseEnabled(false);
            glyph->AddOwnedItem(std::move(gapOwner));
        }
        auto lineOwner = std::make_unique<ui::Control>(this);
        ui::Control* line = lineOwner.get();
        line->SetAttribute("height", "1");
        line->SetAttribute("width", "stretch");
        line->SetAttribute("margin", "2,0,2,0");
        line->SetAttribute("halign", "center");
        line->SetBkColor(m_pal.textHint);
        line->SetMouseEnabled(false);
        glyph->AddOwnedItem(std::move(lineOwner));
    }
    return glyphOwner;
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------
void SpaceForm::BuildUi()
{
    // Every pointer into the old tree dies with it.
    m_pSidebar = nullptr;
    m_pSidebarScroll = nullptr;
    m_pContent = nullptr;
    m_pColumns = nullptr;
    m_pPathLabel = nullptr;
    m_pUpButton = nullptr;
    m_pStatsLabel = nullptr;
    m_pLiveName = nullptr;
    m_pLiveDetail = nullptr;
    m_pLiveStrip = nullptr;
    m_pStatusLabel = nullptr;
    m_pMessageLabel = nullptr;
    m_placeRows.clear();
    m_columnWidgets.clear();

    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    pRoot->SetAttribute("width", "stretch");
    pRoot->SetAttribute("height", "stretch");
    pRoot->SetBkColor(m_pal.windowBg);
    pRoot->SetAttribute("padding", "0,0,0,0");

    BuildHeader(pRoot);

    auto pHairlineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pHairline = pHairlineOwner.get();
    pHairline->SetAttribute("height", "1");
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pRoot->AddOwnedItem(std::move(pHairlineOwner));

    BuildBody(pRoot);
    BuildStatusBar(pRoot);

    AttachBoxOwned(std::move(pRootOwner));
}

void SpaceForm::BuildHeader(ui::VBox* pRoot)
{
    auto pHeaderOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pHeader = pHeaderOwner.get();
    pHeader->SetAttribute("height", "56");
    pHeader->SetAttribute("width", "stretch");
    pHeader->SetAttribute("padding", "16,0,16,0");
    pHeader->SetAttribute("child_align", "vcenter");
    pHeader->SetBkColor(m_pal.headerBg);

    MakeLabel(pHeader, "文件扫描", "system_bold_20", m_pal.textStrong,
              "left,vcenter", "auto", "stretch");

    MakeLabel(pHeader, "一次扫描 · 从左到右逐级展开", "system_12",
              m_pal.textHint, "left,vcenter", "auto", "stretch",
              "12,0,0,0");

    auto pSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pSpacer = pSpacerOwner.get();
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetMouseEnabled(false);
    pHeader->AddOwnedItem(std::move(pSpacerOwner));

    pRoot->AddOwnedItem(std::move(pHeaderOwner));
}

void SpaceForm::BuildBody(ui::VBox* pRoot)
{
    auto pBodyOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pBody = pBodyOwner.get();
    pBody->SetAttribute("width", "stretch");
    pBody->SetAttribute("height", "stretch");
    BuildSidebar(pBody);

    auto pHairlineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pHairline = pHairlineOwner.get();
    pHairline->SetAttribute("width", "1");
    pHairline->SetAttribute("height", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pBody->AddOwnedItem(std::move(pHairlineOwner));

    BuildContent(pBody);
    pRoot->AddOwnedItem(std::move(pBodyOwner));
}

void SpaceForm::BuildSidebar(ui::HBox* pParent)
{
    auto pSidebarOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pSidebar = pSidebarOwner.get();
    pSidebar->SetAttribute("width", Num(kSidebarWidth));
    pSidebar->SetAttribute("height", "stretch");
    pSidebar->SetAttribute("padding", "10,8,10,8");
    pSidebar->SetBkColor(m_pal.sidebarBg);
    m_pSidebar = pSidebar;

    auto m_pSidebarScrollOwner = std::make_unique<ui::VScrollBox>(this);
    m_pSidebarScroll = m_pSidebarScrollOwner.get();
    m_pSidebarScroll->SetAttribute("width", "stretch");
    m_pSidebarScroll->SetAttribute("height", "stretch");
    PrepareScrollBox(m_pSidebarScroll);
    pSidebar->AddOwnedItem(std::move(m_pSidebarScrollOwner));

    pParent->AddOwnedItem(std::move(pSidebarOwner));

    ReloadSidebar();
}

void SpaceForm::BuildContent(ui::HBox* pParent)
{
    auto pContentOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pContent = pContentOwner.get();
    pContent->SetAttribute("width", "stretch");
    pContent->SetAttribute("height", "stretch");
    pContent->SetAttribute("padding", "16,12,16,10");
    pContent->SetBkColor(m_pal.windowBg);
    m_pContent = pContent;

    BuildPathCard(pContent);
    BuildLiveCard(pContent);
    BuildColumnsCard(pContent);

    pParent->AddOwnedItem(std::move(pContentOwner));
}

void SpaceForm::BuildPathCard(ui::VBox* pParent)
{
    auto pPathCardOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pPathCard = pPathCardOwner.get();
    pPathCard->SetAttribute("width", "stretch");
    pPathCard->SetAttribute("height", "auto");
    pPathCard->SetAttribute("margin", "0,0,0,12");
    pPathCard->SetAttribute("padding", "14,12,14,12");
    pPathCard->SetBkColor(m_pal.cardBg);
    pPathCard->SetBorderColor(m_pal.cardBorder);
    pPathCard->SetAttribute("border_size", "1");
    SetRadius(pPathCard, 12, false);
    pParent->AddOwnedItem(std::move(pPathCardOwner));

    auto pRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "30");
    pRow->SetAttribute("child_align", "vcenter");
    pPathCard->AddOwnedItem(std::move(pRowOwner));

    auto m_pUpButtonOwner = std::make_unique<ui::Button>(this);
    m_pUpButton = m_pUpButtonOwner.get();
    m_pUpButton->SetText("↑");
    m_pUpButton->SetAttribute("font", "system_14");
    m_pUpButton->SetAttribute("width", "34");
    m_pUpButton->SetAttribute("height", "28");
    m_pUpButton->SetAttribute("text_align", "hcenter,vcenter");
    m_pUpButton->SetAttribute("cursor_type", "hand");
    SetAllStateColors(m_pUpButton, m_pal.secondaryBg);
    // Same selection look as the tool buttons: accent fill, white arrow.
    m_pUpButton->SetStateColor(ui::kControlStateHot, m_pal.accent);
    m_pUpButton->SetStateColor(ui::kControlStatePushed, m_pal.accent);
    m_pUpButton->SetStateTextColor(ui::kControlStateNormal, m_pal.textStrong);
    m_pUpButton->SetStateTextColor(ui::kControlStateHot, m_pal.onAccent);
    m_pUpButton->SetStateTextColor(ui::kControlStatePushed, m_pal.onAccent);
    m_pUpButton->SetStateColor(ui::kControlStateDisabled,
                               m_pal.secondaryBgDisabled);
    m_pUpButton->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
    SetRadius(m_pUpButton, 7, true);
    m_pUpButton->SetToolTipText("收起一级；在最左列时扫描上一级文件夹");
    m_pUpButton->AttachClick([this](const ui::EventArgs&) {
        GoUp();
        return true;
    });
    pRow->AddOwnedItem(std::move(m_pUpButtonOwner));

    m_pPathLabel = MakeLabel(pRow, "/", "system_bold_14", m_pal.textStrong,
                             "left,vcenter", "stretch", "stretch",
                             "0,0,10,0");
    m_pPathLabel->SetToolTipText("/");

    auto pRescanOwner = MakeToolButton("重新扫描",
                                         "重新读取此文件夹并重建所有层级");
    ui::Button* pRescan = pRescanOwner.get();
    pRescan->AttachClick([this](const ui::EventArgs&) {
        Rescan();
        return true;
    });
    pRow->AddOwnedItem(std::move(pRescanOwner));

    m_pStatsLabel = MakeLabel(pPathCard, "正在扫描…", "system_12",
                              m_pal.textHint, "left,vcenter",
                              "stretch", "22", "0,6,0,0");
}

void SpaceForm::BuildLiveCard(ui::VBox* pParent)
{
    auto pCardOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pCard = pCardOwner.get();
    pCard->SetAttribute("width", "stretch");
    pCard->SetAttribute("height", "38");
    pCard->SetAttribute("margin", "0,0,0,12");
    pCard->SetAttribute("padding", "12,0,12,0");
    pCard->SetAttribute("child_align", "vcenter");
    pCard->SetBkColor(m_pal.cardBg);
    pCard->SetBorderColor(m_pal.cardBorder);
    pCard->SetAttribute("border_size", "1");
    SetRadius(pCard, 10, false);
    pParent->AddOwnedItem(std::move(pCardOwner));

    auto pDotOwner = std::make_unique<ui::Control>(this);
    ui::Control* pDot = pDotOwner.get();
    pDot->SetAttribute("width", "7");
    pDot->SetAttribute("height", "7");
    pDot->SetAttribute("margin", "0,0,8,0");
    pDot->SetAttribute("valign", "center");
    pDot->SetBkColor(m_pal.accent);
    SetRadius(pDot, 4, false);
    pDot->SetMouseEnabled(false);
    pCard->AddOwnedItem(std::move(pDotOwner));

    // During a walk: the child whose subtree is being read, its size climbing.
    // After it: what the selected row is, so the columns are not the only place
    // where a number can be read.
    m_pLiveName = MakeLabel(pCard, "正在扫描…", "system_12", m_pal.textBody,
                            "left,vcenter", "stretch", "stretch");

    m_pLiveDetail = MakeLabel(pCard, "", "system_12", m_pal.textHint,
                              "right,vcenter", "auto", "stretch",
                              "0,0,10,0");

    auto m_pLiveStripOwner = std::make_unique<spaceui::ScanStrip>(this);
    m_pLiveStrip = m_pLiveStripOwner.get();
    m_pLiveStrip->SetAttribute("width", "120");
    m_pLiveStrip->SetAttribute("height", "6");
    m_pLiveStrip->SetAttribute("margin", "0,6,0,0");
    m_pLiveStrip->SetAttribute("valign", "center");
    m_pLiveStrip->SetColours(m_pal.track, m_pal.accent);
    pCard->AddOwnedItem(std::move(m_pLiveStripOwner));
}

void SpaceForm::BuildColumnsCard(ui::VBox* pParent)
{
    auto pCardOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pCard = pCardOwner.get();
    pCard->SetAttribute("width", "stretch");
    pCard->SetAttribute("height", "stretch");
    pCard->SetBkColor(m_pal.cardBg);
    pCard->SetBorderColor(m_pal.cardBorder);
    pCard->SetAttribute("border_size", "1");
    SetRadius(pCard, 12, false);
    pParent->AddOwnedItem(std::move(pCardOwner));

    // One horizontal strip of columns.  Each column scrolls its own list; the
    // strip scrolls sideways when more levels are open than fit.
    auto m_pColumnsOwner = std::make_unique<ui::HScrollBox>(this);
    m_pColumns = m_pColumnsOwner.get();
    m_pColumns->SetAttribute("width", "stretch");
    m_pColumns->SetAttribute("height", "stretch");
    m_pColumns->EnableScrollBar(false, true);
    m_pColumns->SetHorScrollUnitPixels(120, true);
    m_pColumns->SetBkColor(kTransparent);
    m_pColumns->SetBorderColor(kTransparent);
    pCard->AddOwnedItem(std::move(m_pColumnsOwner));
}

void SpaceForm::BuildStatusBar(ui::VBox* pRoot)
{
    auto pHairlineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pHairline = pHairlineOwner.get();
    pHairline->SetAttribute("height", "1");
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    pRoot->AddOwnedItem(std::move(pHairlineOwner));

    auto pStatusOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pStatus = pStatusOwner.get();
    pStatus->SetAttribute("width", "stretch");
    pStatus->SetAttribute("height", "30");
    pStatus->SetAttribute("padding", "12,0,12,0");
    pStatus->SetAttribute("child_align", "vcenter");
    pStatus->SetBkColor(m_pal.windowBg);
    pRoot->AddOwnedItem(std::move(pStatusOwner));

    m_pStatusLabel = MakeLabel(pStatus, "", "system_12", m_pal.textBody,
                               "left,vcenter", "stretch", "stretch");

    m_pMessageLabel = MakeLabel(pStatus, "", "system_12", m_pal.textHint,
                                "right,vcenter", "420", "stretch");
}

// ---------------------------------------------------------------------------
// Columns
// ---------------------------------------------------------------------------
void SpaceForm::RebuildColumns()
{
    if (m_pColumns == nullptr) {
        return;
    }
    m_pColumns->RemoveAllItems();
    m_columnWidgets.clear();

    for (size_t i = 0; i < m_columns.size(); ++i) {
        AddColumnWidget(i);
    }

    const size_t last = m_columns.empty() ? 0 : m_columns.size() - 1;
    ScrollColumnIntoView(last);
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        for (ColumnWidgets& widgets : m_columnWidgets) {
            SyncScrollRange(widgets.list);
        }
    }, 30, 1);
}

void SpaceForm::AddColumnWidget(size_t index)
{
    if (m_pColumns == nullptr || index >= m_columns.size()) {
        return;
    }
    const Column& column = m_columns[index];

    ColumnWidgets widgets;
    if (index > 0) {
        auto separatorOwner = std::make_unique<ui::Control>(this);
        widgets.separator = separatorOwner.get();
        widgets.separator->SetAttribute("width", "1");
        widgets.separator->SetAttribute("height", "stretch");
        widgets.separator->SetBkColor(m_pal.hairline);
        widgets.separator->SetMouseEnabled(false);
        m_pColumns->AddOwnedItem(std::move(separatorOwner));
    }

    auto boxOwner = std::make_unique<ui::VBox>(this);
    widgets.box = boxOwner.get();
    widgets.box->SetAttribute("width", Num(kColumnWidth));
    widgets.box->SetAttribute("height", "stretch");
    // Adjacent columns alternate by half a shade; the 1 px separator does the
    // rest of the work.
    widgets.box->SetBkColor(index % 2 == 0 ? m_pal.cardBg : m_pal.sidebarBg);

    auto pHeaderOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pHeader = pHeaderOwner.get();
    pHeader->SetAttribute("width", "stretch");
    pHeader->SetAttribute("height", Num(kColumnHeader));
    pHeader->SetAttribute("padding", "12,0,8,0");
    pHeader->SetAttribute("child_align", "vcenter");
    pHeader->SetBkColor(m_pal.headerBg);
    widgets.box->AddOwnedItem(std::move(pHeaderOwner));

    ui::Label* pTitle = MakeLabel(pHeader, U8String(column.title.c_str()),
                                  "system_bold_12", m_pal.textStrong,
                                  "left,vcenter", "stretch", "stretch");
    pTitle->SetToolTipText(column.path);

    const std::string total =
        column.sharesKnown ? pollux::FormatSize(column.total) : std::string();
    widgets.total = MakeLabel(pHeader, U8String(total.c_str()), "system_12",
                              m_pal.textHint, "right,vcenter", "auto",
                              "stretch", "8,0,0,0");

    auto pHairlineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pHairline = pHairlineOwner.get();
    pHairline->SetAttribute("height", "1");
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    widgets.box->AddOwnedItem(std::move(pHairlineOwner));

    auto widgetsListOwner = std::make_unique<ui::VScrollBox>(this);
    widgets.list = widgetsListOwner.get();
    widgets.list->SetAttribute("width", "stretch");
    widgets.list->SetAttribute("height", "stretch");
    PrepareScrollBox(widgets.list);
    if (ui::ScrollBar* bar = widgets.list->GetVScrollBar(); bar != nullptr) {
        bar->SetClass("vscrollbar");
        bar->SetAutoHideScroll(false);
    }
    widgets.box->AddOwnedItem(std::move(widgetsListOwner));

    m_pColumns->AddOwnedItem(std::move(boxOwner));
    m_columnWidgets.push_back(std::move(widgets));
    BuildColumnRows(m_columnWidgets.size() - 1);
}

void SpaceForm::RemoveColumnWidgetsFrom(size_t count)
{
    if (m_pColumns == nullptr) {
        m_columnWidgets.clear();
        return;
    }
    const size_t from = (std::min)(count, m_columnWidgets.size());
    for (size_t i = m_columnWidgets.size(); i > from; --i) {
        ColumnWidgets& widgets = m_columnWidgets[i - 1];
        // Detach first, then drop the returned owner: the box goes before its
        // separator so the strip never re-lays-out an orphan separator.
        if (widgets.box != nullptr) {
            std::unique_ptr<ui::Control> detached =
                m_pColumns->DetachOwnedItem(widgets.box);
            detached.reset();
            widgets.box = nullptr;
            widgets.list = nullptr;
        }
        if (widgets.separator != nullptr) {
            std::unique_ptr<ui::Control> detached =
                m_pColumns->DetachOwnedItem(widgets.separator);
            detached.reset();
            widgets.separator = nullptr;
        }
    }
    m_columnWidgets.resize(from);
}

void SpaceForm::BuildColumnRows(size_t index)
{
    if (index >= m_columns.size() || index >= m_columnWidgets.size()) {
        return;
    }
    ColumnWidgets& widgets = m_columnWidgets[index];
    if (widgets.list == nullptr) {
        return;
    }
    Column& column = m_columns[index];

    widgets.list->RemoveAllItems();
    widgets.rows.clear();
    if (column.selected >= static_cast<int>(column.rows.size())) {
        column.selected = -1;
    }

    for (size_t row = 0; row < column.rows.size(); ++row) {
        AppendRowWidget(index, row);
    }
    if (column.rows.empty()) {
        AddColumnMessage(index, EmptyColumnText(index));
    }

    if (index == 0) {
        if (m_truncated) {
            AddColumnNote(index, "仅列出最大的 " +
                                    Num(static_cast<long long>(
                                            space::MaxRows())) + " 项");
        }
        if (m_detailsTruncated) {
            AddColumnNote(index, "部分文件夹的深层结构未记录");
        }
    } else if (column.folder &&
               column.node < static_cast<uint32_t>(column.folder->Count())) {
        const space::Entry& folder = column.folder->At(column.node);
        if (folder.truncated) {
            AddColumnNote(index, "仅列出最大的 " +
                                    Num(static_cast<long long>(
                                            space::MaxRows())) + " 项");
        }
        if (column.folder->Truncated()) {
            AddColumnNote(index, "目录结构超出记录上限，更深层级未保存");
        }
    }

    UpdateRowSelection(index);
    SyncScrollRange(widgets.list);
}

void SpaceForm::AppendRowWidget(size_t columnIndex, size_t rowIndex)
{
    if (columnIndex >= m_columns.size() ||
        columnIndex >= m_columnWidgets.size()) {
        return;
    }
    Column& column = m_columns[columnIndex];
    ColumnWidgets& widgets = m_columnWidgets[columnIndex];
    if (rowIndex >= column.rows.size() || widgets.list == nullptr) {
        return;
    }
    const Row& row = column.rows[rowIndex];

    auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
    ui::ButtonHBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", Num(kRowHeight));
    pRow->SetAttribute("padding", "8,0,8,0");
    pRow->SetAttribute("cursor_type", "hand");
    PaintRow(pRow, column.selected == static_cast<int>(rowIndex));

    pRow->AddOwnedItem(MakeIconCell(row.isDir, row.isDir ? 16 : 14, kRowHeight));

    MakeLabel(pRow, U8String(row.name.c_str()), "system_14",
              m_pal.textStrong, "left,vcenter", "stretch", "stretch");

    auto pBarOwner = std::make_unique<spaceui::ShareBar>(this);
    spaceui::ShareBar* pBar = pBarOwner.get();
    pBar->SetAttribute("width", Num(kBarW));
    pBar->SetAttribute("height", "6");
    pBar->SetAttribute("margin", "0,0,8,0");
    pBar->SetAttribute("valign", "center");
    pBar->SetColours(m_pal.track,
                     row.isDir ? m_pal.accent : m_pal.barQuiet);
    const double share = column.sharesKnown && column.total > 0
                             ? static_cast<double>(row.size) /
                                   static_cast<double>(column.total)
                             : -1.0;
    pBar->SetFraction(share > 0.0 ? static_cast<float>(share) : 0.0f);
    pRow->AddOwnedItem(std::move(pBarOwner));

    MakeLabel(pRow, U8String(pollux::FormatSize(row.size).c_str()),
              "system_12", m_pal.textHint, "right,vcenter", Num(kSizeW),
              "stretch");

    std::string tooltip = row.path;
    tooltip += row.isDir
                   ? "\n" + Num(static_cast<long long>(row.items)) + " 项"
                   : std::string("\n文件");
    tooltip += "  ·  " + pollux::FormatSize(row.size);
    if (row.apparent != row.size) {
        tooltip += "  ·  表观 " + pollux::FormatSize(row.apparent);
    }
    if (share > 0.0) {
        tooltip += "  ·  占比 " + std::string(ShareText(share).c_str());
    }
    tooltip += "\n" + TimeText(row.mtime);
    pRow->SetToolTipText(tooltip);

    const std::string folderPath = column.path;
    const bool isDir = row.isDir;
    pRow->AttachClick([this, columnIndex, rowIndex](const ui::EventArgs&) {
        SelectRow(columnIndex, rowIndex, true);
        return true;
    });
    pRow->AttachDoubleClick([this, isDir, folderPath](
                                const ui::EventArgs&) {
        // A folder already opened on the first click; a double click is only
        // an instruction to the file manager when it lands on a file.
        if (!isDir) {
            LaunchFiles(folderPath);
        }
        return true;
    });

    widgets.list->AddOwnedItem(std::move(pRowOwner));
    widgets.rows.push_back(pRow);
}

void SpaceForm::AddColumnMessage(size_t column, const U8String& text)
{
    if (column >= m_columnWidgets.size() ||
        m_columnWidgets[column].list == nullptr) {
        return;
    }
    auto pBoxOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pBox = pBoxOwner.get();
    pBox->SetAttribute("width", "stretch");
    pBox->SetAttribute("height", "56");
    pBox->SetAttribute("padding", "14,8,14,8");
    MakeLabel(pBox, text, "system_12", m_pal.textHint, "left,vcenter",
              "stretch", "stretch");
    m_columnWidgets[column].list->AddOwnedItem(std::move(pBoxOwner));
}

void SpaceForm::AddColumnNote(size_t column, const U8String& text)
{
    if (column >= m_columnWidgets.size() ||
        m_columnWidgets[column].list == nullptr) {
        return;
    }
    auto pBoxOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pBox = pBoxOwner.get();
    pBox->SetAttribute("width", "stretch");
    pBox->SetAttribute("height", "44");
    pBox->SetAttribute("padding", "12,6,12,6");
    pBox->SetBkColor(m_pal.headerBg);

    auto pLabelOwner = std::make_unique<ui::Label>(this);
    ui::Label* pLabel = pLabelOwner.get();
    pLabel->SetText(text);
    pLabel->SetAttribute("font", "system_12");
    pLabel->SetStateTextColor(ui::kControlStateNormal, m_pal.textHint);
    pLabel->SetAttribute("text_align", "left,vcenter");
    pLabel->SetAttribute("multiline", "true");
    pLabel->SetAttribute("word_wrap", "true");
    pLabel->SetAttribute("width", "stretch");
    pLabel->SetAttribute("height", "stretch");
    pLabel->SetMouseEnabled(false);
    pBox->AddOwnedItem(std::move(pLabelOwner));

    m_columnWidgets[column].list->AddOwnedItem(std::move(pBoxOwner));
}

void SpaceForm::UpdateRowSelection(size_t column)
{
    if (column >= m_columns.size() || column >= m_columnWidgets.size()) {
        return;
    }
    const Column& model = m_columns[column];
    ColumnWidgets& widgets = m_columnWidgets[column];
    const size_t count = (std::min)(widgets.rows.size(), model.rows.size());
    for (size_t i = 0; i < count; ++i) {
        PaintRow(widgets.rows[i], static_cast<int>(i) == model.selected);
    }
}

void SpaceForm::PaintRow(ui::ButtonHBox* row, bool selected)
{
    if (row == nullptr) {
        return;
    }
    row->SetStateColor(ui::kControlStateNormal,
                       selected ? m_pal.selectionStrong : kTransparent);
    row->SetStateColor(ui::kControlStateHot,
                       selected ? m_pal.selectionStrong : m_pal.secondaryBg);
    row->SetStateColor(ui::kControlStatePushed,
                       selected ? m_pal.selectionStrong : m_pal.selection);
    row->SetStateColor(ui::kControlStateDisabled,
                       selected ? m_pal.selectionStrong : kTransparent);
}

void SpaceForm::ScrollColumnIntoView(size_t column)
{
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this, column]() {
        if (m_pColumns == nullptr || column >= m_columns.size()) {
            return;
        }
        const int64_t view = m_pColumns->GetRect().Width();
        if (view <= 0) {
            return;
        }
        const int64_t left = static_cast<int64_t>(column) * (kColumnWidth + 1);
        const int64_t right = left + kColumnWidth;
        const int64_t range = m_pColumns->GetScrollRange().cx;
        int64_t x = m_pColumns->GetScrollPos().cx;
        if (right > x + view) {
            x = right - view;
        }
        if (left < x) {
            x = left;
        }
        if (x < 0) {
            x = 0;
        }
        if (x > range) {
            x = range;
        }
        m_pColumns->SetScrollPosX(x);
    }, 40, 1);
}

void SpaceForm::EnsureRowVisible(size_t column, int row)
{
    if (column >= m_columnWidgets.size() || row < 0) {
        return;
    }
    ui::VScrollBox* pList = m_columnWidgets[column].list;
    if (pList == nullptr) {
        return;
    }
    const int64_t view = pList->GetRect().Height();
    if (view <= 0) {
        return;
    }
    const int64_t top = static_cast<int64_t>(row) * kRowHeight;
    const int64_t bottom = top + kRowHeight;
    int64_t y = pList->GetScrollPos().cy;
    if (top < y) {
        y = top;
    } else if (bottom > y + view) {
        y = bottom - view;
    }
    if (y < 0) {
        y = 0;
    }
    pList->SetScrollPosY(y);
}

void SpaceForm::TruncateColumns(size_t count)
{
    if (count >= m_columns.size()) {
        return;
    }
    RemoveColumnWidgetsFrom(count);
    m_columns.resize(count);
}

U8String SpaceForm::EmptyColumnText(size_t column) const
{
    if (column != 0) {
        return "此文件夹为空。";
    }
    if (m_result != nullptr && !m_result->error.empty()) {
        return U8String(m_result->error.c_str());
    }
    if (m_scanner.Running()) {
        return "正在扫描…";
    }
    if (m_result != nullptr) {
        return "此文件夹为空。";
    }
    return "尚未扫描。";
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
        auto pRowOwner = MakePlaceRow(place, place.path == m_rootPath);
        ui::ButtonHBox* pRow = pRowOwner.get();
        const std::string path = place.path;
        pRow->AttachClick([this, path](const ui::EventArgs&) {
            // A place is a new root: this is the one navigation that does walk
            // the disk, because the tree below it was never read.
            StartScan(path);
            return true;
        });
        m_pSidebarScroll->AddOwnedItem(std::move(pRowOwner));
        m_placeRows.push_back({ pRow, place.path });
    }
    SyncScrollRange(m_pSidebarScroll);
}

void SpaceForm::UpdateSidebarSelection()
{
    for (const auto& entry : m_placeRows) {
        SetAllStateColors(entry.first,
                          entry.second == m_rootPath ? m_pal.selectionStrong
                                                     : kTransparent);
    }
}

std::unique_ptr<ui::ButtonHBox> SpaceForm::MakePlaceRow(const Place& place, bool selected)
{
    auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
    ui::ButtonHBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "40");
    pRow->SetAttribute("padding", "10,0,8,0");
    pRow->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pRow, selected ? m_pal.selectionStrong : kTransparent);
    SetRadius(pRow, 7, true);
    pRow->SetToolTipText(place.path);

    pRow->AddOwnedItem(MakeIconCell(true, 16, 40));

    auto pTextOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pText = pTextOwner.get();
    pText->SetAttribute("width", "stretch");
    pText->SetAttribute("height", "40");
    pText->SetAttribute("padding", "0,2,0,0");
    pText->SetMouseEnabled(false);
    pRow->AddOwnedItem(std::move(pTextOwner));

    // 20 + 16 px of text in a 40 px row: the detail line used to be 12 px
    // high with a font that is really 14 px (system_10 does not exist in the
    // theme, so dui falls back to the default), which cut the bottom of the
    // glyphs off.
    MakeLabel(pText, U8String(place.label.c_str()), "system_14",
              m_pal.textBody, "left,vcenter", "stretch", "20");
    MakeLabel(pText, U8String(place.detail.c_str()), "system_12",
              m_pal.textHint, "left,vcenter", "stretch", "16");
    return pRowOwner;
}

// ---------------------------------------------------------------------------
// Walking
// ---------------------------------------------------------------------------
void SpaceForm::StartScan(const std::string& path)
{
    m_rootPath = space::NormalizePath(path);
    m_result.reset();
    m_displayed.clear();
    m_found = 0;
    m_total = 0;
    m_truncated = false;
    m_detailsTruncated = false;
    m_phase = 0.0f;

    m_columns.clear();
    Column root;
    root.path = m_rootPath;
    root.title = LeafName(m_rootPath);
    m_columns.push_back(std::move(root));

    // Start before the columns are built so the empty column already knows it
    // is looking at a running walk.
    m_scanner.Start(m_rootPath);
    StartScanTimer();

    RebuildColumns();
    UpdateAll();
    UpdateSidebarSelection();
    InvalidateAll();
}

void SpaceForm::Rescan()
{
    if (m_rootPath.empty()) {
        return;
    }
    StartScan(m_rootPath);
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
    // the left column now, so a long scan fills it while it runs.
    DrainCompleted();

    space::Result result;
    const bool finished = m_scanner.TakeResult(result);
    if (finished) {
        StopScanTimer();
        if (!result.cancelled && result.path == m_rootPath) {
            m_result = std::make_unique<space::Result>(std::move(result));
            FinishScan();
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
    if (!m_columnWidgets.empty()) {
        SyncScrollRange(m_columnWidgets[0].list);
    }
    if (const char* trace = std::getenv("POLLUX_SPACE_TRACE"); trace != nullptr) {
        fprintf(stderr, "[space] rows=%zu found=%zu columns=%zu running=%d\n",
                m_displayed.size(), m_found, m_columns.size(),
                m_scanner.Running() ? 1 : 0);
        fflush(stderr);
    }
}

void SpaceForm::DrainCompleted()
{
    std::vector<space::Item> done;
    if (m_scanner.TakeCompleted(done) == 0) {
        return;
    }
    if (m_columns.empty()) {
        return;
    }
    Column& root = m_columns[0];
    const size_t cap = space::MaxRows();
    const bool wasEmpty = root.rows.empty();
    if (wasEmpty && !m_columnWidgets.empty() &&
        m_columnWidgets[0].list != nullptr) {
        // The "正在扫描…" message row is in the way of the first real rows.
        m_columnWidgets[0].list->RemoveAllItems();
        m_columnWidgets[0].rows.clear();
    }

    for (space::Item& item : done) {
        ++m_found;
        if (root.rows.size() >= cap) {
            m_truncated = true;
            continue;
        }
        Row row = RowFromItem(item);
        m_displayed.push_back(std::move(item));
        root.rows.push_back(std::move(row));
        AppendRowWidget(0, root.rows.size() - 1);
    }
    if (!m_columnWidgets.empty()) {
        SyncScrollRange(m_columnWidgets[0].list);
    }
}

void SpaceForm::FinishScan()
{
    if (m_result == nullptr || m_columns.empty()) {
        return;
    }

    const int oldSelection = m_columns[0].selected;
    const std::string selectedPath =
        oldSelection >= 0 &&
                oldSelection < static_cast<int>(m_columns[0].rows.size())
            ? m_columns[0].rows[static_cast<size_t>(oldSelection)].path
            : std::string();

    m_displayed = std::move(m_result->items);
    m_found = m_result->found;
    m_truncated = m_result->truncated;
    m_detailsTruncated = m_result->detailsTruncated;
    m_total = m_result->total;

    m_columns[0].sharesKnown = true;
    m_columns[0].total = m_total;
    m_columns[0].rows.clear();
    for (const space::Item& item : m_displayed) {
        m_columns[0].rows.push_back(RowFromItem(item));
    }
    m_columns[0].selected = FindRow(0, selectedPath);
    if (m_columns[0].selected < 0 && m_columns.size() > 1) {
        // The opened top-level folder fell out of the capped, re-sorted list;
        // the columns that hang off it can no longer be reached.
        TruncateColumns(1);
    }
    RebuildColumns();
}

// ---------------------------------------------------------------------------
// Navigation
// ---------------------------------------------------------------------------
void SpaceForm::SelectRow(size_t column, size_t row, bool open)
{
    if (column >= m_columns.size() || row >= m_columns[column].rows.size()) {
        return;
    }
    const Row selected = m_columns[column].rows[row];
    const bool same = m_columns[column].selected == static_cast<int>(row);
    if (same) {
        // A file row is already selected, or the folder's column is already
        // open to the right; there is nothing to rebuild.
        if (!selected.isDir || m_columns.size() > column + 1) {
            UpdateAll();
            return;
        }
    }

    const auto buildBegan = std::chrono::steady_clock::now();
    m_columns[column].selected = static_cast<int>(row);
    UpdateRowSelection(column);

    if (!selected.isDir) {
        TruncateColumns(column + 1);
    } else if (open) {
        TruncateColumns(column + 1);

        Column next;
        next.path = selected.path;
        next.title = selected.name;
        next.folder = selected.folder;
        next.node = selected.node;
        if (next.folder && next.node < next.folder->Count()) {
            next.total = next.folder->At(next.node).size;
            next.sharesKnown = true;
            next.rows = RowsOf(next.folder, next.node);
        }
        m_columns.push_back(std::move(next));
        AddColumnWidget(m_columns.size() - 1);
        ScrollColumnIntoView(m_columns.size() - 1);
    }
    if (const char* trace = std::getenv("POLLUX_SPACE_TRACE"); trace != nullptr) {
        const double buildMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - buildBegan).count();
        fprintf(stderr,
                "[space] select col=%zu row=%zu columns=%zu build_ms=%.1f "
                "dir=%d path=%s\n",
                column, row, m_columns.size(), buildMs,
                selected.isDir ? 1 : 0, selected.path.c_str());
        fflush(stderr);
    }
    UpdateAll();
}

void SpaceForm::ActivateSelection()
{
    if (m_columns.empty()) {
        return;
    }
    const size_t last = m_columns.size() - 1;
    const Column& column = m_columns[last];
    if (column.rows.empty()) {
        return;
    }
    const int selected = column.selected < 0 ? 0 : column.selected;
    if (column.rows[static_cast<size_t>(selected)].isDir) {
        SelectRow(last, static_cast<size_t>(selected), true);
    } else {
        LaunchFiles(column.path);
    }
}

void SpaceForm::MoveSelection(int delta)
{
    if (m_columns.empty()) {
        return;
    }
    const size_t last = m_columns.size() - 1;
    Column& column = m_columns[last];
    if (column.rows.empty()) {
        return;
    }
    if (column.selected < 0) {
        column.selected = delta > 0 ? 0
                                    : static_cast<int>(column.rows.size()) - 1;
    } else {
        int next = column.selected + delta;
        if (next < 0) {
            next = 0;
        }
        if (next >= static_cast<int>(column.rows.size())) {
            next = static_cast<int>(column.rows.size()) - 1;
        }
        column.selected = next;
    }
    UpdateRowSelection(last);
    EnsureRowVisible(last, column.selected);
    UpdateAll();
}

void SpaceForm::GoUp()
{
    if (m_columns.size() > 1) {
        TruncateColumns(m_columns.size() - 1);
        UpdateRowSelection(m_columns.size() - 1);
        ScrollColumnIntoView(m_columns.size() - 1);
        if (const char* trace = std::getenv("POLLUX_SPACE_TRACE");
            trace != nullptr) {
            fprintf(stderr, "[space] up columns=%zu path=%s\n",
                    m_columns.size(), m_columns.back().path.c_str());
            fflush(stderr);
        }
        UpdateAll();
        return;
    }
    if (m_rootPath.empty() || m_rootPath == "/") {
        return;
    }
    // Going above the scanned folder means reading a tree that was never
    // walked; this is the one "up" that costs a scan.
    StartScan(ParentPath(m_rootPath));
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
void SpaceForm::UpdateAll()
{
    UpdatePathRow();
    UpdateStats();
    UpdateLive();
    UpdateStatus();
    InvalidateAll();
}

void SpaceForm::UpdatePathRow()
{
    const std::string path =
        m_columns.empty() ? m_rootPath : m_columns.back().path;
    if (m_pPathLabel != nullptr) {
        m_pPathLabel->SetText(U8String(ElideHead(path, 96).c_str()));
        m_pPathLabel->SetToolTipText(path);
    }
    if (m_pUpButton != nullptr) {
        const bool canUp = m_columns.size() > 1 ||
                           (!m_rootPath.empty() && m_rootPath != "/");
        m_pUpButton->SetEnabled(canUp);
        m_pUpButton->SetToolTipText(
            m_columns.size() > 1 ? "收起一级" : "扫描上一级文件夹");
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
        if (m_result->detailsTruncated) {
            text += " · 部分深层结构未记录";
        }
    } else {
        text = "尚未扫描。";
    }
    m_pStatsLabel->SetText(text);
}

void SpaceForm::UpdateLive()
{
    const bool scanning = m_scanner.Running();

    if (m_pLiveStrip != nullptr) {
        m_pLiveStrip->SetActive(scanning);
    }
    if (m_pLiveName == nullptr || m_pLiveDetail == nullptr) {
        return;
    }

    if (scanning) {
        const space::Live live = m_scanner.GetLive();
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
        const Row* selected = SelectedRow();
        if (selected != nullptr) {
            m_pLiveName->SetText("已选 " + U8String(selected->name.c_str()) +
                                 (selected->isDir ? U8String("/")
                                                  : U8String()));
            std::string detail = pollux::FormatSize(selected->size);
            const double share = SelectedShare();
            if (share > 0.0) {
                detail += "  ·  占比 " + std::string(ShareText(share).c_str());
            }
            detail += "  ·  " + TimeText(selected->mtime);
            m_pLiveDetail->SetText(U8String(detail.c_str()));
        } else {
            m_pLiveName->SetText("扫描完成 · 共 " +
                                 Num(static_cast<long long>(m_result->found)) +
                                 " 项");
            m_pLiveDetail->SetText(
                U8String(pollux::FormatSize(m_result->total).c_str()));
        }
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
    const long long levels =
        m_columns.empty() ? 0 : static_cast<long long>(m_columns.size()) - 1;

    U8String status;
    if (scanning) {
        status = "已列出 " + Num(static_cast<long long>(m_found)) + " 项";
        if (levels > 0) {
            status += " · 已展开 " + Num(levels) + " 级";
        }
    } else if (m_result != nullptr) {
        status = "共 " + Num(static_cast<long long>(m_found)) + " 项";
        if (m_truncated) {
            status += " · 仅显示最大的 " +
                      Num(static_cast<long long>(m_displayed.size())) + " 项";
        }
        if (levels > 0) {
            status += " · 已展开 " + Num(levels) + " 级";
        }
    } else {
        status = "尚未扫描。";
    }
    m_pStatusLabel->SetText(status);

    if (m_pMessageLabel == nullptr) {
        return;
    }
    if (scanning) {
        const space::Progress progress = m_scanner.GetProgress();
        m_pMessageLabel->SetText(
            progress.current.empty()
                ? U8String("正在读取目录…")
                : U8String(ElideHead(progress.current, 64).c_str()));
        m_pMessageLabel->SetStateTextColor(ui::kControlStateNormal,
                                           m_pal.textHint);
        m_pMessageLabel->SetToolTipText(progress.current);
        return;
    }

    const Row* selected = SelectedRow();
    if (selected != nullptr) {
        m_pMessageLabel->SetText(U8String(ElideHead(selected->path, 56).c_str()));
        m_pMessageLabel->SetToolTipText(selected->path);
    } else {
        m_pMessageLabel->SetText(
            "单击文件夹逐级展开 · 双击文件用文件管理器打开");
        m_pMessageLabel->SetToolTipText(std::string());
    }
    m_pMessageLabel->SetStateTextColor(ui::kControlStateNormal, m_pal.textHint);
}

const SpaceForm::Row* SpaceForm::SelectedRow() const
{
    if (m_columns.empty()) {
        return nullptr;
    }
    const Column& column = m_columns.back();
    if (column.selected < 0 ||
        column.selected >= static_cast<int>(column.rows.size())) {
        return nullptr;
    }
    return &column.rows[static_cast<size_t>(column.selected)];
}

double SpaceForm::SelectedShare() const
{
    if (m_columns.empty()) {
        return -1.0;
    }
    const Column& column = m_columns.back();
    if (!column.sharesKnown || column.total == 0 || column.selected < 0 ||
        column.selected >= static_cast<int>(column.rows.size())) {
        return -1.0;
    }
    return static_cast<double>(
               column.rows[static_cast<size_t>(column.selected)].size) /
           static_cast<double>(column.total);
}

int SpaceForm::FindRow(size_t column, const std::string& path) const
{
    if (column >= m_columns.size() || path.empty()) {
        return -1;
    }
    const std::vector<Row>& rows = m_columns[column].rows;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].path == path) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Row helpers
// ---------------------------------------------------------------------------
SpaceForm::Row SpaceForm::RowFromItem(const space::Item& item)
{
    Row row;
    row.name = item.name;
    row.path = item.path;
    row.isDir = item.isDir;
    row.size = item.size;
    row.apparent = item.apparent;
    row.items = item.items;
    row.mtime = item.mtime;
    row.folder = item.folder;
    row.node = 0;
    return row;
}

std::vector<SpaceForm::Row> SpaceForm::RowsOf(
    const space::Folder::Ptr& folder, uint32_t node) const
{
    std::vector<Row> rows;
    if (!folder || node >= folder->Count()) {
        return rows;
    }
    const size_t count = folder->ChildCount(node);
    rows.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const uint32_t child = folder->ChildAt(node, i);
        if (child == space::kNoNode) {
            continue;
        }
        const space::Entry& entry = folder->At(child);
        Row row;
        row.name = entry.name;
        row.path = folder->PathOf(child);
        row.isDir = entry.isDir;
        row.size = entry.size;
        row.apparent = entry.apparent;
        row.items = entry.Items();
        row.mtime = entry.mtime;
        row.folder = entry.isDir ? folder : space::Folder::Ptr();
        row.node = child;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string SpaceForm::LeafName(const std::string& path)
{
    if (path.empty() || path == "/") {
        return "/";
    }
    std::string trimmed = path;
    while (trimmed.size() > 1 && trimmed.back() == '/') {
        trimmed.pop_back();
    }
    const size_t slash = trimmed.find_last_of('/');
    if (slash == std::string::npos) {
        return trimmed;
    }
    return trimmed.substr(slash + 1);
}

std::string SpaceForm::ParentPath(const std::string& path)
{
    if (path.size() <= 1) {
        return "/";
    }
    std::string trimmed = path;
    while (trimmed.size() > 1 && trimmed.back() == '/') {
        trimmed.pop_back();
    }
    const size_t slash = trimmed.find_last_of('/');
    if (slash == std::string::npos || slash == 0) {
        return "/";
    }
    return trimmed.substr(0, slash);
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
