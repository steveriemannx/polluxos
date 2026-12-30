#ifndef EXAMPLES_POLLUXDESK_FILES_FILES_FORM_H_
#define EXAMPLES_POLLUXDESK_FILES_FILES_FORM_H_

// dui
#include "dui/dui.h"

#include <memory>
#include <vector>

namespace pollux {
class ImeRichEdit;
}

/** PolluxOS file manager (pure code mode, no layout XML, Wayland/wlroots).
 *
 *  Modelled on the two browsers people actually compare things to: Windows
 *  Explorer and GNOME Files. That means a places sidebar, a breadcrumb path,
 *  a sortable column header, a status bar, and a right-click menu on a row --
 *  the parts that make a file list into a file browser.
 *
 *  Interactions:
 *    - single click selects a row, double click opens it; clicking the empty
 *      part of the list clears the selection
 *    - clicking a column heading sorts by it, and again reverses it
 *    - right click opens a menu for that row (open / rename / cut / copy /
 *      paste into it / terminal here / move to the trash)
 *    - right click on the empty part of the list pastes, makes a folder or
 *      refreshes, the way the same click does in Explorer and Files
 *    - a finished paste selects the items it created, and so does a folder
 *      the toolbar or that menu just made
 *    - the toolbar walks the history, goes up, makes a folder and switches
 *      between the list and the icon grid
 */
class FilesForm : public ui::WindowImplBase
{
    typedef ui::WindowImplBase BaseClass;
public:
    FilesForm();
    virtual ~FilesForm() override;

    /** Resource-related interfaces: pure code mode, no layout XML is loaded. */
    virtual U8String GetSkinFolder() override;
    virtual U8String GetSkinFile() override;

    /** Window creation attributes (no caption/shadow: compositor draws them). */
    virtual void GetCreateWindowAttributes(ui::WindowCreateAttributes& attrs) override;

    /** Called after the window is created, for subclasses to do some initialization work */
    virtual void OnInitWindow() override;

    /** Directory to open first.  Set before the window is created; empty (the
     *  default) starts in the home directory, and a value that cannot be read
     *  falls back there rather than leaving an empty window. */
    void SetStartDir(const U8String& dir) { m_startDir = dir; }

private:
    /** One row of the directory listing. */
    struct Entry
    {
        U8String name;      // base name
        bool isDir;
        long long size;    // bytes (0 for directories)
        U8String mtime;     // "yyyy-MM-dd HH:mm"; sorts as it reads
    };

    /** A place in the sidebar. */
    struct Place
    {
        const char* label;
        U8String path;
        const char* icon;   // which drawn glyph: folder / house / trash / disk
    };

    // ---- construction ----------------------------------------------------
    void BuildUi();
    void BuildToolbar(ui::VBox* pRoot);
    void BuildBody(ui::VBox* pRoot);
    void BuildSidebar(ui::HBox* pParent);
    void BuildContent(ui::HBox* pParent);
    void BuildStatusBar(ui::VBox* pRoot);
    std::unique_ptr<ui::VBox> BuildContextMenu();
    std::unique_ptr<ui::VBox> BuildRenamePanel();

    // ---- navigation ------------------------------------------------------
    /** @return false when the directory could not be listed. */
    bool Navigate(const U8String& path);
    void NavigateBack();
    void NavigateForward();
    void NavigateUp();
    void Refresh();

    // ---- content ---------------------------------------------------------
    void ReloadList();
    void UpdateBreadcrumb();
    void UpdateStatus();
    void OpenEntry(const Entry& entry);
    void SelectRow(size_t index, unsigned int modifiers);
    void OpenRow(size_t index);
    /** Drop the selection and redraw the rows.  Clicks on any blank part of
     *  the window -- the list, the sidebar beside its places, the toolbar and
     *  status-bar backgrounds -- end up here, the way they do in Explorer. */
    void ClearSelection();
    void ShowEntryMenu(size_t index, const ui::UiPoint& pt);
    void HideContextMenu();
    /** Floating rename field for one entry, placed at a click.  The same
     *  panel is reused for every rename; the entry it belongs to is
     *  m_renameOriginal. */
    void ShowRenamePanel(size_t index, const ui::UiPoint& pt);
    void HideRenamePanel();
    /** Rename the entry the panel is open for to what the field holds.  A
     *  name that is empty, contains "/" or already exists keeps the panel
     *  open with the reason in its error line. */
    void CommitRename();
    /** Size and place the rename panel at a click, kept inside the window. */
    void PlaceRenamePanelAt(const ui::UiPoint& pt);
    /** Move the row at @p index to the trash: the whole selection when that
     *  row is part of it, the one row otherwise.  A move on the same file
     *  system is rename(2) and has finished before this returns, so the
     *  listing can be re-read straight away; an item on another file system
     *  goes through a child, and PollTrashMove() waits for it.  A name already
     *  in the trash is given a fresh one rather than skipped. */
    void TrashEntry(size_t index);
    /** Wait for the trash child's sources to disappear, then refresh. */
    void PollTrashMove();
    void NewFolder();
    void SetIconView(bool icons);

