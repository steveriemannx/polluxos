#include "LauncherForm.h"

#include "PolluxPaths.h"

#include <memory>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <unistd.h>
#if defined(__FreeBSD__)
#include <pwd.h>
#include <security/pam_appl.h>
#endif

namespace {

// Sessions offered by the greeter. `cmd` is the shell command line that starts
// the session (split on spaces and execvp()ed after forking). PolluxOS is the
// native Wayland compositor session; Xfce is the X11 fallback.
struct SessionInfo
{
    U8String name;
    U8String desc;
    const char*  cmd;
};

/* This branch has no sway: the PolluxOS session is the wlroots + dui
 * compositor; Xfce remains as the X11 fallback. */
const SessionInfo kSessions[] = {
    { "PolluxOS", "wlroots + dui 合成器桌面（macOS 风格）", "" },
    { "Xfce",     "X11 会话（Xfce4 桌面）",            "dbus-run-session -- startxfce4" },
};

const int kSessionCount = static_cast<int>(sizeof(kSessions) / sizeof(kSessions[0]));

// Split a command line into an argv array (max 16 args, 255 chars each).
int SplitCommandLine(const char* cmd, char argv[][256], char* argvPtr[])
{
    int argc = 0;
    const char* p = cmd;
    while (*p != '\0' && argc < 16) {
        while (*p == ' ') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        int len = 0;
        while (*p != '\0' && *p != ' ' && len < 255) {
            argv[argc][len++] = *p++;
        }
        argv[argc][len] = '\0';
        argvPtr[argc] = argv[argc];
        ++argc;
    }
    argvPtr[argc] = nullptr;
    return argc;
}

// Session scripts live beside the installed binaries (or in ~/.local/bin on a
// development machine). PolluxResolveBinary checks POLLUXDESK_BINDIR, the
// running executable's directory, /usr/local/bin and the user fallback.
std::string FindSessionScript(const char* name)
{
    return PolluxResolveBinary(name);
}

// The compositor publishes this marker once the desktop shell, its dock and the
// menu bar have painted (see server_update_desktop_ready_marker). The login page
// must stay up until then: the compositor paints the session under the raised
// wallpaper while it waits, so closing any earlier would expose the session
// painting itself in the clear.
bool DesktopReadyMarkerSeen()
{
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (runtime == nullptr || runtime[0] == '\0') {
        return false;
    }
    const std::string path = std::string(runtime) + "/polluxdesk-desktop-ready";
    return access(path.c_str(), F_OK) == 0;
}

// ---------------------------------------------------------------------------
// GDM-inspired light palette. The compositor still owns the wallpaper; this
// surface supplies the readable login controls above it.
// ---------------------------------------------------------------------------
const U8String kBarBg       = "#E6FFFFFF";
const U8String kBarBorder   = "#33000000";
const U8String kCardBg      = "#F5FFFFFF";
const U8String kCardBorder  = "#FF9A9AA0";
const U8String kInputBg     = "#FFFFFFFF";
const U8String kInputBorder = "#FFB9BFC7";
const U8String kTransparent = "#00000000";
const U8String kBarHot      = "#330A84FF";
const U8String kTextDark    = "#FF1D1D1F";
const U8String kTextBody    = "#FF3A3A3C";
const U8String kTextHint    = "#FF8E8E93";
const U8String kAccent      = "#FF0A84FF";
const U8String kAccentHot   = "#FF2D9BFF";
const U8String kAccentPush  = "#FF0071DE";
const U8String kDanger      = "#FFFF453A";

// Power button labels (U8String so they can be passed straight to SetText;
// _T() only works on string literals, not variables).
const U8String kPowerText[2]    = { "重启", "关机" };
const U8String kPowerConfirm[2] = { "确认重启?", "确认关机?" };

} // namespace

LauncherForm::LauncherForm()
{
}

LauncherForm::~LauncherForm()
{
    if (m_clockTimerId > 0) {
        ui::GlobalManager::Instance().Timer().RemoveTimer(m_clockTimerId);
        m_clockTimerId = 0;
    }
}

U8String LauncherForm::GetSkinFolder()
{
    return "";
}

U8String LauncherForm::GetSkinFile()
{
    // Pure code mode: no layout XML is loaded
    return "";
}

void LauncherForm::GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs)
{
    // Initial size; the greeter goes fullscreen in OnInitWindow anyway.
    attrs.m_bInitSizeDefined = true;
    attrs.m_szInitSize.cx = 1280;
    attrs.m_szInitSize.cy = 800;
    attrs.m_bShadowAttached = false;
    attrs.m_bShadowAttachedDefined = true;
    attrs.m_bIsLayeredWindow = true;
    attrs.m_bIsLayeredWindowDefined = true;
    // No caption (no title bar), no resize border: a bare fullscreen login screen.
    attrs.m_rcCaption = ui::UiRect(0, 0, 0, 0);
    attrs.m_bCaptionDefined = true;
    attrs.m_rcSizeBox = ui::UiRect(0, 0, 0, 0);
    attrs.m_bSizeBoxDefined = true;
    BaseClass::GetCreateWindowAttributes(attrs);
}

