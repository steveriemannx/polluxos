# 白板

`polluxdesk_whiteboard` is PolluxOS's whiteboard: a pure-code dui window with a
freehand canvas, pen/eraser tools, eight colours, three pen sizes, undo/redo,
autosave and BMP export.  It is a regular floating Wayland client; the
compositor draws its title bar, like every other PolluxOS app.

## Features

- **Freehand drawing** with Catmull-Rom-smoothed strokes (`画笔`, `B`).
- **Eraser** (`橡皮`, `E`); the board is white, so erasing is a white stroke in
  the same history, and undo brings the covered ink back.
- **Eight colours** and **three widths** (`细 / 中 / 粗`).  Picking a colour while
  the eraser is selected switches back to the pen.
- **Undo / redo** (`Ctrl+Z`, `Ctrl+Shift+Z` or `Ctrl+Y`), 256 actions deep.
- **Clear** (`清空`) is itself undoable.
- **Autosave** after every completed stroke (a 350 ms timer writes whenever the
  document is dirty; `Ctrl+S` forces it immediately) to
  `~/.local/share/polluxdesk/whiteboard/board.wbd`.
- **Restore on startup** from that same file, or from the path given as
  `argv[1]` (for a desktop entry or a direct invocation).
- **Export** (`导出`, `Ctrl+E`) to a BMP image on `~/Desktop`, named
  `whiteboard-YYYYMMDD-HHMMSS.bmp` (a suffix is added if that name is taken).
- **Appearance**: reads `settings.conf` once at startup and follows the
  desktop's light/dark appearance and accent colour for the chrome; the paper
  itself stays white, as a whiteboard should.

The canvas is the only custom-painted control.  Strokes are stored as vector
points, not pixels, so undoing is cheap and exporting at the canvas's 1x
logical size stays crisp.  Drawing uses dui's Skia `IPath`/`IPen` interfaces;
the screen path scales pen widths with the window DPI, while the exported
image uses the saved logical widths at 1x.

## Source layout

| File | Role |
| :--- | :--- |
| `WhiteboardDocument.h/.cpp` | stroke model, text-format persistence, colour helpers |
| `WhiteboardCanvas.h/.cpp` | pointer handling, smoothed drawing, history, BMP export |
| `WhiteboardForm.h/.cpp` | pure-code toolbar, palette, status line, shortcuts, autosave timer |
| `main.cpp` | `DUI_APP_ENTRY_ARGS` entry point and resource startup |
| `CMakeLists.txt` | executable target with embedded PolluxOS theme resources |

Pure code mode is used everywhere: `GetSkinFolder()` and `GetSkinFile()` are
empty and the whole control tree is built with ordinary `new ui::...` calls.
There is no `whiteboard.xml`, no generated layout.

## Document format

`board.wbd` is deliberately readable text:

```text
polluxdesk-whiteboard 1
stroke pen #FF1D1D1F 4.00 22 594.00,140.00 595.00,141.00 ...
stroke eraser #FFFFFFFF 39.00 9 350.00,231.00 297.00,360.00 ...
```

A stroke field is `tool colour width point-count x,y ...`, all in logical
canvas pixels relative to the paper's top-left corner.  The loader rejects
unknown versions, malformed records, impossible point counts and coordinates
outside a sane range without disturbing the file on disk.  Saves go through a
temporary file, `fsync`, and `rename`, because a crash while autosaving must
not leave the previous complete board half-written.

A 350 ms timer checks for changes and writes a dirty board; it only writes
when there is something to save.  Closing the window flushes a pending save
first.  Undo history is intentionally not persisted: reopening a board gives
you its finished strokes, not the ability to undo yesterday's work.

## Known limits

- A window has one document; the normal launch uses the per-user autosave.  A
  different board is opened by passing a file to `argv[1]`.
- Two simultaneous windows on the same board file each keep their own in-memory
  copy and the last save wins.  The app is not a multi-window document editor.
- Window size, tool selection and undo history are not persisted.  The saved
  strokes keep their original canvas coordinates, so opening the same board in
  a smaller window can clip the outer part of the drawing.
- Export is BMP at the canvas's 1x logical size, to `~/Desktop`; there is no
  file chooser and no PNG encoder in this window.

## Build and run

```sh
cmake --build build/polluxdesk --target polluxdesk_whiteboard -j8
build/polluxdesk/bin/polluxdesk_whiteboard
build/polluxdesk/bin/polluxdesk_whiteboard /tmp/my-board.wbd
```

The target is part of the `userland/polluxdesk` CMake tree, and `make userland`
builds it with the other desktop apps.  The app is listed in Launchpad
(`白板`), Spotlight and the shell's `文件`/quick menus; the Launchpad tile and
the Dock's running tile use the theme's generic embedded app icon, so the
desktop needs no extra theme asset for it.

## Tests

The document model has no UI dependencies.  From the repository root:

```sh
c++ -std=c++20 -Iuserland/polluxdesk/whiteboard \
    userland/polluxdesk/whiteboard/tests/WhiteboardDocumentTest.cpp \
    userland/polluxdesk/whiteboard/WhiteboardDocument.cpp \
    -o /tmp/whiteboard_document_test
/tmp/whiteboard_document_test
```

The test covers a round trip through `Save`/`Load`, eraser and single-point
strokes, colour parsing, and rejecting malformed files.  On the desktop, draw a
few strokes, leave the window open for half a second, then reopen it and check
that the strokes return; `ls ~/.local/share/polluxdesk/whiteboard/board.wbd` is
the quickest proof that autosave ran.
