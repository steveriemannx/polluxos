# PolluxOS historical implementation notes

This snapshot preserves earlier development context. Commands, paths, status
and rules below may be obsolete. Use the [current guide](../../AGENTS.md)
and [build documentation](../Build.md) instead.

## What is this

PolluxOS is a desktop operating system built on **FreeBSD 15.0-STABLE** with **dui**
(a C++ GUI library: XML-described layout + Skia rendering) as its GUI framework.
dui talks to the display stack directly via its **native Wayland backend**
(`-DDUI_ENABLE_WAYLAND=ON`).

Boot flow: kernel (vt/efifb or DRM) → init → getty auto-login on ttyv0 →
`.zprofile` starts the login screen (`polluxdesk_launcher`, a dui client) on the
wlroots compositor → after authentication the compositor adopts **polluxdesk**,
the dui-based desktop shell (taskbar/launcher, XML layouts under
`userland/polluxdesk/ui/`). The boot wiring lives in `overlay/etc/ttys`,
`overlay/etc/gettytab` and `overlay/home/shxu/.zprofile`.

The build produces a **dd-able UEFI image** (`build/polluxos.img`, GPT:
FAT EFI partition with loader.efi + UFS2 rootfs). No installer yet.

## Build system split (this is intentional — do not "unify" it)

| Component | Build system | Notes |
| :--- | :--- | :--- |
| `base/freebsd-src/` (submodule) | **bmake** | `make buildworld/buildkernel`, KERNCONF, src.conf |
| `userland/dui/` (submodule) | **CMake** | Native Wayland backend enabled |
| `userland/polluxdesk/` | **CMake** | Links against installed dui under `build/prefix` |
| top-level `Makefile` | plain make | Orchestration only; never reimplements the above |

## Key commands

```sh
make               # full chain: world → kernel → dui → polluxdesk → polluxos.img
make world         # buildworld (+ injects KERNCONF, applies patches)
make kernel        # buildkernel KERNCONF=POLLUXOS
make dui           # cmake configure/build/install dui into build/prefix
make wayst         # build the patched terminal into build/prefix/bin
make image         # assemble dd-able build/polluxos.img
make qemu          # boot the image in QEMU
sh scripts/fetch.sh && sh scripts/apply-patches.sh
```

**Constraint:** world/kernel builds must run **on FreeBSD** (official tooling
does not support cross-building base from macOS/Linux). Code edits can be made
on macOS; the default build host is a **physical SSD machine** running
FreeBSD 15.x (setup: `scripts/setup-build-host.sh`); a QEMU VM on macOS is the
fallback if the host disk allows (~40 GB).

## Hard rules

1. **Never edit `base/freebsd-src/` directly.** All base modifications must be
   `git format-patch` output in `patches/NNNN-desc.patch`, applied by
   `scripts/apply-patches.sh` (idempotent; skips already-applied patches).
   The kernel config is injected by copying `config/KERNCONF/$KERNCONF` into
   `base/sys/amd64/conf/` at build time — the submodule stays clean.
2. **Duo submodule updates:** bump the pinned commit in `base/freebsd-src` by
   fetching stable/15 (`git fetch origin stable/15 --depth 1`), or pin a fixed
   SHA in `config/base.sha`. Never merge upstream into a local branch in-tree.
3. **FreeBSD base ≠ X11/Wayland.** src.conf only controls base components
   (games/man/tests/...); the X11/Wayland userland stack is entirely
   ports/pkg-level (see `config/make.conf`).

## Layout

```
base/freebsd-src/   FreeBSD stable/15 (submodule, bmake)
config/             KERNCONF/POLLUXOS, src.conf, make.conf, rc.conf (build/runtime config)
patches/            base patches (git format-patch) + README
userland/dui/       dui submodule (tracks main; native Wayland backend)
userland/polluxdesk/  desktop components, one CMake target each:
                    polluxdesk (shell), polluxdesk_launcher (login screen),
                    polluxdesk-compositor (wlroots), polluxdesk_{apps,files,...}
userland/wayst/     terminal: vendored upstream + PolluxOS right-click menu patch
                    (GNU make; see README.polluxos.md; flags must match the port)
overlay/            files copied verbatim into the rootfs (session scripts,
                    boot branding, autologin ttys/gettytab, user .zprofile,
                    pollux-timed/pollux-powerd, wpa_supplicant.conf)
scripts/            fetch.sh, apply-patches.sh, build.sh, mkimage.sh, run-qemu.sh,
                    enable-time-service.sh, enable-power-service.sh
docs/               hardware notes: surface-pro-6.md (Wi-Fi, dd to the SSD)
```

