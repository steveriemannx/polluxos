#include "FilesForm.h"
#include "PolluxIme.h"
#include "PolluxSettings.h"

#include <memory>
#include <cerrno>
#include <ctime>
#include <cstdio>
#include <string>
#include <cstring>
#include <cstdlib>
#include <csignal>
#include <limits.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>
#include <utility>

namespace {

// macOS Big Sur / Sonoma light palette (matches the PolluxOS shell).
const U8String kBarBg        = "#F2FFFFFF";
const U8String kBarBorder    = "#33000000";
const U8String kTransparent  = "#00000000";
const U8String kSidebarBg    = "#E8F2F3F7";
const U8String kListBg       = "#F9FFFFFF";
const U8String kRowSelected  = "#330A84FF";
const U8String kTextDark     = "#FF1D1D1F";
const U8String kTextBody     = "#FF3A3A3C";
const U8String kTextHint     = "#FF8E8E93";
const U8String kTextOnAccent = "#FFFFFFFF";
const U8String kAccent       = "#FF0A84FF";
const U8String kHairline     = "#22000000";
const U8String kFolderColor   = "#FF4C9FDB";

// Hover.
//
// The toolbar's buttons take the selection look -- accent fill, white label --
// while the pointer is over them, and a black label otherwise.  dui clears a
// control's hot state when the pointer moves to another control inside the
// window, but a pointer that leaves the window altogether only takes the
// tooltip with it, so the last button stays filled until it is hovered again;
// that is a one-control cosmetic quirk, not a reason to hide the feedback.
//
// Where a control wants a *selected* look -- the sidebar places, the file rows
// -- every state is set to that look at once (see SetAllStateColors below), so
// a control left in any of them still shows what it means.

const int kRowHeight  = 30;
const int kCrumbW     = 72;   // one path segment in the breadcrumb
const int kIconTileW  = 100;
const int kIconTileH  = 96;
const int kToolH      = 34;   // toolbar button height
const int kArrowW     = 46;   // back / forward / up: a wider target than a word

// One colour for every state of a control.
//
// Which state a control is left in cannot be relied on here (see the note on
// hover above), and dui's own fallback chain -- pushed falls back to hot, hot
// to normal -- means a state that is left set can outlive the reason it was
// set. Painting all four the same makes the control look the same however it
// is left: what it should look like is then the app's decision, taken when the
// selection changes, and nothing else can repaint it a different colour.
void SetAllStateColors(ui::Control* pControl, const U8String& colour)
{
    pControl->SetStateColor(ui::kControlStateNormal, colour);
    pControl->SetStateColor(ui::kControlStateHot, colour);
    pControl->SetStateColor(ui::kControlStatePushed, colour);
    pControl->SetStateColor(ui::kControlStateDisabled, colour);
}

U8String FormatSize(long long bytes)
{
    char buf[64];
    if (bytes >= 1024LL * 1024LL * 1024LL) {
        std::snprintf(buf, sizeof(buf), "%.1f GB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024LL * 1024LL) {
        std::snprintf(buf, sizeof(buf), "%.1f MB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%lld B", bytes);
    }
    return U8String(buf);
}

// Extensions opened in a terminal text editor; everything else also falls
// back to the editor (there is no MIME handler database on this minimal
// system yet), except executables which are run directly.
bool IsTextExtension(const U8String& name)
{
    const char* exts[] = { ".txt", ".md", ".c", ".cpp", ".h", ".hpp", ".cc",
                           ".py", ".sh", ".conf", ".ini", ".log", ".xml",
                           ".json", ".yaml", ".yml", ".cmake", ".toml",
                           ".desktop", ".css", ".js", ".html", ".s", ".S" };
    for (const char* ext : exts) {
        if (name.size() >= std::strlen(ext) &&
            name.compare(name.size() - std::strlen(ext),
                         std::strlen(ext), ext) == 0) {
            return true;
        }
    }
    return false;
}

// dui takes a corner radius through two independent APIs that must agree, so
// everything rounded goes through here.
void SetRadius(ui::Control* pControl, int radius, bool interactive)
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

U8String Num(int value)
{
    return ui::StringUtil::Printf("%d", value);
}

// Where the clipboard is kept between windows (and between runs).
//
// A file rather than a Wayland selection: dui's Wayland Clipboard is a stub
// that returns false without talking to the compositor, and a file-list
// "copy" has to carry paths anyway, not text to paste into an editor.  The
// file starts with a mode word ("copy" or "cut"); every record is
// NUL-terminated, so a file name containing a newline cannot be mistaken for
// two entries.
U8String ClipboardFile()
{
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') {
        return U8String();
    }
    return U8String(home) + "/.cache/polluxdesk/files-clipboard";
}

// Make a scroll pane re-measure itself after its contents have changed.
//
// dui works out a scroll box's range while it arranges the box's children, and
// adding children does not arrange anything. So a box filled after the window
// was laid out never learns it holds more than fits: its bar is never given a
// range, and ScrollBar::SetScrollRange's "range is still zero" branch leaves
// the bar hidden with an empty rect for good -- a blank strip where the bar
// should be, that no click can ever reach. Re-setting the box's own rectangle
// re-runs the arrange, and with it the range.
void SyncScrollRange(ui::VScrollBox* pBox)
{
    if (pBox == nullptr) {
        return;
    }
    pBox->SetPos(pBox->GetPos());

    // And make it opaque. The theme's class carries fade_alpha, whose
    // animation dui only *plays* when the visibility actually changes -- here
    // it does not, so the animation is stopped instead and the bar is left at
    // the alpha its fade would have started from, which is nothing. Visible,
    // sized, and invisible: that is the blank strip the pane showed.
    ui::ScrollBar* pBar = pBox->GetVScrollBar();
    if (pBar != nullptr) {
        pBar->SetAlpha(255);
    }
}

// A hairline used between the panes.
std::unique_ptr<ui::Control> MakeHairline(ui::Window* pWindow, bool vertical)
{
    auto pLineOwner = std::make_unique<ui::Control>(pWindow);
    ui::Control* pLine = pLineOwner.get();
    pLine->SetAttribute("width", vertical ? "1" : "stretch");
    pLine->SetAttribute("height", vertical ? "stretch" : "1");
    pLine->SetBkColor(kHairline);
    pLine->SetMouseEnabled(false);
    return pLineOwner;
}

// A small round-cornered glyph box: the folder tab and the document fold are
// the only detail that survives at this size.
std::unique_ptr<ui::VBox> MakeFolderIcon(ui::Window* pWindow, int size)
{
    auto pIconOwner = std::make_unique<ui::VBox>(pWindow);
    ui::VBox* pIcon = pIconOwner.get();
    pIcon->SetAttribute("width", Num(size * 13 / 10));
    pIcon->SetAttribute("height", Num(size));
    // An HBox aligns a child vertically by the child's own valign -- the bar's
    // child_align only reaches the horizontal axis -- so the glyph has to ask
    // for its own centring, or it rides at the top of the cell.
    pIcon->SetAttribute("valign", "center");
    pIcon->SetBkColor(kFolderColor);
    pIcon->SetBkColor2("#FF3E8ECA");
    pIcon->SetBkColor2Direction("1");
    SetRadius(pIcon, std::max(3, size / 5), false);
    pIcon->SetMouseEnabled(false);

    auto pTabOwner = std::make_unique<ui::Control>(pWindow);
    ui::Control* pTab = pTabOwner.get();
    pTab->SetAttribute("width", Num(size * 3 / 5));
    pTab->SetAttribute("height", Num(size / 5));
    pTab->SetAttribute("margin", "-1,-2,0,0");
    pTab->SetAttribute("halign", "left");
    pTab->SetBkColor("#FF2F7AB8");
    pTab->SetMouseEnabled(false);
    pIcon->AddOwnedItem(std::move(pTabOwner));
    return pIconOwner;
}

std::unique_ptr<ui::VBox> MakeFileIcon(ui::Window* pWindow, int size)
{
    auto pIconOwner = std::make_unique<ui::VBox>(pWindow);
    ui::VBox* pIcon = pIconOwner.get();
    pIcon->SetAttribute("width", Num(size * 9 / 10));
    pIcon->SetAttribute("height", Num(size));
    pIcon->SetAttribute("valign", "center");   // see MakeFolderIcon
    pIcon->SetBkColor("#FFFFFFFF");
    pIcon->SetBorderColor("#FFC9C9CE");
    pIcon->SetAttribute("border_size", "1");
    SetRadius(pIcon, std::max(2, size / 7), false);
    pIcon->SetAttribute("child_align", "vcenter");
    pIcon->SetMouseEnabled(false);
    for (int i = 0; i < 3; ++i) {
        if (i > 0) {
            auto pGapOwner = std::make_unique<ui::Control>(pWindow);
            ui::Control* pGap = pGapOwner.get();
            pGap->SetAttribute("height", "2");
            pGap->SetMouseEnabled(false);
            pIcon->AddOwnedItem(std::move(pGapOwner));
        }
        auto pLineOwner = std::make_unique<ui::Control>(pWindow);
        ui::Control* pLine = pLineOwner.get();
        pLine->SetAttribute("height", "1");
        pLine->SetAttribute("width", "stretch");
        pLine->SetAttribute("margin", "2,0,2,0");
        pLine->SetAttribute("halign", "center");
        pLine->SetBkColor("#FFC7C7CC");
        pLine->SetMouseEnabled(false);
        pIcon->AddOwnedItem(std::move(pLineOwner));
    }
    return pIconOwner;
}

// Sidebar glyphs, drawn from boxes the way the row icons are: the embedded
// font has no symbol set worth relying on, and a folder, a house, a can and a
// disk are all recognisable at this size from two or three rectangles.
std::unique_ptr<ui::VBox> MakePlaceIcon(ui::Window* pWindow, const U8String& kind)
{
    auto pIconOwner = std::make_unique<ui::VBox>(pWindow);
    ui::VBox* pIcon = pIconOwner.get();
    pIcon->SetAttribute("width", "18");
    pIcon->SetAttribute("height", "16");
    pIcon->SetAttribute("valign", "center");
    pIcon->SetMouseEnabled(false);

    if (kind == "folder") {
        pIcon->SetBkColor(kFolderColor);
        pIcon->SetBkColor2("#FF3E8ECA");
        pIcon->SetBkColor2Direction("1");
        pIcon->SetAttribute("height", "13");
        SetRadius(pIcon, 3, false);
        auto pTabOwner = std::make_unique<ui::Control>(pWindow);
        ui::Control* pTab = pTabOwner.get();
        pTab->SetAttribute("width", "8");
        pTab->SetAttribute("height", "3");
        pTab->SetAttribute("margin", "-1,-2,0,0");
        pTab->SetAttribute("halign", "left");
        pTab->SetBkColor("#FF2F7AB8");
        pTab->SetMouseEnabled(false);
        pIcon->AddOwnedItem(std::move(pTabOwner));
        return pIconOwner;
    }

    if (kind == "house") {
        auto pRoofOwner = std::make_unique<ui::Control>(pWindow);
        ui::Control* pRoof = pRoofOwner.get();
        pRoof->SetAttribute("width", "18");
        pRoof->SetAttribute("height", "5");
        pRoof->SetBkColor(kFolderColor);
        pRoof->SetMouseEnabled(false);
        SetRadius(pRoof, 2, false);
        pIcon->AddOwnedItem(std::move(pRoofOwner));

        auto pBodyOwner = std::make_unique<ui::Control>(pWindow);
        ui::Control* pBody = pBodyOwner.get();
        pBody->SetAttribute("width", "14");
        pBody->SetAttribute("height", "9");
        pBody->SetAttribute("margin", "0,1,0,0");
        pBody->SetAttribute("halign", "center");
        pBody->SetBkColor("#FF3E8ECA");
        pBody->SetMouseEnabled(false);
        SetRadius(pBody, 2, false);
        pIcon->AddOwnedItem(std::move(pBodyOwner));
        return pIconOwner;
    }

    if (kind == "trash") {
        auto pLidOwner = std::make_unique<ui::Control>(pWindow);
        ui::Control* pLid = pLidOwner.get();
        pLid->SetAttribute("width", "14");
        pLid->SetAttribute("height", "3");
        pLid->SetAttribute("halign", "center");
        pLid->SetBkColor(kTextHint);
        pLid->SetMouseEnabled(false);
        SetRadius(pLid, 1, false);
        pIcon->AddOwnedItem(std::move(pLidOwner));

        auto pBodyOwner = std::make_unique<ui::Control>(pWindow);
        ui::Control* pBody = pBodyOwner.get();
        pBody->SetAttribute("width", "11");
        pBody->SetAttribute("height", "11");
        pBody->SetAttribute("margin", "0,1,0,0");
        pBody->SetAttribute("halign", "center");
        pBody->SetBkColor(kTextHint);
        pBody->SetMouseEnabled(false);
        SetRadius(pBody, 2, false);
        pIcon->AddOwnedItem(std::move(pBodyOwner));
        return pIconOwner;
    }

    // filesystem: a drive
    pIcon->SetBkColor(kTextHint);
    pIcon->SetAttribute("height", "12");
    SetRadius(pIcon, 2, false);
    auto pSlotOwner = std::make_unique<ui::Control>(pWindow);
    ui::Control* pSlot = pSlotOwner.get();
    pSlot->SetAttribute("width", "14");
    pSlot->SetAttribute("height", "3");
    pSlot->SetAttribute("margin", "0,2,0,0");
    pSlot->SetAttribute("halign", "center");
    pSlot->SetBkColor(kListBg);
    pSlot->SetMouseEnabled(false);
    pIcon->AddOwnedItem(std::move(pSlotOwner));
    return pIconOwner;
}

// A flat toolbar button with a glyph, as the browser's own toolbar uses.
std::unique_ptr<ui::Button> MakeToolButton(ui::Window* pWindow, const U8String& glyph,
                           const U8String& tip, int width,
                           const U8String& font = "system_18")
{
    auto pButtonOwner = std::make_unique<ui::Button>(pWindow);
    ui::Button* pButton = pButtonOwner.get();
    pButton->SetText(glyph);
    pButton->SetAttribute("font", font);
    pButton->SetAttribute("width", Num(width));
    pButton->SetAttribute("height", Num(kToolH));
    pButton->SetAttribute("margin", "0,0,4,0");
    pButton->SetAttribute("text_align", "hcenter,vcenter");
    pButton->SetAttribute("cursor_type", "hand");
    // Accent fill with a white label under the pointer and while pressed --
    // the same look a selected row has -- and a black label at rest.
    SetAllStateColors(pButton, kTransparent);
    pButton->SetStateColor(ui::kControlStateHot, kAccent);
    pButton->SetStateColor(ui::kControlStatePushed, kAccent);
    pButton->SetStateTextColor(ui::kControlStateNormal, kTextDark);
    pButton->SetStateTextColor(ui::kControlStateHot, kTextOnAccent);
    pButton->SetStateTextColor(ui::kControlStatePushed, kTextOnAccent);
    pButton->SetStateTextColor(ui::kControlStateDisabled, kTextHint);
    SetRadius(pButton, 6, true);
    pButton->SetToolTipText(tip);
    return pButtonOwner;
}

// One line of the floating context menu.
//
// Every state is transparent for the same reason the rest of the window has
// no hover colour (see the note at the top of this file): a state that is set
// and never cleared would paint whatever the pointer crossed last.  The
// pressed flash is the only feedback a menu row needs.
std::unique_ptr<ui::Button> MakeMenuRow(ui::Window* pWindow, const U8String& label, bool danger)
{
    auto pItemOwner = std::make_unique<ui::Button>(pWindow);
    ui::Button* pItem = pItemOwner.get();
    pItem->SetText(label);
    pItem->SetAttribute("font", "system_14");
    pItem->SetStateTextColor(ui::kControlStateNormal,
                             danger ? "#FFFF453A" : kTextBody);
    pItem->SetAttribute("text_align", "left,vcenter");
    pItem->SetAttribute("text_padding", "10,0,10,0");
    pItem->SetAttribute("width", "stretch");
    pItem->SetAttribute("height", "30");
    pItem->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pItem, kTransparent);
    SetRadius(pItem, 6, true);
    return pItemOwner;
}