    // ---- clipboard -------------------------------------------------------
    /** Put the selected entries on the clipboard as copies and say so in the
     *  status bar.  The list is shared with other browser windows through a
     *  small file, so copying in one window and pasting in another works. */
    void CopySelection();
    /** The same, but as a cut: the paste moves the sources instead of
     *  copying them, and consumes the clipboard when it finishes. */
    void CutSelection();
    /** Shared body of the two above; cut selects the paste verb. */
    void StoreSelection(bool cut);
    /** Copy or move everything on the clipboard into dir.  The operation runs
     *  in a shell child; a marker file tells PollPaste when it has finished. */
    void PasteInto(const U8String& dir);
    /** Right-click menu for the empty part of the list: paste / new folder /
     *  refresh. */
    void ShowBackgroundMenu(const ui::UiPoint& pt);
    /** Size and place the floating context menu at a click, kept inside the
     *  window. */
    void PlaceMenuAt(int width, int height, const ui::UiPoint& pt);
    /** Replace the status bar's path with a short-lived message.  UpdateStatus
     *  keeps showing it until it expires, so a listing does not wipe it. */
    void ShowStatusNote(const U8String& note);
    void LoadClipboard();
    void SaveClipboard();
    /** Empty the clipboard, in memory and for the other windows. */
    void ClearClipboard();
    /** Wait for the paste child to leave its marker, then refresh. */
    void BeginPasteWait(const std::vector<U8String>& targets);
    void PollPaste();

    /** "dir/name" with exactly one slash between the parts. */
    static U8String JoinPath(const U8String& dir, const U8String& name);
    /** The trash directory, $HOME/.Trash; empty when HOME is not set. */
    static U8String TrashDirectory();
    /** True when the window is showing the trash or something inside it,
     *  where "move to the trash" would only move an item onto itself. */
    bool IsInTrash() const;
    /** Last path component of an absolute path (no trailing slash). */
    static U8String BaseName(const U8String& path);
    /** True when path is ancestor itself or lies beneath it.  Both are
     *  resolved first, so ".." and symlinked directories cannot hide the
     *  fact that a folder is about to be copied into its own tree. */
    static bool IsPathAtOrUnder(const U8String& ancestor, const U8String& path);
    /** Where to put a pasted item without overwriting an existing one.
     *  Clashes become "<stem> - 副本<ext>", then " - 副本 (2)", ...  reserved
     *  holds the targets planned earlier in the same paste, which do not
     *  exist on disk yet. */
    static U8String UniqueTargetPath(const U8String& dir, const U8String& name,
                                     const std::vector<U8String>& reserved);
    /** The same for the trash, with Finder's numbering: a clash becomes
     *  "name 2", "name 3", ... rather than "name - 副本" -- what sits in the
     *  trash is not a copy of the item that came before it. */
    static U8String UniqueTrashPath(const U8String& dir, const U8String& name,
                                    const std::vector<U8String>& reserved);

    void ShowProperties(size_t index);
    bool IsSelected(size_t index) const;

    /** fork/exec a shell command without waiting for it. */
    void LaunchCommand(const U8String& cmdline);

    static bool ListDirectory(const U8String& dir, std::vector<Entry>& out);
    static void ShellQuote(U8String& arg);   // wrap into '...' for /bin/sh

    std::vector<Entry> m_entries;
    std::vector<U8String> m_history;   // visited dirs; last = previous dir
    std::vector<U8String> m_forward;   // dirs popped by NavigateBack
    U8String m_curDir;
    U8String m_startDir;

    // View state.
    int  m_sortColumn = 0;        // 0 = name, 1 = size, 2 = modified
    bool m_sortAscending = true;
    bool m_iconView = false;