void LauncherForm::OnInitWindow()
{
    // The wlroots compositor owns every shadow and titlebar; the greeter
    // surface itself must stay borderless and shadowless.
    SetShadowAttached(false);
    BuildUi();

    BaseClass::OnInitWindow();

    // Fullscreen, macOS lock-screen style.
    EnterFullscreen();
    StartClock();

    // The username is pre-filled (last user); focus the password field.
    if (m_pPasswordEdit != nullptr) {
        m_pPasswordEdit->SetFocus();
    }
}

void LauncherForm::BuildUi()
{
    auto pRootOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pRoot = pRootOwner.get();
    /* Transparent root: the wlroots compositor paints the wallpaper, window
     * chrome and shadows. The login card / top bar / session pills are the
     * only pixels this client draws. */
    pRoot->SetBkColor(kTransparent);
    pRoot->SetBorderColor(kTransparent);
    pRoot->SetAttribute("border_size", "0");
    pRoot->SetAttribute("padding", "0,0,0,0");

    BuildTopBar(pRoot);
    BuildLoginCard(pRoot);
    BuildSessionBar(pRoot);

    AttachBoxOwned(std::move(pRootOwner));
}

void LauncherForm::BuildTopBar(ui::VBox* pRoot)
{
    // GDM-style status strip: the clock is centered on the screen, the power
    // actions sit on the right.
    //
    // The bar used to lay the clock out between two equal stretch spacers, which
    // centered it in the space left over *after* the power group - i.e. half the
    // power group's width left of the screen's centre line, which is what made
    // the clock text look off to the left. Hold the left side open by exactly
    // the power group's width instead and let the clock label stretch across the
    // middle band: its text is hcenter inside that band, so it lands on the
    // screen's centre line whatever the window width.
    const int kPowerButtonWidth = 72;
    const int kPowerButtonGap = 6;       // the button's right margin
    const int kPowerButtonVMargin = 4;   // top and bottom margin, for the height
    const int kPowerGroupWidth = 2 * (kPowerButtonWidth + kPowerButtonGap);

    auto pTopBarOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pTopBar = pTopBarOwner.get();
    pTopBar->SetAttribute("height", "34");
    pTopBar->SetAttribute("padding", "14,0,14,0");
    pTopBar->SetBkColor(kBarBg);
    pTopBar->SetBorderColor(kBarBorder);
    pTopBar->SetAttribute("bottom_border_size", "1");
    pRoot->AddOwnedItem(std::move(pTopBarOwner));

    auto pLeftSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pLeftSpacer = pLeftSpacerOwner.get();
    pLeftSpacer->SetAttribute("width", std::to_string(kPowerGroupWidth));
    pLeftSpacer->SetAttribute("mouse_enabled", "false");
    pTopBar->AddOwnedItem(std::move(pLeftSpacerOwner));

    // An HBox places a child by that child's own valign (the container's
    // child_valign is only consulted by the flow/tile layouts), and a Control
    // defaults to top, which left the clock's text hanging at the top of the
    // strip. Give the label the bar's full height, vcenter its text and also
    // centre it with valign, so it sits on the strip's middle line.
    auto m_pClockLabelOwner = std::make_unique<ui::Label>(this);
    m_pClockLabel = m_pClockLabelOwner.get();
    m_pClockLabel->SetAttribute("font", "system_14");
    m_pClockLabel->SetAttribute("text_color", kTextDark);
    m_pClockLabel->SetAttribute("text_align", "hcenter,vcenter");
    m_pClockLabel->SetAttribute("width", "stretch");
    m_pClockLabel->SetAttribute("height", "34");
    m_pClockLabel->SetAttribute("valign", "center");
    m_pClockLabel->SetText("--月--日 周- --:--");
    pTopBar->AddOwnedItem(std::move(m_pClockLabelOwner));

    for (int i = 0; i < 2; ++i) {
        auto pBtnOwner = std::make_unique<ui::Button>(this);
        ui::Button* pBtn = pBtnOwner.get();
        pBtn->SetText(kPowerText[i]);
        pBtn->SetAttribute("font", "system_14");
        pBtn->SetAttribute("text_color", kTextDark);
        // The label has to be centered inside the button on both axes; a Button
        // defaults to hcenter,vcenter already, but state it so the intent
        // survives a theme class that only sets one of them.
        pBtn->SetAttribute("text_align", "hcenter,vcenter");
        pBtn->SetAttribute("height", std::to_string(34 - 2 * kPowerButtonVMargin));
        pBtn->SetAttribute("width", std::to_string(kPowerButtonWidth));
        pBtn->SetAttribute("margin", "0," + std::to_string(kPowerButtonVMargin) + "," +
            std::to_string(kPowerButtonGap) + "," + std::to_string(kPowerButtonVMargin));
        pBtn->SetStateColor(ui::kControlStateNormal, kTransparent);
        pBtn->SetStateColor(ui::kControlStateHot, kBarHot);
        pBtn->SetStateColor(ui::kControlStatePushed, kDanger);
        pBtn->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(6, 6), false);
        pBtn->SetStateColorRound(ui::kControlStateHot, ui::UiSize(6, 6), false);
        pBtn->SetStateColorRound(ui::kControlStatePushed, ui::UiSize(6, 6), false);
        pBtn->SetAttribute("cursor_type", "hand");
        pBtn->AttachClick([this, i](const ui::EventArgs& /*args*/) {
            OnPowerClicked(i);   // i == 0 -> reboot, i == 1 -> shutdown
            return true;
        });
        pTopBar->AddOwnedItem(std::move(pBtnOwner));
        m_powerButtons[i] = pBtn;
    }
}