// A button of the rename panel.  The primary one is the accent colour with
// white text; Cancel is a quiet grey.  Like every other control here, all of
// its state colours are set, so no stale hover state can repaint it.
std::unique_ptr<ui::Button> MakePanelButton(ui::Window* pWindow, const U8String& label,
                            bool primary, int width)
{
    auto pButtonOwner = std::make_unique<ui::Button>(pWindow);
    ui::Button* pButton = pButtonOwner.get();
    pButton->SetText(label);
    pButton->SetAttribute("font", "system_14");
    pButton->SetAttribute("width", Num(width));
    pButton->SetAttribute("height", "30");
    pButton->SetAttribute("text_align", "hcenter,vcenter");
    pButton->SetAttribute("cursor_type", "hand");
    SetAllStateColors(pButton, primary ? kAccent : "#14000000");
    pButton->SetStateTextColor(ui::kControlStateNormal,
                               primary ? kTextOnAccent : kTextBody);
    pButton->SetStateTextColor(ui::kControlStatePushed,
                               primary ? kTextOnAccent : kTextBody);
    SetRadius(pButton, 7, true);
    return pButtonOwner;
}

// One line of text in the status bar.
std::unique_ptr<ui::Label> MakeStatusText(ui::Window* pWindow, const U8String& text,
                          const U8String& colour, const U8String& align)
{
    auto pLabelOwner = std::make_unique<ui::Label>(pWindow);
    ui::Label* pLabel = pLabelOwner.get();
    pLabel->SetText(text);
    pLabel->SetAttribute("font", "system_12");
    pLabel->SetStateTextColor(ui::kControlStateNormal, colour);
    pLabel->SetAttribute("text_align", align);
    pLabel->SetAttribute("height", "stretch");
    pLabel->SetAttribute("width", "stretch");
    pLabel->SetMouseEnabled(false);
    return pLabelOwner;
}

} // namespace

FilesForm::FilesForm()
{
    signal(SIGCHLD, SIG_IGN);
}

FilesForm::~FilesForm()
{
}

U8String FilesForm::GetSkinFolder()
{
    return "polluxdesk";
}

U8String FilesForm::GetSkinFile()
{
    return "files.xml";
}

void FilesForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    BaseClass::GetCreateWindowAttributes(attrs);
}

void FilesForm::OnInitWindow()
{
    SetShadowAttached(false);
    // The list shows modification times, so it has to agree with the clock in
    // the menu bar about which zone those times are in.
    pollux::ApplySavedTimezone();
    BuildUi();

    BaseClass::OnInitWindow();

    // Escape closes the rename panel even when the focus has moved off its
    // field (the buttons take it): the field itself handles the key while it
    // has focus, and this is the fallback for the rest of the window.
    AttachWindowKeyDownMsg([this](const ui::EventArgs& args) {
        if (args.vkCode == ui::kVK_ESCAPE && m_pRenamePanel != nullptr &&
            m_pRenamePanel->IsVisible()) {
            HideRenamePanel();
            return true;
        }
        return false;
    });

    // The pane scrolls on the wheel out of the box; the bar is shown outright
    // rather than left to the theme's fade.
    //
    // The theme's vscrollbar class sets fade_alpha and the bar starts
    // *hidden*: ScrollBar::SetScrollRange hides it while the range is still
    // zero, which it is at this point because the directory has not been read
    // yet. Nothing brings it back -- the only re-show in dui is gated on
    // "not auto-hide" -- and the box goes on reserving its twelve pixels, so
    // the window shows a blank strip with no bar to grab. Auto-hide off is
    // what makes that branch reachable, and then SetScrollRange shows it as
    // soon as the first listing gives it a range.
    if (m_pFileList != nullptr) {
        ui::ScrollBar* pBar = m_pFileList->GetVScrollBar();
        if (pBar != nullptr) {
            pBar->SetClass("vscrollbar");
            pBar->SetAutoHideScroll(false);
        }
    }

    // Open where we were asked to, falling back rather than leaving the
    // window empty: the dock asks for the trash, which does not exist until
    // something has been thrown away.
    if (m_startDir.empty() || !Navigate(m_startDir)) {
        const char* home = std::getenv("HOME");
        if (home == nullptr || !Navigate(U8String(home))) {
            Navigate("/");
        }
    }

    // That listing was built while the window was still unlaid-out: the pane
    // has no rectangle yet, so syncing its range there does nothing. One
    // deferred pass, once the layout has given the pane its size, is what
    // shows the bar for the opening directory. Listings made later are synced
    // where they are built, in ReloadList.
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        SyncScrollRange(m_pFileList);
    }, 200, 1);
}

void FilesForm::BuildUi()
{
    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    pRoot->SetBkColor(kListBg);
    pRoot->SetBorderColor(kTransparent);
    pRoot->SetAttribute("border_size", "0");
    pRoot->SetAttribute("padding", "0,0,0,0");

    BuildToolbar(pRoot);
    BuildBody(pRoot);
    BuildStatusBar(pRoot);
    pRoot->AddOwnedItem(BuildContextMenu());
    pRoot->AddOwnedItem(BuildRenamePanel());

    // Every container that has blank pixels of its own gets this: a click that
    // finds no button or row falls through to the box, and the box drops the
    // selection.  The panes that hold controls first (the rows, the places)
    // consume their own clicks, so only the empty parts arrive here.
    auto clearOnBlank = [this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    };
    pRoot->AttachButtonDown(clearOnBlank);

    AttachBoxOwned(std::move(pRootOwner));
}

void FilesForm::BuildToolbar(ui::VBox* pRoot)
{
    auto pToolbarOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pToolbar = pToolbarOwner.get();
    pToolbar->SetAttribute("height", "auto");
    pToolbar->SetAttribute("width", "stretch");
    pToolbar->SetAttribute("padding", "10,8,10,8");
    pToolbar->SetBkColor(kBarBg);

    // Row one is the buttons. They get a row to themselves rather than
    // sharing with the path: a row that holds both a stretch item and several
    // fixed ones lays out unpredictably, and whatever lost the width was
    // simply not drawn.
    auto pRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", Num(kToolH));

    // The three arrows get more room than the word buttons next to them: a
    // single glyph in a 34px square was a small target for the two controls
    // used most.
    auto m_pBackButtonOwner = MakeToolButton(this, "←", "后退", kArrowW,
                                  "system_20");
    m_pBackButton = m_pBackButtonOwner.get();
    m_pBackButton->AttachClick([this](const ui::EventArgs&) {
        NavigateBack();
        return true;
    });
    pRow->AddOwnedItem(std::move(m_pBackButtonOwner));

    auto m_pForwardButtonOwner = MakeToolButton(this, "→", "前进", kArrowW,
                                     "system_20");
    m_pForwardButton = m_pForwardButtonOwner.get();
    m_pForwardButton->AttachClick([this](const ui::EventArgs&) {
        NavigateForward();
        return true;
    });
    pRow->AddOwnedItem(std::move(m_pForwardButtonOwner));

    auto pUpOwner = MakeToolButton(this, "↑", "上一级", kArrowW,
                                      "system_20");
    ui::Button* pUp = pUpOwner.get();
    pUp->AttachClick([this](const ui::EventArgs&) {
        NavigateUp();
        return true;
    });
    pRow->AddOwnedItem(std::move(pUpOwner));

    auto pSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pSpacer = pSpacerOwner.get();
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetMouseEnabled(false);
    pRow->AddOwnedItem(std::move(pSpacerOwner));

    // Text rather than symbols: the embedded font has the arrows but not most
    // of the geometric shapes, which come out as empty boxes.
    auto pNewFolderOwner = MakeToolButton(this, "新建", "新建文件夹", 52);
    ui::Button* pNewFolder = pNewFolderOwner.get();
    pNewFolder->AttachClick([this](const ui::EventArgs&) {
        NewFolder();
        return true;
    });
    pRow->AddOwnedItem(std::move(pNewFolderOwner));

    auto pViewOwner = MakeToolButton(this, "视图", "切换列表 / 图标", 52);
    ui::Button* pView = pViewOwner.get();
    pView->AttachClick([this](const ui::EventArgs&) {
        SetIconView(!m_iconView);
        return true;
    });
    pRow->AddOwnedItem(std::move(pViewOwner));

    auto pRefreshOwner = MakeToolButton(this, "刷新", "刷新", 52);
    ui::Button* pRefresh = pRefreshOwner.get();
    pRefresh->AttachClick([this](const ui::EventArgs&) {
        Refresh();
        return true;
    });
    pRow->AddOwnedItem(std::move(pRefreshOwner));
    // Blank space between the buttons is this row, not the toolbar box around
    // it, so the row is what a click on that emptiness reaches.
    pRow->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });
    pToolbar->AddOwnedItem(std::move(pRowOwner));

    // Row two is the path. Its segments are built once here at a fixed width
    // each: dui lays a control out during the layout pass and does not re-run
    // it for a box that merely gained children, so segments created on the
    // way into a directory would exist but never get a size. Navigation only
    // rewrites their text.
    auto m_pBreadcrumbOwner = std::make_unique<ui::HBox>(this);
    m_pBreadcrumb = m_pBreadcrumbOwner.get();
    m_pBreadcrumb->SetAttribute("width", "stretch");
    m_pBreadcrumb->SetAttribute("height", "28");
    m_pBreadcrumb->SetAttribute("margin", "0,6,0,0");
    for (int i = 0; i < kCrumbSlots; ++i) {
        if (i > 0) {
            auto pSepOwner = std::make_unique<ui::Label>(this);
            ui::Label* pSep = pSepOwner.get();
            pSep->SetText("›");
            pSep->SetAttribute("font", "system_13");
            pSep->SetStateTextColor(ui::kControlStateNormal, kTextHint);
            pSep->SetAttribute("width", "14");
            pSep->SetAttribute("height", "stretch");
            pSep->SetAttribute("text_align", "hcenter,vcenter");
            pSep->SetMouseEnabled(false);
            m_pBreadcrumb->AddOwnedItem(std::move(pSepOwner));
            // Kept so a shorter path can take the separator with it; a trail
            // of "›" pointing at nothing is what a path that ends early looks
            // like otherwise.
            m_pCrumbSeps.push_back(pSep);
        }
        auto pCrumbOwner = std::make_unique<ui::Button>(this);
        ui::Button* pCrumb = pCrumbOwner.get();
        pCrumb->SetAttribute("font", "system_13");
        pCrumb->SetAttribute("text_align", "hcenter,vcenter");
        pCrumb->SetAttribute("text_padding", "4,0,4,0");
        pCrumb->SetAttribute("height", "stretch");
        pCrumb->SetAttribute("width", Num(kCrumbW));
        pCrumb->SetAttribute("cursor_type", "hand");
        // The crumb is a word in a path, not a button: no hover box, and
        // nothing left behind by a click either.
        SetAllStateColors(pCrumb, kTransparent);
        SetRadius(pCrumb, 5, true);
        const int slot = i;
        pCrumb->AttachClick([this, slot](const ui::EventArgs&) {
            if (!m_crumbTargets[slot].empty()) {
                Navigate(m_crumbTargets[slot]);
            }
            return true;
        });
        m_pBreadcrumb->AddOwnedItem(std::move(pCrumbOwner));
        m_pCrumbButtons[i] = pCrumb;
    }
    pToolbar->AddOwnedItem(std::move(m_pBreadcrumbOwner));
    pToolbar->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });
    m_pBreadcrumb->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });

    pRoot->AddOwnedItem(std::move(pToolbarOwner));
    pRoot->AddOwnedItem(MakeHairline(this, false));
}

