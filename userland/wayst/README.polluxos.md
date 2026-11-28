# wayst (PolluxOS fork)

Vendored copy of wayst, the terminal emulator used by the PolluxOS desktop,
with a small patch set on top. Upstream is <https://github.com/91861/wayst>;
this snapshot is the one the FreeBSD port (`x11/wayst`, `g20260608`) packages,
commit `51a1c97`.

The build is driven by the top-level Makefile:

```sh
make wayst          # builds userland/wayst/wayst and installs it to build/prefix/bin
```

`mkimage.sh` copies `build/prefix` into `/usr/local`, so the built binary
replaces the package's `wayst` in the image.

## Build flags

`Makefile` is patched to build like the FreeBSD port does:

```make
CFLAGS ?= -O2 -pipe
CFLAGS += -std=c18 -MD
LDFLAGS =
```

Upstream's release flags include `-fshort-enums`, `-ffast-math` and
`-flto=auto`. `-fshort-enums` changes enum sizes and breaks the ABI with
system libraries; a binary built with it segfaults in fontconfig
(`FcFontSetAdd`) while wayst resolves its fonts at startup. The same patch
that the port carries applies here.

## PolluxOS changes

* **Right-click context menu** (`src/menu.c`, `src/menu.h`): Copy, Paste and
  Select All. `Copy` is greyed out unless there is a selection; `Select All`
  selects the whole scrollback; actions also publish PRIMARY selection, so a
  middle-click right after works.
  * Right-click opens the menu. Shift+right-click keeps upstream's
    "extend selection" behaviour, and programs that track the mouse keep
    receiving the button.
  * Escape, a click outside, focus loss, resizing or scrolling close it.
  * The menu is rasterized on the CPU with the terminal's own freetype face
    and drawn by the renderer as one RGBA overlay texture
    (`Gfx_draw_overlay_rgba`, implemented in `src/gfx_gl2.c`).
* `Vt_select_all()` (`src/vt_select.c`) backs the Select All item.
* `main.c` owns the menu state, hit-testing and the clipboard actions
  (`App_open_menu`, `App_menu_action`, `App_close_menu`).

Everything else is upstream code as packaged by the port.