void LauncherForm::BuildLoginCard(ui::VBox* pRoot)
{
    // Vertical centering uses two 50%-stretch spacers (the valign/child_valign
    // centering proved unreliable); horizontal centering uses an HBox with
    // child_align="hcenter".
    auto pCenterOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pCenter = pCenterOwner.get();
    pCenter->SetAttribute("height", "stretch");
    pRoot->AddOwnedItem(std::move(pCenterOwner));

    auto pCenterTopSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pCenterTopSpacer = pCenterTopSpacerOwner.get();
    pCenterTopSpacer->SetAttribute("height", "46%");
    pCenterTopSpacer->SetAttribute("mouse_enabled", "false");
    pCenter->AddOwnedItem(std::move(pCenterTopSpacerOwner));

    auto pCardRowOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pCardRow = pCardRowOwner.get();
    pCardRow->SetAttribute("height", "500");
    pCardRow->SetAttribute("child_align", "hcenter");
    pCenter->AddOwnedItem(std::move(pCardRowOwner));

    auto pCardOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pCard = pCardOwner.get();
    pCard->SetAttribute("width", "400");
    pCard->SetAttribute("height", "500");
    pCard->SetAttribute("padding", "28,32,28,44");
    pCard->SetBkColor(kCardBg);
    pCard->SetBorderColor(kCardBorder);
    pCard->SetAttribute("border_size", "1");
    pCard->SetAttribute("border_round", "22,22");
    pCard->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(22, 22), false);
    pCardRow->AddOwnedItem(std::move(pCardOwner));

    auto pCenterBottomSpacerOwner = std::make_unique<ui::Control>(this);
    ui::Control* pCenterBottomSpacer = pCenterBottomSpacerOwner.get();
    pCenterBottomSpacer->SetAttribute("height", "54%");
    pCenterBottomSpacer->SetAttribute("mouse_enabled", "false");
    pCenter->AddOwnedItem(std::move(pCenterBottomSpacerOwner));

    // ---- Avatar (macOS user avatar circle with the first letter) ----
    // A VBox places a child by the child's own halign, and the value is
    // "center" - "hcenter" is the spelling the Box's child_align attribute uses
    // and is rejected by Control::SetAttribute, which left the avatar pinned to
    // the card's left edge.
    auto pAvatarOwner = std::make_unique<ui::VBox>(this);
    ui::VBox* pAvatar = pAvatarOwner.get();
    pAvatar->SetAttribute("width", "96");
    pAvatar->SetAttribute("height", "96");
    pAvatar->SetAttribute("halign", "center");
    pAvatar->SetAttribute("margin", "0,0,0,14");
    pAvatar->SetBkColor("#FF4C9FDB");
    pAvatar->SetBkColor2("#FF8E7CC3");
    pAvatar->SetBkColor2Direction("1");
    pAvatar->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(48, 48), false);
    pCard->AddOwnedItem(std::move(pAvatarOwner));

    auto m_pAvatarTextOwner = std::make_unique<ui::Label>(this);
    m_pAvatarText = m_pAvatarTextOwner.get();
    m_pAvatarText->SetText("S");
    m_pAvatarText->SetAttribute("font", "system_bold_38");
    m_pAvatarText->SetAttribute("text_color", "#FFFFFFFF");
    m_pAvatarText->SetAttribute("text_align", "hcenter,vcenter");
    m_pAvatarText->SetAttribute("width", "stretch");
    m_pAvatarText->SetAttribute("height", "stretch");
    m_pAvatarText->SetMouseEnabled(false);
    pAvatar->AddOwnedItem(std::move(m_pAvatarTextOwner));

    // GDM shows the selected account name above the password prompt.
    // A Label is auto-width (LabelImpl sizes it to its text), so text_align
    // "hcenter" has nothing to center inside: the VBox left-aligns the label
    // itself. stretch the label across the card so its text can be centered.
    auto m_pUserTitleOwner = std::make_unique<ui::Label>(this);
    m_pUserTitle = m_pUserTitleOwner.get();
    m_pUserTitle->SetText("shxu");
    m_pUserTitle->SetAttribute("font", "system_bold_24");
    m_pUserTitle->SetAttribute("text_color", kTextDark);
    m_pUserTitle->SetAttribute("text_align", "hcenter,vcenter");
    m_pUserTitle->SetAttribute("width", "stretch");
    m_pUserTitle->SetAttribute("height", "34");
    pCard->AddOwnedItem(std::move(m_pUserTitleOwner));

    auto pSubtitleOwner = std::make_unique<ui::Label>(this);
    ui::Label* pSubtitle = pSubtitleOwner.get();
    pSubtitle->SetText("输入密码以登录");
    pSubtitle->SetAttribute("font", "system_14");
    pSubtitle->SetAttribute("text_color", kTextHint);
    pSubtitle->SetAttribute("text_align", "hcenter,vcenter");
    pSubtitle->SetAttribute("width", "stretch");
    pSubtitle->SetAttribute("height", "24");
    pSubtitle->SetAttribute("margin", "0,0,0,18");
    pCard->AddOwnedItem(std::move(pSubtitleOwner));

    // ---- Username ----
    // Every text in the card is centered the same way, and every label has to be
    // stretch-width for that to show: an auto-width Label is exactly as wide as
    // its text, so TEXT_HCENTER inside it moves nothing and the VBox parks it at
    // the left edge. The two input fields keep left text on purpose - the caret
    // and the typed name/password start at the field's left edge, macOS style.
    auto pUserLabelOwner = std::make_unique<ui::Label>(this);
    ui::Label* pUserLabel = pUserLabelOwner.get();
    pUserLabel->SetText("用户名");
    pUserLabel->SetAttribute("font", "system_12");
    pUserLabel->SetAttribute("text_color", kTextHint);
    pUserLabel->SetAttribute("text_align", "hcenter,vcenter");
    pUserLabel->SetAttribute("width", "stretch");
    pUserLabel->SetAttribute("height", "20");
    pCard->AddOwnedItem(std::move(pUserLabelOwner));

    auto m_pUserEditOwner = std::make_unique<ui::RichEdit>(this);
    m_pUserEdit = m_pUserEditOwner.get();
    m_pUserEdit->SetAttribute("height", "44");
    m_pUserEdit->SetAttribute("width", "stretch");
    m_pUserEdit->SetAttribute("max_char", "64");
    m_pUserEdit->SetAttribute("font", "system_14");
    m_pUserEdit->SetAttribute("text_align", "left,vcenter");
    m_pUserEdit->SetPromptMode(true);
    m_pUserEdit->SetPromptText("输入用户名");
    m_pUserEdit->SetPromptTextColor(kTextHint);
    m_pUserEdit->SetTextColor(kTextDark);
    m_pUserEdit->SetBkColor(kInputBg);
    m_pUserEdit->SetBorderColor(kInputBorder);
    m_pUserEdit->SetFocusBorderColor(kAccent);
    m_pUserEdit->SetAttribute("border_size", "1");
    m_pUserEdit->SetAttribute("border_round", "12,12");
    m_pUserEdit->SetTextPadding(ui::UiPadding(14, 0, 14, 0), false);
    const char* user = getenv("USER");
    m_pUserEdit->SetText(user != nullptr && user[0] != '\0'
                             ? U8String(user) : U8String("shxu"));
    UpdateUserDisplay(m_pUserEdit->GetText());
    pCard->AddOwnedItem(std::move(m_pUserEditOwner));

    // The avatar and user name follow the typed username, macOS style.
    m_pUserEdit->AttachTextChanged([this](const ui::EventArgs& /*args*/) {
        if (m_pUserEdit != nullptr) {
            UpdateUserDisplay(m_pUserEdit->GetText());
        }
        return true;
    });

    // Enter in the username field moves focus to the password field.
    //
    // dui runs AttachEvent handlers *before* the control's own key handling, and
    // their return value gates it: false skips the RichEdit's handling entirely.
    // Returning false for every key therefore disabled the field's editing keys
    // (Backspace/Delete did nothing, the arrows did not move the caret). Only
    // the keys this handler actually consumes may return false.
    m_pUserEdit->AttachEvent(ui::kEventKeyDown, [this](const ui::EventArgs& args) {
        if (args.vkCode == ui::kVK_RETURN) {
            if (m_pPasswordEdit != nullptr) {
                m_pPasswordEdit->SetFocus();
            }
            return false;   // Enter is consumed: it only moves focus
        }
        return true;        // let the RichEdit handle its own editing keys
    }, 0);

    // ---- Password ----
    auto pPasswordLabelOwner = std::make_unique<ui::Label>(this);
    ui::Label* pPasswordLabel = pPasswordLabelOwner.get();
    pPasswordLabel->SetText("密码");
    pPasswordLabel->SetAttribute("font", "system_12");
    pPasswordLabel->SetAttribute("text_color", kTextHint);
    pPasswordLabel->SetAttribute("text_align", "hcenter,vcenter");
    pPasswordLabel->SetAttribute("width", "stretch");
    pPasswordLabel->SetAttribute("height", "20");
    pPasswordLabel->SetAttribute("margin", "14,0,0,0");
    pCard->AddOwnedItem(std::move(pPasswordLabelOwner));

    auto m_pPasswordEditOwner = std::make_unique<ui::RichEdit>(this);
    m_pPasswordEdit = m_pPasswordEditOwner.get();
    m_pPasswordEdit->SetAttribute("height", "44");
    m_pPasswordEdit->SetAttribute("width", "stretch");
    m_pPasswordEdit->SetAttribute("max_char", "64");
    m_pPasswordEdit->SetAttribute("font", "system_14");
    m_pPasswordEdit->SetAttribute("text_align", "left,vcenter");
    m_pPasswordEdit->SetPasswordMode(true);
    m_pPasswordEdit->SetPromptMode(true);
    m_pPasswordEdit->SetPromptText("输入密码");
    m_pPasswordEdit->SetPromptTextColor(kTextHint);
    m_pPasswordEdit->SetTextColor(kTextDark);
    m_pPasswordEdit->SetBkColor(kInputBg);
    m_pPasswordEdit->SetBorderColor(kInputBorder);
    m_pPasswordEdit->SetFocusBorderColor(kAccent);
    m_pPasswordEdit->SetAttribute("border_size", "1");
    m_pPasswordEdit->SetAttribute("border_round", "12,12");
    m_pPasswordEdit->SetTextPadding(ui::UiPadding(14, 0, 14, 0), false);
    pCard->AddOwnedItem(std::move(m_pPasswordEditOwner));

    // Enter in the password field logs in. Same handler contract as the username
    // field above: only the keys consumed here may return false, or the RichEdit
    // never sees Backspace and a typo cannot be corrected.
    m_pPasswordEdit->AttachEvent(ui::kEventKeyDown, [this](const ui::EventArgs& args) {
        if (args.vkCode == ui::kVK_RETURN) {
            OnLoginClicked();
            return false;   // Enter is consumed by the login attempt
        }
        return true;        // Backspace/Delete/arrows belong to the RichEdit
    }, 0);

    // ---- Status / selected session hint ----
    auto m_pStatusLabelOwner = std::make_unique<ui::Label>(this);
    m_pStatusLabel = m_pStatusLabelOwner.get();
    m_pStatusLabel->SetText("");
    m_pStatusLabel->SetAttribute("font", "system_12");
    m_pStatusLabel->SetAttribute("text_color", kTextHint);
    m_pStatusLabel->SetAttribute("text_align", "hcenter,vcenter");
    m_pStatusLabel->SetAttribute("width", "stretch");
    m_pStatusLabel->SetAttribute("height", "22");
    m_pStatusLabel->SetAttribute("margin", "10,0,0,0");
    pCard->AddOwnedItem(std::move(m_pStatusLabelOwner));

    // ---- Login button ----
    auto pLoginBtnOwner = std::make_unique<ui::Button>(this);
    ui::Button* pLoginBtn = pLoginBtnOwner.get();
    pLoginBtn->SetText("登录");
    pLoginBtn->SetAttribute("font", "system_bold_16");
    pLoginBtn->SetAttribute("text_color", "#FFFFFFFF");
    pLoginBtn->SetAttribute("height", "44");
    pLoginBtn->SetAttribute("width", "stretch");
    pLoginBtn->SetAttribute("margin", "14,0,0,0");
    pLoginBtn->SetStateColor(ui::kControlStateNormal, kAccent);
    pLoginBtn->SetStateColor(ui::kControlStateHot, kAccentHot);
    pLoginBtn->SetStateColor(ui::kControlStatePushed, kAccentPush);
    pLoginBtn->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(14, 14), false);
    pLoginBtn->SetStateColorRound(ui::kControlStateHot, ui::UiSize(14, 14), false);
    pLoginBtn->SetStateColorRound(ui::kControlStatePushed, ui::UiSize(14, 14), false);
    pLoginBtn->SetAttribute("cursor_type", "hand");
    pLoginBtn->AttachClick([this](const ui::EventArgs& /*args*/) {
        OnLoginClicked();
        return true;
    });
    pCard->AddOwnedItem(std::move(pLoginBtnOwner));

    auto pHintOwner = std::make_unique<ui::Label>(this);
    ui::Label* pHint = pHintOwner.get();
    pHint->SetText("请选择桌面会话后登录");
    pHint->SetAttribute("font", "system_12");
    pHint->SetAttribute("text_color", kTextHint);
    pHint->SetAttribute("text_align", "hcenter,vcenter");
    pHint->SetAttribute("width", "stretch");
    pHint->SetAttribute("height", "20");
    pHint->SetAttribute("margin", "10,0,0,0");
    pCard->AddOwnedItem(std::move(pHintOwner));
}

