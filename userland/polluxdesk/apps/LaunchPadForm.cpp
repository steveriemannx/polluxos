#include "LaunchPadForm.h"
#include "PolluxAppIcons.h"
#include "PolluxDesktopApps.h"
#include "PolluxPaths.h"
#include "PolluxSettings.h"

#include <memory>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <csignal>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>

namespace {

// macOS Big Sur / Sonoma light palette (matches the PolluxOS shell).
const U8String kMenuPanelLine = "#33000000";
const U8String kTextDark      = "#FF1D1D1F";
const U8String kTextBody      = "#FF3A3A3C";

// First UTF-8 character of `s` (glyph for the app tile icon).
static U8String FirstUtf8Char(const U8String& s)
{
    if (s.empty()) {
        return s;
    }
    const unsigned char c = static_cast<unsigned char>(s[0]);
    size_t len = 1;
    if ((c & 0xE0) == 0xC0) {
        len = 2;
    } else if ((c & 0xF0) == 0xE0) {
        len = 3;
    } else if ((c & 0xF8) == 0xF0) {
        len = 4;
    }
    return s.substr(0, std::min(len, s.size()));
}

} // namespace

LaunchPadForm::LaunchPadForm()
{
}

LaunchPadForm::~LaunchPadForm()
{
}

U8String LaunchPadForm::GetSkinFolder()
{
    return "";
}

U8String LaunchPadForm::GetSkinFile()
{
    // Pure code mode: no layout XML is loaded
    return "";
}

void LaunchPadForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 1040;
    attrs.m_szInitSize.cy = 620;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    // Borderless overlay: the compositor centers and pins it above apps.
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void LaunchPadForm::OnInitWindow()
{
    SetShadowAttached(false);
    pollux::ApplySavedTimezone();
    BuildUi();
    BaseClass::OnInitWindow();


    // Esc dismisses the pad.
    AttachWindowKeyDownMsg([this](const ui::EventArgs& args) {
        if (args.vkCode == ui::kVK_ESCAPE) {
            HidePad();
            return true;
        }
        return false;
    });
    // Losing activation (clicking another app window) also dismisses it.
    AttachWindowKillFocusMsg([this](const ui::EventArgs& /*args*/) {
        if (m_shown) {
            HidePad();
        }
        return true;
    });
}

void LaunchPadForm::ScanDesktopApps(std::vector<DesktopApp>& apps)
{
    // The entries come from the one shared scan (common/PolluxDesktopApps.h):
    // the launchpad and the Dock must resolve an application's icon the same
    // way, or the same program shows two different icons.
    pollux::ScanDesktopApps(apps);

    const char* home = std::getenv("HOME");

    // PolluxOS system tools are not necessarily installed as desktop files.
    // Keep the native settings application and the activity monitor visible in
    // Apps on a fresh system.
    if (home != nullptr) {
        U8String settingsExec = U8String("\"") + POLLUX_BIN +
            "/polluxdesk_settings\"";
        apps.push_back({ "屏幕与外观", settingsExec, "polluxdesk/icons/settings.svg" });

        U8String activityExec = U8String("\"") + POLLUX_BIN +
            "/polluxdesk_activity\"";
        apps.push_back({ "活动监视器", activityExec, "polluxdesk/icons/activity.svg" });

        U8String wifiExec = U8String("\"") + POLLUX_BIN +
            "/polluxdesk_wifi\"";
        apps.push_back({ "Wi-Fi", wifiExec, "polluxdesk/icons/wifi.svg" });

        U8String disksExec = U8String("\"") + POLLUX_BIN +
                             "/polluxdesk_disks\"";
        apps.push_back({ "磁盘管理器", disksExec,
                         "public/filesystem/drive-harddisk.svg" });

        U8String spaceExec = U8String("\"") + POLLUX_BIN +
                             "/polluxdesk_space\"";
        apps.push_back({ "文件扫描", spaceExec,
                         "public/filesystem/folder.svg" });

        U8String whiteboardExec = U8String("\"") + POLLUX_BIN +
                                  "/polluxdesk_whiteboard\"";
        apps.push_back({ "白板", whiteboardExec,
                         "polluxdesk/icons/app-generic.svg" });

        U8String spotfixExec = U8String("\"") + POLLUX_BIN +
                               "/polluxdesk_spotfix\"";
        apps.push_back({ "亮点修复", spotfixExec,
                         "polluxdesk/icons/app-generic.svg" });
    }
    std::sort(apps.begin(), apps.end(),
              [](const DesktopApp& a, const DesktopApp& b) {
                  return a.name < b.name;
              });
}