void FilesForm::BuildBody(ui::VBox* pRoot)
{
    auto pBodyOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pBody = pBodyOwner.get();
    pBody->SetAttribute("width", "stretch");
    pBody->SetAttribute("height", "stretch");
    BuildSidebar(pBody);
    pBody->AddOwnedItem(MakeHairline(this, true));
    BuildContent(pBody);
    pRoot->AddOwnedItem(std::move(pBodyOwner));
}

void FilesForm::BuildSidebar(ui::HBox* pParent)
{
    auto m_pSidebarOwner = std::make_unique<ui::VBox>(this);
    m_pSidebar = m_pSidebarOwner.get();
    m_pSidebar->SetAttribute("width", "180");
    m_pSidebar->SetAttribute("height", "stretch");
    m_pSidebar->SetAttribute("padding", "8,10,8,10");
    m_pSidebar->SetBkColor(kSidebarBg);

    auto pTitleOwner = std::make_unique<ui::Label>(this);
    ui::Label* pTitle = pTitleOwner.get();
    pTitle->SetText("位置");
    pTitle->SetAttribute("font", "system_12");
    pTitle->SetStateTextColor(ui::kControlStateNormal, kTextHint);
    pTitle->SetAttribute("text_align", "left,vcenter");
    pTitle->SetAttribute("height", "24");
    pTitle->SetMouseEnabled(false);
    m_pSidebar->AddOwnedItem(std::move(pTitleOwner));

    const char* home = std::getenv("HOME");
    const U8String homeDir(home != nullptr ? home : "/");

    std::vector<Place> places;
    places.push_back({ "主目录", homeDir, "house" });
    struct Shortcut { const char* label; const char* sub; };
    const Shortcut shortcuts[] = {
        { "桌面", "Desktop" }, { "文档", "Documents" }, { "下载", "Downloads" },
        { "音乐", "Music" }, { "图片", "Pictures" }, { "视频", "Videos" },
    };
    for (const Shortcut& shortcut : shortcuts) {
        const U8String path = homeDir + "/" + U8String(shortcut.sub);
        struct stat st;
        if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            places.push_back({ shortcut.label, path, "folder" });
        }
    }
    places.push_back({ "废纸篓", homeDir + "/.Trash", "trash" });
    places.push_back({ "文件系统", "/", "disk" });

    for (const Place& place : places) {
        // An icon and a label rather than the button's own text, so each place
        // gets the glyph it deserves.
        auto pItemOwner = std::make_unique<ui::ButtonHBox>(this);
        ui::ButtonHBox* pItem = pItemOwner.get();
        pItem->SetAttribute("width", "stretch");
        pItem->SetAttribute("height", "30");
        pItem->SetAttribute("margin", "0,1,0,1");
        pItem->SetAttribute("cursor_type", "hand");
        // No hover, and no press flash either: the sidebar's one highlight is
        // the place the window is at, which UpdateBreadcrumb sets and clears.
        SetAllStateColors(pItem, kTransparent);
        SetRadius(pItem, 6, true);

        auto pIconCellOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pIconCell = pIconCellOwner.get();
        pIconCell->SetAttribute("width", "30");
        pIconCell->SetAttribute("height", "stretch");
        pIconCell->SetAttribute("child_align", "hcenter,vcenter");
        pIconCell->SetMouseEnabled(false);
        pIconCell->AddOwnedItem(MakePlaceIcon(this, U8String(place.icon)));
        pItem->AddOwnedItem(std::move(pIconCellOwner));

        auto pTextOwner = std::make_unique<ui::Label>(this);
        ui::Label* pText = pTextOwner.get();
        pText->SetText(U8String(place.label));
        pText->SetAttribute("font", "system_14");
        pText->SetAttribute("text_align", "left,vcenter");
        pText->SetStateTextColor(ui::kControlStateNormal, kTextBody);
        pText->SetAttribute("width", "stretch");
        pText->SetAttribute("height", "stretch");
        pText->SetMouseEnabled(false);
        pItem->AddOwnedItem(std::move(pTextOwner));
        const U8String path = place.path;
        pItem->AttachClick([this, path](const ui::EventArgs&) {
            Navigate(path);
            return true;
        });
        m_pSidebar->AddOwnedItem(std::move(pItemOwner));
        m_pPlaceButtons.push_back(pItem);
        m_placePaths.push_back(place.path);
        if (place.path == m_curDir) {
            SetAllStateColors(pItem, kRowSelected);
        }
    }

    // A click on the sidebar's own background -- below the last place, or in
    // the margins around them -- clears the file selection, like the same
    // click in Explorer's navigation pane.  The place rows are buttons and
    // consume their own clicks, so they never reach this handler.
    m_pSidebar->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });

    // The sidebar's own record of where each button points, so the highlight
    // can follow navigation. Stored on the button's tooltip, which is unused
    // here and survives without another parallel array to keep in step.
    pParent->AddOwnedItem(std::move(m_pSidebarOwner));
}

void FilesForm::BuildContent(ui::HBox* pParent)
{
    auto pContentOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pContent = pContentOwner.get();
    pContent->SetAttribute("width", "stretch");
    pContent->SetAttribute("height", "stretch");
    // Inset on the right so the list's scrollbar does not sit hard against the
    // window edge: the compositor treats the outermost pixels of a window as a
    // resize hotspot, and a bar drawn there is under the pointer's own edge
    // rather than under the app. The headings move with the list, so the
    // columns stay lined up.
    pContent->SetAttribute("padding", "0,0,8,0");

    // Column headings. Clicking one sorts by it and clicks again reverse it,
    // which is the one thing every file browser's list view shares.
    auto m_pHeaderRowOwner = std::make_unique<ui::HBox>(this);
    m_pHeaderRow = m_pHeaderRowOwner.get();
    m_pHeaderRow->SetAttribute("width", "stretch");
    m_pHeaderRow->SetAttribute("height", "26");
    m_pHeaderRow->SetAttribute("padding", "8,0,8,0");
    m_pHeaderRow->SetBkColor(kBarBg);

    const char* kColumnNames[] = { "名称", "大小", "修改日期" };
    const int kColumnWidths[] = { 0, 110, 160 };   // 0 = stretch
    for (int i = 0; i < 3; ++i) {
        auto pColumnOwner = std::make_unique<ui::Button>(this);
        ui::Button* pColumn = pColumnOwner.get();
        pColumn->SetAttribute("font", "system_12");
        pColumn->SetStateTextColor(ui::kControlStateNormal, kTextHint);
        pColumn->SetAttribute("text_align", "left,vcenter");
        pColumn->SetAttribute("text_padding", "6,0,6,0");
        pColumn->SetAttribute("height", "stretch");
        pColumn->SetAttribute("width",
            kColumnWidths[i] == 0 ? "stretch" : Num(kColumnWidths[i]));
        pColumn->SetAttribute("cursor_type", "hand");
        SetAllStateColors(pColumn, kTransparent);
        pColumn->AttachClick([this, i](const ui::EventArgs&) {
            if (m_sortColumn == i) {
                m_sortAscending = !m_sortAscending;
            } else {
                m_sortColumn = i;
                m_sortAscending = true;
            }
            ReloadList();
            return true;
        });
        pColumn->SetText(U8String(kColumnNames[i]));
        m_pHeaderRow->AddOwnedItem(std::move(pColumnOwner));
        m_pColumnButtons[i] = pColumn;
    }
    pContent->AddOwnedItem(std::move(m_pHeaderRowOwner));

    auto m_pFileListOwner = std::make_unique<ui::VScrollBox>(this);
    m_pFileList = m_pFileListOwner.get();
    m_pFileList->SetAttribute("width", "stretch");
    m_pFileList->SetAttribute("height", "stretch");
    m_pFileList->SetBkColor(kListBg);
    m_pFileList->SetBorderColor(kTransparent);
    // Without this the pane only moves on a drag: dui builds a scroll box's
    // bar on request rather than by default.
    m_pFileList->EnableScrollBar(true, false);
    m_pFileList->SetVerScrollUnitPixels(48, true);

    // Right-clicking the empty part of the pane opens the paste menu.  The
    // rows are children of this box and are the target of a right click on
    // one of them, so this only fires where there is no row.
    m_pFileList->AttachRClick([this](const ui::EventArgs& args) {
        ShowBackgroundMenu(args.ptMouse);
        return true;
    });
    // A plain left click on that same emptiness dismisses an open menu and
    // clears the selection, the way clicking the white space of Explorer's
    // list does.  Rows are the target of their own clicks, so this never
    // swallows one.
    m_pFileList->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });

    // The content pane's own margins and the spaces between the header
    // buttons and the list are blank too.
    pContent->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });
    m_pHeaderRow->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });

    pContent->AddOwnedItem(std::move(m_pFileListOwner));

    pParent->AddOwnedItem(std::move(pContentOwner));
}

void FilesForm::BuildStatusBar(ui::VBox* pRoot)
{
    auto pStatusOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pStatus = pStatusOwner.get();
    pStatus->SetAttribute("height", "30");
    pStatus->SetAttribute("width", "stretch");
    pStatus->SetAttribute("padding", "12,0,12,0");
    pStatus->SetBkColor(kBarBg);
    pStatus->AddOwnedItem(MakeHairline(this, false));

    auto pRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pRow = pRowOwner.get();
    pRow->SetAttribute("width", "stretch");
    pRow->SetAttribute("height", "stretch");
    // The bar and its row both hold blank pixels; a click on either one is a
    // click on nothing.  The two labels in the row are mouse-disabled, so a
    // click on their text falls through here too.
    pRow->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });

    // The path takes whatever room is left; the counts get a fixed column so
    // neither squeezes the other off the end.
    auto m_pStatusLabelOwner = MakeStatusText(this, "", kTextBody, "left,vcenter");
    m_pStatusLabel = m_pStatusLabelOwner.get();
    m_pStatusLabel->SetAttribute("width", "stretch");
    pRow->AddOwnedItem(std::move(m_pStatusLabelOwner));
    auto m_pSelectionLabelOwner = MakeStatusText(this, "", kTextHint, "right,vcenter");
    m_pSelectionLabel = m_pSelectionLabelOwner.get();
    m_pSelectionLabel->SetAttribute("width", "200");
    pRow->AddOwnedItem(std::move(m_pSelectionLabelOwner));

    pStatus->AddOwnedItem(std::move(pRowOwner));
    pStatus->AttachButtonDown([this](const ui::EventArgs&) {
        ClearSelection();
        return true;
    });
    pRoot->AddOwnedItem(std::move(pStatusOwner));
}

std::unique_ptr<ui::VBox> FilesForm::BuildContextMenu()
{
    auto m_pContextMenuOwner = std::make_unique<ui::VBox>(this);
    m_pContextMenu = m_pContextMenuOwner.get();
    m_pContextMenu->SetFloat(true);
    m_pContextMenu->SetKeepFloatPos(true);
    m_pContextMenu->SetBkColor(kBarBg);
    m_pContextMenu->SetBorderColor(kBarBorder);
    m_pContextMenu->SetAttribute("border_size", "1");
    m_pContextMenu->SetAttribute("width", "180");
    m_pContextMenu->SetAttribute("padding", "6,6,6,6");
    SetRadius(m_pContextMenu, 9, false);
    m_pContextMenu->SetPaintOrder(200);
    m_pContextMenu->SetVisible(false);
    return m_pContextMenuOwner;
}