void LauncherForm::UpdateUserDisplay(const U8String& username)
{
    U8String name = username;
    if (name.empty()) {
        name = "User";
    }

    if (m_pUserTitle != nullptr) {
        m_pUserTitle->SetText(name);
    }
    if (m_pAvatarText != nullptr) {
        U8String::value_type upper = static_cast<U8String::value_type>(
            std::toupper(static_cast<unsigned char>(name[0])));
        m_pAvatarText->SetText(U8String(1, upper));
    }
}

void LauncherForm::BuildSessionBar(ui::VBox* pRoot)
{
    // GDM-style session selector (equivalent to the gear menu).
    auto pBottomBarOwner = std::make_unique<ui::HBox>(this);
    ui::HBox* pBottomBar = pBottomBarOwner.get();
    pBottomBar->SetAttribute("height", "44");
    pBottomBar->SetAttribute("child_align", "hcenter");
    pBottomBar->SetAttribute("margin", "0,0,0,12");
    pRoot->AddOwnedItem(std::move(pBottomBarOwner));

    for (int i = 0; i < kSessionCount; ++i) {
        auto pBtnOwner = std::make_unique<ui::Button>(this);
        ui::Button* pBtn = pBtnOwner.get();
        pBtn->SetText(kSessions[i].name);
        pBtn->SetAttribute("font", "system_bold_14");
        pBtn->SetAttribute("text_color", kTextBody);
        pBtn->SetAttribute("height", "36");
        pBtn->SetAttribute("width", "118");
        pBtn->SetAttribute("margin", "0,0,8,0");
        pBtn->SetStateColor(ui::kControlStateNormal, kTransparent);
        pBtn->SetStateColor(ui::kControlStateHot, "#220A84FF");
        pBtn->SetStateColor(ui::kControlStatePushed, "#330A84FF");
        pBtn->SetStateColorRound(ui::kControlStateNormal, ui::UiSize(10, 10), false);
        pBtn->SetStateColorRound(ui::kControlStateHot, ui::UiSize(10, 10), false);
        pBtn->SetStateColorRound(ui::kControlStatePushed, ui::UiSize(10, 10), false);
        pBtn->SetBorderColor(ui::kControlStateNormal, kCardBorder);
        pBtn->SetBorderColor(ui::kControlStateHot, kAccent);
        pBtn->SetAttribute("border_size", "1");
        pBtn->SetAttribute("cursor_type", "hand");
        pBtn->AttachClick([this, i](const ui::EventArgs& /*args*/) {
            ResetPowerConfirm();
            SelectSession(i);
            return true;
        });
        pBottomBar->AddOwnedItem(std::move(pBtnOwner));
        m_sessionButtons[i] = pBtn;
    }

    // Default selection: PolluxOS (the macOS-style compositor desktop).
    SelectSession(0);
}

