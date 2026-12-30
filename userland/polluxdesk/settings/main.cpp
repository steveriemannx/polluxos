#include "SettingsForm.h"
#include "PolluxI18n.h"
#include "PolluxTheme.h"
#include "PolluxPaths.h"
#include "dui/Utils/AppEntry.h"

#include <string>
#include <memory>

class App : public ui::FrameworkThread
{
public:
    App() : FrameworkThread("App", ui::kThreadUI) {}

    static App& Instance()
    {
        static App instance;
        return instance;
    }

    /** argv[1], when present, names the section to open: "time" is what the
     *  shell's clock popover passes, so the calendar panel can lead straight
     *  to the Date & Time settings, and "keyboard" is what the input-source
     *  menu passes. */
    int Run(int argc, char** argv)
    {
        if (argc > 1 && argv[1] != nullptr && argv[1][0] != '\0') {
            m_section = argv[1];
        }
        RunMessageLoop();
        return 0;
    }

private:
    void OnInit() override
    {
        PolluxEnsureBindirEnv();
        ui::GlobalManager::Instance().Startup(
            PolluxResParam());
        // The language is read before the first control is created: every
        // string is translated at build time.
        pollux::ApplyLanguage();
        auto window = std::make_unique<SettingsForm>(m_section);
        window->CreateWnd(nullptr,
                          ui::WindowCreateParam(pollux::T("系统设置"), true));
        window->PostQuitMsgWhenClosed(true);
        window->ShowWindow(ui::kSW_SHOW_NORMAL);
        window.release();
    }
    void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }

    std::string m_section;
};

DUI_APP_ENTRY_ARGS(App)
