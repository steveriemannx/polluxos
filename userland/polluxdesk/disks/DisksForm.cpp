#include "DisksForm.h"

#include "DiskWidgets.h"
#include "PolluxAppIcons.h"
#include "PolluxPaths.h"
#include "PolluxSettings.h"

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>

namespace {

const U8String kTransparent = "#00000000";

const int kSidebarWidth = 208;
const int kRowHeight    = 46;
const int kHeaderHeight = 32;

// The table's column widths.  The name column takes what is left; the other
// four are fixed so the heading row and the data rows line up without either
// of them measuring text.
const int kTypeW   = 160;
const int kSizeW   = 86;
const int kStatusW = 170;
const int kUsageW  = 130;
const int kBarW    = 64;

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

U8String WithAlpha(const U8String& colour, const char* alpha)
{
    if (colour.size() != 9 || colour[0] != '#') {
        return colour;
    }
    return U8String("#") + U8String(alpha) + colour.substr(3);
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

std::string FirstLineOf(std::string text)
{
    const size_t newline = text.find('\n');
    if (newline != std::string::npos) {
        text.resize(newline);
    }
    return text;
}

}  // namespace

// ---------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------
DisksForm::DisksForm() = default;

DisksForm::~DisksForm()
{
    if (m_timerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_timerId);
        m_timerId = 0;
    }
}

U8String DisksForm::GetSkinFolder()
{
    return "";
}

U8String DisksForm::GetSkinFile()
{
    // Pure code mode: no layout XML is loaded.
    return "";
}

void DisksForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 1040;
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

void DisksForm::OnInitWindow()
{
    SetShadowAttached(false);

    m_settings = pollux::Load();
    m_settingsMtime = pollux::MtimeNs(pollux::ConfigPath());
    ApplyAppearance();

    // Read before building so the first paint already has the real inventory;
    // the window is not shown until the constructor returns anyway.
    RefreshData(false);

    BuildUi();
    BaseClass::OnInitWindow();

    // The table's scrollbar: the theme's bar starts hidden and only comes back
    // when it is not auto-hiding, so the range change can show it.
    for (ui::VScrollBox* box : { m_pSidebarScroll, m_pTable }) {
        if (box != nullptr) {
            ui::ScrollBar* bar = box->GetVScrollBar();
            if (bar != nullptr) {
                bar->SetClass("vscrollbar");
                bar->SetAutoHideScroll(false);
            }
        }
    }

    RefreshUi();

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

void DisksForm::OnTick()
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

void DisksForm::RebuildUi()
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

    RefreshUi();
    InvalidateAll();

    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        SyncScrollRange(m_pSidebarScroll);
        SyncScrollRange(m_pTable);
    }, 200, 1);
}

// ---------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------
void DisksForm::ApplyAppearance()
{
    const bool dark = pollux::IsDark(m_settings);
    m_pal.accent = U8String(pollux::AccentHex(m_settings));
    m_pal.onAccent = "#FFFFFFFF";
    m_pal.selection = WithAlpha(m_pal.accent, "33");
    m_pal.selectionStrong = WithAlpha(m_pal.accent, "4D");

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
        m_pal.mapFree           = "#24FFFFFF";
        m_pal.mapInactive       = "#FF7C7C82";
        m_pal.mapUnknown        = "#FF55555A";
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
        m_pal.mapFree           = "#FFE9E9EE";
        m_pal.mapInactive       = "#FFB8B8C0";
        m_pal.mapUnknown        = "#FFD1D1D6";
        m_pal.secondaryBg       = "#14000000";
        m_pal.secondaryBgDisabled = "#0A000000";
        m_pal.success           = "#FF248A3D";
        m_pal.danger            = "#FFD70015";
    }
}

// ---------------------------------------------------------------------------
// Shared control helpers
// ---------------------------------------------------------------------------
void DisksForm::SetRadius(ui::Control* control, int radius, bool interactive)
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

void DisksForm::SetAllStateColors(ui::Control* control, const U8String& colour)
{
    control->SetStateColor(ui::kControlStateNormal, colour);
    control->SetStateColor(ui::kControlStateHot, colour);
    control->SetStateColor(ui::kControlStatePushed, colour);
    control->SetStateColor(ui::kControlStateDisabled, colour);
}

void DisksForm::SyncScrollRange(ui::VScrollBox* box)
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

void DisksForm::PrepareScrollBox(ui::VScrollBox* box)
{
    box->EnableScrollBar(true, false);
    box->SetVerScrollUnitPixels(48, true);
    box->SetBkColor(kTransparent);
    box->SetBorderColor(kTransparent);
}

void DisksForm::ShellQuote(U8String& arg)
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

ui::Label* DisksForm::MakeLabel(ui::Box* parent, const U8String& text,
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
    // box when a child is added, and setting a width afterwards does not run
    // that arrangement again.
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

std::unique_ptr<ui::Button> DisksForm::MakeToolButton(const U8String& text,
                                                      const U8String& tip)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(text);
    button->SetAttribute("font", "system_14");
    button->SetAttribute("width", "72");
    button->SetAttribute("height", "30");
    button->SetAttribute("text_align", "hcenter,vcenter");
    // The header row centres its children by the child's own valign -- the
    // row's child_align does not move a 30 px button inside a 56 px bar -- so
    // the button sits 13 px below the top instead of hugging it, on the same
    // centre line as the title beside it.
    button->SetAttribute("valign", "center");
    button->SetAttribute("cursor_type", "hand");
    SetAllStateColors(button, m_pal.secondaryBg);
    // Hovering or pressing fills the button with the accent colour (blue by
    // default) and turns the text white, the same way the file scanner's
    // tool buttons behave; the idle look stays quiet.
    button->SetStateColor(ui::kControlStateHot, m_pal.accent);
    button->SetStateColor(ui::kControlStatePushed, m_pal.accent);
    button->SetStateTextColor(ui::kControlStateNormal, m_pal.textBody);
    button->SetStateTextColor(ui::kControlStateHot, m_pal.onAccent);
    button->SetStateTextColor(ui::kControlStatePushed, m_pal.onAccent);
    button->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
    SetRadius(button, 7, true);
    button->SetToolTipText(tip);
    return buttonOwner;
}