void LauncherForm::SelectSession(int index)
{
    if (index < 0 || index >= kSessionCount) {
        return;
    }
    m_selectedSession = index;
    for (int i = 0; i < kSessionCount; ++i) {
        if (m_sessionButtons[i] == nullptr) {
            continue;
        }
        bool selected = (i == index);
        // Selected pill: white frosted fill + blue border + blue bold text.
        m_sessionButtons[i]->SetStateColor(ui::kControlStateNormal,
                                           selected ? "#F2FFFFFF" : kTransparent);
        m_sessionButtons[i]->SetBorderColor(ui::kControlStateNormal,
                                            selected ? kAccent : kCardBorder);
        m_sessionButtons[i]->SetAttribute("text_color",
                                          selected ? kAccent : kTextBody);
        m_sessionButtons[i]->SetAttribute("font",
                                          selected ? "system_bold_14" : "system_14");
    }
    if (m_pStatusLabel != nullptr) {
        m_pStatusLabel->SetText(kSessions[index].desc);
        m_pStatusLabel->SetAttribute("text_color", kTextHint);
    }
}

void LauncherForm::OnLoginClicked()
{
    ResetPowerConfirm();

    U8String username = m_pUserEdit != nullptr ? m_pUserEdit->GetText() : "";
    if (username.empty()) {
        if (m_pStatusLabel != nullptr) {
            m_pStatusLabel->SetText("请输入用户名");
            m_pStatusLabel->SetAttribute("text_color", kDanger);
        }
        return;
    }

    U8String password = m_pPasswordEdit != nullptr ? m_pPasswordEdit->GetText() : "";
    if (!AuthenticateUser(username, password)) {
        if (m_pStatusLabel != nullptr) {
            m_pStatusLabel->SetText("用户名或密码错误");
            m_pStatusLabel->SetAttribute("text_color", kDanger);
        }
        if (m_pPasswordEdit != nullptr) {
            m_pPasswordEdit->SetText("");
            m_pPasswordEdit->SetFocus();
        }
        return;
    }

    // Simulated login: no PAM. A non-empty username starts the selected session.
    printf("[launcher] login authenticated (username=%zu chars), session %d (%s)\n",
           username.size(), m_selectedSession, kSessions[m_selectedSession].cmd);
    fflush(stdout);

    LaunchSession();
}

