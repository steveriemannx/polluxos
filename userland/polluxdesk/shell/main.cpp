#include "dui/dui.h"
#include "PolluxTheme.h"
#include "PolluxOSForm.h"
#include "PolluxI18n.h"
#include "PolluxSessionEnv.h"
#include "PolluxPaths.h"
#include "dui/Utils/AppEntry.h"
#include <memory>

/** App: FrameworkThread subclass that serves as the DUI_APP_ENTRY target.
 *  Launches the PolluxOS desktop shell (fullscreen dui window on the wlroots compositor).
 */
class App : public ui::FrameworkThread
{
public:
    App() : FrameworkThread("App", ui::kThreadUI) {}

    void Run() { RunMessageLoop(); }

private:
    virtual void OnInit() override
    {
        // Before any application is launched: the login client scrubs the
        // environment it inherited, which left terminals with sh(1)'s bare
        // "$ " prompt.  Restore the shell and rc file a login session gets.
        ApplyLoginSessionEnvironment();
        PolluxEnsureBindirEnv();
        // All resources (global.xml, images, fonts, language files) are embedded in
        // the executable and accessed directly from memory; no resource directory
        // is needed at runtime.
        ui::GlobalManager::Instance().Startup(
            PolluxResParam());
        // The shell is built from its saved language preference, so a change
        // made in System Settings survives a restart.
        pollux::ApplyLanguage();

        auto window = std::make_unique<PolluxOSForm>();
        window->CreateWnd(nullptr, ui::WindowCreateParam("PolluxOS Desktop", true));
        window->PostQuitMsgWhenClosed(true);
        window->ShowWindow(ui::kSW_SHOW_NORMAL);

        auto dock = std::make_unique<PolluxOSForm>(true, window.get());
        dock->CreateWnd(nullptr, ui::WindowCreateParam("PolluxOS Dock", true));
        dock->PostQuitMsgWhenClosed(false);

        auto menuBar = std::make_unique<PolluxOSForm>(false, window.get(), true);
        menuBar->CreateWnd(nullptr, ui::WindowCreateParam("PolluxOS MenuBar", true));
        menuBar->PostQuitMsgWhenClosed(false);

        // Both overlays are fully built before either becomes visible.
        // ShowWindow() is otherwise called immediately after each CreateWnd(),
        // so the dock's first frame can reach the compositor while the menu
        // bar is still building.  Deferring both ShowWindow() calls removes
        // that visible gap.
        dock->ShowWindow(ui::kSW_SHOW_NORMAL);
        menuBar->ShowWindow(ui::kSW_SHOW_NORMAL);
        window.release();
        dock.release();
        menuBar.release();
    }

    virtual void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }
};

DUI_APP_ENTRY(App)
