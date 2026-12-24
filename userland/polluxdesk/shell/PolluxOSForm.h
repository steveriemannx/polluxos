#ifndef EXAMPLES_POLLUXDESK_POLLUXDESK_FORM_H_
#define EXAMPLES_POLLUXDESK_POLLUXDESK_FORM_H_

// dui
#include "dui/dui.h"

#include "PolluxI18n.h"
#include "PolluxSettings.h"

#include <chrono>
#include <functional>
#include <set>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class LaunchPadForm;

/** The mark drawn inside the battery: bolt = charging, plug = on mains but
 *  not charging (the macOS distinction). */
enum class BatteryGlyphMark
{
    None,
    Bolt,
    Plug,
};

/** PolluxOS desktop shell (pure code mode, no layout XML, Wayland/wlroots).
 *
 *  A wlroots-based desktop environment styled after macOS Big Sur / Sonoma
 *  (light appearance):
 *    - Big Sur style light gradient wallpaper (drawn by the wlroots
 *      compositor, not by this client)
 *    - translucent macOS-style top menu bar with app/menu dropdowns and clock
 *    - centered translucent icon-only dock with colored app tiles
 *
 *  Window chrome is deliberately absent from this client: the compositor
 *  owns every app window titlebar, traffic light and drop shadow.
 *  The shell is a fullscreen borderless window pinned behind apps and is
 *  launched by the wlroots compositor via the
 *  polluxdesk-compositor-desktop session script.
 */
class PolluxOSForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    explicit PolluxOSForm(bool dockOverlay = false,
                          PolluxOSForm* desktopOwner = nullptr,
                          bool menuOverlay = false);
    virtual ~PolluxOSForm() override;

    /** Resource-related interfaces: pure code mode, no layout XML is loaded. */
    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;

    /** Window creation attributes (fullscreen, no caption, no shadow). */
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;

    /** Called after the window is created, for subclasses to do some initialization work */
    virtual void OnInitWindow() override;

    /** Publishes the dock area on the first paint: the compositor draws the dock's
     *  frosted plate from that title, and the login transition waits for it, so
     *  waiting for the first 250 ms clock tick left the icons on bare wallpaper. */
    virtual LRESULT OnPaintMsg(const ui::UiRect& rcPaint, const ui::NativeMsg& nativeMsg,
                               bool& bHandled) override;

    /** Drops the dock's hover name when the pointer leaves the dock's surface;
     *  the window is full-screen, so dui's own leave test never fires for it. */
    virtual LRESULT OnMouseLeaveMsg(const ui::NativeMsg& nativeMsg,
                                    bool& bHandled) override;

    /** A single native menu entry. `cmd == nullptr` + enabled == false means a
     *  disabled item; `separator` renders a hairline divider. */
    struct MenuItem
    {
        const char* text;
        const char* cmd;      // shell command; nullptr for disabled entries
        bool        separator;
        bool        enabled;
    };