## Current status / TODO

- dui submodule: tracked on `main`; bump the pinned commit (and
  `userland/dui`) only through commits, never in-tree edits
- polluxdesk: dui desktop shell (dock, menu bar, Launchpad, Spotlight, panels);
  the login screen is `polluxdesk_launcher` (`userland/polluxdesk/launcher/`),
  a standalone dui client the greeter compositor runs as its startup client.
  Logout always goes through it (`--logout` in the shell)
- dui themes: PolluxOS is a FreeBSD distribution, so the target product is
  selected with dui's `DUI_OS_POLLUXOS` CMake option rather than by the OS
  (it also controls the caption-bar default). With it, dui's runtime default
  theme is `themes/polluxos` instead of `themes/freebsd` and the examples embed
  `themes/polluxos` too; a plain FreeBSD build keeps `themes/freebsd`. `make dui`
  and `make userland` both pass `-DDUI_OS_POLLUXOS=ON`, and an installed dui
  package carries the macro to the applications that link it. The PolluxOS
  components additionally select the theme explicitly
  (`userland/polluxdesk/common/PolluxTheme.h`, embedded `themes/polluxos`).
- login transitions: the compositor swaps login <-> session as a hard cut at
  constant brightness. The incoming side paints out of view (the session windows
  disabled, the login page lowered behind the wallpaper) while a
  frame-callback pump (`transition_timer` in the compositor) keeps dui painting;
  the launcher holds the login page until the desktop paint marker, which waits
  for each shell window's first painted frame (the pump keeps them painting while
  hidden), for the compositor's dock plate to exist (the shell publishes the dock
  area on its first paint) and for a short settle
  (`POLLUXDESK_SESSION_SETTLE_SECONDS`, 150 ms), so only a finished surface is
  ever swapped in; Return -> desktop is ~0.3-0.6 s on the 1080p panel. Both
  swaps force a full-output redraw (`server_force_full_damage`): the login page
  is transparent, so a swap that only damages the page's own pixels leaves the
  previous frame's dock visible through it for one frame. Logout is a handshake: the shell
  waits for the compositor's `polluxdesk-login-ready` marker (written when the
  login page is on screen) before closing its window, so the session is never
  taken down before the login page is up (a bare wallpaper gap or an overlap
  otherwise). The greeter tries card0 (the panel)
  before card1 (the discrete GPU, whose backend exits cleanly when it has no
  enabled output)
- boot wiring: `overlay/etc/ttys` (`ttyv0` = `getty auto`) +
  `overlay/etc/gettytab` (the `auto`/`al=shxu` entry) auto-login the desktop
  user, whose `overlay/home/shxu/.zprofile` starts the login screen. Image
  assembly still has no user/password creation step (bsdinstall-based installer
  is future work), so an image built today needs the account set up by hand
- wayst: vendored and patched with a right-click Copy/Paste/Select All menu;
  `make wayst` builds it over the package binary (`userland/wayst/README.polluxos.md`)
- session shell: wayst only execs `$SHELL`, so the prompt is whatever shell that
  is. The desktop's login client scrubs the environment it inherited
  (`SHELL=/bin/sh`, no `ENV`), which left every terminal with sh(1)'s bare `$ `
  instead of the user's prompt. `polluxdesk` repairs that once at startup
  (`common/PolluxSessionEnv.h`: `SHELL` from the password database, `ENV` →
  `~/.shrc`), so every process the desktop launches sees a login session's
  shell environment. The shipped zsh prompt (`overlay/home/shxu/.zshrc`) is
  macOS-style — `user@host dir %`, e.g. `shxu@polluxos ~ %` — instead of the
  old `host:/full/path%`.
