#include "LauncherForm.h"
#include "PolluxTheme.h"
#include "PolluxPaths.h"
#include "dui/Utils/AppEntry.h"

#include <cstring>
#include <cstdlib>
#include <memory>

/** App: FrameworkThread subclass that serves as the DUI_APP_ENTRY_ARGS target.
 *  Usage: polluxdesk_launcher [--launch <session-index>]
 *  --launch N auto-starts the N-th session right after the window is shown
 *  (test hook for the fork/exec launch chain).
 */
class App : public ui::FrameworkThread
{
public:
    App() : FrameworkThread("App", ui::kThreadUI) {}

    static App& Instance()
    {
        static App s_app;
        return s_app;
    }

    int Run(int argc, char** argv)
    {
        m_autoLaunchIndex = -1;
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::strcmp(argv[i], "--launch") == 0) {
                m_autoLaunchIndex = std::atoi(argv[i + 1]);
            }
        }
        RunMessageLoop();
        return 0;
    }

private:
    virtual void OnInit() override
    {
        // All resources (global.xml, images, fonts, language files) are embedded
        // in the executable and accessed directly from memory; no resource
        // directory is needed at runtime.
        PolluxEnsureBindirEnv();
        ui::GlobalManager::Instance().Startup(PolluxResParam());

        auto window = std::make_unique<LauncherForm>();
        // The title is how the compositor recognises the login screen: this
        // exact string is what makes it borderless and full-screen, and what
        // keeps it out of the window list. It has to match
        // toplevel_is_login_shell() in polluxdesk_compositor.c.
        window->CreateWnd(nullptr, ui::WindowCreateParam("PolluxOS", true));
        window->PostQuitMsgWhenClosed(true);
        window->ShowWindow(ui::kSW_SHOW_NORMAL);

        // Test hook: --launch N selects the N-th session and attempts login
        // right after the window is shown (end-to-end fork/exec + quit chain).
        if (m_autoLaunchIndex >= 0) {
            window->SelectSession(m_autoLaunchIndex);
            window->LaunchSession();
        }
        window.release();
    }

    virtual void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }

    int m_autoLaunchIndex = -1;
};

DUI_APP_ENTRY_ARGS(App)
