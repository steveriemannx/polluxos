#include "DisksForm.h"
#include "PolluxTheme.h"
#include "dui/Utils/AppEntry.h"

#include <string>

/** App: FrameworkThread subclass that serves as the DUI_APP_ENTRY_ARGS
 *  target.  Launches the PolluxOS disk manager (a regular floating app window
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

    /** argv[1], when present, either names the disk to select first ("da0")
     *  or, when it starts with '/', opens the file-space view on that
     *  directory. */
    int Run(int argc, char** argv)
    {
        if (argc > 1 && argv[1] != nullptr && argv[1][0] != '\0') {
            if (argv[1][0] == '/') {
                m_startPath = U8String(argv[1]);
            } else {
                m_startDisk = U8String(argv[1]);
            }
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

        DisksForm* window = new DisksForm();
        window->SetStartDisk(m_startDisk);
        window->SetStartPath(m_startPath);
        window->CreateWnd(nullptr, ui::WindowCreateParam("磁盘管理器", true));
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

    U8String m_startDisk;
    U8String m_startPath;
};

DUI_APP_ENTRY_ARGS(App)
