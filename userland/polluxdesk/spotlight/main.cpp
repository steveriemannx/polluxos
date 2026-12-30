#include "SpotlightForm.h"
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
        auto window = std::make_unique<SpotlightForm>();
        window->CreateWnd(nullptr,
            ui::WindowCreateParam("PolluxOS Spotlight", true));
        window->PostQuitMsgWhenClosed(true);
        // CreateWnd only builds the surface and role; without this the client
        // never attaches a buffer, so the compositor never sees a map event and
        // Alt+Space appears to do nothing.
        window->ShowWindow(ui::kSW_SHOW_NORMAL);
        window.release();
    }

    void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }
};

DUI_APP_ENTRY(App)