// The rename panel: a title, the field, a line for a refusal, and the two
// buttons.  It is built with the window rather than on every rename because
// dui measures a box when it is laid out, not when a child is added; a panel
// filled on demand would show children with no size at all.
std::unique_ptr<ui::VBox> FilesForm::BuildRenamePanel()
{
    auto m_pRenamePanelOwner = std::make_unique<ui::VBox>(this);
    m_pRenamePanel = m_pRenamePanelOwner.get();
    m_pRenamePanel->SetFloat(true);
    m_pRenamePanel->SetKeepFloatPos(true);
    m_pRenamePanel->SetBkColor(kBarBg);
    m_pRenamePanel->SetBorderColor(kBarBorder);
    m_pRenamePanel->SetAttribute("border_size", "1");
    m_pRenamePanel->SetAttribute("width", "340");
    m_pRenamePanel->SetAttribute("height", "146");
    m_pRenamePanel->SetAttribute("padding", "12,10,12,12");
    SetRadius(m_pRenamePanel, 10, false);
    // Above the context menu: a rename is opened from a menu row and must not
    // be painted underneath the menu it came from.
    m_pRenamePanel->SetPaintOrder(210);
    m_pRenamePanel->SetVisible(false);

    auto pTitleOwner = std::make_unique<ui::Label>(this);
    ui::Label* pTitle = pTitleOwner.get();
    pTitle->SetText("重命名");
    pTitle->SetAttribute("font", "system_14");
    pTitle->SetStateTextColor(ui::kControlStateNormal, kTextDark);
    pTitle->SetAttribute("text_align", "left,vcenter");
    pTitle->SetAttribute("width", "stretch");
    pTitle->SetAttribute("height", "20");
    pTitle->SetMouseEnabled(false);
    m_pRenamePanel->AddOwnedItem(std::move(pTitleOwner));

    auto m_pRenameEditOwner = std::make_unique<pollux::ImeRichEdit>(this);
    m_pRenameEdit = m_pRenameEditOwner.get();
    m_pRenameEdit->SetAttribute("width", "stretch");
    m_pRenameEdit->SetAttribute("height", "34");
    m_pRenameEdit->SetAttribute("margin", "0,8,0,0");
    m_pRenameEdit->SetAttribute("single_line", "true");
    m_pRenameEdit->SetAttribute("want_return", "false");
    m_pRenameEdit->SetFontId("system_16");
    m_pRenameEdit->SetTextColor(kTextDark);
    m_pRenameEdit->SetBkColor("#FFFFFFFF");
    m_pRenameEdit->SetBorderColor("#33000000");
    m_pRenameEdit->SetAttribute("border_size", "1");
    m_pRenameEdit->SetAttribute("border_round", "7,7");
    m_pRenameEdit->SetAttribute("text_padding", "8,0,8,0");
    // NAME_MAX on FreeBSD; a longer name would only fail in rename(2).
    m_pRenameEdit->SetLimitText(255);
    m_pRenameEdit->AttachReturn([this](const ui::EventArgs&) {
        CommitRename();
        return true;
    });
    m_pRenameEdit->AttachEsc([this](const ui::EventArgs&) {
        HideRenamePanel();
        return true;
    });
    m_pRenameEdit->AttachTextChanged([this](const ui::EventArgs&) {
        if (m_pRenameError != nullptr) {
            m_pRenameError->SetText("");
        }
        return true;
    });
    m_pRenamePanel->AddOwnedItem(std::move(m_pRenameEditOwner));

    auto m_pRenameErrorOwner = std::make_unique<ui::Label>(this);
    m_pRenameError = m_pRenameErrorOwner.get();
    m_pRenameError->SetText("");
    m_pRenameError->SetAttribute("font", "system_12");
    m_pRenameError->SetStateTextColor(ui::kControlStateNormal, "#FFFF453A");
    m_pRenameError->SetAttribute("text_align", "left,vcenter");
    m_pRenameError->SetAttribute("width", "stretch");
    m_pRenameError->SetAttribute("height", "18");
    m_pRenameError->SetAttribute("margin", "0,4,0,0");
    m_pRenameError->SetMouseEnabled(false);
    m_pRenamePanel->AddOwnedItem(std::move(m_pRenameErrorOwner));

    auto pActionsOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pActions = pActionsOwner.get();
    pActions->SetAttribute("width", "stretch");
    pActions->SetAttribute("height", "32");
    pActions->SetAttribute("margin", "0,8,0,0");

    auto pSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pSpacer = pSpacerOwner.get();
    pSpacer->SetAttribute("width", "stretch");
    pSpacer->SetMouseEnabled(false);
    pActions->AddOwnedItem(std::move(pSpacerOwner));

    auto pCancelOwner = MakePanelButton(this, "取消", false, 76);
    ui::Button* pCancel = pCancelOwner.get();
    pCancel->SetAttribute("valign", "center");
    pCancel->AttachClick([this](const ui::EventArgs&) {
        HideRenamePanel();
        return true;
    });
    pActions->AddOwnedItem(std::move(pCancelOwner));

    auto pConfirmOwner = MakePanelButton(this, "重命名", true, 88);
    ui::Button* pConfirm = pConfirmOwner.get();
    pConfirm->SetAttribute("valign", "center");
    pConfirm->SetAttribute("margin", "8,0,0,0");
    pConfirm->AttachClick([this](const ui::EventArgs&) {
        CommitRename();
        return true;
    });
    pActions->AddOwnedItem(std::move(pConfirmOwner));

    m_pRenamePanel->AddOwnedItem(std::move(pActionsOwner));
    return m_pRenamePanelOwner;
}

void FilesForm::ShowRenamePanel(size_t index, const ui::UiPoint& pt)
{
    if (m_pRenamePanel == nullptr || m_pRenameEdit == nullptr ||
        index >= m_entries.size()) {
        return;
    }
    HideContextMenu();
    m_renameOriginal = m_entries[index].name;
    m_pRenameError->SetText("");
    m_pRenameEdit->SetTextNoEvent(m_renameOriginal);
    PlaceRenamePanelAt(pt);

    // The panel has to be visible and laid out before a child can take focus.
    // One timer turn is long enough and keeps the click that opened the menu
    // from being delivered into the field.
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        if (m_pRenamePanel != nullptr && m_pRenamePanel->IsVisible() &&
            m_pRenameEdit != nullptr) {
            m_pRenameEdit->SetFocus();
            m_pRenameEdit->SetSelAll();
        }
    }, 40, 1);
}

void FilesForm::HideRenamePanel()
{
    if (m_pRenamePanel == nullptr || !m_pRenamePanel->IsVisible()) {
        return;
    }
    // Leave whatever part of the panel had the focus before hiding it: an
    // invisible focused control would go on taking the keyboard, and the next
    // click would seem to do nothing.
    SetFocusControl(nullptr);
    m_pRenamePanel->SetVisible(false);
    m_renameOriginal.clear();
    InvalidateAll();
}

void FilesForm::CommitRename()
{
    if (m_pRenamePanel == nullptr || m_pRenameEdit == nullptr ||
        !m_pRenamePanel->IsVisible()) {
        return;
    }
    // The listing may have been reloaded while the panel was open; the entry
    // is tracked by name so the row index does not matter.
    size_t index = m_entries.size();
    for (size_t i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].name == m_renameOriginal) {
            index = i;
            break;
        }
    }
    if (index >= m_entries.size()) {
        HideRenamePanel();
        ShowStatusNote("要重命名的项目已不存在");
        return;
    }

    const U8String entered = U8String(m_pRenameEdit->GetText());
    const U8String name = U8String(pollux::Trim(entered));
    if (name.empty()) {
        m_pRenameError->SetText("名称不能为空");
        return;
    }
    if (name == "." || name == "..") {
        m_pRenameError->SetText("这个名称不能用");
        return;
    }
    if (name.find('/') != U8String::npos) {
        m_pRenameError->SetText("名称不能包含“/”");
        return;
    }
    if (name == m_renameOriginal) {
        HideRenamePanel();
        return;
    }

    const U8String source = JoinPath(m_curDir, m_renameOriginal);
    const U8String target = JoinPath(m_curDir, name);
    // rename(2) replaces an existing target, so the collision has to be
    // checked first: Enter on a name that is already there must not delete the
    // file that has it.
    struct stat st;
    if (lstat(target.c_str(), &st) == 0) {
        m_pRenameError->SetText("已有同名项目");
        return;
    }
    if (::rename(source.c_str(), target.c_str()) != 0) {
        U8String reason = std::strerror(errno);
        m_pRenameError->SetText("无法重命名：" + reason);
        return;
    }

    HideRenamePanel();
    // The new name is what the user just asked for, so it becomes the
    // selection, exactly like a freshly created folder or pasted item.
    m_selected.assign(1, name);
    m_anchor = name;
    Refresh();
    ShowStatusNote("已重命名为 " + name);
}

void FilesForm::PlaceRenamePanelAt(const ui::UiPoint& pt)
{
    if (m_pRenamePanel == nullptr) {
        return;
    }
    const int width = 340;
    const int height = 146;
    ui::UiRect client;
    GetClientRect(client);
    int px = pt.x;
    int py = pt.y;
    if (px + width > client.right) {
        px = client.right - width - 4;
    }
    if (py + height > client.bottom) {
        py = client.bottom - height - 4;
    }
    if (px < 4) {
        px = 4;
    }
    if (py < 4) {
        py = 4;
    }
    m_pRenamePanel->SetAttribute("width", Num(width));
    m_pRenamePanel->SetAttribute("height", Num(height));
    m_pRenamePanel->SetPos(ui::UiRect(px, py, px + width, py + height));
    m_pRenamePanel->SetVisible(true);
    m_pRenamePanel->Invalidate();
}

bool FilesForm::Navigate(const U8String& path)
{
    HideContextMenu();
    HideRenamePanel();
    std::vector<Entry> entries;
    if (!ListDirectory(path, entries)) {
        if (m_pStatusLabel != nullptr) {
            m_pStatusLabel->SetText("无法打开目录：" + path);
        }
        return false;
    }
    if (!m_curDir.empty()) {
        m_history.push_back(m_curDir);
    }
    m_forward.clear();
    m_curDir = path;
    m_entries = std::move(entries);
    m_selected.clear();
    UpdateBreadcrumb();
    ReloadList();
    return true;
}

void FilesForm::NavigateBack()
{
    if (m_history.empty()) {
        return;
    }
    m_forward.push_back(m_curDir);
    const U8String previous = m_history.back();
    m_history.pop_back();
    std::vector<Entry> entries;
    if (ListDirectory(previous, entries)) {
        m_curDir = previous;
        m_entries = std::move(entries);
        m_selected.clear();
        UpdateBreadcrumb();
        ReloadList();
    }
}

void FilesForm::NavigateForward()
{
    if (m_forward.empty()) {
        return;
    }
    const U8String next = m_forward.back();
    std::vector<Entry> entries;
    if (ListDirectory(next, entries)) {
        m_forward.pop_back();
        if (!m_curDir.empty()) {
            m_history.push_back(m_curDir);
        }
        m_curDir = next;
        m_entries = std::move(entries);
        m_selected.clear();
        UpdateBreadcrumb();
        ReloadList();
    }
}

void FilesForm::NavigateUp()
{
    if (m_curDir.empty() || m_curDir == "/") {
        return;
    }
    U8String parent = m_curDir;
    while (parent.size() > 1 && parent.back() == '/') {
        parent.pop_back();
    }
    const size_t slash = parent.find_last_of('/');
    parent = (slash == U8String::npos || slash == 0) ? U8String("/")
                                                    : parent.substr(0, slash);
    Navigate(parent);
}

void FilesForm::Refresh()
{
    HideRenamePanel();
    std::vector<Entry> entries;
    if (ListDirectory(m_curDir, entries)) {
        m_entries = std::move(entries);
        ReloadList();
    }
}

void FilesForm::SetIconView(bool icons)
{
    HideRenamePanel();
    m_iconView = icons;
    ReloadList();
}

bool FilesForm::IsSelected(size_t index) const
{
    if (index >= m_entries.size()) {
        return false;
    }
    const U8String& name = m_entries[index].name;
    return std::find(m_selected.begin(), m_selected.end(), name) != m_selected.end();
}

