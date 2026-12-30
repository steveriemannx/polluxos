# PolluxOS

[Documentation](docs/Summary.md) · [Build](docs/Build.md) ·
[Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) · [Roadmap](docs/Roadmap.md)

PolluxOS is a new operating system built on **FreeBSD 15.0-STABLE** with **dui**
(a cross-platform C++ UI library using XML-described layout + Skia rendering)
as its GUI framework. dui connects to the display stack through its native
**Wayland backend** (`-DDUI_ENABLE_WAYLAND=ON`).

The goal is a dd-able UEFI image: write `build/polluxos.img` to a USB stick or
disk and boot straight into the polluxdesk desktop shell (taskbar, launcher,
dui + Skia rendering).

## Desktop features

The desktop session is the small wlroots compositor in
`userland/polluxdesk/compositor` plus dui clients (`polluxdesk` shell,
`polluxdesk_launcher` login screen, `polluxdesk_spotlight`, files, settings,
activity, Wi-Fi, whiteboard). It deliberately follows macOS:

- **Menu bar** with working app menus (文件 / 编辑 / 显示 / 前往 / 窗口 / 帮助),
  status items, Control Centre, and a live clock.
- **Notification Centre / calendar**: clicking the clock opens the selected
  date, a month grid with working month arrows and a *today* button, and the
  (currently empty) notification list.
- **Spotlight**: `Alt+Space` or the menu-bar magnifier opens a search overlay
  for installed applications, system actions, and files under `$HOME`.
  Up/Down selects, `Enter` opens, `Esc` or a click outside dismisses it.
- **Control Centre** (top-right): light/dark/auto appearance, wallpaper,
  volume, screenshot and Spotlight shortcuts, Wi-Fi and battery status.
- **Power & automatic sleep**: Settings → 电源 shows charge, remaining time,
  battery health and cycle count, and configures the low-battery warning,
  display blanking, automatic system sleep, the Auto-Sleep Battery Level and
  a Low Power Mode switch separately for battery and mains. Low Power Mode
  lowers CPU frequency and panel brightness and caps idle timeouts at
  2/10 minutes on battery and 5/20 minutes on mains. The compositor tracks
  real input idleness (`ext-idle-notify-v1` and `idle-inhibit-v1` honoured),
  blanks the panel, and asks the root `pollux-powerd` helper to suspend; at
  the Auto-Sleep Battery Level the shell warns for 30 seconds and then sleeps.
  `scripts/enable-power-service.sh` installs the helper on a development
  machine.
- **Screenshots**: *文件 → 截屏* or the Control Centre button; full-screen via
  `grim`, region via `grim -g "$(slurp)"`. Files are saved to `~/Desktop` with
  a Finder-style name, followed by a notification toast.
- **Dock**: pinned apps, running-app indicators, minimized-window thumbnails,
  and a trash can whose right-click menu offers *open* and a confirmed
  *empty trash*. A running app that is not pinned grows a tile in launch
  order and hops once when it appears, and its icon comes from the same
  `.desktop` lookup the launchpad uses (`common/PolluxDesktopApps.h`), so the
  two never disagree about what an app looks like. The clicked icon gives one short bounce when an app is first
  launched, and not at all once its black running dot is showing -- just like
  the macOS Dock. The icons keep their size.
- **Window menu**: right-click any compositor-drawn title bar for minimize,
  zoom, fullscreen, left/right half-screen and close. The menu is drawn by the
  compositor, so it also works over client content.
- **Wine-compatible viewporter**: the compositor exposes `wp_viewporter`,
  which Wine 11's native Wayland driver requires. The scene graph already
  applies the viewport source box, so Wine's WinForms and WPF examples can run
  through `winewayland`.
- **About PolluxOS** (Apple-menu slot) and a keyboard-shortcuts panel, both
  drawn by the shell instead of a terminal.
- **Disk manager**: a Disk Utility-shaped window listing every disk and
  partition, a to-scale capacity map with the free space included, per-volume
  usage, and mount/unmount of the selected partition (`磁盘管理器` in the menu
  and Launchpad). Usage is `df -h`'s arithmetic -- `used / (used + avail)`, the
  root-only UFS reserve left out -- and shares its definition with the activity
  monitor (`userland/polluxdesk/common/PolluxDiskUsage.h`), so the two windows
  agree about the same volume.
- **File scanner**: `文件扫描` (`polluxdesk_space`), the column browser that
  ranks what fills a folder (`userland/polluxdesk/space/`). One walk reads the
  tree and keeps each directory's children ranked by size, so the left column
  fills while the walk runs and clicking a folder opens its children in the
  next column without reading the disk again. It never follows symlinks or
  crosses a mount point; at most 1000 rows per folder and 500k tree nodes per
  walk are kept (the counts and sizes stay exact).