    // What is selected, by name. The listing is sorted on every reload, so a
    // row index would point at whatever the sort moved into that position --
    // only the name stays with the file the click landed on.
    std::vector<U8String> m_selected;
    U8String m_anchor;                 // last clicked, for shift-click ranges

    // Absolute paths of the copied items.  They are also written to
    // ~/.cache/polluxdesk/files-clipboard (a mode word, then NUL-terminated
    // paths), so a second browser window -- a separate process -- can paste
    // what this one copied.  Empty means nothing has been copied.
    std::vector<U8String> m_clipboard;
    // A cut is pasted by moving, and is used up by that paste; a copy stays.
    bool m_clipboardCut = false;
    // What the running paste child is expected to create, the marker whose
    // arrival means it has finished, and the poll that is watching for it.
    // Only meaningful while m_pasteTimerId is non-zero.
    std::vector<U8String> m_pasteTargets;
    U8String m_pasteMarker;
    U8String m_pasteDir;        // directory the paste is writing into
    size_t   m_pasteTimerId = 0;
    int      m_pasteTriesLeft = 0;
    bool     m_pasteCut = false;   // this paste is a move
    // The trash move that had to run in a shell child -- an item on another
    // file system -- the sources it is expected to take away, and the marker
    // whose arrival means the child has finished.  Only meaningful while
    // m_trashTimerId is non-zero.
    std::vector<U8String> m_trashSources;
    U8String m_trashMarker;
    size_t   m_trashTimerId = 0;
    int      m_trashTriesLeft = 0;
    // A message that temporarily replaces the path in the status bar.  The
    // sequence number keeps an older message's expiry from clearing a newer
    // one that was shown before it fired.
    U8String     m_statusNote;
    unsigned int m_statusNoteSeq = 0;

    ui::VScrollBox* m_pFileList = nullptr;
    ui::HBox*       m_pHeaderRow = nullptr;
    ui::HBox*       m_pBreadcrumb = nullptr;
    ui::Label*      m_pStatusLabel = nullptr;
    ui::Label*      m_pSelectionLabel = nullptr;
    ui::VBox*       m_pSidebar = nullptr;

    ui::Button*     m_pBackButton = nullptr;
    ui::Button*     m_pForwardButton = nullptr;
    // Kept so the sorted column can carry its arrow.
    ui::Button*     m_pColumnButtons[3] = { nullptr, nullptr, nullptr };

    // The breadcrumb is a fixed row of slots rather than one button per path
    // segment. dui lays a control out when the layout pass runs, and adding
    // children to a live box does not re-run it -- so segments created on the
    // way into a directory would exist but never get a size. These are built
    // once at their final width and navigation only changes their text.
    static const int kCrumbSlots = 4;
    ui::Button* m_pCrumbButtons[kCrumbSlots] = { nullptr, nullptr, nullptr,
                                                 nullptr };
    U8String     m_crumbTargets[kCrumbSlots];
    // The "›" in front of each slot but the first, so a path that ends early
    // can take its separators with it.
    std::vector<ui::Label*> m_pCrumbSeps;
    // Control, not Button: the rows are ButtonHBox so they can hold an icon
    // and a label, and that is a different type. The paths sit alongside
    // rather than being read back off a tooltip.
    std::vector<ui::Control*> m_pPlaceButtons;
    std::vector<U8String>     m_placePaths;

    // The right-click menu: a floating panel inside the window, the same
    // technique the desktop shell uses for its dropdowns.
    ui::VBox* m_pContextMenu = nullptr;
    size_t    m_contextIndex = 0;

    // Rename is a small floating panel of its own rather than an edit field
    // swapped into a row: dui lays a control out once, so putting a field in
    // place of a row's label would need the whole pane re-measured, and the
    // rebuild would destroy the very field that is receiving the keystroke.
    // A panel is built once with the window and only moved and shown.
    ui::VBox*        m_pRenamePanel = nullptr;
    pollux::ImeRichEdit* m_pRenameEdit = nullptr;
    ui::Label*       m_pRenameError = nullptr;
    // The entry the panel is renaming, by name rather than by row: the listing
    // is sorted on every reload, so the position can move under the panel.
    U8String m_renameOriginal;
};

#endif // EXAMPLES_POLLUXDESK_FILES_FILES_FORM_H_
