#include "LaunchPadForm.h"
#include "PolluxTheme.h"
#include "PolluxPaths.h"
#include "dui/Utils/AppEntry.h"
#include <memory>

class App : public ui::FrameworkThread
{
public:
    App() : FrameworkThread("App", ui::kThreadUI) {}
    void Run() { RunMessageLoop(); }

private:
    void OnInit() override
    {
        PolluxEnsureBindirEnv();
        ui::GlobalManager::Instance().Startup(
            PolluxResParam());
        auto window = std::make_unique<LaunchPadForm>();
        window->CreateWnd(nullptr,
            ui::WindowCreateParam("PolluxOS Launchpad", true));
        window->PostQuitMsgWhenClosed(true);
        window->SetLaunchHandler(nullptr);
        window->RefreshAndShow();
        window.release();
    }

    void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }
};

DUI_APP_ENTRY(App)