std::unique_ptr<ui::Button> DisksForm::MakeActionButton(const U8String& text, bool primary)
{
    auto buttonOwner = std::make_unique<ui::Button>(this);
    ui::Button* button = buttonOwner.get();
    button->SetText(text);
    button->SetAttribute("font", "system_14");
    button->SetAttribute("width", "76");
    button->SetAttribute("height", "30");
    button->SetAttribute("margin", "8,0,0,0");
    button->SetAttribute("text_align", "hcenter,vcenter");
    button->SetAttribute("cursor_type", "hand");
    if (primary) {
        SetAllStateColors(button, m_pal.accent);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.onAccent);
        button->SetStateTextColor(ui::kControlStateHot, m_pal.onAccent);
        button->SetStateTextColor(ui::kControlStatePushed, m_pal.onAccent);
        button->SetStateColor(ui::kControlStateDisabled,
                              m_pal.secondaryBgDisabled);
        button->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
    } else {
        SetAllStateColors(button, m_pal.secondaryBg);
        button->SetStateTextColor(ui::kControlStateNormal, m_pal.textBody);
        button->SetStateTextColor(ui::kControlStateHot, m_pal.textBody);
        button->SetStateTextColor(ui::kControlStatePushed, m_pal.textBody);
        button->SetStateColor(ui::kControlStateDisabled,
                              m_pal.secondaryBgDisabled);
        button->SetStateTextColor(ui::kControlStateDisabled, m_pal.textHint);
    }
    SetRadius(button, 7, true);
    return buttonOwner;
}

/** The disk icon: the same artwork the Dock and the Launchpad show for this
 *  app (`public/filesystem/drive-harddisk.svg`, with the offset correction in
 *  common/PolluxAppIcons.h).  The window used to paint its own flat drive out
 *  of boxes, so the icon inside the app did not look like the app's icon. */
std::unique_ptr<ui::Control> DisksForm::MakeDriveIcon(int size)
{
    auto pIconOwner = std::make_unique<ui::Control>(this);
    ui::Control* pIcon = pIconOwner.get();
    pIcon->SetAttribute("width", Num(size));
    pIcon->SetAttribute("height", Num(size));
    pIcon->SetAttribute("valign", "center");
    pIcon->SetMouseEnabled(false);
    pIcon->SetBkImage(U8String(pollux::TileIconImage(
        "public/filesystem/drive-harddisk.svg", size, size).c_str()));
    return pIconOwner;
}

