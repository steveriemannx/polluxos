#ifndef POLLUXDESK_LAUNCHER_FORM_H_
#define POLLUXDESK_LAUNCHER_FORM_H_

// dui
#include "dui/dui.h"

#include <ctime>

/** PolluxOS fullscreen login screen / greeter (pure code mode, no layout XML,
 *  Wayland/wlroots).
 *
 *  The layout mirrors a GDM login screen:
 *    - fullscreen, borderless window (no caption / shadow; the compositor
 *      owns all window chrome)
 *    - compositor wallpaper behind the transparent dui surface
 *    - light top bar with centered clock and power buttons on the right
 *    - centered light login card: avatar, username, password, login button
 *    - bottom session chooser (PolluxOS / Xfce), like the GDM gear menu
 *
 *  Login authenticates through FreeBSD PAM, then starts the selected session
 *  via fork/exec. Power buttons execute the real
 *  /sbin/shutdown command after a two-click confirmation.
 */
class LauncherForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    LauncherForm();
    virtual ~LauncherForm() override;

    /** Select the i-th session (updates the button highlight), no launch. */
    void SelectSession(int index);

    /** Launch the currently selected session (fork/exec), then close the window. */
    void LaunchSession();

    /** Resource-related interfaces: pure code mode, no layout XML is loaded. */
    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;

    /** Window creation attributes (fullscreen, no caption, no shadow). */
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;

    /** Called after the window is created, for subclasses to do some initialization work */
    virtual void OnInitWindow() override;

private:
    void BuildUi();
    void BuildTopBar(ui::VBox* pRoot);
    void BuildLoginCard(ui::VBox* pRoot);
    void BuildSessionBar(ui::VBox* pRoot);

    void StartClock();
    void UpdateClock();

    void OnLoginClicked();
    bool AuthenticateUser(const U8String& username, const U8String& password);
    void OnPowerClicked(int action);   // 0 = reboot, 1 = shutdown
    void ExecutePower(int action);
    void ResetPowerConfirm();
    void UpdateUserDisplay(const U8String& username);

    int m_selectedSession = 0;         // 0 = PolluxOS, 1 = Xfce
    ui::RichEdit* m_pUserEdit = nullptr;
    ui::RichEdit* m_pPasswordEdit = nullptr;
    ui::Label*    m_pStatusLabel = nullptr;
    ui::Label*    m_pClockLabel = nullptr;
    ui::Label*    m_pAvatarText = nullptr;
    ui::Label*    m_pUserTitle = nullptr;
    ui::Button*   m_sessionButtons[2] = { nullptr, nullptr };
    ui::Button*   m_powerButtons[2] = { nullptr, nullptr };
    int           m_pendingPower = -1; // -1 = none, 0 = reboot, 1 = shutdown
    std::time_t   m_pendingPowerAt = 0;
    size_t        m_clockTimerId = 0;
};

#endif // POLLUXDESK_LAUNCHER_FORM_H_
