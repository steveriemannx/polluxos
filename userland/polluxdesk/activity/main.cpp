#include "ActivityForm.h"
#include "PolluxTheme.h"
#include "PolluxPaths.h"
#include "dui/Utils/AppEntry.h"
#include <memory>

/** App: FrameworkThread subclass that serves as the DUI_APP_ENTRY target.
 *  Launches the PolluxOS activity monitor (a regular floating app window on
 *  the wlroots compositor; the compositor draws its titlebar and traffic
 *  lights).
 */
class App : public ui::FrameworkThread
{
public:
    App() : FrameworkThread("App", ui::kThreadUI) {}

    void Run() { RunMessageLoop(); }

private:
    virtual void OnInit() override
    {
        PolluxEnsureBindirEnv();
        // All resources (global.xml, images, fonts, language files) are
        // embedded in the executable; no resource directory is needed.
        ui::GlobalManager::Instance().Startup(
            PolluxResParam());

        auto window = std::make_unique<ActivityForm>();
        window->CreateWnd(nullptr, ui::WindowCreateParam("活动监视器", true));
        // Clicking the compositor's red traffic light sends an xdg close:
        // without this the window is destroyed but the process lingers
        // invisibly (the "traffic lights do not work" symptom).
        window->PostQuitMsgWhenClosed(true);
        window->ShowWindow(ui::kSW_SHOW_NORMAL);
        window.release();
    }

    virtual void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }
};

DUI_APP_ENTRY(App)