std::unique_ptr<ui::VBox> DisksForm::MakeFolderGlyph(int size)
{
    auto glyphOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* glyph = glyphOwner.get();
    glyph->SetAttribute("width", Num(size * 13 / 10));
    glyph->SetAttribute("height", Num(size * 4 / 5));
    glyph->SetBkColor(m_pal.accent);
    glyph->SetBkColor2(WithAlpha(m_pal.accent, "CC"));
    glyph->SetBkColor2Direction("1");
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

std::unique_ptr<ui::VBox> DisksForm::MakeFileGlyph(int size)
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
void DisksForm::BuildUi()
{
    m_diskRows.clear();
    m_volumeRows.clear();
    m_partRows.clear();

    m_pTitle = nullptr;
    m_pRefreshButton = nullptr;
    m_pViewHost = nullptr;
    m_pSidebar = nullptr;
    m_pSidebarScroll = nullptr;
    m_pContent = nullptr;
    m_pDiskCard = nullptr;
    m_pDiskIconCell = nullptr;
    m_pDiskTitle = nullptr;
    m_pDiskMeta = nullptr;
    m_pSchemePill = nullptr;
    m_pMap = nullptr;
    m_pMapFreeLabel = nullptr;
    m_pMapTotalLabel = nullptr;
    m_pTableCard = nullptr;
    m_pTable = nullptr;
    m_pActionTitle = nullptr;
    m_pActionDetail = nullptr;
    m_pMountButton = nullptr;
    m_pUnmountButton = nullptr;
    m_pOpenButton = nullptr;
    m_pStatusLabel = nullptr;
    m_pMessageLabel = nullptr;

    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    pRoot->SetBkColor(m_pal.windowBg);
    pRoot->SetBorderColor(kTransparent);
    pRoot->SetAttribute("border_size", "0");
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

void DisksForm::BuildHeader(ui::VBox* pRoot)
{
    auto pHeaderOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pHeader = pHeaderOwner.get();
    pHeader->SetAttribute("height", "56");
    pHeader->SetAttribute("width", "stretch");
    pHeader->SetAttribute("padding", "16,0,16,0");
    pHeader->SetAttribute("child_align", "vcenter");
    pHeader->SetBkColor(m_pal.headerBg);

    m_pTitle = MakeLabel(pHeader, "磁盘管理器", "system_bold_20",
                         m_pal.textStrong, "left,vcenter", "auto", "stretch");

    auto pSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pSpacer = pSpacerOwner.get();
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetMouseEnabled(false);
    pHeader->AddOwnedItem(std::move(pSpacerOwner));

    auto m_pRefreshButtonOwner = MakeToolButton("刷新", "重新扫描磁盘与分区");
    m_pRefreshButton = m_pRefreshButtonOwner.get();
    m_pRefreshButton->AttachClick([this](const ui::EventArgs&) {
        RefreshData(true);
        RefreshUi();
        SetMessage("已重新扫描磁盘。", false);
        return true;
    });
    pHeader->AddOwnedItem(std::move(m_pRefreshButtonOwner));

    pRoot->AddOwnedItem(std::move(pHeaderOwner));
}

void DisksForm::BuildBody(ui::VBox* pRoot)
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

void DisksForm::BuildSidebar(ui::HBox* pParent)
{
    auto m_pSidebarOwner = std::make_unique<ui::VBox>(this);
    m_pSidebar = m_pSidebarOwner.get();
    m_pSidebar->SetAttribute("width", Num(kSidebarWidth));
    m_pSidebar->SetAttribute("height", "stretch");
    m_pSidebar->SetAttribute("padding", "10,8,10,8");
    m_pSidebar->SetBkColor(m_pal.sidebarBg);

    auto m_pSidebarScrollOwner = std::make_unique<ui::VScrollBox>(this);
    m_pSidebarScroll = m_pSidebarScrollOwner.get();
    m_pSidebarScroll->SetAttribute("width", "stretch");
    m_pSidebarScroll->SetAttribute("height", "stretch");
    PrepareScrollBox(m_pSidebarScroll);
    m_pSidebar->AddOwnedItem(std::move(m_pSidebarScrollOwner));

    pParent->AddOwnedItem(std::move(m_pSidebarOwner));
}

void DisksForm::BuildContent(ui::HBox* pParent)
{
    auto m_pContentOwner = std::make_unique<ui::VBox>(this);
    m_pContent = m_pContentOwner.get();
    m_pContent->SetAttribute("width", "stretch");
    m_pContent->SetAttribute("height", "stretch");
    m_pContent->SetAttribute("padding", "16,12,16,10");
    m_pContent->SetBkColor(m_pal.windowBg);

    // One host, swapped between the disk inventory and the file-space walk.
    // Switching happens from the header's tabs, so emptying this box cannot
    // delete the control that is handling the click.
    auto m_pViewHostOwner = std::make_unique<ui::VBox>(this);
    m_pViewHost = m_pViewHostOwner.get();
    m_pViewHost->SetAttribute("width", "stretch");
    m_pViewHost->SetAttribute("height", "stretch");
    m_pContent->AddOwnedItem(std::move(m_pViewHostOwner));
    BuildActiveView();

    pParent->AddOwnedItem(std::move(m_pContentOwner));
}

void DisksForm::BuildDiskCard(ui::VBox* pParent)
{
    auto m_pDiskCardOwner = std::make_unique<ui::VBox>(this);
    m_pDiskCard = m_pDiskCardOwner.get();
    m_pDiskCard->SetAttribute("width", "stretch");
    m_pDiskCard->SetAttribute("height", "auto");
    m_pDiskCard->SetAttribute("margin", "0,0,0,12");
    m_pDiskCard->SetAttribute("padding", "16,14,16,14");
    m_pDiskCard->SetBkColor(m_pal.cardBg);
    m_pDiskCard->SetBorderColor(m_pal.cardBorder);
    m_pDiskCard->SetAttribute("border_size", "1");
    SetRadius(m_pDiskCard, 12, false);

    auto pTopOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pTop = pTopOwner.get();
    pTop->SetAttribute("width", "stretch");
    pTop->SetAttribute("height", "52");
    pTop->SetAttribute("child_align", "vcenter");
    m_pDiskCard->AddOwnedItem(std::move(pTopOwner));

    auto m_pDiskIconCellOwner = std::make_unique<ui::HBox>(this);
    m_pDiskIconCell = m_pDiskIconCellOwner.get();
    m_pDiskIconCell->SetAttribute("width", "60");
    m_pDiskIconCell->SetAttribute("height", "52");
    m_pDiskIconCell->SetAttribute("child_align", "hcenter");
    m_pDiskIconCell->SetMouseEnabled(false);
    m_pDiskIconCell->AddOwnedItem(MakeDriveIcon(40));
    pTop->AddOwnedItem(std::move(m_pDiskIconCellOwner));

    auto pInfoOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pInfo = pInfoOwner.get();
    pInfo->SetAttribute("width", "stretch");
    pInfo->SetAttribute("height", "52");
    pInfo->SetAttribute("padding", "4,0,0,0");
    pTop->AddOwnedItem(std::move(pInfoOwner));

    m_pDiskTitle = MakeLabel(pInfo, "未选择磁盘", "system_bold_18",
                             m_pal.textStrong, "left,vcenter",
                             "stretch", "26");

    m_pDiskMeta = MakeLabel(pInfo, "", "system_12", m_pal.textHint,
                            "left,vcenter", "stretch", "18");

    m_pSchemePill = MakeLabel(pTop, "—", "system_12", m_pal.textHint,
                              "hcenter,vcenter", "64", "24");
    m_pSchemePill->SetBkColor(m_pal.track);
    SetRadius(m_pSchemePill, 6, false);

    auto m_pMapOwner = std::make_unique<diskui::PartitionMap>(this);
    m_pMap = m_pMapOwner.get();
    m_pMap->SetAttribute("width", "stretch");
    m_pMap->SetAttribute("height", "28");
    m_pMap->SetAttribute("margin", "0,8,0,0");
    m_pMap->SetTrackColour(m_pal.track);
    m_pDiskCard->AddOwnedItem(std::move(m_pMapOwner));

    auto pLegendOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pLegend = pLegendOwner.get();
    pLegend->SetAttribute("width", "stretch");
    pLegend->SetAttribute("height", "22");
    pLegend->SetAttribute("margin", "0,6,0,0");
    pLegend->SetAttribute("child_align", "vcenter");
    m_pDiskCard->AddOwnedItem(std::move(pLegendOwner));

    auto addLegend = [this, pLegend](const U8String& colour, const char* text,
                                     bool outlined) {
        auto pDotOwner = std::make_unique<ui::Control>(this);
        ui::Control* pDot = pDotOwner.get();
        pDot->SetAttribute("width", "8");
        pDot->SetAttribute("height", "8");
        pDot->SetAttribute("margin", "0,0,6,0");
        pDot->SetAttribute("valign", "center");
        pDot->SetBkColor(colour);
        if (outlined) {
            pDot->SetBorderColor(m_pal.hairline);
            pDot->SetAttribute("border_size", "1");
        }
        SetRadius(pDot, 4, false);
        pDot->SetMouseEnabled(false);
        pLegend->AddOwnedItem(std::move(pDotOwner));

        MakeLabel(pLegend, text, "system_12", m_pal.textHint,
                  "left,vcenter", "auto", "stretch");

        auto pGapOwner = std::make_unique<ui::Control>(this);
        ui::Control* pGap = pGapOwner.get();
        pGap->SetAttribute("width", "14");
        pGap->SetMouseEnabled(false);
        pLegend->AddOwnedItem(std::move(pGapOwner));
    };
    addLegend(m_pal.accent, "已装载", false);
    addLegend(m_pal.mapInactive, "未装载", false);
    addLegend(m_pal.mapFree, "未分区空间", true);

    auto pSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pSpacer = pSpacerOwner.get();
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetMouseEnabled(false);
    pLegend->AddOwnedItem(std::move(pSpacerOwner));

    m_pMapTotalLabel = MakeLabel(pLegend, "", "system_12", m_pal.textHint,
                                 "right,vcenter", "auto", "stretch");

    pParent->AddOwnedItem(std::move(m_pDiskCardOwner));
}

void DisksForm::BuildTableCard(ui::VBox* pParent)
{
    auto m_pTableCardOwner = std::make_unique<ui::VBox>(this);
    m_pTableCard = m_pTableCardOwner.get();
    m_pTableCard->SetAttribute("width", "stretch");
    m_pTableCard->SetAttribute("height", "stretch");
    m_pTableCard->SetBkColor(m_pal.cardBg);
    m_pTableCard->SetBorderColor(m_pal.cardBorder);
    m_pTableCard->SetAttribute("border_size", "1");
    SetRadius(m_pTableCard, 12, false);

    auto pHeaderOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pHeader = pHeaderOwner.get();
    pHeader->SetAttribute("width", "stretch");
    pHeader->SetAttribute("height", Num(kHeaderHeight));
    pHeader->SetAttribute("padding", "12,0,12,0");
    pHeader->SetAttribute("child_align", "vcenter");
    pHeader->SetBkColor(m_pal.headerBg);
    m_pTableCard->AddOwnedItem(std::move(pHeaderOwner));

    auto addColumn = [this, pHeader](const char* text, int width,
                                     const char* align,
                                     const char* margin = "") {
        return MakeLabel(pHeader, text, "system_12", m_pal.textHint, align,
                         width == 0 ? U8String("stretch") : Num(width),
                         "stretch", margin);

    };
    addColumn("名称", 0, "left,vcenter");
    addColumn("类型", kTypeW, "left,vcenter", "0,0,8,0");
    addColumn("大小", kSizeW, "right,vcenter", "0,0,12,0");
    addColumn("状态", kStatusW, "left,vcenter");
    addColumn("使用", kUsageW, "left,vcenter");

    auto pHairlineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pHairline = pHairlineOwner.get();
    pHairline->SetAttribute("height", "1");
    pHairline->SetAttribute("width", "stretch");
    pHairline->SetBkColor(m_pal.hairline);
    pHairline->SetMouseEnabled(false);
    m_pTableCard->AddOwnedItem(std::move(pHairlineOwner));

    auto m_pTableOwner = std::make_unique<ui::VScrollBox>(this);
    m_pTable = m_pTableOwner.get();
    m_pTable->SetAttribute("width", "stretch");
    m_pTable->SetAttribute("height", "stretch");
    PrepareScrollBox(m_pTable);
    m_pTableCard->AddOwnedItem(std::move(m_pTableOwner));

    auto pBottomLineOwner = std::make_unique<ui::Control>(this);
    ui::Control* pBottomLine = pBottomLineOwner.get();
    pBottomLine->SetAttribute("height", "1");
    pBottomLine->SetAttribute("width", "stretch");
    pBottomLine->SetBkColor(m_pal.hairline);
    pBottomLine->SetMouseEnabled(false);
    m_pTableCard->AddOwnedItem(std::move(pBottomLineOwner));

    auto pActionsOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pActions = pActionsOwner.get();
    pActions->SetAttribute("width", "stretch");
    pActions->SetAttribute("height", "58");
    pActions->SetAttribute("padding", "12,0,12,0");
    pActions->SetAttribute("child_align", "vcenter");
    m_pTableCard->AddOwnedItem(std::move(pActionsOwner));

    auto pInfoOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pInfo = pInfoOwner.get();
    pInfo->SetAttribute("width", "stretch");
    pInfo->SetAttribute("height", "58");
    pInfo->SetAttribute("padding", "8,0,0,0");
    pActions->AddOwnedItem(std::move(pInfoOwner));

    m_pActionTitle = MakeLabel(pInfo, "未选择分区", "system_bold_14",
                               m_pal.textStrong, "left,vcenter",
                               "stretch", "24");

    m_pActionDetail = MakeLabel(pInfo, "选择一个分区以装载、卸载或在文件中打开。",
                                "system_12", m_pal.textHint,
                                "left,vcenter", "stretch", "18");

    auto m_pMountButtonOwner = MakeActionButton("装载", true);
    m_pMountButton = m_pMountButtonOwner.get();
    m_pMountButton->AttachClick([this](const ui::EventArgs&) {
        DoMount();
        return true;
    });
    pActions->AddOwnedItem(std::move(m_pMountButtonOwner));

    auto m_pUnmountButtonOwner = MakeActionButton("卸载", false);
    m_pUnmountButton = m_pUnmountButtonOwner.get();
    m_pUnmountButton->AttachClick([this](const ui::EventArgs&) {
        DoUnmount();
        return true;
    });
    pActions->AddOwnedItem(std::move(m_pUnmountButtonOwner));

    auto m_pOpenButtonOwner = MakeActionButton("打开", false);
    m_pOpenButton = m_pOpenButtonOwner.get();
    m_pOpenButton->AttachClick([this](const ui::EventArgs&) {
        OpenInFiles();
        return true;
    });
    pActions->AddOwnedItem(std::move(m_pOpenButtonOwner));

    pParent->AddOwnedItem(std::move(m_pTableCardOwner));
}

void DisksForm::BuildActiveView()
{
    if (m_pViewHost == nullptr) {
        return;
    }
    m_pViewHost->RemoveAllItems();
    m_partRows.clear();

    // Every pointer into the old content dies with it.
    m_pDiskCard = nullptr;
    m_pDiskIconCell = nullptr;
    m_pDiskTitle = nullptr;
    m_pDiskMeta = nullptr;
    m_pSchemePill = nullptr;
    m_pMap = nullptr;
    m_pMapFreeLabel = nullptr;
    m_pMapTotalLabel = nullptr;
    m_pTableCard = nullptr;
    m_pTable = nullptr;
    m_pActionTitle = nullptr;
    m_pActionDetail = nullptr;
    m_pMountButton = nullptr;
    m_pUnmountButton = nullptr;
    m_pOpenButton = nullptr;

    BuildDiskCard(m_pViewHost);
    BuildTableCard(m_pViewHost);
}

void DisksForm::BuildStatusBar(ui::VBox* pRoot)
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
// Data
// ---------------------------------------------------------------------------
void DisksForm::RefreshData(bool keepSelection)
{
    const std::string wantDisk =
        keepSelection ? m_selectedDisk
                      : (!m_startDisk.empty() ? std::string(m_startDisk.c_str())
                                              : m_selectedDisk);
    const std::string wantPart = keepSelection ? m_selectedPart : std::string();

    disks::Snapshot snapshot;
    const bool loaded = disks::Load(snapshot);
    m_disks = std::move(snapshot.disks);
    m_loadError = loaded ? std::string() : snapshot.error;
    if (m_disks.empty() && m_loadError.empty()) {
        m_loadError = "未发现磁盘。";
    }

    m_selectedDisk.clear();
    m_selectedPart.clear();

    for (const disks::Disk& disk : m_disks) {
        if (disk.name == wantDisk) {
            m_selectedDisk = disk.name;
            break;
        }
    }
    if (m_selectedDisk.empty() && !m_disks.empty()) {
        m_selectedDisk = m_disks.front().name;
    }

    const disks::Disk* disk = SelectedDisk();
    if (disk == nullptr) {
        return;
    }
    for (const disks::Partition& part : disk->partitions) {
        if (!part.freeSpace && part.name == wantPart) {
            m_selectedPart = part.name;
            break;
        }
    }
    if (m_selectedPart.empty()) {
        const disks::Partition* pick = DefaultPartition(*disk);
        if (pick != nullptr) {
            m_selectedPart = pick->name;
        }
    }
}

void DisksForm::RefreshUi()
{
    RebuildSidebar();
    ReloadTable();
    UpdateDiskCard();
    UpdateActionBar();
    UpdateStatus();
}

void DisksForm::RebuildSidebar()
{
    if (m_pSidebarScroll == nullptr) {
        return;
    }
    m_pSidebarScroll->RemoveAllItems();
    m_diskRows.clear();
    m_volumeRows.clear();

    MakeLabel(m_pSidebarScroll, "磁盘", "system_12", m_pal.textHint,
              "left,vcenter", "stretch", "24");

    if (m_disks.empty()) {
        MakeLabel(m_pSidebarScroll,
                  m_loadError.empty() ? "未发现磁盘。"
                                      : U8String(m_loadError.c_str()),
                  "system_12", m_pal.textHint, "left,vcenter",
                  "stretch", "40");
        SyncScrollRange(m_pSidebarScroll);
        return;
    }

    for (const disks::Disk& disk : m_disks) {
        auto pRowOwner = MakeDiskRow(
            disk, disk.name == m_selectedDisk);
        ui::ButtonHBox* pRow = pRowOwner.get();
        pRow->AttachClick([this, name = disk.name](const ui::EventArgs&) {
            SelectDisk(name);
            return true;
        });
        m_pSidebarScroll->AddOwnedItem(std::move(pRowOwner));
        DiskRowRef ref;
        ref.button = pRow;
        ref.name = disk.name;
        m_diskRows.push_back(std::move(ref));
    }

    bool anyMounted = false;
    for (const disks::Disk& disk : m_disks) {
        for (const disks::Partition& part : disk.partitions) {
            if (!part.freeSpace && part.mounted) {
                anyMounted = true;
                break;
            }
        }
        if (anyMounted) {
            break;
        }
    }
    if (!anyMounted) {
        SyncScrollRange(m_pSidebarScroll);
        return;
    }

    MakeLabel(m_pSidebarScroll, "已装载的宗卷", "system_12",
              m_pal.textHint, "left,vcenter", "stretch", "24",
              "10,4,0,0");

    for (const disks::Disk& disk : m_disks) {
        for (const disks::Partition& part : disk.partitions) {
            if (part.freeSpace || !part.mounted) {
                continue;
            }
            auto pRowOwner = MakeVolumeRow(
                disk, part, disk.name == m_selectedDisk &&
                               part.name == m_selectedPart);
            ui::ButtonHBox* pRow = pRowOwner.get();
            pRow->AttachClick([this, diskName = disk.name,
                               partName = part.name](const ui::EventArgs&) {
                SelectDisk(diskName);
                SelectPartition(partName);
                return true;
            });
            m_pSidebarScroll->AddOwnedItem(std::move(pRowOwner));
            VolumeRowRef ref;
            ref.button = pRow;
            ref.disk = disk.name;
            ref.part = part.name;
            ref.mountPoint = part.mountPoint;
            m_volumeRows.push_back(std::move(ref));
        }
    }
    SyncScrollRange(m_pSidebarScroll);
}

std::unique_ptr<ui::ButtonHBox> DisksForm::MakeDiskRow(const disks::Disk& disk, bool selected)
{
    auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
    ui::ButtonHBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "46");
    pRow->SetAttribute("margin", "0,1,0,1");
    pRow->SetAttribute("padding", "8,0,8,0");
    pRow->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pRow, selected ? m_pal.selectionStrong : kTransparent);
    SetRadius(pRow, 7, true);
    pRow->SetToolTipText(disk.model.empty() ? disk.name : disk.model);

    auto pIconCellOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pIconCell = pIconCellOwner.get();
    pIconCell->SetAttribute("width", "32");
    pIconCell->SetAttribute("height", "stretch");
    pIconCell->SetAttribute("child_align", "hcenter");
    pIconCell->SetMouseEnabled(false);
    // The icon's own valign, not the cell's child_align: dui centres a child
    // inside a stretch-height cell only when the child asks for it, and an
    // unasked icon ends up 17 px high with an invisible gap underneath.
    pIconCell->AddOwnedItem(MakeDriveIcon(18));
    pRow->AddOwnedItem(std::move(pIconCellOwner));

    MakeLabel(pRow, disk.name, "system_14", m_pal.textStrong,
              "left,vcenter", "stretch", "stretch");

    if (disk.MountedCount() > 0) {
        auto pDotOwner = std::make_unique<ui::Control>(this);
        ui::Control* pDot = pDotOwner.get();
        pDot->SetAttribute("width", "7");
        pDot->SetAttribute("height", "7");
        pDot->SetAttribute("margin", "0,0,6,0");
        pDot->SetAttribute("valign", "center");
        pDot->SetBkColor(m_pal.accent);
        SetRadius(pDot, 4, false);
        pDot->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pDotOwner));
    }

    MakeLabel(pRow, disks::SizeText(disk.size), "system_12",
              m_pal.textHint, "right,vcenter", "62", "stretch");
    return pRowOwner;
}