void LaunchPadForm::SetLaunchHandler(
    std::function<void(const U8String& cmd)> handler)
{
    m_launchHandler = std::move(handler);
}

void LaunchPadForm::BuildUi()
{
    // The window IS the frosted panel: transparent root over a rounded
    // frosted card that fills the whole overlay surface.
    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    pRoot->SetBkColor("#00000000");
    pRoot->SetAttribute("padding", "0,0,0,0");

    auto pCardOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pCard = pCardOwner.get();
    m_pCard = pCard;
    pCard->SetAttribute("width", "stretch");
    pCard->SetAttribute("height", "stretch");
    pCard->SetAttribute("padding", "16,12,16,16");
    pCard->SetBkColor("#F0F6F7FA");
    // Visible hairline border (macOS Apps / GNOME style framed panel).
    pCard->SetBorderColor("#FF9A9AA0");
    pCard->SetAttribute("border_size", "1");
    pCard->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(18, 18), false);
    pCard->SetAttribute("border_round", "18,18");
    pRoot->AddOwnedItem(std::move(pCardOwner));

    // Panel caption: centered bold title like GNOME's app grid header.
    auto pTitleOwner = std::make_unique<ui::Label>(this);
    ui::Label* pTitle = pTitleOwner.get();
    pTitle->SetText("应用");
    pTitle->SetAttribute("font", "system_bold_16");
    pTitle->SetAttribute("text_color", kTextDark);
    pTitle->SetAttribute("text_align", "hcenter,vcenter");
    pTitle->SetAttribute("height", "34");
    pTitle->SetMouseEnabled(false);
    pCard->AddOwnedItem(std::move(pTitleOwner));

    // Scrollable grid area below the caption: there are usually more apps
    // than fit in the short panel. No child_align here: rows fill the full
    // width so the scroll range is measured correctly.
    auto m_pGridOwner = std::make_unique<ui::VScrollBox>(this);
    m_pGrid = m_pGridOwner.get();
    m_pGrid->SetAttribute("height", "stretch");
    m_pGrid->SetAttribute("vscrollbar", "true");
    m_pGrid->SetMouseEnabled("true");
    pCard->AddOwnedItem(std::move(m_pGridOwner));

    AttachBoxOwned(std::move(pRootOwner));
}

