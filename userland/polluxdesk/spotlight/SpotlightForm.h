#ifndef EXAMPLES_POLLUXDESK_SPOTLIGHT_FORM_H_
#define EXAMPLES_POLLUXDESK_SPOTLIGHT_FORM_H_

// dui
#include "dui/dui.h"

#include <string>
#include <vector>

/** PolluxOS Spotlight (pure code mode, no layout XML, Wayland/wlroots).
 *
 *  A separate borderless overlay WINDOW titled "PolluxOS Spotlight": the
 *  wlroots compositor keeps that title centered above every app window and
 *  closes it on Escape, exactly as it does for the Launchpad. The shell never
 *  receives the keyboard, so search has to live in a window of its own.
 *
 *  - searches installed .desktop applications, a handful of system actions,
 *    and files under $HOME
 *  - live results with the keyboard driving selection: Up/Down, Return, Esc
 *  - clicking a row opens it; launching closes the overlay
 */
class SpotlightForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    SpotlightForm();
    virtual ~SpotlightForm() override;

    /** Resource-related interfaces: pure code mode, no layout XML is loaded. */
    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;

    /** Window creation attributes (borderless overlay, no shadow). */
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;

    /** Called after the window is created, for subclasses to do some
     *  initialization work. */
    virtual void OnInitWindow() override;

private:
    /** One scanned .desktop application. */
    struct AppEntry
    {
        std::string name;
        std::string exec;
    };

    /** One row of the result list. */
    struct Item
    {
        std::string title;
        std::string kind;     // 应用程序 / 操作 / 文件 / 文件夹
        std::string command;  // /bin/sh command line
    };

    /** The controls of one fixed result row. Rows are created once and only
     *  relabelled, so typing never deletes the control handling a key. */
    struct Row
    {
        ui::ButtonHBox* row = nullptr;
        ui::Label*      title = nullptr;
        ui::Label*      kind = nullptr;
    };

    void BuildUi();
    void LoadApps();

    /** Timer tick: focus the field once the window is mapped, and rebuild the
     *  result list for a query that changed since the previous tick. */
    void OnTick();

    void RefreshResults();
    void ApplySelection();
    void SelectRow(int index);
    void LaunchSelected();
    void LaunchCommand(const std::string& command);
    void CloseSpotlight();

    /** Files under $HOME, limited to a shallow search and a few hits. */
    std::vector<Item> SearchFiles(const std::string& query) const;

    std::vector<AppEntry> m_apps;
    std::vector<Item>     m_results;
    std::vector<Row>      m_rows;

    ui::RichEdit* m_pSearch = nullptr;    // real text field; this app has the keyboard
    ui::Label*    m_pHint = nullptr;      // "no results" / search hint
    ui::VBox*     m_pResults = nullptr;

    std::string m_query;
    int         m_selected = 0;
    bool        m_dirty = false;
    bool        m_armed = false;   // ignore kill-focus during creation
    bool        m_closing = false;
    int         m_focusTicks = 0;
    size_t      m_timerId = 0;

    // Palette, resolved from the same settings file the shell reads.
    U8String m_bg;
    U8String m_border;
    U8String m_textDark;
    U8String m_textBody;
    U8String m_textHint;
    U8String m_accent;
    U8String m_rowHot;
    U8String m_fieldBg;
    bool     m_dark = false;

    static const int kMaxRows = 8;
};

#endif // EXAMPLES_POLLUXDESK_SPOTLIGHT_FORM_H_