#if defined(__FreeBSD__)
namespace {
struct PamConversationData {
    const char* password;
};

int PamConversation(int count, const struct pam_message** messages,
                   struct pam_response** responses, void* data)
{
    if (count <= 0 || messages == nullptr || responses == nullptr || data == nullptr) {
        return PAM_CONV_ERR;
    }
    auto* context = static_cast<PamConversationData*>(data);
    *responses = static_cast<struct pam_response*>(calloc(
        static_cast<size_t>(count), sizeof(struct pam_response)));
    if (*responses == nullptr) {
        return PAM_BUF_ERR;
    }
    for (int i = 0; i < count; ++i) {
        if (messages[i] == nullptr) {
            free(*responses);
            *responses = nullptr;
            return PAM_CONV_ERR;
        }
        if (messages[i]->msg_style == PAM_PROMPT_ECHO_OFF) {
            (*responses)[i].resp = strdup(context->password);
        } else if (messages[i]->msg_style == PAM_TEXT_INFO ||
                   messages[i]->msg_style == PAM_ERROR_MSG) {
            (*responses)[i].resp = strdup("");
        } else {
            free(*responses);
            *responses = nullptr;
            return PAM_CONV_ERR;
        }
        if ((*responses)[i].resp == nullptr) {
            for (int j = 0; j <= i; ++j) free((*responses)[j].resp);
            free(*responses);
            *responses = nullptr;
            return PAM_BUF_ERR;
        }
    }
    return PAM_SUCCESS;
}
} // namespace
#endif

