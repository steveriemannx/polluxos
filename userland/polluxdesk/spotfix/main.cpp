#include "SpotFixForm.h"
#include "PolluxI18n.h"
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
        ui::GlobalManager::Instance().Startup(PolluxResParam());
        pollux::ApplyLanguage();
        auto window = std::make_unique<SpotFixForm>();
        window->CreateWnd(nullptr,
            ui::WindowCreateParam(pollux::T("亮点修复"), true));
        window->PostQuitMsgWhenClosed(true);
        window->ShowWindow(ui::kSW_SHOW_NORMAL);
        window.release();
    }

    void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }
};

DUI_APP_ENTRY(App)