private:
    void BuildUi();

    /** Tear the control tree down and build it again so layout is recomputed
     *  from scratch. Only ever called from the clock timer: AttachBox
     *  deletes the previous tree synchronously, which would be a
     *  use-after-free inside an event handler. */
    void RebuildUi();

    /** Fill the drawing palette from m_settings. Runs before every build, so
     *  the tree is built with the colours it should be seen in. */
    void ApplyAppearance();

    /** Watch the settings file and rebuild when it changes. Polled on the
     *  clock timer like the window state: no signal, no protocol, and editing
     *  the file by hand works exactly the same way. */
    void PollSettings();
    void BuildMenuBar(ui::VBox* pRoot);
    void BuildDesktopArea(ui::VBox* pRoot);
    void BuildDock(ui::VBox* pRoot);
    void SetCompositorMenuOpen(bool open, int menuHeight = 0);
    void UpdateDockHitArea();
    void SetDockCompositorTitle();
    void RequestRestoreWindow(unsigned long id);

    void StartClock();
    void UpdateClock();

    /** Read the battery level and write it beside the battery glyph. Taken
     *  once while the menu bar is built and refreshed by the clock timer: the
     *  reading shells out to sysctl, so it must not run on every clock tick. */
    void UpdateBatteryLabel();

    /** Keep the menu-bar battery glyph in step with the charge level and the
     *  charger: its fill follows the percentage, with a bolt while charging
     *  and a plug while connected but not charging.  The percentage is
     *  resampled once a minute
     *  (Apple's AppleSmartBattery publishes user-visible changes on the same
     *  cadence), while devd's ACAD/CMBAT events trigger an immediate sample.
     *  The SSAM-backed hw.acpi sysctls can take ~100 ms, so the reading runs
     *  on a worker thread and the clock timer collects its result. */
    void PollBatteryGlyph();
    void ApplyBatteryGlyph();
    /** Start the short "just plugged in, show the bolt now" window. */
    void StartBatteryGlyphAssumption();
    /** End the short "just plugged in, assume it will charge" window and
     *  re-read the BST state: charging keeps the bolt, otherwise the plug. */
    void ExpireBatteryGlyphAssumption();

    /** Apply the configured low/critical battery policy after a fresh
     *  reading: warn once, then give the user half a minute before the
     *  fixed critical action (sleep). `m_batteryCriticalTicks` counts the
     *  250 ms clock ticks until that action fires. */
    void UpdateBatteryPolicy();
    void PerformBatteryAction();
    void ResetBatteryPolicy();

    /** Ask pollux-powerd for the CPU-frequency/brightness half of Low Power
     *  Mode.  The compositor and the dock bounce follow the same setting
     *  independently, so a missing service still leaves those working. */
    void ApplyLowPowerMode(bool enabled);

    /** Re-read the Wi-Fi link and, when it disagrees with the glyph already
     *  drawn, swap in the slashed or the ordinary one. The menu bar is the
     *  only window with that glyph; elsewhere this is a no-op. */
    void UpdateWifiGlyph();

    /** Swap the menu-bar speaker for its crossed-out variant when the mixer
     *  is muted. The popover and the icon therefore never disagree. */
    void UpdateVolumeGlyph();

    /** One window as reported by the compositor's state file. */
    struct WindowInfo
    {
        unsigned long id = 0;
        std::string   appId;
        std::string   title;
        bool          minimized = false;
        bool          focused = false;
        int           width = 0;
        int           height = 0;
        long          pid = 0;
        std::string   exe;   // resolved from pid
    };

    /** Re-read the compositor's window list if it has been rewritten since
     *  the last look, and repaint the dock's running indicators if the set
     *  of running applications changed. */
    void PollWindowState();
    void ApplyRunningIndicators();
    bool IsAppRunning(const char* exeList) const;

    /** True when one of the pinned tiles already stands for this program. */
    static bool HasPinnedTile(const std::string& exe);

    /** Rebuild the dock's running-application tiles when the set of programs
     *  without a pinned tile changes. Like the shelf, this defers the rebuild
     *  to the next timer tick rather than doing it where the change was
     *  noticed. */
    void UpdateRunningApps();

    /** A dock tile's right-click menu: the window title, then the two ways to
     *  end the program -- `pids` is what would go after `kill`. */
    void ShowDockMenu(const std::string& title, const std::string& pids, int x, int y);

    /** Repopulate the shelf of minimized windows in the dock. Chips are
     *  created once with the dock and only shown, hidden and relabelled, so
     *  a window being minimized never rebuilds the shell. */
    void UpdateMinimizedShelf();

    /** Capture the window the compositor is holding on screen for us and
     *  tell it the pixels are safely in a file. */
    void GrabPendingThumbnail();

    void LaunchApp(const char* cmdline);

    void ToggleMenu(int menuIndex);
    void ShowMenuPanel(const MenuItem* items, int count, int x, int y);
    void HideMenuPanel();
    void SetMenuButtonActive(int index, bool active);
    void ShowQuickMenu(int x, int y);

    /** A dropdown that is not a menu. The right-hand end of the menu bar is
     *  not decoration -- each item opens a panel of real controls, the way it
     *  does on macOS. `build` fills the panel and returns its height. */
    void ShowPopover(int x, int y, int width,
                     const std::function<int(ui::VBox* panel)>& build);
    void ShowControlCentre(int x, int y);
    void ShowVolumePanel(int x, int y);
    void ShowWifiPanel(int x, int y);
    void ShowBatteryPanel(int x, int y);
    /** The input-source menu in the menu bar: the two sources the keyboard
     *  panel offers, and which one is live. */
    void ShowInputPanel(int x, int y);
    void UpdateInputButton();

    /** The clock opens the macOS Notification Centre: the selected date, a
     *  real month grid with working month arrows, and the (currently empty)
     *  notification list. Drawn once per opening; the arrows and day cells
     *  only re-apply text and colours, because deleting the control that is
     *  handling its own click would be a use-after-free. */
    void ShowClockPanel(int x, int y);
    void UpdateCalendarGrid();
    void SelectCalendarSlot(int slot);
    void StepCalendarMonth(int delta);

    /** A macOS-style system alert / information panel. Both are opened from
     *  the clock timer because their trigger is a click on a menu item that
     *  lives in the panel they replace. */
    void ShowShortcutsPanel(int x, int y);
    void ShowAboutPanel(int x, int y);

    /** A small notification in the top-right corner, macOS style. */
    void ShowToast(const std::string& text, const std::string& actionLabel,
                   const std::string& actionCmd);
    void QueueToast(const std::string& text, const std::string& actionLabel,
                    const std::string& actionCmd);

    /** grim reads the composited output; slurp picks the rectangle. Both save
     *  to ~/Desktop with a Finder-style name. */
    void TakeScreenshot(bool region);

    /** Right-click on the Dock's trash: open it, or empty it behind a
     *  confirmation (the menu item cannot open the confirmation itself --
     *  RemoveAllItems() would delete the item that is handling the click). */
    void ShowTrashMenu(int x, int y);
    void ShowEmptyTrashPanel(int x, int y);

    /** Menu commands are shell strings, with a few sentinels for actions
     *  that are implemented by the shell rather than by a program. */
    void RunMenuCommand(const char* cmd);

    // Launchpad: a separate always-on-top overlay window (see LaunchPadForm)
    // so the app grid is never buried under other app windows.
    void ShowLaunchPad();
    void HideAppPanel();
    bool IsAppPanelVisible() const;

    void AttachMenuDismissHandlers();
    bool IsPointInMenuButton(const ui::UiPoint& pt) const;
    bool ShouldMenuStayOpenForMove(const ui::UiPoint& pt) const;
    bool ShouldMenuStayOpenForPress(const ui::UiPoint& pt) const;

    // Menu bar content (macOS style).
    static const MenuItem kAppMenu[];
    static const MenuItem kFileMenu[];
    static const MenuItem kEditMenu[];
    static const MenuItem kViewMenu[];
    static const MenuItem kGoMenu[];
    static const MenuItem kWindowMenu[];
    static const MenuItem kHelpMenu[];
    static const MenuItem* kMenuBarMenus[];
    static const int kMenuBarMenuCounts[];

    // Desktop right-click quick actions.
    static const MenuItem kQuickMenu[];
    static const int kQuickMenuCount;

    /** One live dock tile, kept so the launch bounce can move it without
     *  rebuilding the dock. */
    struct DockItem
    {
        ui::Control* wrapper = nullptr;   // pItem / the chip itself
        ui::Control* anchor = nullptr;    // what the dot is centred under
        ui::Control* dot = nullptr;
        // Bounce only on the first launch: once the app is running its black
        // indicator dot is visible, and clicking it focuses instead. `exe` is
        // the same "|"-separated list the dock uses for the dot.  A running
        // tile's exe comes from the polled window list, so it is owned here
        // rather than borrowed.
        bool bounce = false;
        std::string exe;
    };

    // macOS Dock launch animation: the clicked icon bounces up and down, the
    // same size it always had. Nothing grows on hover.
    /** macOS-style hop of one tile.  @p evenIfRunning bounces the tile of an
     *  application that has just appeared (its dot is already showing). */
    void StartDockBounce(int index, bool evenIfRunning = false);
    void StartDockAnimation();
    void UpdateDockAnimation();
    void StopDockAnimationTimer();

    std::vector<DockItem> m_dockItems;
    int  m_dockBounceIndex = -1;
    int  m_dockBounceTicks = 0;
    int  m_dockBounceTotal = 0;
    ui::UiRect m_dockBounceBase;
    bool m_dockAnimating = false;
    // Executable names seen in the last window-list poll, so a tile can be
    // bounced when an application starts.
    std::set<std::string> m_runningExes;
    bool m_runningExesReady = false;   // the first poll only fills the set
    std::string m_bounceExe;   // bounce this app's tile after the next rebuild
    size_t m_dockAnimTimerId = 0;

    // Dock launcher commands (client-side launchers for the wlroots
    // compositor desktop).
    static const struct DockApp
    {
        const char* label;   // Chinese name shown under the icon
        const char* glyph;   // icon glyph (ASCII/CJK, rendered in the embedded fonts)
        const char* icon;    // embedded SVG icon path, when available
        const char* color;   // macOS-like icon color ("#RRGGBB", gradient base)
        const char* color2;  // gradient end color
        const char* cmd;     // shell command
        const char* exe;     // executable names that light the running dot,
                             // "|"-separated; empty for tiles that never do
        int         group;   // dock section; a divider is drawn between groups
    } kDockApps[];

    ui::VBox*    m_pMenuPanel = nullptr;
    ui::HBox*    m_pMenuBar = nullptr;
    ui::Button*  m_pAppButton = nullptr;
    ui::Button*  m_menuButtons[6] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
    int          m_openMenuIndex = -1;

    LaunchPadForm* m_pLaunchPad = nullptr;   // overlay app-grid window
    std::weak_ptr<ui::WeakFlag> m_launchPadWeak;  // lifetime of m_pLaunchPad

    // Read from disk and reloaded when the settings file changes; the dock,
    // the menus and everything else that follows the appearance read it here
    // rather than re-reading the file per control.
    pollux::Settings m_settings;
    bool m_dockOverlay = false;
    PolluxOSForm* m_desktopOwner = nullptr;
    bool m_menuOverlay = false;
    ui::HBox* m_pDockBar = nullptr;
    ui::UiRect m_dockHitArea;
    int m_dockHitRadius = 0;
    bool m_dockHitAreaValid = false;
    bool m_dockMenuOpen = false;
    std::vector<ui::Control*> m_dockDotAnchors;

    // The name shown above the tile under the pointer, macOS style: one
    // rounded pill inside the dock's own surface. dui's tooltip is a separate
    // native window, which the compositor would frame with a system titlebar
    // and list in the dock like an application, so the dock draws its own.
    ui::Label* m_pDockTip = nullptr;
    ui::Control* m_dockTipAnchor = nullptr;   // tile the pill currently names
    void ShowDockTip(ui::Control* pAnchor, const U8String& text);
    void HideDockTip(ui::Control* pAnchor = nullptr);

    // Window state published by the compositor, refreshed on the clock timer.
    // Polled rather than signalled: the shell already ticks once a second and
    // that is well below the threshold where a running indicator looks late.
    std::vector<WindowInfo> m_windows;
    unsigned long long m_stateMtime = 0;
    unsigned long long m_settingsMtime = 0;
    // Indicator dot per dock tile, index-aligned with kDockApps. The controls
    // persist across state changes; only their colour is repainted, so an app
    // starting never rebuilds the dock.
    std::vector<ui::Control*> m_dockDots;

    // Minimized windows: a chip each, between the separator and the trash.
    // Clicking one asks the compositor to bring that window back.
    static const int kMinimizedSlots = 4;
    std::vector<ui::Button*>   m_minimizedSlots;
    std::vector<unsigned long> m_minimizedIds;   // window id per slot; 0 = empty
    std::vector<unsigned long> m_shelfIds;       // last applied set

    // Programs running without a launcher of their own, drawn as tiles of
    // their own in the dock. Built by BuildDock(), so a change to the set
    // means a rebuild -- hence the last-applied copy, compared against.
    static const int kRunningTileSlots = 8;
    std::vector<unsigned long> m_runningIds;
    // The restore request travels as the window title; the marker is cleared
    // on the next timer tick rather than immediately, because two SetText
    // calls in the same handler can coalesce into one commit and the
    // compositor would never see the request.
    bool m_titleMarkerPending = false;

    // Published by the compositor while it keeps a just-minimized window on
    // screen: the rectangle to grab before it is hidden.
    bool          m_thumbPending = false;
    unsigned long m_thumbId = 0;
    int           m_thumbX = 0, m_thumbY = 0, m_thumbW = 0, m_thumbH = 0;
    // Set when something the dock has to draw differently has changed, so the
    // rebuild happens on the next timer tick rather than where it was noticed.
    bool m_uiDirty = false;
    // Window-level dismiss callbacks append rather than replace, so attaching
    // them once per rebuild would stack duplicates and close menus instantly.
    bool m_handlersAttached = false;

    ui::Label* m_pBatteryLabel = nullptr;   // percentage beside the battery glyph
    // Low-battery policy state.  The warning is shown once per discharge
    // cycle; the critical countdown gives the user time to plug the charger
    // in before the configured action fires.
    bool m_batteryWarned = false;
    bool m_batteryActed = false;
    int  m_batteryCriticalTicks = 0;
    ui::Button* m_pVolumeButton = nullptr;      // status items; each opens a panel
    ui::Button* m_pWifiButton = nullptr;
    ui::Button* m_pInputButton = nullptr;
    ui::Button* m_pBatteryButton = nullptr;
    // The battery glyph follows the sampled level and charger state. Only the
    // menu-bar form owns the button, so only it starts the sampler. The worker
    // writes m_batteryGlyphReading under the mutex and sets `done` last; the
    // clock timer takes the result after seeing it.
    struct BatteryGlyphReading
    {
        int  life = -1;
        bool acOnline = false;
        bool charging = false;
        bool done = false;
    };
    std::thread m_batteryGlyphThread;
    std::mutex  m_batteryGlyphMutex;
    BatteryGlyphReading m_batteryGlyphReading;
    std::chrono::steady_clock::time_point m_batteryGlyphNextSample;
    bool m_batteryGlyphKnown = false;
    int  m_batteryGlyphLife = -1;   // last sampled level, -1 when unknown
    bool m_batteryGlyphAcOnline = false;   // last sampled AC line state
    bool m_batteryGlyphCharging = false;   // last sampled BST charging bit
    // A plug event gets the bolt immediately: the EC's BST charging bit can
    // trail the adapter event by a second or two.  While this window is
    // open the bolt is kept; its expiry redraws the plug if charging did not
    // start (full battery, charge limit, too weak an adapter, ...).
    bool m_batteryGlyphAssumeCharging = false;
    std::chrono::steady_clock::time_point m_batteryGlyphAssumeUntil;
    // devd forwards kernel devctl events to clients on this socket. Read it
    // from the UI clock timer; an ACAD/CMBAT record sets the pending flag so
    // the next sample does not wait for the one-minute cadence.
    int  m_batteryGlyphEventFd = -1;
    int  m_batteryGlyphEventRetry = 0;   // fast checks until reconnecting
    bool m_batteryGlyphEventPending = false;
    // The Wi-Fi glyph follows the link, not the device, and the reading costs
    // a process spawn -- so it is sampled on the clock tick instead of per
    // repaint. `m_wifiUp` is the last reading, kept so a rebuild (appearance,
    // dock position, ...) can draw the right glyph immediately.
    int  m_wifiTicks = 0;       // clock ticks since the last sample
    bool m_wifiKnown = false;   // a sample has been taken at least once
    bool m_wifiUp = false;      // the last sample found the link up
    // Ticks left of "watch closely": after a join is requested from the
    // panel, sample every tick for a few seconds so the bar catches the
    // association instead of waiting out a whole sample interval.
    int  m_wifiWatch = 0;
    ui::Label* m_pDesktopClockLabel = nullptr;
    ui::Label* m_pDesktopDateLabel = nullptr;
    size_t     m_clockTimerId = 0;
    // The menu-bar form drains the devd socket at 100 Hz instead of waiting
    // for the 250 ms clock tick, so an ACAD event reaches the glyph at once.
    size_t     m_batteryGlyphTimerId = 0;

    // The menu-bar clock is a button so clicking it opens Notification
    // Centre, exactly as it does on macOS.
    ui::Button* m_pClockButton = nullptr;

    // Calendar panel state. `m_calendarMonthOffset` is relative to the month
    // containing today; the selection starts at today and only moves when a
    // day cell is clicked. The day cells are created once per opening and
    // then relabelled in place, so navigation never deletes the button whose
    // click is still on the stack.
    int m_calendarMonthOffset = 0;
    int m_calendarSelYear = 0;
    int m_calendarSelMonth = 0;
    int m_calendarSelDay = 0;
    ui::Label* m_pCalendarHeading = nullptr;
    ui::Label* m_pCalendarMonth = nullptr;
    std::vector<ui::Button*> m_calendarDays;

    // One deferred panel at a time: a menu item cannot build the panel that
    // replaces its own menu synchronously. UpdateClock() opens it on the next
    // half-second tick, which is imperceptible for a menu command.
    enum class PendingPanel { None, Toast, TrashConfirm, Shortcuts, About };
    PendingPanel m_pendingPanel = PendingPanel::None;
    std::string m_toastText;
    std::string m_toastActionLabel;
    std::string m_toastActionCmd;
    // 250 ms timer ticks left before the toast closes itself; 0 means none is
    // showing. A menu opened over it cancels the countdown in HideMenuPanel().
    int m_toastTicks = 0;
    int m_trashX = 0;
    int m_trashY = 0;
};

#endif // EXAMPLES_POLLUXDESK_POLLUXDESK_FORM_H_