- **Whiteboard**: `白板` (`polluxdesk_whiteboard`) is a pure-code dui drawing
  window (`userland/polluxdesk/whiteboard/`): freehand pen and eraser, eight
  colours, three widths, undo/redo, an undoable clear, autosave to
  `~/.local/share/polluxdesk/whiteboard/board.wbd`, and BMP export to
  `~/Desktop`. There is no layout XML; the canvas paints its own strokes and
  the toolbar is built in C++.

## Layout

| Path | Purpose | Build system |
| :--- | :--- | :--- |
| `base/freebsd-src/` | FreeBSD source (official GitHub mirror, submodule, stable/15) | bmake |
| `config/` | KERNCONF / src.conf / make.conf / rc.conf (build & runtime config) | — |
| `patches/` | Patches against base (git format-patch) | — |
| `userland/dui/` | dui library (submodule, Wayland backend) | CMake |
| `userland/polluxdesk/` | Desktop session: wlroots compositor, login screen (`polluxdesk_launcher`), dui shell, Spotlight, and apps | CMake |
| `overlay/` | Files copied verbatim into the rootfs (session scripts, boot branding, autologin `ttys`/`gettytab`, user `.zprofile`, helper services) | — |
| `docs/` | Engineering, verification, release and hardware documentation | — |
| `scripts/` | fetch / apply-patches / build / mkimage / run-qemu / check / setup-build-host / enable-time-service / enable-power-service | — |

## Development loop

Use a FreeBSD 15.x host or guest for base builds. See the [build guide](docs/Build.md)
for setup, targets, submodule handling and current image staging gaps. Run
`sh scripts/check.sh` on any POSIX host for the portable review gate. Verify a
staged image with the [UEFI boot and session test](docs/Testing.md) before
hardware testing.

## Display stack

```
FreeBSD DRM/KMS → polluxdesk-compositor (wlroots)
                         ↕ Wayland
                  PolluxDesk clients (dui + Skia)
```

- The FreeBSD kernel provides KMS/DRM and vt(4); the userland Wayland stack
  comes from ports/pkg; dui builds with `-DDUI_ENABLE_WAYLAND=ON`.
- `config/rc.conf` enables `seatd` and loads AMD/NVIDIA DRM modules. GPU kernel
  modules must be installed for the running FreeBSD release, and the user
  starting the compositor must belong to the `video` group.
- **GTX 1060 (Pascal) hosts:** use the NVIDIA 580 legacy driver branch
  with `nvidia-drm` built for the running FreeBSD kernel ABI. The 595 branch no
  longer supports pre-Turing GPUs. Check `uname -K` against the kmod's ABI
  before installing a prebuilt module; `overlay/boot/loader.conf` enables the
  required NVIDIA DRM modesetting.
  The Ryzen 5 2600 has no integrated GPU, so connect the monitor to the GTX
  1060, not the motherboard video outputs.
- A laptop with a Ryzen 4800H can appear to work through its Radeon iGPU even
  when its NVIDIA GPU is not usable by wlroots; successful laptop startup does
  not validate a Pascal-only desktop. For X11-only NVIDIA setups, use the
  `xfce-desktop` session rather than the wlroots DRM session.
- The greeter tries `/dev/dri/card0` first, then `/dev/dri/card1`. The standalone
  desktop launcher uses the reverse order. On the current hybrid
  laptop, `card1` is NVIDIA and `card0` is AMD; a one-GPU GTX 1060 host skips the
  missing `card1` and tries its NVIDIA `card0`. Override the order with the
  space-separated `POLLUX_DRM_DEVICES` environment variable. Module load order
  alone does not choose the GPU used by wlroots.
- The target disk layout is GPT with a FAT EFI partition and UFS2 root.
  There is no installer yet.

## Wi-Fi

The image ships the full 802.11 userland (`wpa_supplicant`/`wpa_cli`,
`ifconfig`'s 802.11 support, `/etc/rc.d/wpa_supplicant`) — `config/src.conf`
must never set `WITHOUT_WIRELESS`, which would strip all of it and make any
wireless card look like no card at all. `rc.d/pollux_wifi` runs after
`devmatch(8)` (which loads the driver module from the device ID) and before
`netif`, so the first wireless parent becomes `wlan0`; `ifconfig_wlan0="WPA
SYNCDHCP"` then starts the supplicant (with the control socket the desktop
needs) and DHCP. `etc/devd/pollux_wifi.conf` does the same for an adapter
plugged in after boot.

USB adapters whose drivers and firmware are in the base tree work out of the
box: RTL8188EU/RTL8192EU/RTL8192CU (`urtwn`, `rtwn_usb`) and
RTL8812AU/RTL8821AU (`rtwn_usb`). iwlwifi/rtw88/rtw89/mt76 cards need firmware
from the `net/wifi-firmware-*` ports, which image assembly does not install yet.

**Surface Pro 6:** the built-in Marvell AVASTAR 88W8897 has no FreeBSD driver
at all, so no build option can bring it up; Wi-Fi there means a USB adapter.
See [docs/surface-pro-6.md](docs/surface-pro-6.md).

## Updating FreeBSD upstream

Follow the [build guide](docs/Build.md) and [patch procedure](patches/README.md).
