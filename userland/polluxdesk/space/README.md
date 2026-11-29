# PolluxOS 文件扫描

`polluxdesk_space` answers one question: **what is filling this folder?** It
walks a directory tree once, ranks its immediate children by the space they
take, and shows the walk *while it runs* instead of after it.

It used to be a tab inside the disk manager. It is its own app now because the
two answer different questions on different timescales: the disk manager reads
a mount table in milliseconds, a walk over `/usr/local` takes a minute and
should not make a disk tool look frozen. The disk manager links to this window
where it makes sense (a volume's place in the sidebar), and this window links
back by opening the file manager.

## What is on screen

- **Sidebar** -- 主目录, 文件系统 and every mounted volume (mounted volumes
  show their capacity percentage, computed the same way `df` does; see
  `../common/PolluxDiskUsage.h`).
- **Path card** -- the folder being read, an up button, and 重新扫描.
- **Live card** -- the child whose subtree is being walked right now, with its
  size and file count climbing and a strip that sweeps while the walk runs.
- **Table** -- one compact row per finished child: name, the space it takes,
  its share of the folder, and the newest modification time below it.  Rows
  are 34 px because the list is the point: a folder of a few thousand entries
  should not be a scrolling exercise.  How many items a folder holds (and the
  apparent size) is in the row's tooltip, not on a second line.
- **Status bar** -- how many children have been listed, and the entry being
  read.

## Progressive display

The scanner publishes each top-level child **the moment that child's subtree
is complete**. `fts(3)` walks depth-first, so "the next top-level name appears"
is exactly "the previous child is done" -- there is no guessing and no
half-finished size in a row. The window polls the scanner every 120 ms and
appends the finished rows, so a big folder fills in as it is read:

```
rows=4 found=4 running=1
rows=8 found=8 running=1
rows=32 found=32 running=1
rows=184 found=184 running=1
rows=185 found=185 running=0     <- final, sorted by size
```

`POLLUX_SPACE_TRACE=1` prints that trace; it is how the progressive behaviour
is verified.

Two deliberate choices:

- **Shares (占比) appear only when the walk ends.** A percentage of a total
  that is still growing means nothing, so while the walk runs the column says
  `—` and the size column carries the reading. The final table is rebuilt in
  size order, which is the ranking the window exists to show.
- **At most 1000 rows.** The count of children is exact, the tail is simply
  not listed (the status bar says so). A folder with thousands of children
  makes a list nobody scrolls, and the cap keeps the one-shot final rebuild
  small -- the walk itself still totals everything.

The footer exists for folders with few, huge children: scanning `/` publishes
one row per top-level directory, minutes apart, and the footer is what shows
that the walk is alive between them.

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
| `SpaceData.h/.cpp` | the `fts(3)` walk: one thread, live counters, completed children published as they finish, one final sorted result. No dui types. |
| `SpaceWidgets.h/.cpp` | `ShareBar` (a row's share of the folder) and `ScanStrip` (the sweeping "still reading" bar). |
| `SpaceForm.h/.cpp` | the window: sidebar, path card, live card, ranked table, status bar. |
| `main.cpp` | `DUI_APP_ENTRY_ARGS` wrapper. |
| `../common/PolluxDiskUsage.h` | the shared volume arithmetic and size formatting used by the sidebar and by the disk manager. |
