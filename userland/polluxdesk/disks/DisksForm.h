#ifndef EXAMPLES_POLLUXDESK_DISKS_DISKS_FORM_H_
#define EXAMPLES_POLLUXDESK_DISKS_DISKS_FORM_H_

// dui
#include "dui/dui.h"

#include "DisksData.h"
#include "DiskWidgets.h"
#include "PolluxSettings.h"
#include "SpaceData.h"

#include <memory>
#include <string>
#include <vector>

/** PolluxOS disk manager.
 *
 *  The shape is macOS Disk Utility's: a sidebar of disks, a capacity map of
 *  the selected disk with its partition table under it, and the mount actions
 *  for the selected partition along the bottom.  The one thing it adds is the
 *  free space between partitions in the map, so the bar answers "how much of
 *  this disk is still unused" at a glance.
 *
 *  Only mount and unmount change the system.  There is no erase, no partition
 *  editing, and no format button: those need a confirmation flow and a
 *  privileged helper of their own, and a disk tool that can destroy a volume
 *  from a stray click is worse than one that cannot.
 *
 *  Appearance follows the desktop settings file, like the activity monitor:
 *  the settings mtime is polled once a second and a change rebuilds the tree
 *  between ticks, never inside a click handler.
 */
class DisksForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    DisksForm();
    virtual ~DisksForm() override;

    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;
    virtual void OnInitWindow() override;

    /** argv[1], when present, is a disk name ("da0") to select first. */
    void SetStartDisk(const U8String& name) { m_startDisk = name; }

    /** argv[1] that starts with '/', when present, opens the file-space view
     *  on that directory instead of the disk view. */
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
        std::string mapFree;
        std::string mapInactive;
        std::string mapUnknown;
        std::string secondaryBg;
        std::string secondaryBgDisabled;
        std::string success;
        std::string danger;
    };

    struct DiskRowRef
    {
        ui::Control* button = nullptr;
        std::string name;
    };

    struct VolumeRowRef
    {
        ui::Control* button = nullptr;
        std::string disk;
        std::string part;
        std::string mountPoint;
    };

    struct PartRowRef
    {
        ui::Control* button = nullptr;
        std::string name;
    };

    enum ViewMode {
        kViewDisks = 0,
        kViewFiles = 1
    };

    // ---- construction ----------------------------------------------------
    void ApplyAppearance();
    void BuildUi();
    void BuildHeader(ui::VBox* pRoot);
    void BuildBody(ui::VBox* pRoot);
    void BuildSidebar(ui::HBox* pParent);
    void BuildContent(ui::HBox* pParent);
    void BuildDiskCard(ui::VBox* pParent);
    void BuildTableCard(ui::VBox* pParent);
    void BuildStatusBar(ui::VBox* pRoot);
    void BuildActiveView();
    void BuildFileView();
    void RebuildUi();

    // ---- data ------------------------------------------------------------
    void RefreshData(bool keepSelection);
    void RefreshUi();
    void RebuildSidebar();
    void ReloadTable();
    void UpdateDiskCard();
    void UpdateMap();
    void UpdateActionBar();
    void UpdateStatus();
    void UpdateSelectionColors();
    void SetView(int view);
    void UpdateViewTabs();
    void OnTick();

    // ---- file-space view -------------------------------------------------
    void StartSpaceScan(const std::string& path);
    void PollSpaceScan();
    void StartScanTimer();
    void StopScanTimer();
    void NavigateSpace(const std::string& path, bool force = false);
    void SpaceGoUp();
    void SpaceRescan();
    void ReloadSpaceTable();
    void UpdateFileView();
    void UpdateFileSidebarSelection();
    static std::string NormalizeSpacePath(std::string path);

    // ---- selection -------------------------------------------------------
    void SelectDisk(const std::string& name);
    void SelectPartition(const std::string& name);
    const disks::Disk* SelectedDisk() const;
    const disks::Partition* SelectedPartition() const;
    const disks::Partition* FindPartition(const std::string& name) const;
    static const disks::Partition* DefaultPartition(const disks::Disk& disk);
    static std::string PartitionTitle(const disks::Partition& part);

    // ---- actions ---------------------------------------------------------
    void DoMount();
    void DoUnmount();
    void OpenInFiles();
    void SetMessage(const std::string& text, bool error);
    void LaunchFiles(const std::string& path);

    // ---- helpers ---------------------------------------------------------
    static void SetRadius(ui::Control* control, int radius, bool interactive);
    static void SetAllStateColors(ui::Control* control, const U8String& colour);
    static void SyncScrollRange(ui::VScrollBox* box);
    static void PrepareScrollBox(ui::VScrollBox* box);
    static void ShellQuote(U8String& arg);
    /** Keep the tail of a long path, cut at a component boundary: the deepest
     *  directory is what a scan is reading when the head no longer fits. */
    static std::string ElideHead(const std::string& path, size_t chars);
    ui::Label* MakeLabel(ui::Box* parent, const U8String& text,
                         const U8String& font, const U8String& colour,
                         const U8String& align,
                         const U8String& width = U8String(),
                         const U8String& height = U8String(),
                         const U8String& margin = U8String());
    ui::Button* MakeToolButton(const U8String& text, const U8String& tip);
    ui::Button* MakeActionButton(const U8String& text, bool primary);
    ui::ButtonHBox* MakeDiskRow(const disks::Disk& disk, bool selected);
    ui::ButtonHBox* MakeVolumeRow(const disks::Disk& disk,
                                  const disks::Partition& part,
                                  bool selected);
    ui::ButtonHBox* MakeSpaceVolumeRow(const disks::Disk& disk,
                                       const disks::Partition& part);
    ui::ButtonHBox* MakePathRow(const U8String& title,
                                const std::string& path, bool selected);
    ui::VBox* MakeDriveGlyph(int size, const U8String& body,
                             const U8String& slot);
    ui::VBox* MakeFolderGlyph(int size);
    ui::VBox* MakeFileGlyph(int size);

    // ---- window state ----------------------------------------------------
    pollux::Settings m_settings;
    Palette m_pal;

    std::vector<disks::Disk> m_disks;
    std::string m_loadError;
    std::string m_selectedDisk;
    std::string m_selectedPart;
    std::string m_startDisk;
    std::string m_startPath;
    std::string m_message;
    bool        m_messageError = false;

    unsigned long long m_settingsMtime = 0;
    bool        m_settingsDirty = false;
    size_t      m_timerId = 0;

    // Static parts of the tree (built once per appearance change).
    ui::Label*  m_pTitle = nullptr;
    ui::Button* m_pRefreshButton = nullptr;
    ui::HBox*   m_pViewSwitch = nullptr;
    ui::Button* m_pDiskTab = nullptr;
    ui::Button* m_pFilesTab = nullptr;
    int         m_view = kViewDisks;

    ui::VBox*   m_pViewHost = nullptr;
    ui::VBox*   m_pSidebar = nullptr;
    ui::VScrollBox* m_pSidebarScroll = nullptr;
    ui::VBox*   m_pContent = nullptr;

    ui::VBox*   m_pDiskCard = nullptr;
    ui::HBox*   m_pDiskIconCell = nullptr;
    ui::Label*  m_pDiskTitle = nullptr;
    ui::Label*  m_pDiskMeta = nullptr;
    ui::Label*  m_pSchemePill = nullptr;
    diskui::PartitionMap* m_pMap = nullptr;
    ui::Label*  m_pMapFreeLabel = nullptr;
    ui::Label*  m_pMapTotalLabel = nullptr;

    ui::VBox*   m_pTableCard = nullptr;
    ui::VScrollBox* m_pTable = nullptr;
    ui::Label*  m_pActionTitle = nullptr;
    ui::Label*  m_pActionDetail = nullptr;
    ui::Button* m_pMountButton = nullptr;
    ui::Button* m_pUnmountButton = nullptr;
    ui::Button* m_pOpenButton = nullptr;

    ui::Label*  m_pStatusLabel = nullptr;
    ui::Label*  m_pMessageLabel = nullptr;

    // File-space view.  The scanner walks on its own thread; m_spaceResult is
    // the last finished walk and disappears when another path is opened.
    std::string                     m_spacePath;
    std::unique_ptr<space::Result>  m_spaceResult;
    space::Scanner                  m_scanner;
    size_t                          m_scanTimerId = 0;
    ui::Label*      m_pSpacePath = nullptr;
    ui::Label*      m_pSpaceStats = nullptr;
    ui::VScrollBox* m_pSpaceTable = nullptr;
    ui::Button*     m_pSpaceUpButton = nullptr;

    // Data-dependent rows.  Selection repaints these in place rather than
    // rebuilding the list from inside the row's own click handler.
    std::vector<DiskRowRef>   m_diskRows;
    std::vector<VolumeRowRef> m_volumeRows;
    std::vector<PartRowRef>   m_partRows;
};

#endif  // EXAMPLES_POLLUXDESK_DISKS_DISKS_FORM_H_
