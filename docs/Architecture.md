# PolluxOS architecture

## Current boot and session path

The target is an amd64 GPT disk with a FAT EFI system partition and UFS2 root.
FreeBSD starts init and getty. The [tty configuration](../overlay/etc/ttys)
and [getty profile](../overlay/etc/gettytab) select a fixed local account.
Its [login profile](../overlay/home/shxu/.zprofile) starts the graphical path.
The wlroots compositor hosts `polluxdesk_launcher`, which checks the current
account using PAM, and then the desktop shell. This assumes a provisioned
account. It does not establish isolated multi-user login or secure screen lock.

| Owner | Responsibilities |
| --- | --- |
| FreeBSD base and `config/` | Kernel, boot configuration, base utilities, device discovery and rc ordering |
| `overlay/` | Image defaults, session startup, rc.d scripts and privileged helpers |
| `userland/polluxdesk/compositor/` | Outputs, seats, focus, scene graph, decorations, idle policy, Wayland protocols and session visibility |
| `userland/dui/` | Framework controls, rendering, layout, themes and native client integration |
| `userland/polluxdesk/shell/` | Desktop surfaces, menus, Dock, panels and desktop actions |
| `userland/polluxdesk/common/` | Shared settings, translation, input data and app discovery |
| Component directories under `userland/polluxdesk/` | Individual clients and their domain logic |
| `userland/wayst/` | Vendored terminal with [local changes](../userland/wayst/README.polluxos.md) |

## Contracts to preserve

- Session transitions coordinate first paints and readiness markers. Keep the
  outgoing surface until the incoming side is ready; verify full redraw and
  input focus. Define timeout, stale-marker and client-crash behavior on changes.
- Settings are shared through `~/.config/polluxdesk/settings.conf`. Document
  key types, units, defaults, valid ranges and live reload behavior. Preserve
  unrelated keys and handle concurrent writes and interrupted saves.
- The compositor tracks idle activity and inhibition; the shell handles battery
  warnings. `pollux-powerd` and `pollux-timed` receive privileged requests via
  FIFOs under `/var/run`; both enforce a fixed operation allow-list and bounded
  request input. Peer-credential authentication and per-caller authorization on
  those endpoints remain an open P0 item; review changes against
  [Security](../SECURITY.md).
- Wi-Fi setup runs after `devmatch` and before `netif`; devd handles hotplug.
  Preserve base wireless tools as well as the driver and firmware dependencies.
- dui text controls and the compositor's text-input-v3 path share input settings
  and dictionary data. Verify both paths when changing composition or paging.

## Requirements for new work

Applications select their GUI and system dependencies independently. The
[PolluxKit boundary](PolluxKit.md) applies to new system API candidates even
while they live in `userland/polluxdesk/common/`. That directory also holds
private UI helpers; its contents do not form a public SDK.

Keep views independent of privileged operations. Use a domain controller and
typed system adapter; prefer an existing FreeBSD API or service over a new daemon.
For new IPC define framing, message limits, caller credentials, authorization,
version negotiation, error responses, cancellation, restart and retry semantics.
Do not retry non-idempotent operations blindly.

Keep product styles in the PolluxOS theme and shared behavior in its owner.
Use localized strings, accessible labels, deterministic focus order, scalable
layout and keyboard equivalents. Test changes with both appearance modes,
long translations and supported output scales. Track missing capabilities in
the [roadmap](Roadmap.md).
