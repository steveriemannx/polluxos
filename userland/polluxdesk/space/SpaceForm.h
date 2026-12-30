#ifndef EXAMPLES_POLLUXDESK_SPACE_SPACE_FORM_H_
#define EXAMPLES_POLLUXDESK_SPACE_SPACE_FORM_H_

// dui
#include "dui/dui.h"

#include "PolluxSettings.h"
#include "SpaceData.h"
#include "SpaceWidgets.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

/** PolluxOS file scanner.
 *
 *  "What is filling this folder?" -- answered as a column browser.  The walk
 *  reads the tree once and keeps it; the window shows the scanned folder's
 *  children in the left column, and clicking a folder opens its children in the
 *  column to the right.  Opening a level is a lookup into the tree the first
 *  walk already built, so switching folders does not start another scan.
 *
 *  The list of a column is ranked by size, exactly as the old single table was,
 *  and a directory row carries the subtree below it.  While the first walk is
 *  running only the left column fills, one finished top-level child at a time;
 *  a row that is on screen can already be opened because its subtree is
 *  complete by the time it is published.
 *
 *  Appearance follows the desktop settings file, like the other apps: the
 *  settings mtime is polled once a second and a change rebuilds the tree
 *  between ticks, never inside a click handler.
 */
class SpaceForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    SpaceForm();
    virtual ~SpaceForm() override;

    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;
    virtual void OnInitWindow() override;
    virtual LRESULT OnKeyDownMsg(ui::VirtualKeyCode vkCode, uint32_t modifierKey,
                                 const ui::NativeMsg& nativeMsg,
                                 bool& bHandled) override;

    /** argv[1], when present, is the folder to scan first. */
    void SetStartPath(const U8String& path) { m_startPath = path; }

