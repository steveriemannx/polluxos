#include "SpaceForm.h"
#include "PolluxTheme.h"
#include "PolluxPaths.h"
#include "dui/Utils/AppEntry.h"

#include <string>
#include <memory>

/** App: FrameworkThread subclass that serves as the DUI_APP_ENTRY_ARGS
 *  target.  Launches the PolluxOS file scanner (a regular floating app window
 *  on the wlroots compositor; the compositor draws its titlebar and traffic
 *  lights).
 */
class App : public ui::FrameworkThread
{
public:
    App() : FrameworkThread("App", ui::kThreadUI) {}

    /** The entry macro builds the process entry point around one instance. */
    static App& Instance()
    {
        static App instance;
        return instance;
    }

    /** argv[1], when present, is the folder to scan first. */
    int Run(int argc, char** argv)
    {
        if (argc > 1 && argv[1] != nullptr && argv[1][0] != '\0') {
            m_startPath = U8String(argv[1]);
        }
        RunMessageLoop();
        return 0;
    }

private:
    virtual void OnInit() override
    {
        PolluxEnsureBindirEnv();
        // All resources (global.xml, images, fonts, language files) are
        // embedded in the executable; no resource directory is needed.
        ui::GlobalManager::Instance().Startup(
            PolluxResParam());

        auto window = std::make_unique<SpaceForm>();
        window->SetStartPath(m_startPath);
        window->CreateWnd(nullptr, ui::WindowCreateParam("文件扫描", true));
        // Clicking the compositor's red traffic light sends an xdg close:
        // without this the window is destroyed but the process lingers
        // invisibly.
        window->PostQuitMsgWhenClosed(true);
        window->ShowWindow(ui::kSW_SHOW_NORMAL);
        window.release();
    }

    virtual void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }

    U8String m_startPath;
};

DUI_APP_ENTRY_ARGS(App)
