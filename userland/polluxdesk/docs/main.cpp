#include "DocsForm.h"
#include "PolluxTheme.h"
#include "PolluxPaths.h"
#include "dui/Utils/AppEntry.h"

#include <string>
#include <memory>

/** App: FrameworkThread subclass that serves as the DUI_APP_ENTRY_ARGS
 *  target.  Launches "PolluxOS 说明", the desktop's document browser (a regular
 *  floating window on the wlroots compositor; the compositor draws its title
 *  bar and traffic lights).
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

    /** argv[1], when present, is the document to open first.  The Help menu
     *  passes the README; without it the window opens the same page. */
    int Run(int argc, char** argv)
    {
        if (argc > 1 && argv[1] != nullptr && argv[1][0] != '\0') {
            m_startDocument = argv[1];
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

        auto window = std::make_unique<DocsForm>();
        window->SetStartDocument(m_startDocument);
        window->CreateWnd(nullptr, ui::WindowCreateParam("PolluxOS 说明", true));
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

    std::string m_startDocument;
};

DUI_APP_ENTRY_ARGS(App)