private:
    struct Palette
    {
        std::string windowBg;
        std::string cardBg;
        std::string cardBorder;
        std::string sidebarBg;
        std::string headerBg;
        std::string hairline;
        std::string textStrong;
        std::string textBody;
        std::string textHint;
        std::string accent;
        std::string onAccent;
        std::string selection;
        std::string selectionStrong;
        std::string track;
        std::string barQuiet;
        std::string secondaryBg;
        std::string secondaryBgDisabled;
        std::string success;
        std::string danger;
    };

    /** A place in the sidebar (home, root, a mounted volume). */
    struct Place
    {
        std::string label;
        std::string path;
        std::string detail;      // "已用 82%" or a filesystem name
    };

    /** One row of a column: either a child of the scanned folder (with the
     *  subtree that was published with it) or a child of a tree node. */
    struct Row
    {
        std::string   name;
        std::string   path;
        bool          isDir = false;
        uint64_t      size = 0;
        uint64_t      apparent = 0;
        uint64_t      items = 0;
        long long     mtime = 0;
        space::Folder::Ptr folder;   // directories only
        uint32_t      node = 0;      // entry in @c folder
    };

    /** The state of one column.  Rows are kept even while the widgets are
     *  thrown away (theme rebuild), so a rebuild never re-reads anything. */
    struct Column
    {
        std::string   path;
        std::string   title;
        space::Folder::Ptr folder;   // empty for the leftmost column
        uint32_t      node = 0;
        uint64_t      total = 0;     // share denominator
        bool          sharesKnown = false;
        std::vector<Row> rows;
        int           selected = -1;
    };

    /** The widgets of one column.  Rebuilt from the matching Column. */
    struct ColumnWidgets
    {
        ui::Control*    separator = nullptr;
        ui::VBox*       box = nullptr;
        ui::VScrollBox* list = nullptr;
        ui::Label*      total = nullptr;
        std::vector<ui::ButtonHBox*> rows;
    };

    // ---- construction ----------------------------------------------------
    void ApplyAppearance();
    void BuildUi();
    void BuildHeader(ui::VBox* pRoot);
    void BuildBody(ui::VBox* pRoot);
    void BuildSidebar(ui::HBox* pParent);
    void BuildContent(ui::HBox* pParent);
    void BuildPathCard(ui::VBox* pParent);
    void BuildLiveCard(ui::VBox* pParent);
    void BuildColumnsCard(ui::VBox* pParent);
    void BuildStatusBar(ui::VBox* pRoot);
    void RebuildUi();
    void ConfigureColumnsScroll();

    // ---- columns ---------------------------------------------------------
    void RebuildColumns();
    void AddColumnWidget(size_t index);
    void RemoveColumnWidgetsFrom(size_t index);
    void BuildColumnRows(size_t index);
    void AppendRowWidget(size_t column, size_t row);
    void AddColumnMessage(size_t column, const U8String& text);
    void AddColumnNote(size_t column, const U8String& text);
    void UpdateRowSelection(size_t column);
    void PaintRow(ui::ButtonHBox* row, bool selected);
    void ScrollColumnIntoView(size_t column);
    void EnsureRowVisible(size_t column, int row);
    void TruncateColumns(size_t count);
    U8String EmptyColumnText(size_t column) const;

    // ---- walking ---------------------------------------------------------
    void StartScan(const std::string& path);
    void Rescan();
    void Poll();
    void OnTick();
    void DrainCompleted();
    void FinishScan();
    void StopScanTimer();
    void StartScanTimer();

    // ---- navigation ------------------------------------------------------
    void SelectRow(size_t column, size_t row, bool open);
    void ActivateSelection();
    void MoveSelection(int delta);
    void GoUp();

    // ---- rendering -------------------------------------------------------
    void RefreshPlaces();
    void ReloadSidebar();
    void UpdateSidebarSelection();
    void UpdatePathRow();
    void UpdateStats();
    void UpdateLive();
    void UpdateStatus();
    void UpdateAll();

    // ---- helpers ---------------------------------------------------------
    static void SetRadius(ui::Control* control, int radius, bool interactive);
    static void SetAllStateColors(ui::Control* control, const U8String& colour);
    static void SyncScrollRange(ui::VScrollBox* box);
    static void PrepareScrollBox(ui::VScrollBox* box);
    static void ShellQuote(U8String& arg);
    static std::string LeafName(const std::string& path);
    static std::string ParentPath(const std::string& path);
    static Row RowFromItem(const space::Item& item);
    std::vector<Row> RowsOf(const space::Folder::Ptr& folder, uint32_t node) const;
    const Row* SelectedRow() const;
    double SelectedShare() const;
    int FindRow(size_t column, const std::string& path) const;

    ui::Label* MakeLabel(ui::Box* parent, const U8String& text,
                         const U8String& font, const U8String& colour,
                         const U8String& align,
                         const U8String& width = U8String(),
                         const U8String& height = U8String(),
                         const U8String& margin = U8String());
    std::unique_ptr<ui::Button> MakeToolButton(const U8String& text, const U8String& tip);
    std::unique_ptr<ui::VBox> MakeFolderGlyph(int size);
    std::unique_ptr<ui::VBox> MakeFileGlyph(int size);
    std::unique_ptr<ui::HBox> MakeIconCell(bool isDir, int size, int rowHeight);
    std::unique_ptr<ui::ButtonHBox> MakePlaceRow(const Place& place, bool selected);
    void LaunchFiles(const std::string& path);

    // ---- window state ----------------------------------------------------
    pollux::Settings m_settings;
    Palette m_pal;

    std::string m_startPath;
    std::string m_rootPath;                 // folder the walk read
    std::vector<Place> m_places;            // sidebar contents

    space::Scanner m_scanner;
    std::unique_ptr<space::Result> m_result;   // last finished walk
    std::vector<space::Item> m_displayed;      // published top-level rows
    std::vector<Column> m_columns;             // left to right
    std::vector<ColumnWidgets> m_columnWidgets;
    std::vector<std::pair<ui::Control*, std::string>> m_placeRows;
    size_t   m_found = 0;       // top-level children seen so far
    bool     m_truncated = false;
    bool     m_detailsTruncated = false;
    uint64_t m_total = 0;       // final total of the scanned folder

    unsigned long long m_settingsMtime = 0;
    bool     m_settingsDirty = false;
    size_t   m_timerId = 0;
    size_t   m_scanTimerId = 0;
    float    m_phase = 0.0f;

    // Static parts of the tree (built once per appearance change).
    ui::VBox*   m_pSidebar = nullptr;
    ui::VScrollBox* m_pSidebarScroll = nullptr;
    ui::VBox*   m_pContent = nullptr;
    ui::HScrollBox* m_pColumns = nullptr;

    ui::Label*  m_pPathLabel = nullptr;
    ui::Button* m_pUpButton = nullptr;
    ui::Label*  m_pStatsLabel = nullptr;

    ui::Label*       m_pLiveName = nullptr;
    ui::Label*       m_pLiveDetail = nullptr;
    spaceui::ScanStrip* m_pLiveStrip = nullptr;

    ui::Label*  m_pStatusLabel = nullptr;
    ui::Label*  m_pMessageLabel = nullptr;
};

#endif  // EXAMPLES_POLLUXDESK_SPACE_SPACE_FORM_H_
