# PolluxOS Compositor

A small Wayland compositor for FreeBSD built on **wlroots 0.20** with a
macOS Big Sur / Sonoma look. The desktop UI (menu bar, dock) is drawn by the
dui `polluxdesk` client; the compositor itself owns outputs, input, the
wallpaper and every window's **server-side titlebar**.

## Architecture

```
wl_display (wayland-server)
└── wlr_backend (DRM / Wayland nested / headless)
    └── wlr_scene graph
        ├── background tree        # compositor-drawn smooth 128-step Big Sur gradient
        ├── PolluxOS Desktop       # dui client, fullscreen, borderless, bottom
        ├── PolluxOS Dock          # dui client, transparent, above apps
        ├── PolluxOS MenuBar       # dui client, 30px, grows for popovers
        ├── app window tree        # one per xdg_toplevel
        │   ├── soft shadow pixmap # compositor-generated quadratic falloff
        │   ├── titlebar rect      # compositor-drawn (macOS/Windows style)
        │   │   ├── red close button
        │   │   ├── yellow minimize button
        │   │   └── green fullscreen button
        │   └── content tree       # client surface only
        └── overlay                # Launchpad / Spotlight, top-most, centered
```

- xdg-decoration mode is forced to `SERVER_SIDE`: applications never draw their
  own titlebar, they only draw content.
- Clicking a titlebar drags the window; dragging the four edges or corners
  resizes it; traffic lights close / minimize (scratchpad) / fullscreen the
  window. F11 toggles fullscreen and Alt+F10 toggles maximize.
- Right-clicking a titlebar opens a compositor-drawn window menu: minimize,
  zoom, fullscreen, left/right half-screen and close. It is modal (Escape or a
  click outside dismisses it) and its tiling respects the menu bar and dock
  work area.
- Fullscreen covers the dock. Moving the pointer to the top edge reveals the
  desktop menu bar and the application's traffic lights; moving away hides them.
- The dui desktop shell is recognized by its Wayland title
  (`PolluxOS Desktop`) and is kept borderless behind every app window.
- Overlays (`PolluxOS Launchpad`, `PolluxOS Spotlight`) are borderless, centered
  above every app, dismissed by Escape or a click outside, and never listed in
  `state.conf`.
- The compositor advertises `wp_viewporter`. Wine 11's native Wayland driver
  requires it; the wlroots scene graph consumes the viewport source box, so
  surfaces can be clipped/scaled correctly. With this enabled, Wine's
  WinForms and WPF examples run through `winewayland` under PolluxOS.
- `Alt+Tab` cycles windows and restores minimized ones. `Alt+Space` toggles
  Spotlight; the compositor finds `polluxdesk_spotlight` next to itself (or via
  `POLLUXDESK_BINDIR` / `/usr/local/bin`).
- On a headless session the seat advertises virtual input as soon as
  `POLLUX_VIRTUAL_INPUT=1` is set, and a keyboard attached after a window was
  mapped re-enters the active window — without these, `wlrctl`/`wtype` drive a
  cursor and keyboard that no client ever sees.

## Build (FreeBSD)

The wlroots package on this host is `wlroots020-0.20.2`; its pkg-config file
has dependency-version metadata newer than the installed wayland 1.23. The
example's CMakeLists therefore locates `wlroots-0.20` manually and uses
pkg-config for `wayland-server`, `pixman-1` and `xkbcommon`.

```sh
cmake -S . -B build
cmake --build build --target polluxdesk-compositor
```

Output: `bin/polluxdesk-compositor`.

## Run / test

Nested inside an existing Wayland session:

```sh
WLR_BACKENDS=wayland WLR_RENDERER=pixman \
  ./bin/polluxdesk-compositor \
  -s 'foot & sleep 1; ./bin/polluxdesk'
```

Full sessions:

- login: `scripts/sessions/polluxdesk-compositor-greeter`
- desktop: `scripts/sessions/polluxdesk-compositor-desktop`

## License

MIT. Dependency stack: wlroots (MIT), wayland (MIT), pixman (MIT),
xkbcommon (MIT), dui (MIT), Skia (BSD). No GPL or LGPL components are used
by this compositor.

## Input method

The compositor is the desktop's system-wide 拼音 input method. It publishes
`zwp_text_input_v3`, takes the keys while a client text field holds focus, draws
the candidate strip under the caret, and commits the chosen word back. This is
what makes typing work in Chromium/Electron, GTK, Qt and Firefox windows; dui's
own text fields compose inside the app instead (`common/PolluxIme.h`), because
dui's Wayland backend does not implement text-input.

- dictionary: `pinyin_table.h`, generated from
  `../common/PolluxPinyinData.h` by `scripts/gen-pinyin-table.py`; roughly
  40,000 keys (every syllable plus the common words) and up to 40 candidates
  for one syllable
- candidates are paged nine at a time: `+` / `=` / PageDown for the next page,
  `-` / PageUp for the previous, `1`..`9` for the visible row. The strip shows
  `2/5 +` while there are pages left
- input source: `input_source` in `~/.config/polluxdesk/settings.conf`
  (Ctrl+Space while a text field has focus toggles it and rewrites the file)
- Chromium/Electron apps must be launched with `--enable-wayland-ime`, else they
  never send `enable` and the compositor leaves their keys alone.