std::unique_ptr<ui::ButtonHBox> DisksForm::MakeVolumeRow(const disks::Disk& disk,
                                                              const disks::Partition& part,
                                                              bool selected)
{
    auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
    ui::ButtonHBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "38");
    pRow->SetAttribute("padding", "12,0,8,0");
    pRow->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pRow, selected ? m_pal.selectionStrong : kTransparent);
    SetRadius(pRow, 7, true);

    auto pDotOwner = std::make_unique<ui::Control>(this);
    ui::Control* pDot = pDotOwner.get();
    pDot->SetAttribute("width", "7");
    pDot->SetAttribute("height", "7");
    pDot->SetAttribute("margin", "0,0,8,0");
    pDot->SetAttribute("valign", "center");
    pDot->SetBkColor(m_pal.accent);
    SetRadius(pDot, 4, false);
    pDot->SetMouseEnabled(false);
    pRow->AddOwnedItem(std::move(pDotOwner));

    MakeLabel(pRow, U8String(part.mountPoint.c_str()), "system_12",
              m_pal.textBody, "left,vcenter", "stretch", "stretch");

    MakeLabel(pRow, PercentText(part.UsedFraction()), "system_12",
              m_pal.textHint, "right,vcenter", "40", "stretch");
    // The activity monitor prints exactly these three readings for the same
    // volume; the tooltip is where the disk manager shows them in full.
    pRow->SetToolTipText(disk.name + " · " + part.device + " · " +
                         part.mountFs + " · 已用 " +
                         disks::SizeText(part.used) + " · 可用 " +
                         disks::SizeText(part.avail) + "（" +
                         PercentText(part.UsedFraction()) + "）");
    return pRowOwner;
}