bool LauncherForm::AuthenticateUser(const U8String& username, const U8String& password)
{
#if defined(__FreeBSD__)
    // This greeter is started as the auto-login account, so it cannot safely
    // switch to an arbitrary account. Authenticate and launch only that user.
    struct passwd* current = getpwuid(getuid());
    if (current == nullptr || current->pw_name == nullptr ||
        username != U8String(current->pw_name) || password.empty()) {
        return false;
    }

    PamConversationData conversation{password.c_str()};
    struct pam_conv pamConversation = { PamConversation, &conversation };
    pam_handle_t* pam = nullptr;
    int result = pam_start("login", current->pw_name, &pamConversation, &pam);
    if (result == PAM_SUCCESS) {
        result = pam_authenticate(pam, 0);
    }
    if (result == PAM_SUCCESS) {
        result = pam_acct_mgmt(pam, 0);
    }
    if (pam != nullptr) {
        pam_end(pam, result);
    }
    return result == PAM_SUCCESS;
#else
    (void)username;
    (void)password;
    return false;
#endif
}

void LauncherForm::OnPowerClicked(int action)
{
    // Two-click confirmation: first click arms, second click (within 5s) executes.
    if (m_pendingPower == action && std::time(nullptr) - m_pendingPowerAt <= 5) {
        ExecutePower(action);
        return;
    }

    m_pendingPower = action;
    m_pendingPowerAt = std::time(nullptr);
    m_powerButtons[action]->SetText(kPowerConfirm[action]);
    m_powerButtons[action]->SetStateColor(ui::kControlStateNormal, kDanger);
    m_powerButtons[action]->SetAttribute("text_color", "#FFFFFFFF");
    // Re-arm the other button to its normal text/color.
    int other = 1 - action;
    m_powerButtons[other]->SetText(kPowerText[other]);
    m_powerButtons[other]->SetStateColor(ui::kControlStateNormal, kTransparent);
    m_powerButtons[other]->SetAttribute("text_color", kTextDark);
}