bool FilesForm::ListDirectory(const U8String& dir, std::vector<Entry>& out)
{
    out.clear();
    DIR* dp = opendir(dir.c_str());
    if (dp == nullptr) {
        return false;
    }
    struct dirent* ent = nullptr;
    while ((ent = readdir(dp)) != nullptr) {
        const char* name = ent->d_name;
        if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0) {
            continue;
        }
        Entry entry;
        entry.name = name;
        entry.isDir = (ent->d_type == DT_DIR);
        entry.size = 0;

        U8String full = dir;
        if (!full.empty() && full.back() != '/') {
            full += '/';
        }
        full += entry.name;

        struct stat st;
        if (stat(full.c_str(), &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                entry.isDir = true;
            } else {
                entry.size = static_cast<long long>(st.st_size);
            }
            std::tm tm_mtime;
            localtime_r(&st.st_mtim.tv_sec, &tm_mtime);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d",
                          tm_mtime.tm_year + 1900, tm_mtime.tm_mon + 1,
                          tm_mtime.tm_mday, tm_mtime.tm_hour, tm_mtime.tm_min);
            entry.mtime = buf;
        }
        out.push_back(entry);
    }
    closedir(dp);
    return true;
}

void FilesForm::ReloadList()
{
    if (m_pFileList == nullptr) {
        return;
    }

    // Sorting lives here rather than in ListDirectory so the heading clicks
    // can pick the key. Directories lead in every column, as both Explorer
    // and Files do.
    std::sort(m_entries.begin(), m_entries.end(),
              [this](const Entry& a, const Entry& b) {
                  if (a.isDir != b.isDir) {
                      return a.isDir;
                  }
                  bool less;
                  switch (m_sortColumn) {
                  case 1:  less = a.size < b.size; break;
                  case 2:  less = a.mtime < b.mtime; break;
                  default: less = a.name < b.name; break;
                  }
                  return m_sortAscending ? less : !less;
              });

    // Drop names the listing no longer holds -- a file trashed or deleted
    // since the click. Nothing would show it, but the status bar would go on
    // counting it as selected.
    for (size_t i = 0; i < m_selected.size();) {
        bool found = false;
        for (const Entry& entry : m_entries) {
            if (entry.name == m_selected[i]) {
                found = true;
                break;
            }
        }
        if (found) {
            ++i;
        } else {
            m_selected.erase(m_selected.begin() + i);
        }
    }

    // Mark the column the list is ordered by, the way both browsers do.
    const char* kColumnNames[] = { "名称", "大小", "修改日期" };
    for (int i = 0; i < 3; ++i) {
        if (m_pColumnButtons[i] == nullptr) {
            continue;
        }
        U8String text(kColumnNames[i]);
        if (i == m_sortColumn) {
            text += m_sortAscending ? " ▲" : " ▼";
        }
        m_pColumnButtons[i]->SetText(text);
    }

    // The column headings only mean anything in the report view.
    if (m_pHeaderRow != nullptr) {
        m_pHeaderRow->SetVisible(!m_iconView);
    }

    // The selection is deliberately *not* cleared here. It is keyed by name,
    // so it survives the re-sort and the rebuild, and this is where a click's
    // new selection is asked to show up -- clearing it here is what made a
    // click on a row or a tile leave no highlight anywhere.
    m_pFileList->RemoveAllItems();

    if (m_iconView) {
        // A grid of tiles. The column count is taken from the pane's width
        // once, at build time: a resize re-lays the tiles but does not
        // re-flow them into a different number of columns.
        ui::UiRect client;
        GetClientRect(client);
        // Sidebar, the hairline beside it, the content's right inset, and the
        // handful of pixels the window's own edges take.
        int width = client.Width() - 198;
        // A tile takes its width plus the 4px margin on either side, and the
        // count has to allow for both: counting the tile alone fitted one
        // column too many, and the grid ran off the window's right edge.
        const int tileStep = kIconTileW + 8;
        if (width < tileStep) {
            width = tileStep;
        }
        const int columns = std::max(1, width / tileStep);

        ui::HBox* pRow = nullptr;
        for (size_t i = 0; i < m_entries.size(); ++i) {
            if (i % columns == 0) {
                auto pRowOwner = std::make_unique<ui::HBox>(this);
                pRow = pRowOwner.get();
                pRow->SetAttribute("width", "stretch");
                pRow->SetAttribute("height", Num(kIconTileH));
                m_pFileList->AddOwnedItem(std::move(pRowOwner));
            }
            const Entry& entry = m_entries[i];

            auto pTileOwner = std::make_unique<ui::ButtonVBox>(this);
            ui::ButtonVBox* pTile = pTileOwner.get();
            pTile->SetAttribute("width", Num(kIconTileW));
            pTile->SetAttribute("height", Num(kIconTileH));
            pTile->SetAttribute("margin", "4,4,4,4");
            pTile->SetAttribute("cursor_type", "hand");
            // Selected and hot the same: the click that selects a tile leaves
            // it hot, and the two must not disagree (see the note on hover at
            // the top of this file).
            SetAllStateColors(pTile, IsSelected(i) ? kRowSelected : kTransparent);
            SetRadius(pTile, 8, true);

            auto pIconCellOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* pIconCell = pIconCellOwner.get();
            pIconCell->SetAttribute("width", Num(kIconTileW - 8));
            pIconCell->SetAttribute("height", "56");
            pIconCell->SetAttribute("halign", "center");
            // The cell centres its glyph: a box packs its children at the top
            // left unless it is told otherwise, so without this the icon sits
            // at the left of the cell while the name below it is centred, and
            // the two do not line up.
            pIconCell->SetAttribute("child_align", "hcenter,vcenter");
            pIconCell->SetMouseEnabled(false);
            pIconCell->AddOwnedItem(entry.isDir ? MakeFolderIcon(this, 42)
                                           : MakeFileIcon(this, 42));
            pTile->AddOwnedItem(std::move(pIconCellOwner));

            auto pNameOwner = std::make_unique<ui::Label>(this);
            ui::Label* pName = pNameOwner.get();
            pName->SetText(entry.name);
            pName->SetAttribute("font", "system_12");
            pName->SetStateTextColor(ui::kControlStateNormal,
                                     entry.isDir ? kAccent : kTextDark);
            pName->SetAttribute("text_align", "hcenter,vtop");
            pName->SetAttribute("width", Num(kIconTileW - 8));
            pName->SetAttribute("height", "34");
            pName->SetAttribute("halign", "center");
            pName->SetMouseEnabled(false);
            pTile->AddOwnedItem(std::move(pNameOwner));

            pTile->AttachClick([this, i](const ui::EventArgs& args) {
                SelectRow(i, args.modifierKey);
                return true;
            });
            pTile->AttachDoubleClick([this, i](const ui::EventArgs&) {
                OpenRow(i);
                return true;
            });
            // The tiles get the same menu as the report rows: copy/paste must
            // not depend on which view the window happens to be in.
            pTile->AttachRClick([this, i](const ui::EventArgs& args) {
                ShowEntryMenu(i, args.ptMouse);
                return true;
            });
            pRow->AddOwnedItem(std::move(pTileOwner));
        }
        SyncScrollRange(m_pFileList);
        UpdateStatus();
        return;
    }

    // Report view: icon, name, size, modified.
    for (size_t i = 0; i < m_entries.size(); ++i) {
        const Entry& entry = m_entries[i];
        auto pRowOwner = std::make_unique<ui::ButtonHBox>(this);
        ui::ButtonHBox* pRow = pRowOwner.get();
        pRow->SetAttribute("height", Num(kRowHeight));
        pRow->SetAttribute("width", "stretch");
        pRow->SetAttribute("padding", "10,0,10,0");
        SetAllStateColors(pRow, IsSelected(i) ? kRowSelected : kTransparent);
        SetRadius(pRow, 6, true);
        pRow->SetAttribute("cursor_type", "hand");

        auto pIconCellOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pIconCell = pIconCellOwner.get();
        pIconCell->SetAttribute("width", "32");
        pIconCell->SetAttribute("height", "stretch");
        pIconCell->SetAttribute("child_align", "hcenter,vcenter");
        pIconCell->SetMouseEnabled(false);
        pIconCell->AddOwnedItem(entry.isDir ? MakeFolderIcon(this, 20)
                                       : MakeFileIcon(this, 20));
        pRow->AddOwnedItem(std::move(pIconCellOwner));

        auto pNameOwner = std::make_unique<ui::Label>(this);
        ui::Label* pName = pNameOwner.get();
        pName->SetText(entry.name);
        pName->SetAttribute("font", "system_14");
        pName->SetStateTextColor(ui::kControlStateNormal,
                                 entry.isDir ? kAccent : kTextDark);
        pName->SetAttribute("text_align", "left,vcenter");
        pName->SetAttribute("width", "stretch");
        pName->SetAttribute("height", "stretch");
        pName->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pNameOwner));

        auto pSizeOwner = std::make_unique<ui::Label>(this);
        ui::Label* pSize = pSizeOwner.get();
        pSize->SetText(entry.isDir ? "—" : FormatSize(entry.size));
        pSize->SetAttribute("font", "system_13");
        pSize->SetStateTextColor(ui::kControlStateNormal, kTextHint);
        pSize->SetAttribute("text_align", "right,vcenter");
        pSize->SetAttribute("width", "110");
        pSize->SetAttribute("height", "stretch");
        pSize->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pSizeOwner));

        auto pTimeOwner = std::make_unique<ui::Label>(this);
        ui::Label* pTime = pTimeOwner.get();
        pTime->SetText(entry.mtime);
        pTime->SetAttribute("font", "system_13");
        pTime->SetStateTextColor(ui::kControlStateNormal, kTextHint);
        pTime->SetAttribute("text_align", "right,vcenter");
        pTime->SetAttribute("width", "160");
        pTime->SetAttribute("height", "stretch");
        pTime->SetMouseEnabled(false);
        pRow->AddOwnedItem(std::move(pTimeOwner));

        pRow->AttachClick([this, i](const ui::EventArgs& args) {
            SelectRow(i, args.modifierKey);
            return true;
        });
        pRow->AttachDoubleClick([this, i](const ui::EventArgs&) {
            OpenRow(i);
            return true;
        });
        pRow->AttachRClick([this, i](const ui::EventArgs& args) {
            ShowEntryMenu(i, args.ptMouse);
            return true;
        });

        m_pFileList->AddOwnedItem(std::move(pRowOwner));
    }

    SyncScrollRange(m_pFileList);
    UpdateStatus();
}

void FilesForm::ClearSelection()
{
    HideContextMenu();
    HideRenamePanel();
    if (m_selected.empty()) {
        return;
    }
    m_selected.clear();
    m_anchor.clear();
    // This usually runs inside a control's own event (a pane's button-down).
    // Rebuilding the rows now would delete controls while the dispatch is
    // still under way, so one timer turn later is soon enough.  The rows are
    // painted from m_selected, so the same turn also repaints them.
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        ReloadList();
    }, 1, 1);
}

void FilesForm::SelectRow(size_t index, unsigned int modifiers)
{
    if (index >= m_entries.size()) {
        return;
    }
    HideContextMenu();
    HideRenamePanel();

    if ((modifiers & ui::kControl) != 0 || (modifiers & ui::kShift) != 0) {
        if ((modifiers & ui::kShift) != 0) {
            // A range from the anchor, the way both Explorer and Files do it.
            // The anchor is a name, so it still marks the row it was clicked
            // on even if a reload has since sorted that row elsewhere.
            size_t anchor = index;
            for (size_t i = 0; i < m_entries.size(); ++i) {
                if (m_entries[i].name == m_anchor) {
                    anchor = i;
                    break;
                }
            }
            const size_t from = std::min(anchor, index);
            const size_t to = std::max(anchor, index);
            m_selected.clear();
            for (size_t i = from; i <= to; ++i) {
                m_selected.push_back(m_entries[i].name);
            }
        } else if (IsSelected(index)) {
            const U8String& name = m_entries[index].name;
            m_selected.erase(std::find(m_selected.begin(), m_selected.end(), name));
            m_anchor = name;
        } else {
            m_selected.push_back(m_entries[index].name);
            m_anchor = m_entries[index].name;
        }
    } else {
        m_selected.assign(1, m_entries[index].name);
        m_anchor = m_entries[index].name;
    }

    ReloadList();
}

void FilesForm::OpenRow(size_t index)
{
    if (index < m_entries.size()) {
        HideContextMenu();
        HideRenamePanel();
        OpenEntry(m_entries[index]);
    }
}