void DisksForm::ReloadTable()
{
    if (m_pTable == nullptr) {
        return;
    }
    m_pTable->RemoveAllItems();
    m_partRows.clear();

    auto addMessage = [this](const U8String& text) {
        auto pLineOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pLine = pLineOwner.get();
        pLine->SetAttribute("width", "stretch");
        pLine->SetAttribute("height", "48");
        pLine->SetAttribute("padding", "14,0,14,0");
        MakeLabel(pLine, text, "system_12", m_pal.textHint,
                  "left,vcenter", "stretch", "stretch");
        m_pTable->AddOwnedItem(std::move(pLineOwner));
    };

    if (m_disks.empty()) {
        addMessage(m_loadError.empty() ? "未发现磁盘。" : U8String(m_loadError.c_str()));
        SyncScrollRange(m_pTable);
        return;
    }
    const disks::Disk* disk = SelectedDisk();
    if (disk == nullptr) {
        addMessage("请选择一个磁盘。");
        SyncScrollRange(m_pTable);
        return;
    }

    int rows = 0;
    for (const disks::Partition& part : disk->partitions) {
        if (part.freeSpace || part.size == 0) {
            continue;
        }
        ++rows;
        const bool selected = part.name == m_selectedPart;

        auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
        ui::ButtonHBox* pRow = pRowOwner.get();
        pRow->SetAttribute("width", "stretch");
        pRow->SetAttribute("height", Num(kRowHeight));
        pRow->SetAttribute("padding", "12,0,12,0");
        pRow->SetAttribute("cursor_type", "hand");
        SetAllStateColors(pRow, selected ? m_pal.selectionStrong : kTransparent);
        SetRadius(pRow, 6, true);

        // Name over device path: a gpart label is the name a person
        // recognizes, while the provider (nda0p1) is what tools and fstyp
        // talk about.  Both fit on a 46px row without stealing each other's
        // width, which a single line could not do for a label like
        // "Basic data partition".
        auto pNameCellOwner = std::make_unique<ui::VBox>(this);
        ui::VBox* pNameCell = pNameCellOwner.get();
        pNameCell->SetAttribute("width", "stretch");
        pNameCell->SetAttribute("height", "stretch");
        pNameCell->SetAttribute("padding", "0,5,0,0");
        pNameCell->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pNameCellOwner));

        MakeLabel(pNameCell,
                  part.label.empty() ? part.name : U8String(part.label.c_str()),
                  "system_14", m_pal.textStrong, "left,vcenter",
                  "stretch", "20");

        MakeLabel(pNameCell, U8String("/dev/") + U8String(part.name.c_str()),
                  "system_12", m_pal.textHint, "left,vcenter",
                  "stretch", "16");

        ui::Label* pType = MakeLabel(pRow,
                                     U8String(disks::TypeText(part).c_str()),
                                     "system_14", m_pal.textBody,
                                     "left,vcenter", Num(kTypeW), "stretch",
                                     "0,0,8,0");
        std::string typeTip = part.type;
        if (!part.fsType.empty()) {
            typeTip += typeTip.empty() ? part.fsType : " · " + part.fsType;
        }
        if (!typeTip.empty()) {
            pType->SetToolTipText(typeTip);
        }

        MakeLabel(pRow, disks::SizeText(part.size), "system_14",
                  m_pal.textHint, "right,vcenter", Num(kSizeW), "stretch",
                  "0,0,12,0");

        const bool mounted = part.mounted;
        ui::Label* pStatus = MakeLabel(
            pRow, U8String(disks::StatusText(part).c_str()), "system_12",
            mounted ? m_pal.accent : m_pal.textHint, "left,vcenter",
            Num(kStatusW), "stretch");
        pStatus->SetToolTipText(disks::StatusText(part));

        auto pUsageOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pUsage = pUsageOwner.get();
        pUsage->SetAttribute("width", Num(kUsageW));
        pUsage->SetAttribute("height", "stretch");
        pUsage->SetAttribute("child_align", "vcenter");
        pUsage->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pUsageOwner));

        const double fraction = part.UsedFraction();
        auto pBarOwner = std::make_unique<diskui::UsageBar>(this);
        diskui::UsageBar* pBar = pBarOwner.get();
        pBar->SetAttribute("width", Num(kBarW));
        pBar->SetAttribute("height", "8");
        pBar->SetAttribute("margin", "8,0,0,0");
        pBar->SetAttribute("valign", "center");
        pBar->SetColours(m_pal.track,
                         fraction >= 0.90 ? m_pal.danger : m_pal.accent);
        pBar->SetFraction(static_cast<float>(fraction));
        pUsage->AddOwnedItem(std::move(pBarOwner));

        ui::Label* pPercent =
            MakeLabel(pUsage, mounted ? PercentText(fraction) : U8String("—"),
                      "system_12", m_pal.textHint, "right,vcenter",
                      "52", "stretch");
        if (mounted) {
            // The same two numbers the activity monitor prints for this
            // volume, plus the two reasons the row's partition size does not
            // add up to them: the root-only reserve inside the filesystem, and
            // the part of the partition the filesystem does not cover.  A
            // person comparing 104 GB with 76 + 16 wants to know why.
            const uint64_t fsTotal = part.used + part.avail + part.reserved;
            std::string tip = "已用 " + disks::SizeText(part.used) +
                              " · 可用 " + disks::SizeText(part.avail) +
                              " · 文件系统 " + disks::SizeText(fsTotal);
            if (part.reserved > 0) {
                tip += "（其中 " + disks::SizeText(part.reserved) +
                       " 由系统保留，仅 root 可写）";
            }
            pBar->SetToolTipText(tip);
            pPercent->SetToolTipText(tip);
        }

        const std::string name = part.name;
        pRow->AttachClick([this, name](const ui::EventArgs&) {
            SelectPartition(name);
            return true;
        });
        pRow->AttachDoubleClick([this, name](const ui::EventArgs&) {
            SelectPartition(name);
            OpenInFiles();
            return true;
        });

        m_pTable->AddOwnedItem(std::move(pRowOwner));
        PartRowRef ref;
        ref.button = pRow;
        ref.name = part.name;
        m_partRows.push_back(std::move(ref));
    }

    if (rows == 0) {
        addMessage("此磁盘没有可显示的分区。");
    }
    SyncScrollRange(m_pTable);
}