void LauncherForm::ExecutePower(int action)
{
    // /sbin/shutdown is setuid-root; on FreeBSD real execution requires the
    // operator group (or equivalent sudo rights). fork/exec so the greeter is
    // never blocked; failures are logged and the greeter stays alive.
    const char* arg = (action == 0) ? "-r" : "-p";
    printf("[launcher] power action: /sbin/shutdown %s now\n", arg);
    fflush(stdout);

    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        execl("/sbin/shutdown", "shutdown", arg, "now", (char*)nullptr);
        perror("[launcher] /sbin/shutdown");
        _exit(127);
    }
}

void LauncherForm::ResetPowerConfirm()
{
    if (m_pendingPower < 0) {
        return;
    }
    for (int i = 0; i < 2; ++i) {
        m_powerButtons[i]->SetText(kPowerText[i]);
        m_powerButtons[i]->SetStateColor(ui::kControlStateNormal, kTransparent);
        m_powerButtons[i]->SetAttribute("text_color", kTextDark);
    }
    m_pendingPower = -1;
}

void LauncherForm::LaunchSession()
{
    int index = m_selectedSession;
    if (index < 0 || index >= kSessionCount) {
        return;
    }

    // Build the command line. The PolluxOS session hands the desktop client to
    // the greeter's compositor; the X11 fallback goes through session-switch,
    // which first exits the greeter compositor (releasing the seat/tty) and
    // then starts the real session with its own X server.
    std::string cmd;
    if (index == 0) {
        // Keep the greeter compositor alive and hand it the desktop client --
        // which is the contract polluxdesk-compositor-greeter implements: it
        // watches for `polluxdesk` to appear and adopts it, so login and logout
        // never tear DRM down and re-modeset.
        //
        // Do not run polluxdesk-compositor-desktop here: that script starts a
        // second compositor, but the greeter still owns the DRM seat, so the new
        // one dies with seatd's "seat is VT-bound and has an active client" /
        // "Device busy".  The session then fails, wait-session restarts the
        // greeter, and login bounces straight back to the login screen.
        cmd = PolluxResolveBinary("polluxdesk");
    }
    else {
        // Xfce (X11): start the X server + Xfce inside a session D-Bus.
        cmd = FindSessionScript("session-switch") + " " +
              FindSessionScript("xfce-desktop");
    }

    char argv[16][256];
    char* argvPtr[17];
    SplitCommandLine(cmd.c_str(), argv, argvPtr);

    printf("[launcher] launching session %d: %s\n", index, cmd.c_str());
    fflush(stdout);

    pid_t pid = fork();
    if (pid < 0) {
        perror("[launcher] fork");
        m_pStatusLabel->SetText("启动会话失败，请重试");
        return;
    }
    if (pid == 0) {
        // Child: detach from the greeter's process group, then start the session
        setsid();
        execvp(argvPtr[0], argvPtr);
        perror("[launcher] execvp");
        _exit(127);
    }
    // Parent: wait for the compositor's desktop paint marker, then close. The
    // login page does not change at all while the session paints out of the
    // picture; the compositor swaps the settled desktop in within one commit (a
    // hard cut, no brightness change). Closing earlier exposed the session's own
    // startup frames -- the flash on login. The marker also waits for the
    // shell's startup animations to finish, so the cap is several seconds: a
    // session that never reports ready is what it is a backstop for.
    if (index == 0) {
        // 10 ms polling: the compositor writes the marker as soon as the desktop
        // has painted and settled, and the login page stays up until this window
        // closes, so a coarse poll is extra pause after Return.
        for (int i = 0; i < 300 && !DesktopReadyMarkerSeen(); ++i) {
            usleep(10 * 1000);
        }
    }
    CloseWnd(ui::kWindowCloseNormal);
}

void LauncherForm::StartClock()
{
    UpdateClock();
    m_clockTimerId = ui::GlobalManager::Instance().Timer().AddTimer(GetWeakFlag(), [this]() {
        UpdateClock();
    }, 1000);
}

void LauncherForm::UpdateClock()
{
    if (m_pClockLabel == nullptr) {
        return;
    }
    std::time_t now = std::time(nullptr);
    std::tm tm_now;
    localtime_r(&now, &tm_now);

    const char* weekdays[] = { "周日", "周一", "周二", "周三", "周四", "周五", "周六" };
    char timeBuf[96];
    std::snprintf(timeBuf, sizeof(timeBuf), "%02d月%02d日 %s %02d:%02d",
                  tm_now.tm_mon + 1, tm_now.tm_mday,
                  weekdays[tm_now.tm_wday],
                  tm_now.tm_hour, tm_now.tm_min);

    if (m_pClockLabel->GetText() != U8String(timeBuf)) {
        m_pClockLabel->SetText(U8String(timeBuf));
    }
}