- compositor primary selection: implemented (`zwp_primary_selection_device_manager_v1`)
  so mouse-selection / middle-click paste works
- compositor viewporter: implemented (`wp_viewporter`), required by Wine 11's
  native Wayland driver (`winewayland.drv`); WinForms and WPF have been run
  through `winewayland` with it
- compositor choice (weston vs sway) undecided; `config/rc.conf` has commented templates
- time: Settings → 「日期与时间」 sets the clock/time zone/NTP. The desktop's
  zone is a `TZ` value in `~/.config/polluxdesk/settings.conf` (no root, applies
  within a second); the system-wide half (clock, `/etc/localtime`, sntp) runs in
  `overlay/usr/local/sbin/pollux-timed`, started by `overlay/etc/rc.d/pollux_timed`
  (`pollux_timed_enable="YES"` in `config/rc.conf`), and is requested over a FIFO
  in `/var/run/pollux-timed`. Dev machines can install it with
  `scripts/enable-time-service.sh`.
- power: Settings → 「电源」 shows charge/remaining time/health and writes the
  policy keys in `settings.conf` (`battery_warn`, `battery_critical`,
  `display_sleep_battery/ac`, `sleep_battery/ac`, `low_power_mode`; minutes,
  0 = never). Low Power Mode lowers CPU frequency and panel brightness through
  `pollux-powerd` and caps idle timeouts at 2/10 minutes on battery and 5/20
  on mains. `battery_critical` is the Auto-Sleep Battery Level (default 5%);
  the shell warns for 30 seconds and then sleeps. The compositor owns idle
  detection: it calls
  `wlr_idle_notifier_v1_notify_activity()` from key/pointer events, honours
  `ext-idle-notify-v1`/`idle-inhibit-v1`, blanks outputs after the display
  timeout and sends `suspend` after the sleep timeout. The shell handles the
  low-battery toast and the 30-second critical-battery grace period. Privileged
  sleep/hibernate/shutdown runs in `overlay/usr/local/sbin/pollux-powerd`
  (`/var/run/pollux-powerd` FIFO, fixed operation allow-list), started by
  `overlay/etc/rc.d/pollux_powerd` (`pollux_powerd_enable="YES"`). Dev
  machines can install it with `scripts/enable-power-service.sh`.
- input method: 拼音 works in two layers. dui windows compose in the text
  control (`common/PolluxIme.h`, used by Settings/Spotlight/Wi-Fi); every other
  Wayland client (Chromium/Electron, GTK, Qt, Firefox) gets it from the
  compositor, which implements `zwp_text_input_v3` and draws the candidate
  strip itself (`userland/polluxdesk/compositor`, generated table
  `pinyin_table.h`). Both layers share one dictionary
  (`common/PolluxPinyinData.h`, generated by `scripts/build-pinyin-dict.py`
  from MIT-licensed pinyin/jieba data plus `common/pinyin-curated.txt`) and one
  switch (`input_source` in `settings.conf`; Ctrl+Space or the menu-bar 拼/A
  button). The dictionary holds ~40,000 keys and each syllable up to 40
  candidates; both layers page nine at a time with `+`/`-` (or PageDown/PageUp)
  and the strip shows `2/5 +`. Chromium/Electron only sends `enable` when it is
  started with `--enable-wayland-ime`; terminals (wayst) cannot take this text
  at all.
- docs: `polluxdesk_docs` (`userland/polluxdesk/docs/`) renders a Markdown file
  in its own window; the Help menu opens `README.md` and dui's `docs/Summary.md`
  in it, falling back to `cat` in wayst only when the binary is missing.
- disks: `polluxdesk_disks` disk manager (`userland/polluxdesk/disks/`):
  disk/partition inventory from `geom`/`gpart`/`fstyp`, a to-scale capacity
  map, per-volume usage, and mount/unmount of the selected partition (needs a
  passwordless `sudo -n`/`doas -n`; no format or partition editing by design).
  Usage is df's arithmetic (`used / (used + avail)`), shared with the activity
  monitor through `common/PolluxDiskUsage.h`