void DisksForm::UpdateDiskCard()
{
    if (m_pDiskTitle == nullptr || m_pDiskMeta == nullptr ||
        m_pSchemePill == nullptr) {
        return;
    }
    const disks::Disk* disk = SelectedDisk();
    if (disk == nullptr) {
        m_pDiskTitle->SetText("未选择磁盘");
        m_pDiskMeta->SetText("从左侧选择一个磁盘以查看其分区。");
        m_pSchemePill->SetText("—");
        if (m_pMap != nullptr) {
            m_pMap->SetSegments({});
        }
        if (m_pMapTotalLabel != nullptr) {
            m_pMapTotalLabel->SetText("");
        }
        return;
    }

    m_pDiskTitle->SetText(disk->model.empty()
                              ? U8String("磁盘 ") + U8String(disk->name.c_str())
                              : U8String(disk->model.c_str()));

    U8String meta = U8String(disk->name.c_str()) + " · " +
                    U8String(disks::SizeText(disk->size).c_str());
    if (disk->rotationKnown) {
        meta += disk->solidState ? " · 固态硬盘" : " · 机械硬盘";
    } else {
        meta += " · 存储设备";
    }
    if (disk->sectorSize > 0) {
        meta += " · 扇区 " + Num(disk->sectorSize) + " B";
    }
    meta += " · " + Num(disk->PartitionCount()) + " 个分区";
    if (disk->MountedCount() > 0) {
        meta += " · " + Num(disk->MountedCount()) + " 个已装载";
    }
    m_pDiskMeta->SetText(meta);
    m_pSchemePill->SetText(disks::SchemeText(*disk).c_str());

    UpdateMap();
}