void FilesForm::ShowEntryMenu(size_t index, const ui::UiPoint& pt)
{
    if (m_pContextMenu == nullptr || index >= m_entries.size()) {
        return;
    }
    HideRenamePanel();

    // Right-clicking a row outside the selection selects just that row, the
    // way Explorer does; right-clicking one that is already selected keeps
    // the selection, so copy/cut takes the whole set.  Rows are painted from
    // m_selected when they are built and this runs inside a row's own event,
    // so the list cannot be rebuilt here -- the sender would be destroyed
    // mid-dispatch.  One timer turn later is soon enough.
    if (!IsSelected(index)) {
        m_selected.assign(1, m_entries[index].name);
        m_anchor = m_entries[index].name;
        ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
            ReloadList();
        }, 1, 1);
    }
    m_contextIndex = index;

    // Pick up a copy or cut made in another browser window.  That is a
    // separate process, so the clipboard file is the only way it can reach
    // us.
    LoadClipboard();

    m_pContextMenu->RemoveAllItems();
    const Entry& entry = m_entries[index];

    enum ActionId { kOpen = 0, kRename, kCut, kCopy, kPasteInto, kTerminal,
                    kNewFolder, kProperties, kTrash };
    struct Action { const char* label; int id; bool danger; };
    std::vector<Action> actions;
    actions.push_back({ "打开", kOpen, false });
    actions.push_back({ "重命名", kRename, false });
    actions.push_back({ "剪切", kCut, false });
    actions.push_back({ "复制", kCopy, false });
    // Only a folder can take a paste, and only when there is something to
    // paste: an entry that could never do anything is not shown at all.
    if (entry.isDir && !m_clipboard.empty()) {
        actions.push_back({ "粘贴到此处", kPasteInto, false });
    }
    actions.push_back({ "在终端中打开", kTerminal, false });
    actions.push_back({ "新建文件夹", kNewFolder, false });
    actions.push_back({ "属性", kProperties, false });
    // Nothing to move onto: the trash cannot hold the trash, and the same
    // row inside the window that *is* the trash would only rename an item
    // onto itself.  It is left out there rather than shown doing nothing.
    if (!IsInTrash()) {
        actions.push_back({ "移到废纸篓", kTrash, true });
    }

    const size_t row = index;
    for (const Action& action : actions) {
        auto pItemOwner = MakeMenuRow(this, U8String(action.label),
                                        action.danger);
        ui::Button* pItem = pItemOwner.get();
        const int id = action.id;
        pItem->AttachClick([this, row, id, pt](const ui::EventArgs&) {
            HideContextMenu();
            if (row >= m_entries.size()) {
                return true;
            }
            switch (id) {
            case kOpen:
                OpenEntry(m_entries[row]);
                break;
            case kRename:
                ShowRenamePanel(row, pt);
                break;
            case kCut:
                CutSelection();
                break;
            case kCopy:
                CopySelection();
                break;
            case kPasteInto:
                PasteInto(JoinPath(m_curDir, m_entries[row].name));
                break;
            case kTerminal: {
                U8String cmd = m_curDir;
                ShellQuote(cmd);
                LaunchCommand(U8String("wayst -e sh -c 'cd ") + cmd +
                              " && exec bash'");
                break;
            }
            case kNewFolder:
                NewFolder();
                break;
            case kProperties:
                ShowProperties(row);
                break;
            case kTrash:
                TrashEntry(row);
                break;
            }
            return true;
        });
        m_pContextMenu->AddOwnedItem(std::move(pItemOwner));
    }

    const int width = 180;
    const int height = 6 * 2 + 30 * static_cast<int>(actions.size());
    PlaceMenuAt(width, height, pt);
}

void FilesForm::ShowBackgroundMenu(const ui::UiPoint& pt)
{
    if (m_pContextMenu == nullptr) {
        return;
    }
    HideRenamePanel();
    LoadClipboard();
    m_pContextMenu->RemoveAllItems();

    // "粘贴" keeps its place when the clipboard is empty -- greyed out, as in
    // Explorer -- rather than disappearing, so the menu does not change shape
    // under the pointer as copies come and go.
    auto pPasteOwner = MakeMenuRow(this, "粘贴", false);
    ui::Button* pPaste = pPasteOwner.get();
    if (m_clipboard.empty()) {
        pPaste->SetEnabled(false);
        pPaste->SetStateTextColor(ui::kControlStateNormal, kTextHint);
        pPaste->SetStateTextColor(ui::kControlStateDisabled, kTextHint);
        pPaste->SetAttribute("cursor_type", "arrow");
    } else {
        pPaste->AttachClick([this](const ui::EventArgs&) {
            HideContextMenu();
            PasteInto(m_curDir);
            return true;
        });
    }
    m_pContextMenu->AddOwnedItem(std::move(pPasteOwner));

    auto pNewFolderOwner = MakeMenuRow(this, "新建文件夹", false);
    ui::Button* pNewFolder = pNewFolderOwner.get();
    pNewFolder->AttachClick([this](const ui::EventArgs&) {
        HideContextMenu();
        NewFolder();
        return true;
    });
    m_pContextMenu->AddOwnedItem(std::move(pNewFolderOwner));

    auto pRefreshOwner = MakeMenuRow(this, "刷新", false);
    ui::Button* pRefresh = pRefreshOwner.get();
    pRefresh->AttachClick([this](const ui::EventArgs&) {
        HideContextMenu();
        Refresh();
        return true;
    });
    m_pContextMenu->AddOwnedItem(std::move(pRefreshOwner));

    PlaceMenuAt(180, 6 * 2 + 30 * 3, pt);
}

void FilesForm::PlaceMenuAt(int width, int height, const ui::UiPoint& pt)
{
    if (m_pContextMenu == nullptr) {
        return;
    }
    // The width has to be set here as well as the height: ShowProperties
    // widens this same floating menu, and a width left behind by it made the
    // next entry menu 300px wide with its 180px rows stranded on the left.
    ui::UiRect client;
    GetClientRect(client);
    int px = pt.x;
    int py = pt.y;
    if (px + width > client.right) {
        px = client.right - width - 4;
    }
    if (py + height > client.bottom) {
        py = client.bottom - height - 4;
    }
    if (px < 4) {
        px = 4;
    }
    if (py < 4) {
        py = 4;
    }
    m_pContextMenu->SetAttribute("width", Num(width));
    m_pContextMenu->SetAttribute("height", Num(height));
    m_pContextMenu->SetPos(ui::UiRect(px, py, px + width, py + height));
    m_pContextMenu->SetVisible(true);
    m_pContextMenu->Invalidate();
}

void FilesForm::ShowProperties(size_t index)
{
    if (m_pContextMenu == nullptr || index >= m_entries.size()) {
        return;
    }
    const Entry& entry = m_entries[index];

    U8String full = m_curDir;
    if (!full.empty() && full.back() != '/') {
        full += '/';
    }
    full += entry.name;

    std::string owner;
    struct stat st;
    if (stat(full.c_str(), &st) == 0) {
        char mode[16];
        std::snprintf(mode, sizeof(mode), "%o",
                      static_cast<unsigned>(st.st_mode & 07777));
        owner = mode;
    }

    m_pContextMenu->RemoveAllItems();
    auto pTitleOwner = std::make_unique<ui::Label>(this);
    ui::Label* pTitle = pTitleOwner.get();
    pTitle->SetText(entry.name);
    pTitle->SetAttribute("font", "system_14");
    pTitle->SetStateTextColor(ui::kControlStateNormal, kTextDark);
    pTitle->SetAttribute("text_align", "left,vcenter");
    pTitle->SetAttribute("text_padding", "10,0,10,0");
    pTitle->SetAttribute("width", "stretch");
    pTitle->SetAttribute("height", "26");
    pTitle->SetMouseEnabled(false);
    m_pContextMenu->AddOwnedItem(std::move(pTitleOwner));

    struct Row { const char* label; U8String value; };
    std::vector<Row> rows;
    rows.push_back({ "类型", entry.isDir ? U8String("文件夹") : U8String("文件") });
    if (!entry.isDir) {
        rows.push_back({ "大小", FormatSize(entry.size) });
    }
    rows.push_back({ "修改时间", entry.mtime });
    if (!owner.empty()) {
        rows.push_back({ "权限", U8String(owner.c_str()) });
    }
    rows.push_back({ "位置", m_curDir });

    for (const Row& row : rows) {
        auto pLineOwner = std::make_unique<ui::HBox>(this);
        ui::HBox* pLine = pLineOwner.get();
        pLine->SetAttribute("width", "stretch");
        pLine->SetAttribute("height", "22");
        pLine->SetMouseEnabled(false);

        auto pKeyOwner = std::make_unique<ui::Label>(this);
        ui::Label* pKey = pKeyOwner.get();
        pKey->SetText(U8String(row.label));
        pKey->SetAttribute("font", "system_12");
        pKey->SetStateTextColor(ui::kControlStateNormal, kTextHint);
        pKey->SetAttribute("text_align", "left,vcenter");
        pKey->SetAttribute("text_padding", "10,0,0,0");
        pKey->SetAttribute("width", "70");
        pKey->SetAttribute("height", "stretch");
        pKey->SetMouseEnabled(false);
        pLine->AddOwnedItem(std::move(pKeyOwner));

        auto pValueOwner = std::make_unique<ui::Label>(this);
        ui::Label* pValue = pValueOwner.get();
        pValue->SetText(row.value);
        pValue->SetAttribute("font", "system_12");
        pValue->SetStateTextColor(ui::kControlStateNormal, kTextBody);
        pValue->SetAttribute("text_align", "left,vcenter");
        pValue->SetAttribute("width", "stretch");
        pValue->SetAttribute("height", "stretch");
        pValue->SetMouseEnabled(false);
        pLine->AddOwnedItem(std::move(pValueOwner));

        m_pContextMenu->AddOwnedItem(std::move(pLineOwner));
    }

    ui::UiRect client;
    GetClientRect(client);
    const int width = 300;
    const int height = 12 + 26 + static_cast<int>(rows.size()) * 22;
    int px = client.right - width - 40;
    int py = 140;
    if (px < 4) px = 4;
    if (py + height > client.bottom) py = client.bottom - height - 8;
    m_pContextMenu->SetAttribute("width", Num(width));
    m_pContextMenu->SetAttribute("height", Num(height));
    m_pContextMenu->SetPos(ui::UiRect(px, py, px + width, py + height));
    m_pContextMenu->SetVisible(true);
    m_pContextMenu->Invalidate();
}

void FilesForm::HideContextMenu()
{
    if (m_pContextMenu != nullptr && m_pContextMenu->IsVisible()) {
        m_pContextMenu->SetVisible(false);
        InvalidateAll();
    }
}

// ---------------------------------------------------------------------------
// Copy, cut and paste
// ---------------------------------------------------------------------------

void FilesForm::CopySelection()
{
    StoreSelection(false);
}

void FilesForm::CutSelection()
{
    StoreSelection(true);
}

void FilesForm::StoreSelection(bool cut)
{
    // Resolve the containing directory, not the entries: a relative start
    // directory (or a symlinked one) must not leave a relative path in the
    // clipboard file, but resolving an entry itself would turn a copied
    // symlink into a copy of its target -- cp -R copies the link as a link.
    U8String dir = m_curDir;
    char resolved[PATH_MAX];
    if (realpath(m_curDir.c_str(), resolved) != nullptr) {
        dir = resolved;
    }

    std::vector<U8String> picked;
    for (size_t i = 0; i < m_entries.size(); ++i) {
        if (IsSelected(i)) {
            picked.push_back(JoinPath(dir, m_entries[i].name));
        }
    }
    if (picked.empty()) {
        ShowStatusNote(cut ? "没有选中要剪切的项目" : "没有选中要复制的项目");
        return;
    }
    m_clipboard = std::move(picked);
    m_clipboardCut = cut;
    SaveClipboard();
    ShowStatusNote(U8String(cut ? "已剪切 " : "已复制 ") +
                   Num(static_cast<int>(m_clipboard.size())) + " 项");
    // Repaint the rows the selection took, and put the status bar back in
    // step with it.
    ReloadList();
}

void FilesForm::SaveClipboard()
{
    const U8String file = ClipboardFile();
    if (file.empty()) {
        return;
    }
    // mkdir directly rather than through the shell: the write below is not
    // asynchronous, so ordering a child command first would race it.
    const char* home = std::getenv("HOME");
    const U8String cache = U8String(home) + "/.cache";
    mkdir(cache.c_str(), 0700);
    mkdir((cache + "/polluxdesk").c_str(), 0700);

    FILE* fp = std::fopen(file.c_str(), "wb");
    if (fp == nullptr) {
        // The operation still works in this window; it just will not reach
        // another one.
        return;
    }
    // The first record is the mode word, so a paste in any window knows
    // whether to copy or move.  It is written even for an empty list: "copy"
    // followed by no paths is an explicitly cleared clipboard, which is not
    // the same thing as a file that could not be written at all.
    const char* mode = m_clipboardCut ? "cut" : "copy";
    std::fwrite(mode, 1, std::strlen(mode), fp);
    std::fputc('\0', fp);
    for (const U8String& path : m_clipboard) {
        std::fwrite(path.data(), 1, path.size(), fp);
        std::fputc('\0', fp);
    }
    std::fclose(fp);
}

void FilesForm::ClearClipboard()
{
    m_clipboard.clear();
    m_clipboardCut = false;
    SaveClipboard();
}

