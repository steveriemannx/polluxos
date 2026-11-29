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
 *  "What is filling this folder?" -- a DiskSweeper-shaped window: a sidebar of
 *  places, the folder's children ranked by the space they take, and a footer
 *  that narrates the walk.
 *
 *  The app exists separately from the disk manager on purpose: the disk
 *  manager answers "what disks and partitions are there, and how full are
 *  they", while a walk over a big tree takes minutes and deserves a window of
 *  its own.  The table fills *while* the walk runs -- one row per finished
 *  child, in the order the walk finished them -- and the footer shows the
 *  child being read with its size climbing.  When the walk ends the table is
 *  rebuilt in size order, which is the ranking a person actually wants.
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

    // ---- construction ----------------------------------------------------
    void ApplyAppearance();
    void BuildUi();
    void BuildHeader(ui::VBox* pRoot);
    void BuildBody(ui::VBox* pRoot);
    void BuildSidebar(ui::HBox* pParent);
    void BuildContent(ui::HBox* pParent);
    void BuildPathCard(ui::VBox* pParent);
    void BuildLiveCard(ui::VBox* pParent);
    void BuildTableCard(ui::VBox* pParent);
    void BuildStatusBar(ui::VBox* pRoot);
    void RebuildUi();

    // ---- walking ---------------------------------------------------------
    void StartScan(const std::string& path);
    void Rescan();
    void Navigate(const std::string& path);
    void GoUp();
    void Poll();
    void OnTick();
    void DrainCompleted();
    void TakeResult();
    void StopScanTimer();
    void StartScanTimer();

    // ---- rendering -------------------------------------------------------
    void RefreshPlaces();
    void ReloadSidebar();
    void UpdateSidebarSelection();
    void ClearTable();
    void AddMessageRow(const U8String& text);
    void AppendRow(const space::Item& item, bool withShare);
    void RebuildTable();
    void UpdatePathRow();
    void UpdateStats();
    void UpdateLive();
    void UpdateStatus();

    // ---- helpers ---------------------------------------------------------
    static void SetRadius(ui::Control* control, int radius, bool interactive);
    static void SetAllStateColors(ui::Control* control, const U8String& colour);
    static void SyncScrollRange(ui::VScrollBox* box);
    static void PrepareScrollBox(ui::VScrollBox* box);
    static void ShellQuote(U8String& arg);
    ui::Label* MakeLabel(ui::Box* parent, const U8String& text,
                         const U8String& font, const U8String& colour,
                         const U8String& align,
                         const U8String& width = U8String(),
                         const U8String& height = U8String(),
                         const U8String& margin = U8String());
    ui::Button* MakeToolButton(const U8String& text, const U8String& tip);
    ui::VBox* MakeFolderGlyph(int size);
    ui::VBox* MakeFileGlyph(int size);
    ui::HBox* MakeIconCell(bool isDir, int size, int rowHeight);
    ui::ButtonHBox* MakePlaceRow(const Place& place, bool selected);
    void LaunchFiles(const std::string& path);

    // ---- window state ----------------------------------------------------
    pollux::Settings m_settings;
    Palette m_pal;

    std::string m_startPath;
    std::string m_path;                     // folder being shown
    std::vector<Place> m_places;            // sidebar contents

    space::Scanner m_scanner;
    std::unique_ptr<space::Result> m_result;   // last finished walk
    std::vector<space::Item> m_displayed;      // rows currently in the table
    std::vector<std::pair<ui::Control*, std::string>> m_placeRows;
    size_t   m_found = 0;       // top-level children seen so far
    bool     m_truncated = false;
    uint64_t m_total = 0;       // final total, the share column's denominator

    unsigned long long m_settingsMtime = 0;
    bool     m_settingsDirty = false;
    size_t   m_timerId = 0;
    size_t   m_scanTimerId = 0;
    float    m_phase = 0.0f;

    // Static parts of the tree (built once per appearance change).
    ui::HBox*   m_pHeader = nullptr;
    ui::VBox*   m_pSidebar = nullptr;
    ui::VScrollBox* m_pSidebarScroll = nullptr;
    ui::VBox*   m_pContent = nullptr;

    ui::Label*  m_pPathLabel = nullptr;
    ui::Button* m_pUpButton = nullptr;
    ui::Label*  m_pStatsLabel = nullptr;

    ui::Label*       m_pLiveName = nullptr;
    ui::Label*       m_pLiveDetail = nullptr;
    spaceui::ScanStrip* m_pLiveStrip = nullptr;

    ui::VScrollBox* m_pTable = nullptr;

    ui::Label*  m_pStatusLabel = nullptr;
    ui::Label*  m_pMessageLabel = nullptr;
};

#endif  // EXAMPLES_POLLUXDESK_SPACE_SPACE_FORM_H_
