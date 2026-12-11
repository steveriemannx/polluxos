# PolluxOS 文件扫描

`polluxdesk_space` answers one question: **what is filling this folder?** It
walks a directory tree once and shows the answer as a column browser: the
scanned folder's children in the left column, ranked by the space they take.
Clicking a folder opens its children in the next column to the right, and so
on. The walk is the only read of the disk. Every level after it is a lookup
into the tree that walk already built, so changing folders does not start
another scan.

It used to be a tab inside the disk manager, and before this change it showed
one folder at a time and threw the walk away when you opened a subfolder. On
a big tree that meant a minute per level. Keeping the tree is what makes
drilling down free; the left-to-right layout is what shows where you are in
the hierarchy.

## What is on screen

- **Sidebar** -- 主目录, 文件系统 and every mounted volume (mounted volumes
  show their capacity percentage, computed the same way `df` does; see
  `../common/PolluxDiskUsage.h`). Choosing a place starts a **new** walk: it
  is a new root, and its tree was never read.
- **Path card** -- the folder open at the right edge, the up button and
  重新扫描. The up button collapses one level; when only the left column is
  open it scans the parent folder (again, a tree that was never read).
- **Live card** -- while the walk runs: the child whose subtree is being read,
  with its size climbing and a strip that sweeps. After it: the selected row
  with its size, share and date.
- **Columns** -- one per level. A column header shows the folder's name and
  total size. A row shows the icon, the name, a bar for the row's share of
  that folder and the size; the modification date and the item count are in
  the tooltip. A column lists at most 1000 rows.
- **Status bar** -- how many children have been listed, how many levels are
  open, and either the entry being read or the selected path.

## One walk, every level

The walk runs on its own thread and publishes each top-level child **the
moment that child's subtree is complete**. `fts(3)` walks depth-first, so
"the next top-level name appears" is exactly "the previous child is done" --
there is no guessing and no half-finished size in a row. What each published
child carries is the whole subtree below it, with every directory's children
already ranked by size. That is the difference that removes the re-scan:

- the left column fills while the walk runs, one finished top-level child at a
  time;
- every row that is on screen is already complete, so clicking it opens the
  next column at once -- even in the middle of a long walk;
- opening a level, going back up, and opening a sibling all read from the
  cached tree, never from the disk.

Only three actions read the disk again: choosing a sidebar place, pressing up
in the leftmost column (scan the parent), and 重新扫描.

## Sharing and caps

- **Shares appear when the walk ends for the left column.** A percentage of a
  total that is still growing means nothing, so while the walk runs the bars
  in the left column stay empty and the size column carries the reading. The
  left column is rebuilt in size order when the walk finishes. A column
  opened from the cached tree already knows its folder's total, so its bars
  are available immediately.
- **At most 1000 rows per folder.** The child count and the folder's size are
  exact; the tail is folded into the size and is not listed. The column says
  so at the bottom.
- **At most 500,000 tree nodes per walk** (`MaxNodes()`). Past that the sizes
  are still exact, but the structure below the last recorded folder is not
  kept, and the column says so. This is what keeps a walk of `/` or a home
  directory with a huge build tree from pinning the whole directory tree in
  memory. `POLLUX_SPACE_MAX_NODES` lowers the cap for a test run.
- `POLLUX_SPACE_TRACE=1` prints the trace used to verify all of this: the
  row/column count per tick while walking, and every column open/collapse
  with its build time.

## Keyboard

- ↑ / ↓ move the selection in the rightmost column;
- → or Return opens the selected folder;
- ← collapses one level (the up button's first job);
- a double click on a file opens the file manager at its folder.

## What it does not do

- It never follows symlinks and never crosses a mount point
  (`FTS_PHYSICAL | FTS_XDEV`), so scanning `/` does not wander into `/tmp`,
  `/dev` or another filesystem.
- It does not delete anything. It is a viewer; removals belong to the file
  manager.
- Entries it cannot read are counted (`N 项无法读取`) instead of aborting the
  walk -- a scan of `/` as a normal user will always hit a few.

## Build and run

```sh
make userland                                  # builds build/polluxdesk/bin/polluxdesk_space
build/polluxdesk/bin/polluxdesk_space          # start at $HOME
build/polluxdesk/bin/polluxdesk_space /usr/local
```

It is registered in the File menu as **文件扫描**, in the Launchpad, in
Spotlight, and the dock gets a running-app tile automatically.

## Files

| File | Role |
| :--- | :--- |
| `SpaceData.h/.cpp` | the `fts(3)` walk and the cached tree: one thread, live counters, a completed subtree published with every top-level child, one final sorted result. No dui types. |
| `SpaceWidgets.h/.cpp` | `ShareBar` (a row's share of its folder) and `ScanStrip` (the sweeping "still reading" bar). |
| `SpaceForm.h/.cpp` | the window: sidebar, path card, live card, the column strip, status bar. |
| `main.cpp` | `DUI_APP_ENTRY_ARGS` wrapper. |
| `../common/PolluxDiskUsage.h` | the shared volume arithmetic and size formatting used by the sidebar and by the disk manager. |