void FilesForm::LoadClipboard()
{
    const U8String file = ClipboardFile();
    if (file.empty()) {
        return;
    }
    FILE* fp = std::fopen(file.c_str(), "rb");
    if (fp == nullptr) {
        return;
    }
    std::string data;
    char buf[4096];
    size_t got = 0;
    while ((got = std::fread(buf, 1, sizeof(buf), fp)) > 0) {
        data.append(buf, got);
        if (data.size() > (1u << 20)) {
            break;   // a list of paths, not a file delivery
        }
    }
    std::fclose(fp);

    std::vector<U8String> fields;
    size_t begin = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        if (data[i] != '\0') {
            continue;
        }
        if (i > begin) {
            fields.push_back(U8String(data.c_str() + begin, i - begin));
        }
        begin = i + 1;
    }
    // A zero-byte file is a failed write, not a request to forget: keep what
    // this window already has in memory.
    if (fields.empty()) {
        return;
    }

    bool cut = false;
    size_t first = 0;
    if (fields[0] == "copy" || fields[0] == "cut") {
        cut = (fields[0] == "cut");
        first = 1;
    }
    // No mode word means a file from before cut existed; it was a copy, and
    // its first record is a path rather than a verb.
    m_clipboardCut = cut;
    m_clipboard.assign(fields.begin() + first, fields.end());
}

void FilesForm::PasteInto(const U8String& dir)
{
    LoadClipboard();
    if (m_clipboard.empty()) {
        ShowStatusNote("剪贴板中没有可粘贴的项目");
        return;
    }
    const bool cut = m_clipboardCut;
    struct stat st;
    if (dir.empty() || stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        ShowStatusNote("无法粘贴到这个位置");
        return;
    }
    if (m_pasteTimerId != 0) {
        ShowStatusNote("上一个粘贴还在进行中");
        return;
    }

    std::vector<U8String> targets;
    U8String script;
    int skipped = 0;
    for (const U8String& source : m_clipboard) {
        struct stat sourceStat;
        if (lstat(source.c_str(), &sourceStat) != 0) {
            ++skipped;   // moved or deleted since the copy/cut
            continue;
        }
        // A folder pasted into its own tree would either recurse (copy) or
        // fail halfway (move), so it is refused rather than attempted.
        if (IsPathAtOrUnder(source, dir)) {
            ++skipped;
            continue;
        }
        const U8String target = UniqueTargetPath(dir, BaseName(source), targets);
        U8String quotedSource = source;
        U8String quotedTarget = target;
        ShellQuote(quotedSource);
        ShellQuote(quotedTarget);
        // A cut is a move: the source is gone once the target is in place.
        // A copy uses -R, not -Rp: preserving an owner the user cannot chown
        // to would turn an ordinary paste of someone else's file into a
        // permission error, and what paste means here is the content.  -R
        // copies a symlink as a link, which is what was copied.  "--" ends
        // the options, so a directory whose name starts with "-" (possible
        // when the window was opened with a relative start directory) cannot
        // be read as a flag.
        script += cut ? "mv -- " : "cp -R -- ";
        script += quotedSource + " " + quotedTarget + "\n";
        targets.push_back(target);
    }
    if (targets.empty()) {
        ShowStatusNote(skipped > 0 ? "不能把文件夹放到它自身内部"
                                   : "剪贴板中的项目已不存在");
        return;
    }

    // The shell touches this after the last copy/move, so its arrival --
    // rather than the first target appearing -- is what says the operation
    // has finished.  /tmp keeps it out of the directory the user is about to
    // see refreshed.
    static unsigned int s_pasteSeq = 0;
    m_pasteMarker = ui::StringUtil::Printf("/tmp/.polluxdesk-files-paste-%ld-%u",
                                           static_cast<long>(getpid()),
                                           ++s_pasteSeq);
    U8String quotedMarker = m_pasteMarker;
    ShellQuote(quotedMarker);
    script += "touch " + quotedMarker + "\n";

    LaunchCommand(script);
    m_pasteDir = dir;
    m_pasteCut = cut;
    ShowStatusNote(U8String(cut ? "正在移动 " : "正在粘贴 ") +
                   Num(static_cast<int>(targets.size())) + " 项…");
    BeginPasteWait(targets);
}

void FilesForm::BeginPasteWait(const std::vector<U8String>& targets)
{
    m_pasteTargets = targets;
    // The cap only exists so a child that never reaches its marker (killed,
    // or out of space before it runs) cannot keep the window polling for the
    // rest of the session.  Two minutes is generous for a desktop copy or
    // move.
    m_pasteTriesLeft = 400;   // 400 x 300 ms
    m_pasteTimerId = ui::GlobalManager::Instance().Timer().AddTimer(
        GetWeakFlag(), [this]() { PollPaste(); }, 300, 0x7FFFFFFF);
}

void FilesForm::PollPaste()
{
    const bool childDone = !m_pasteMarker.empty() &&
        access(m_pasteMarker.c_str(), F_OK) == 0;
    if (!childDone && --m_pasteTriesLeft > 0) {
        return;
    }

    if (m_pasteTimerId != 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_pasteTimerId);
        m_pasteTimerId = 0;
    }
    if (!m_pasteMarker.empty()) {
        unlink(m_pasteMarker.c_str());
        m_pasteMarker.clear();
    }

    int copied = 0;
    std::vector<U8String> pastedNames;
    const bool inCurrentDir = (m_pasteDir == m_curDir);
    for (const U8String& target : m_pasteTargets) {
        struct stat st;
        if (lstat(target.c_str(), &st) == 0) {
            ++copied;
            if (inCurrentDir) {
                pastedNames.push_back(BaseName(target));
            }
        }
    }
    const int wanted = static_cast<int>(m_pasteTargets.size());
    const bool cut = m_pasteCut;
    m_pasteTargets.clear();
    m_pasteDir.clear();
    m_pasteCut = false;

    // The new items are what the user just asked for, so they become the
    // selection.  Only when they landed in the directory on screen: pasting
    // into a subfolder must not select same-named rows in the listing here.
    if (!pastedNames.empty()) {
        m_selected = pastedNames;
        m_anchor = pastedNames.back();
    }
    if (cut) {
        // A cut is used up by the paste that consumes it; pasting again would
        // only find the sources gone.
        ClearClipboard();
    }

    Refresh();
    if (!childDone) {
        ShowStatusNote(cut ? "移动仍在进行，可稍后刷新"
                           : "粘贴仍在进行，可稍后刷新");
    } else if (copied == wanted) {
        ShowStatusNote(U8String(cut ? "已移动 " : "已粘贴 ") + Num(copied) +
                       " 项");
    } else if (copied > 0) {
        ShowStatusNote(U8String(cut ? "已移动 " : "已粘贴 ") + Num(copied) +
                       "/" + Num(wanted) + " 项");
    } else {
        ShowStatusNote(cut ? "移动失败：源项目可能已被移动或删除"
                           : "粘贴失败：源项目可能已被移动或删除");
    }
}

U8String FilesForm::JoinPath(const U8String& dir, const U8String& name)
{
    if (dir.empty()) {
        return name;
    }
    U8String joined = dir;
    if (joined.back() != '/') {
        joined += '/';
    }
    joined += name;
    return joined;
}

U8String FilesForm::BaseName(const U8String& path)
{
    U8String trimmed = path;
    while (trimmed.size() > 1 && trimmed.back() == '/') {
        trimmed.pop_back();
    }
    const size_t slash = trimmed.find_last_of('/');
    return (slash == U8String::npos) ? trimmed : trimmed.substr(slash + 1);
}

bool FilesForm::IsPathAtOrUnder(const U8String& ancestor, const U8String& path)
{
    char resolvedAncestor[PATH_MAX];
    char resolvedPath[PATH_MAX];
    if (realpath(ancestor.c_str(), resolvedAncestor) == nullptr ||
        realpath(path.c_str(), resolvedPath) == nullptr) {
        return false;
    }
    if (std::strcmp(resolvedAncestor, "/") == 0) {
        return true;   // everything is under the root
    }
    const size_t length = std::strlen(resolvedAncestor);
    return std::strncmp(resolvedAncestor, resolvedPath, length) == 0 &&
           (resolvedPath[length] == '\0' || resolvedPath[length] == '/');
}