void DisksForm::UpdateMap()
{
    if (m_pMap == nullptr) {
        return;
    }
    const disks::Disk* disk = SelectedDisk();
    if (disk == nullptr || disk->size == 0) {
        m_pMap->SetSegments({});
        if (m_pMapTotalLabel != nullptr) {
            m_pMapTotalLabel->SetText("");
        }
        return;
    }

    std::vector<diskui::Segment> segments;
    segments.reserve(disk->partitions.size());
    for (const disks::Partition& part : disk->partitions) {
        diskui::Segment segment;
        segment.start = static_cast<float>(
            static_cast<double>(part.offset) / static_cast<double>(disk->size));
        segment.size = static_cast<float>(
            static_cast<double>(part.size) / static_cast<double>(disk->size));
        if (part.freeSpace) {
            segment.colour = m_pal.mapFree;
        } else if (part.mounted) {
            segment.colour = m_pal.accent;
            segment.selected = part.name == m_selectedPart;
        } else if (!part.fsType.empty()) {
            segment.colour = m_pal.mapInactive;
            segment.selected = part.name == m_selectedPart;
        } else {
            segment.colour = m_pal.mapUnknown;
            segment.selected = part.name == m_selectedPart;
        }
        segments.push_back(segment);
    }
    m_pMap->SetSegments(std::move(segments));

    if (m_pMapTotalLabel != nullptr) {
        uint64_t freeBytes = 0;
        for (const disks::Partition& part : disk->partitions) {
            if (part.freeSpace) {
                freeBytes += part.size;
            }
        }
        U8String total = U8String("共 ") +
                         U8String(disks::SizeText(disk->size).c_str());
        if (freeBytes > 0) {
            // "未分区", not "可用": this is room no partition covers, while the
            // activity monitor's "可用" is a filesystem's free space.  Two
            // different numbers under one word is what made the windows look
            // like they disagreed about the same disk.
            total += U8String(" · 未分区 ") +
                     U8String(disks::SizeText(freeBytes).c_str());
        }
        m_pMapTotalLabel->SetText(total);
    }
}

void DisksForm::UpdateActionBar()
{
    if (m_pMountButton == nullptr || m_pActionTitle == nullptr) {
        return;
    }
    const disks::Partition* part = SelectedPartition();
    if (part == nullptr) {
        m_pActionTitle->SetText("未选择分区");
        m_pActionDetail->SetText("选择一个分区以装载、卸载或在文件中打开。");
        m_pMountButton->SetEnabled(false);
        m_pUnmountButton->SetEnabled(false);
        m_pOpenButton->SetEnabled(false);
        return;
    }

    m_pActionTitle->SetText(U8String(PartitionTitle(*part).c_str()));
    U8String detail = U8String(part->device.c_str()) + " · " +
                      U8String(disks::TypeText(*part).c_str()) + " · " +
                      U8String(disks::SizeText(part->size).c_str()) + " · " +
                      U8String(disks::StatusText(*part).c_str());
    m_pActionDetail->SetText(detail);

    const std::string mountType = disks::MountType(*part);
    const bool canMount = !part->mounted && !mountType.empty();
    m_pMountButton->SetEnabled(canMount);
    if (mountType.empty()) {
        m_pMountButton->SetToolTipText(FirstLineOf(disks::MountHint(*part)));
    } else if (mountType == "ntfs") {
        m_pMountButton->SetToolTipText("以只读方式装载此 NTFS 分区");
    } else {
        m_pMountButton->SetToolTipText("装载此分区");
    }

    m_pUnmountButton->SetEnabled(part->mounted);
    m_pUnmountButton->SetToolTipText(part->mounted
                                         ? "卸载 " + part->mountPoint
                                         : "此分区尚未装载");
    m_pOpenButton->SetEnabled(part->mounted);
    m_pOpenButton->SetToolTipText(part->mounted
                                      ? "在文件管理器中打开 " + part->mountPoint
                                      : "装载后才能在文件中打开");
}

