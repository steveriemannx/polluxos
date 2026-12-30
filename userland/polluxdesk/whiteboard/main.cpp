#include "WhiteboardForm.h"
#include "PolluxTheme.h"
#include "dui/Utils/AppEntry.h"

#include <string>

/** App: FrameworkThread subclass that serves as the DUI_APP_ENTRY_ARGS
 *  target.  Launches the PolluxOS whiteboard (a regular floating window on the
 *  wlroots compositor; the compositor draws its titlebar and traffic lights).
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

    /** argv[1], when present, is the board file to open instead of the
     *  per-user autosave (used for testing and for desktop entries that open
     *  a particular whiteboard file). */
    int Run(int argc, char** argv)
    {
        if (argc > 1 && argv[1] != nullptr && argv[1][0] != '\0') {
            m_startPath = argv[1];
        }
        RunMessageLoop();
        return 0;
    }

private:
    virtual void OnInit() override
    {
        // All resources (global.xml, images, fonts, language files) are
        // embedded in the executable; no resource directory is needed.
        ui::GlobalManager::Instance().Startup(
            PolluxResParam());

        WhiteboardForm* window = new WhiteboardForm();
        if (!m_startPath.empty()) {
            window->SetDocumentPath(m_startPath);
        }
        window->CreateWnd(nullptr, ui::WindowCreateParam("白板", true));
        // Clicking the compositor's red traffic light sends an xdg close:
        // without this the window is destroyed but the process lingers
        // invisibly.
        window->PostQuitMsgWhenClosed(true);
        window->ShowWindow(ui::kSW_SHOW_NORMAL);
    }

    virtual void OnCleanup() override
    {
        ui::GlobalManager::Instance().Shutdown();
    }

    std::string m_startPath;
};

DUI_APP_ENTRY_ARGS(App)