void LaunchPadForm::RefreshAndShow()
{
    ScanDesktopApps(m_apps);
    if (m_apps.empty()) {
        m_apps.push_back({ "终端", "wayst", "polluxdesk/icons/terminal.svg" });
    }

    const int kColumns = 8;
    const size_t totalRows = (m_apps.size() + kColumns - 1) / kColumns;
    m_totalRows = totalRows;
    if (m_firstRow >= static_cast<int>(totalRows)) {
        m_firstRow = 0;
    }

    // Rebuild the grid page inside the scrollable container.
    if (m_pGrid != nullptr) {
        m_pGrid->RemoveAllItems();

        const U8String kTileColors[][2] = {
            { "#FF4C9FDB", "#FF2E6FA3" },
            { "#FF6FBF73", "#FF3E8E50" },
            { "#FF8E7CC3", "#FF5F4B8B" },
            { "#FFF0A35C", "#FFC97A2B" },
            { "#FF5AA9E6", "#FF2F6FAB" },
            { "#FFED6A5E", "#FFB33A30" },
        };
        const int kColorCount =
            static_cast<int>(sizeof(kTileColors) / sizeof(kTileColors[0]));

        const int first = m_firstRow;
        const int last = static_cast<int>(
            std::min(totalRows, static_cast<size_t>(m_firstRow + kMaxVisibleRows)));

        for (int row = first; row < last; ++row) {
            auto pRowOwner = std::make_unique<ui::HBox>(this);
            ui::HBox* pRow = pRowOwner.get();
            pRow->SetAttribute("height", "88");
            pRow->SetAttribute("width", "stretch");
            pRow->SetAttribute("child_align", "hcenter");
            m_pGrid->AddOwnedItem(std::move(pRowOwner));

            for (int col = 0; col < kColumns; ++col) {
                const size_t i = static_cast<size_t>(row) * kColumns + col;
                if (i >= m_apps.size()) {
                    break;
                }
                const DesktopApp& app = m_apps[i];
                const int colorIndex = static_cast<int>(i) % kColorCount;

                auto pIconOwner = std::make_unique<ui::Button>(this);
                ui::Button* pIcon = pIconOwner.get();
                pIcon->SetText(FirstUtf8Char(app.name));
                pIcon->SetAttribute("font", "system_bold_24");
                pIcon->SetAttribute("text_color", "#FFFFFFFF");
                pIcon->SetAttribute("text_align", "hcenter,vcenter");
                pIcon->SetAttribute("width", "56");
                pIcon->SetAttribute("height", "56");
                pIcon->SetAttribute("margin", "0,0,0,0");
                // The disk manager keeps the yellow it has always had in the
                // launchpad; the dock's running tile reads the same pair, so
                // opening it no longer switches the tile to blue.
                const bool diskTile = pollux::IsDiskTile(app.icon.c_str());
                pIcon->SetBkColor(diskTile ? U8String(pollux::kDiskTileColor)
                                           : kTileColors[colorIndex][0]);
                pIcon->SetBkColor2(diskTile ? U8String(pollux::kDiskTileColor2)
                                            : kTileColors[colorIndex][1]);
                pIcon->SetBkColor2Direction("1");
                if (!app.icon.empty()) {
                    pIcon->SetText("");
                    pIcon->SetBkImage(U8String(
                        pollux::TileIconImage(app.icon.c_str(), 52, 56).c_str()));
                }
                pIcon->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(13, 13), false);
                pIcon->SetStateColorRound(ui::kControlStateHot, ui::UiSize(13, 13), false);
                pIcon->SetStateColorRound(ui::kControlStatePushed, ui::UiSize(13, 13), false);
                pIcon->SetAttribute("border_round", "13,13");
                pIcon->SetAttribute("cursor_type", "hand");
                pIcon->SetToolTipText(app.name);

                // The tile is icon + caption; clicking either launches.
                auto pNameOwner = std::make_unique<ui::Button>(this);
                ui::Button* pName = pNameOwner.get();
                pName->SetText(app.name);
                pName->SetAttribute("font", "system_12");
                pName->SetAttribute("text_color", kTextBody);
                pName->SetAttribute("text_align", "hcenter,vcenter");
                pName->SetAttribute("halign", "center");
                pName->SetAttribute("width", "112");
                pName->SetAttribute("height", "22");
                pName->SetStateColor(ui::kControlStateNormal, "#00000000");
                pName->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(6, 6), false);
                pName->SetAttribute("cursor_type", "hand");

                auto onLaunch = [this, i](const ui::EventArgs&) {
                    if (i < m_apps.size()) {
                        // Launch before closing: CloseWnd can end this
                        // client's message loop immediately on Wayland.
                        const U8String command = m_apps[i].exec;
                        if (m_launchHandler) {
                            m_launchHandler(command);
                        } else {
                            LaunchCommand(command);
                        }
                    }
                    HidePad();
                    return true;
                };
                pIcon->AttachClick(onLaunch);
                pName->AttachClick(onLaunch);

                auto pTileOwner = std::make_unique<ui::VBox>(this);
                ui::VBox* pTile = pTileOwner.get();
                pTile->SetAttribute("width", "112");
                pTile->SetAttribute("child_align", "hcenter,vcenter");
                auto pIconCellOwner = std::make_unique<ui::HBox>(this);
                ui::HBox* pIconCell = pIconCellOwner.get();
                pIconCell->SetAttribute("width", "stretch");
                pIconCell->SetAttribute("height", "56");
                pIconCell->SetAttribute("child_align", "hcenter,vcenter");
                pIconCell->AddOwnedItem(std::move(pIconOwner));
                pTile->AddOwnedItem(std::move(pIconCellOwner));
                pTile->AddOwnedItem(std::move(pNameOwner));
                pRow->AddOwnedItem(std::move(pTileOwner));
            }
        }
    }

    // Window size: caption + visible rows (+ pager row when needed).
    const size_t visibleRows = std::min(totalRows, static_cast<size_t>(6));
    const bool hasPager = totalRows > static_cast<size_t>(kMaxVisibleRows);
    const int width = kColumns * 112 + 2 * 32;
    (void)visibleRows;
    int height = 620;
    (void)hasPager;
    SetWindowPos(ui::InsertAfterWnd(), 0, 0, width, height, 0);

    // Pager row (prev / page indicator / next), fixed below the scroll area
    // so paging works even without a mouse wheel.
    if (m_pCard != nullptr) {
        if (m_pNav != nullptr) {
            std::unique_ptr<ui::Control> detached =
                m_pCard->DetachOwnedItem(m_pNav);
            detached.reset();
            m_pNav = nullptr;
        }
        if (hasPager) {
            const U8String kPageText = ui::StringUtil::Printf(
                "%d / %d", m_firstRow + 1,
                static_cast<int>((totalRows - 1) / kMaxVisibleRows) + 1);

            auto navOwner = std::make_unique<ui::HBox>(this);
            m_pNav = navOwner.get();
            m_pNav->SetAttribute("height", "32");
            m_pNav->SetAttribute("child_align", "hcenter");
            m_pCard->AddOwnedItem(std::move(navOwner));

            auto makeNavButton = [this](const U8String& text) {
                auto pBtnOwner = std::make_unique<ui::Button>(this);
                ui::Button* pBtn = pBtnOwner.get();
                pBtn->SetText(text);
                pBtn->SetAttribute("font", "system_bold_14");
                pBtn->SetAttribute("text_color", kTextBody);
                pBtn->SetAttribute("text_align", "hcenter,vcenter");
                pBtn->SetAttribute("width", "64");
                pBtn->SetAttribute("height", "28");
                pBtn->SetAttribute("margin", "8,0,8,0");
                pBtn->SetStateColor(ui::kControlStateNormal, "#00000000");
                pBtn->SetStateColor(ui::kControlStateHot, "#330A84FF");
                pBtn->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(6, 6), false);
                pBtn->SetStateColorRound(ui::kControlStateHot, ui::UiSize(6, 6), false);
                pBtn->SetAttribute("cursor_type", "hand");
                return pBtnOwner;
            };

            auto pPrevOwner = makeNavButton("‹ 上一页");
            ui::Button* pPrev = pPrevOwner.get();
            pPrev->AttachClick([this](const ui::EventArgs&) {
                if (m_firstRow > 0) {
                    m_firstRow -= kMaxVisibleRows;
                    RefreshAndShow();
                }
                return true;
            });
            m_pNav->AddOwnedItem(std::move(pPrevOwner));

            auto pIndicatorOwner = std::make_unique<ui::Label>(this);
            ui::Label* pIndicator = pIndicatorOwner.get();
            pIndicator->SetText(kPageText);
            pIndicator->SetAttribute("font", "system_12");
            pIndicator->SetAttribute("text_color", kTextDark);
            pIndicator->SetAttribute("text_align", "hcenter,vcenter");
            pIndicator->SetAttribute("width", "80");
            pIndicator->SetAttribute("height", "28");
            pIndicator->SetMouseEnabled(false);
            m_pNav->AddOwnedItem(std::move(pIndicatorOwner));

            auto pNextOwner = makeNavButton("下一页 ›");
            ui::Button* pNext = pNextOwner.get();
            pNext->AttachClick([this](const ui::EventArgs&) {
                if (static_cast<size_t>(m_firstRow + kMaxVisibleRows) < m_totalRows) {
                    m_firstRow += kMaxVisibleRows;
                    RefreshAndShow();
                }
                return true;
            });
            m_pNav->AddOwnedItem(std::move(pNextOwner));
        }
    }

    m_shown = true;
    ShowWindow(ui::kSW_SHOW_NORMAL);
}

void LaunchPadForm::LaunchCommand(const U8String& command)
{
    if (command.empty()) {
        return;
    }
    printf("[polluxdesk-apps] launch: %s\n", command.c_str());
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        execl("/bin/sh", "sh", "-c", command.c_str(), static_cast<char*>(nullptr));
        perror("[polluxdesk-apps] exec");
        _exit(127);
    }
}

void LaunchPadForm::HidePad()
{
    // Destroy the overlay window (ShowWindow(HIDE) does not reliably unmap
    // on the Wayland backend). The shell recreates it on next open; the
    // weak-flag guard in PolluxOSForm tracks our lifetime.
    if (m_closing) {
        return;
    }
    m_closing = true;
    m_shown = false;
    CloseWnd(ui::kWindowCloseNormal);
}