void DisksForm::UpdateStatus()
{
    if (m_pStatusLabel == nullptr) {
        return;
    }

    U8String status;
    if (m_disks.empty()) {
        status = m_loadError.empty() ? U8String("未发现磁盘。")
                                     : U8String(m_loadError.c_str());
    } else {
        int parts = 0;
        int mounted = 0;
        for (const disks::Disk& disk : m_disks) {
            parts += disk.PartitionCount();
            mounted += disk.MountedCount();
        }
        status = Num(static_cast<long long>(m_disks.size())) + " 个磁盘 · " +
                 Num(parts) + " 个分区";
        if (mounted > 0) {
            status += " · " + Num(mounted) + " 个已装载";
        }
    }
    m_pStatusLabel->SetText(status);

    if (m_pMessageLabel != nullptr) {
        m_pMessageLabel->SetText(U8String(m_message.c_str()));
        m_pMessageLabel->SetStateTextColor(
            ui::kControlStateNormal,
            m_messageError ? m_pal.danger : m_pal.success);
    }
}

// ---------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------
void DisksForm::SelectDisk(const std::string& name)
{
    if (name == m_selectedDisk) {
        return;
    }
    m_selectedDisk = name;
    m_selectedPart.clear();
    const disks::Disk* disk = SelectedDisk();
    if (disk != nullptr) {
        const disks::Partition* pick = DefaultPartition(*disk);
        if (pick != nullptr) {
            m_selectedPart = pick->name;
        }
    }
    UpdateSelectionColors();
    ReloadTable();
    UpdateDiskCard();
    UpdateActionBar();
    UpdateStatus();
}

void DisksForm::SelectPartition(const std::string& name)
{
    if (name == m_selectedPart) {
        return;
    }
    m_selectedPart = name;
    UpdateSelectionColors();
    UpdateMap();
    UpdateActionBar();
    UpdateStatus();
}

void DisksForm::UpdateSelectionColors()
{
    for (const DiskRowRef& row : m_diskRows) {
        SetAllStateColors(row.button,
                          row.name == m_selectedDisk ? m_pal.selectionStrong
                                                     : kTransparent);
    }
    for (const VolumeRowRef& row : m_volumeRows) {
        const bool selected = row.disk == m_selectedDisk &&
                              row.part == m_selectedPart;
        SetAllStateColors(row.button,
                          selected ? m_pal.selectionStrong : kTransparent);
    }
    for (const PartRowRef& row : m_partRows) {
        SetAllStateColors(row.button,
                          row.name == m_selectedPart ? m_pal.selectionStrong
                                                     : kTransparent);
    }
}

const disks::Disk* DisksForm::SelectedDisk() const
{
    for (const disks::Disk& disk : m_disks) {
        if (disk.name == m_selectedDisk) {
            return &disk;
        }
    }
    return nullptr;
}

const disks::Partition* DisksForm::SelectedPartition() const
{
    return FindPartition(m_selectedPart);
}

const disks::Partition* DisksForm::FindPartition(const std::string& name) const
{
    if (name.empty()) {
        return nullptr;
    }
    const disks::Disk* disk = SelectedDisk();
    if (disk == nullptr) {
        return nullptr;
    }
    for (const disks::Partition& part : disk->partitions) {
        if (!part.freeSpace && part.name == name) {
            return &part;
        }
    }
    return nullptr;
}

const disks::Partition* DisksForm::DefaultPartition(const disks::Disk& disk)
{
    // Opening a disk should land on the volume a person can act on: the one
    // that is mounted (the root of a running system, most often), and failing
    // that the largest partition rather than whichever boot stub the table
    // happens to list first.
    const disks::Partition* largest = nullptr;
    for (const disks::Partition& part : disk.partitions) {
        if (part.freeSpace || part.size == 0) {
            continue;
        }
        if (part.mounted) {
            return &part;
        }
        if (largest == nullptr || part.size > largest->size) {
            largest = &part;
        }
    }
    return largest;
}

std::string DisksForm::PartitionTitle(const disks::Partition& part)
{
    return part.label.empty() ? part.name : part.label;
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------
void DisksForm::DoMount()
{
    const disks::Partition* part = SelectedPartition();
    if (part == nullptr || part->mounted) {
        return;
    }
    const disks::Partition requested = *part;
    std::string mountPoint;
    std::string error;
    const bool ok = disks::Mount(requested, mountPoint, error);

    RefreshData(true);
    RefreshUi();
    if (ok) {
        SetMessage("已装载到 " + mountPoint + "。", false);
    } else {
        SetMessage(error, true);
    }
}

void DisksForm::DoUnmount()
{
    const disks::Partition* part = SelectedPartition();
    if (part == nullptr || !part->mounted) {
        return;
    }
    const disks::Partition requested = *part;
    std::string error;
    const bool ok = disks::Unmount(requested, error);

    RefreshData(true);
    RefreshUi();
    if (ok) {
        SetMessage("已卸载 " + requested.mountPoint + "。", false);
    } else {
        SetMessage(error, true);
    }
}

void DisksForm::OpenInFiles()
{
    const disks::Partition* part = SelectedPartition();
    if (part == nullptr || !part->mounted) {
        return;
    }
    LaunchFiles(part->mountPoint);
}

void DisksForm::LaunchFiles(const std::string& path)
{
    U8String quoted(path.c_str());
    ShellQuote(quoted);
    const std::string command =
        std::string("\"") + POLLUX_BIN + "/polluxdesk_files\" " +
        quoted.c_str();

    printf("[polluxdesk-disks] launch: %s\n", command.c_str());
    fflush(stdout);

    // The intermediate child exits immediately, so the file manager is
    // reparented to init and reaped there: this process never calls waitpid()
    // for something that may outlive it, and Run() above remains free to
    // waitpid() the tools it does need the status of.
    const pid_t pid = fork();
    if (pid < 0) {
        perror("[polluxdesk-disks] fork");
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

void DisksForm::SetMessage(const std::string& text, bool error)
{
    m_message = text;
    m_messageError = error;
    if (m_pMessageLabel != nullptr) {
        m_pMessageLabel->SetText(U8String(m_message.c_str()));
        m_pMessageLabel->SetStateTextColor(
            ui::kControlStateNormal,
            error ? m_pal.danger : m_pal.success);
    }
}