U8String FilesForm::UniqueTargetPath(const U8String& dir, const U8String& name,
                                     const std::vector<U8String>& reserved)
{
    struct stat st;
    const U8String direct = JoinPath(dir, name);
    const auto planned = [&reserved](const U8String& path) {
        return std::find(reserved.begin(), reserved.end(), path) !=
               reserved.end();
    };
    // lstat, not access: a dangling symlink already occupies the name, and
    // cp would follow the link to wherever it points.
    if (lstat(direct.c_str(), &st) != 0 && !planned(direct)) {
        return direct;
    }

    // A file keeps its extension: "notes.txt" becomes "notes - 副本.txt",
    // not "notes.txt - 副本", which no longer looks like the same kind of
    // file.  A directory keeps its whole name.
    U8String stem = name;
    U8String extension;
    const bool isDir = lstat(direct.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    if (!isDir) {
        const size_t dot = name.find_last_of('.');
        if (dot != U8String::npos && dot != 0 && dot + 1 < name.size()) {
            stem = name.substr(0, dot);
            extension = name.substr(dot);
        }
    }
    for (int n = 1; n < 10000; ++n) {
        U8String candidate = stem + " - 副本";
        if (n > 1) {
            candidate += " (" + Num(n) + ")";
        }
        candidate += extension;
        const U8String path = JoinPath(dir, candidate);
        if (!planned(path) && lstat(path.c_str(), &st) != 0) {
            return path;
        }
    }
    // Nothing sensible left; the timestamp almost certainly is free.
    return JoinPath(dir, stem + " - 副本 " +
                    Num(static_cast<int>(std::time(nullptr))) + extension);
}

U8String FilesForm::UniqueTrashPath(const U8String& dir, const U8String& name,
                                    const std::vector<U8String>& reserved)
{
    // Finder's rule rather than the paste rule: a trashed item is not a copy
    // of the one before it, so a clash becomes "notes 2.txt", not
    // "notes - 副本.txt".  A file still keeps its extension, so an item in the
    // trash opens as the kind of file it is; a directory keeps its whole name.
    struct stat st;
    const U8String direct = JoinPath(dir, name);
    const auto planned = [&reserved](const U8String& path) {
        return std::find(reserved.begin(), reserved.end(), path) !=
               reserved.end();
    };
    if (lstat(direct.c_str(), &st) != 0 && !planned(direct)) {
        return direct;
    }

    U8String stem = name;
    U8String extension;
    const bool isDir = lstat(direct.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    if (!isDir) {
        const size_t dot = name.find_last_of('.');
        if (dot != U8String::npos && dot != 0 && dot + 1 < name.size()) {
            stem = name.substr(0, dot);
            extension = name.substr(dot);
        }
    }
    for (int n = 2; n < 10000; ++n) {
        const U8String path = JoinPath(dir, stem + " " + Num(n) + extension);
        if (!planned(path) && lstat(path.c_str(), &st) != 0) {
            return path;
        }
    }
    // Nothing sensible left; the timestamp almost certainly is free.
    return JoinPath(dir, stem + " " +
                    Num(static_cast<int>(std::time(nullptr))) + extension);
}

U8String FilesForm::TrashDirectory()
{
    const char* home = std::getenv("HOME");
    if (home == nullptr || *home == '\0') {
        return U8String();
    }
    return U8String(home) + "/.Trash";
}

bool FilesForm::IsInTrash() const
{
    // A path that cannot be resolved -- an empty trash that was never made,
    // a directory that went away under the window -- is not in the trash.
    const U8String trashDir = TrashDirectory();
    return !trashDir.empty() && IsPathAtOrUnder(trashDir, m_curDir);
}

void FilesForm::TrashEntry(size_t index)
{
    if (index >= m_entries.size()) {
        return;
    }
    const U8String trashDir = TrashDirectory();
    if (trashDir.empty()) {
        ShowStatusNote("无法移到废纸篓：找不到主目录");
        return;
    }
    // Made here rather than by the shell child that used to do it: the move
    // has to have a directory to land in before it can run.
    if (::mkdir(trashDir.c_str(), 0700) != 0 && errno != EEXIST) {
        ShowStatusNote(U8String("无法创建废纸篓：") + std::strerror(errno));
        return;
    }

    // What the click acts on: the whole selection when the clicked row is part
    // of it, the one row otherwise -- the rule Cut and Copy follow.
    std::vector<U8String> names;
    if (IsSelected(index)) {
        names = m_selected;
    } else {
        names.push_back(m_entries[index].name);
    }

    // What could not be renamed and has to be copied instead (another file
    // system), by source and target.
    std::vector<std::pair<U8String, U8String>> crossDevice;
    std::vector<U8String> reserved;   // targets planned by this same click
    std::vector<U8String> moved;      // the names the items now have there
    U8String failure;                 // the first reason a move was refused
    int failed = 0;

    for (const U8String& name : names) {
        const U8String source = JoinPath(m_curDir, name);
        // Never overwrite what is already in the trash: "新建文件夹" is
        // trashed again every day, and mv -n would have skipped the second
        // one in silence.
        const U8String target = UniqueTrashPath(trashDir, name, reserved);
        reserved.push_back(target);
        // rename(2), not mv(1).  The listing is re-read when this returns,
        // and a fork+exec child would not have reached mv by then -- which is
        // why the row used to stay in the window after a successful move.
        if (::rename(source.c_str(), target.c_str()) == 0) {
            // The name it took in the trash: a clash was numbered, and the
            // status bar should say what the item is called now.
            moved.push_back(BaseName(target));
            continue;
        }
        const int error = errno;
        if (error == EXDEV) {
            // Another file system: mv copies the tree instead of renaming
            // it, which takes as long as the copy does.  It runs in a child
            // and PollTrashMove() refreshes once the sources are gone.
            crossDevice.emplace_back(source, target);
            continue;
        }
        ++failed;
        if (failure.empty()) {
            failure = std::strerror(error);
        }
    }

    if (!crossDevice.empty()) {
        U8String script;
        for (const auto& item : crossDevice) {
            U8String quotedSource = item.first;
            U8String quotedTarget = item.second;
            ShellQuote(quotedSource);
            ShellQuote(quotedTarget);
            // "--" ends the options, so a name that starts with "-" is not
            // read as a flag.  Each line stands alone: one refusal must not
            // leave the rest unmoved.
            script += "mv -- " + quotedSource + " " + quotedTarget + "\n";
        }
        // The child touches this after the last mv, so PollTrashMove() learns
        // that it has finished -- including when mv refused -- instead of
        // waiting out its whole budget.  /tmp keeps it out of the directory
        // being listed.
        static unsigned int s_trashSeq = 0;
        m_trashMarker = ui::StringUtil::Printf(
            "/tmp/.polluxdesk-files-trash-%ld-%u",
            static_cast<long>(getpid()), ++s_trashSeq);
        U8String quotedMarker = m_trashMarker;
        ShellQuote(quotedMarker);
        script += "touch " + quotedMarker + "\n";

        LaunchCommand(script);
        m_trashSources.clear();
        for (const auto& item : crossDevice) {
            m_trashSources.push_back(item.first);
        }
        m_trashTriesLeft = 400;   // 400 x 300 ms, the paste poll's cap
        m_trashTimerId = ui::GlobalManager::Instance().Timer().AddTimer(
            GetWeakFlag(), [this]() { PollTrashMove(); }, 300, 0x7FFFFFFF);
    }

    if (!moved.empty() || failed > 0) {
        Refresh();
    }
    if (!crossDevice.empty()) {
        // The rows for these are still listed; PollTrashMove() reports the
        // outcome once the child is done.
        ShowStatusNote("正在移到废纸篓…");
        return;
    }
    if (moved.empty()) {
        ShowStatusNote(U8String("无法移到废纸篓：") + failure);
        return;
    }
    U8String note = moved.size() == 1
                        ? U8String("已移到废纸篓 ") + moved.front()
                        : U8String("已把 ") +
                              Num(static_cast<int>(moved.size())) +
                              " 项移到废纸篓";
    if (failed > 0) {
        note += "，" + Num(failed) + " 项未能移动";
    }
    ShowStatusNote(note);
}

void FilesForm::PollTrashMove()
{
    // The child is done once its marker is there; until then the copy may
    // still be under way and the sources are expected to remain.
    const bool childDone = !m_trashMarker.empty() &&
        ::access(m_trashMarker.c_str(), F_OK) == 0;
    if (!childDone && --m_trashTriesLeft > 0) {
        return;
    }

    if (m_trashTimerId != 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_trashTimerId);
        m_trashTimerId = 0;
    }
    if (!m_trashMarker.empty()) {
        ::unlink(m_trashMarker.c_str());
        m_trashMarker.clear();
    }

    // A source that is gone was moved; one that is still there was refused
    // (a read-only directory, a full disk, a name it could not write).
    int missed = 0;
    for (const U8String& source : m_trashSources) {
        if (::access(source.c_str(), F_OK) == 0) {
            ++missed;
        }
    }
    const int count = static_cast<int>(m_trashSources.size());
    m_trashSources.clear();
    // The listing is the authority on what is left, and Refresh() also drops
    // the moved names from the selection.
    Refresh();
    if (missed == 0) {
        ShowStatusNote(count == 1 ? U8String("已移到废纸篓")
                                  : U8String("已把 ") + Num(count) +
                                        " 项移到废纸篓");
    } else {
        ShowStatusNote(U8String("有 ") + Num(missed) + " 项未能移到废纸篓");
    }
}

void FilesForm::NewFolder()
{
    HideRenamePanel();
    std::vector<Entry> existing;
    ListDirectory(m_curDir, existing);

    // mkdir here rather than through the shell so the folder exists before the
    // listing is re-read: the child used to be forked and Refresh ran first,
    // which left the new folder missing from the list -- and therefore
    // impossible to select -- until something else refreshed the window.
    U8String name = "新建文件夹";
    U8String path;
    bool created = false;
    int mkdirError = 0;
    for (int suffix = 1; suffix < 10000; ++suffix) {
        if (suffix > 1) {
            name = U8String("新建文件夹 ") + Num(suffix);
        }
        bool taken = false;
        for (const Entry& entry : existing) {
            if (entry.name == name) {
                taken = true;
                break;
            }
        }
        if (taken) {
            continue;
        }
        path = JoinPath(m_curDir, name);
        if (::mkdir(path.c_str(), 0777) == 0) {
            created = true;
            break;
        }
        // A race, or a stale listing: try the next free number rather than
        // reporting a failure that a suffix would have avoided.
        if (errno != EEXIST) {
            mkdirError = errno;
            break;
        }
    }
    if (!created) {
        const char* reason = mkdirError != 0 ? std::strerror(mkdirError)
                                             : "已存在同名文件夹";
        ShowStatusNote(U8String("无法新建文件夹：") + U8String(reason));
        return;
    }

    // What was just created is what the user wants to act on, so it becomes
    // the selection and the anchor, in the list and the icon grid alike.
    m_selected.assign(1, name);
    m_anchor = name;
    Refresh();
    ShowStatusNote("已新建文件夹 " + name);
}

void FilesForm::UpdateBreadcrumb()
{
    if (m_pBreadcrumb == nullptr) {
        return;
    }

    // Split the path into segments, each of which navigates to its prefix.
    std::vector<std::pair<U8String, U8String>> crumbs;   // label, full path
    crumbs.push_back({ "文件系统", U8String("/") });
    U8String accumulated("/");
    U8String rest = m_curDir;
    if (!rest.empty() && rest[0] == '/') {
        rest = rest.substr(1);
    }
    while (!rest.empty()) {
        const size_t slash = rest.find('/');
        const U8String segment = (slash == U8String::npos) ? rest : rest.substr(0, slash);
        if (!segment.empty()) {
            if (accumulated.size() > 1) {
                accumulated += '/';
            }
            accumulated += segment;
            crumbs.push_back({ segment, accumulated });
        }
        if (slash == U8String::npos) {
            break;
        }
        rest = rest.substr(slash + 1);
    }

    // Keep the tail when the path is deeper than the row has slots for.
    size_t first = 0;
    if (crumbs.size() > static_cast<size_t>(kCrumbSlots)) {
        first = crumbs.size() - kCrumbSlots;
    }
    const size_t shown = crumbs.size() - first;

    for (int i = 0; i < kCrumbSlots; ++i) {
        ui::Button* pCrumb = m_pCrumbButtons[i];
        if (pCrumb == nullptr) {
            continue;
        }
        if (static_cast<size_t>(i) < shown) {
            const std::pair<U8String, U8String>& crumb = crumbs[first + i];
            U8String label = crumb.first;
            if (i == 0 && first > 0) {
                label = U8String("…/") + label;
            }
            pCrumb->SetText(label);
            m_crumbTargets[i] = crumb.second;
            const bool last = (static_cast<size_t>(i) + 1 == shown);
            pCrumb->SetStateTextColor(ui::kControlStateNormal,
                                      last ? kTextDark : kTextHint);
        } else {
            // Slots past the end of the path are emptied, separator and all.
            // They keep their width -- dui lays a control out once -- so the
            // only thing that can make them disappear is painting nothing.
            pCrumb->SetText("");
            m_crumbTargets[i] = "";
        }
    }

    // One separator per gap between the segments that are actually shown, and
    // none after the last one: m_pCrumbSeps[i-1] belongs in front of slot i.
    for (size_t i = 0; i < m_pCrumbSeps.size(); ++i) {
        const bool wanted = (i + 1) < shown;
        m_pCrumbSeps[i]->SetText(wanted ? "›" : "");
    }

    // Highlight the deepest place the current directory sits under. Only one
    // of them: "/" is a prefix of everything, and /home/shxu is a prefix of
    // the Desktop, so a plain prefix test lights half the sidebar.
    // The deepest place whose path is a prefix of the current directory -- and
    // the path itself is what gets compared afterwards, not its length. Two
    // places can be the same length: /home/shxu/Documents and
    // /home/shxu/Downloads are both 21 characters, so a "length == the deepest
    // match's length" test lit both of them whenever the window was in either.
    const U8String* best = nullptr;
    if (!m_curDir.empty()) {
        for (const U8String& target : m_placePaths) {
            if (target.empty() || target.size() > m_curDir.size()) {
                continue;
            }
            if (m_curDir.compare(0, target.size(), target) != 0) {
                continue;
            }
            const bool atBoundary = target.size() == m_curDir.size() ||
                (target != "/" && m_curDir[target.size()] == '/');
            if (!atBoundary) {
                continue;
            }
            if (best == nullptr || target.size() > best->size()) {
                best = &target;
            }
        }
    }
    for (size_t i = 0; i < m_pPlaceButtons.size(); ++i) {
        const bool here = best != nullptr && i < m_placePaths.size() &&
            m_placePaths[i] == *best;
        // Every state, and all of them cleared again when the window moves on:
        // the highlight of the place we are at is the only one there should
        // ever be, and a control left in some other state must not show it.
        SetAllStateColors(m_pPlaceButtons[i], here ? kRowSelected : kTransparent);
    }

    if (m_pBackButton != nullptr) {
        m_pBackButton->SetEnabled(!m_history.empty());
    }
    if (m_pForwardButton != nullptr) {
        m_pForwardButton->SetEnabled(!m_forward.empty());
    }
}

void FilesForm::ShowStatusNote(const U8String& note)
{
    m_statusNote = note;
    const unsigned int seq = ++m_statusNoteSeq;
    if (m_pStatusLabel != nullptr) {
        m_pStatusLabel->SetText(note);
    }
    // The message expires on its own.  An older expiry must not clear a newer
    // message that replaced it in the meantime, which the sequence guards.
    ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this, seq]() {
        if (seq != m_statusNoteSeq) {
            return;
        }
        m_statusNote.clear();
        UpdateStatus();
    }, 2600, 1);
}

void FilesForm::UpdateStatus()
{
    if (m_pStatusLabel != nullptr) {
        // A copy/paste message owns the path slot until it expires; a listing
        // made while it is up must not wipe it.
        m_pStatusLabel->SetText(m_statusNote.empty() ? m_curDir : m_statusNote);
    }
    if (m_pSelectionLabel != nullptr) {
        // The full path sits here rather than in a floating label over the
        // breadcrumb: a float reports whatever size dui estimates for it and
        // ignores the rectangle it is given, so it could never span the row.
        // The status bar has shown the path in this browser's ancestors since
        // Explorer 95, and it needs no dynamic sizing at all.
        size_t dirs = 0;
        for (const Entry& entry : m_entries) {
            if (entry.isDir) {
                ++dirs;
            }
        }
        U8String text = Num(static_cast<int>(m_entries.size())) + " 个项目";
        if (dirs > 0) {
            text += "（" + Num(static_cast<int>(dirs)) + " 个文件夹）";
        }
        if (!m_selected.empty()) {
            text += "  已选 " + Num(static_cast<int>(m_selected.size())) + " 项";
        }
        m_pSelectionLabel->SetText(text);
    }
}

void FilesForm::ShellQuote(U8String& arg)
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

void FilesForm::OpenEntry(const Entry& entry)
{
    U8String full = m_curDir;
    if (!full.empty() && full.back() != '/') {
        full += '/';
    }
    full += entry.name;

    if (entry.isDir) {
        Navigate(full);
        return;
    }

    // Executables run directly; everything else opens in wayst+vim.
    struct stat st;
    if (stat(full.c_str(), &st) == 0 &&
        S_ISREG(st.st_mode) && (st.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH)) != 0 &&
        !IsTextExtension(entry.name)) {
        U8String cmd = full;
        ShellQuote(cmd);
        LaunchCommand(cmd);
        return;
    }

    U8String quoted = full;
    ShellQuote(quoted);
    LaunchCommand(U8String("wayst -e vim ") + quoted);
}

void FilesForm::LaunchCommand(const U8String& cmdline)
{
    printf("[polluxdesk-files] launch: %s\n", cmdline.c_str());
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) {
        perror("[polluxdesk-files] fork");
        return;
    }
    if (pid == 0) {
        setsid();
        execl("/bin/sh", "sh", "-c", cmdline.c_str(), static_cast<char*>(nullptr));
        perror("[polluxdesk-files] execl");
        _exit(127);
    }
}