- file scanner: `polluxdesk_space` (`userland/polluxdesk/space/`, 文件扫描):
  a left-to-right column browser over a cached tree. One `fts(3)` walk reads
  the folder once and keeps every directory's children ranked by size; the
  left column fills while the walk runs, and clicking a folder opens its
  children in the next column without reading the disk again. Only a sidebar
  place, up above the scanned root, and 重新扫描 start another walk. At most
  1000 rows per folder and 500k tree nodes per walk
  (`POLLUX_SPACE_MAX_NODES` lowers the cap for tests); the walk still totals
  everything. `POLLUX_SPACE_TRACE=1` prints the tick trace and each column
  open/collapse with its build time
- whiteboard: `polluxdesk_whiteboard` (`userland/polluxdesk/whiteboard/`, 白板)
  is a pure-code dui app (no layout XML): freehand pen/eraser on one
  self-painting canvas, eight colours, three widths, undo/redo and an undoable
  clear. Strokes are saved as vectors in
  `~/.local/share/polluxdesk/whiteboard/board.wbd`; a 350 ms timer writes a
  dirty board through a temporary file plus rename, and the window flushes a
  pending save on close. It is listed in Launchpad, Spotlight and the shell
  menus, with a running icons entry. `导出`/Ctrl+E writes a BMP to `~/Desktop`
  (the screen chrome and empty-canvas hint are not part of the document).
- wifi: the 802.11 userland is part of the product — `config/src.conf` must keep
  `MK_WIRELESS` on. `WITHOUT_WIRELESS=yes` removes `wpa_supplicant`/`wpa_cli`,
  ifconfig's 802.11 support (`ifieee80211.c`) and `/etc/rc.d/wpa_supplicant`,
  after which every wireless card reads as "no wireless NIC" in the desktop
  (the window only looks for `wlan*` interfaces). Boot order matters too:
  `overlay/etc/rc.d/pollux_wifi` is `REQUIRE: devmatch` + `BEFORE: netif`,
  because the modern drivers (rtwn_usb, urtwn, iwlwifi, rtw88/rtw89, mt76) are
  modules that devmatch loads while rc is still starting — run before devmatch
  and `net.wlan.devices` is empty, so no `wlan0` is ever created.
  `overlay/etc/devd/pollux_wifi.conf` plus `/usr/local/sbin/pollux-wifi-hotplug`
  do the same for an adapter plugged in after boot (devd starts after netif).
  China 2.4GHz channels 12/13: FreeBSD maps the country code CN to the ROW
  regdomain, whose 2.4GHz band stops at channel 11. A Chinese phone hotspot
  on channel 13 is then never seen (the Wi-Fi window shows an empty scan,
  not a failed authentication). `patches/0001-regdomain-cn-apac.patch` maps
  CN to APAC (channels 1-13 and the 5GHz ranges used in China) and
  `config/rc.conf` sets `ifconfig_wlan0="... country CN"` so the interface
  actually uses that mapping.
  Surface Pro 6: the built-in Marvell AVASTAR 88W8897 has **no** FreeBSD driver
  (`mwifiex` was never ported; base only has `mwl(4)` for the older 88W8363), so
  no build option can bring it up — Wi-Fi on that machine means a USB adapter.
  See `docs/surface-pro-6.md`. USB chips with drivers and firmware in the base
  tree: RTL8188EU/RTL8192EU/RTL8192CU (`urtwn`/`rtwn_usb`),
  RTL8812AU/RTL8821AU (`rtwn_usb`); iwlwifi/rtw88/rtw89/mt76 need the
  `net/wifi-firmware-*` packages, which image assembly does not install yet.
- build chain gaps (as of this commit): `make userland` builds only the
  `userland/polluxdesk` cmake tree, and that tree has no `install()` rules, so
  `cmake --install` puts no desktop binaries in `build/prefix`; the compositor
  (`userland/polluxdesk/compositor`) is not part of that tree at all and is
  configured/built separately (`cmake -S userland/polluxdesk/compositor
  -B build/polluxdesk/compositor -DDUI_ROOT=<abs>/build/polluxdesk`), landing
  `build/polluxdesk/bin/polluxdesk-compositor`. Until those are wired in,
  `make image` cannot produce a bootable desktop without manual steps.
- installer: none; dd-able image only (image-side only; plan: bsdinstall-based later)
