# Building PolluxOS

## Environment and entry points

Run world/kernel and image work on a FreeBSD 15.x amd64 host or VM. Review
[host setup](../scripts/setup-build-host.sh) before provisioning. Record the
host and target revisions, compiler, CMake, package versions and kernel module
ABI. The [top-level Makefile](../Makefile) uses FreeBSD make for orchestration.
Retain bmake for base, CMake for dui and PolluxDesk, and GNU make for Wayst.

From the repository root on FreeBSD, select the relevant target:

| Command | Purpose |
| --- | --- |
| `make fetch` | Initialize pinned submodules using [fetch.sh](../scripts/fetch.sh) |
| `make world` | Fetch, inject `config/KERNCONF/POLLUXOS`, apply patches and build world |
| `make kernel` | Build the kernel after world |
| `make dui` | Build and install native Wayland dui with `DUI_OS_POLLUXOS=ON` |
| `make wayst` | Build and stage the patched terminal |
| `make userland` | Build dui, Wayst and desktop clients; invoke CMake install |
| `make image` or `make` | Request kernel, userland and image assembly |
| `make qemu` | Request the image target and launch the QEMU wrapper |

Use `make fetch` before standalone component builds in a fresh clone. The
compositor currently requires a separate configuration with wlroots 0.20:

```sh
cmake -S userland/polluxdesk/compositor -B build/polluxdesk/compositor \
  -DDUI_ROOT="$PWD/build/polluxdesk"
cmake --build build/polluxdesk/compositor
```

Use `cmake4` in place of `cmake` if required by the selected toolchain.
For an existing image, the [QEMU wrapper](../scripts/run-qemu.sh) accepts
additional QEMU arguments. Supply compatible UEFI firmware explicitly and use
a disposable copy or `-snapshot`; the wrapper does not select firmware.

## Known integration gaps

The main Makefile builds base but does not run `installworld` and `installkernel`
into `build/root`. [build.sh](../scripts/build.sh) includes these operations but
has different userland options. Neither path proves a complete image. PolluxDesk
still reads the dui build tree, lacks client install rules and excludes the
compositor from its component list. See [dui integration](DuiIntegration.md)
for package migration and candidate validation requirements. Account provisioning
and deployment of runtime packages and firmware require separate verification.

[mkimage.sh](../scripts/mkimage.sh) copies `build/prefix` into the root under
`/usr/local`, applies `overlay/` and `config/rc.conf`, and assembles a GPT image.
Do not treat a successful `mkimg` invocation as a successful desktop boot.

## Source and dependency rules

- Track submodule commits, not floating branch heads. For an intentional base
  update fetch `origin stable/15 --depth 1` in the base checkout and review
  the selected revision, or use the `config/base.sha` override. Record the
  effective SHA and reconcile it with the gitlink. Never merge upstream in-tree.
- Produce `patches/NNNN-description.patch` with `git format-patch` in a separate
  FreeBSD checkout. Replay via [apply-patches.sh](../scripts/apply-patches.sh)
  and check repeated builds. The script checks for unstaged tracked changes
  before checking for applied patches, so a previous `git apply` can block
  the next run. Inspect the diff rather than discarding changes. Config injection
  and patch application must not become upstream source edits in the parent PR.
- Update dui through a reviewed upstream commit and parent gitlink. Preserve
  [Wayst port flags](../userland/wayst/README.polluxos.md). Regenerate derived
  data from its inputs; document generator, provenance and reproducibility.
- `config/src.conf` controls base; keep wireless enabled. Ports and packages
  supply Wayland, graphics and optional firmware. Do not assume host packages
  are installed in the image.

## Image acceptance

Start with empty staging directories. Use matching `SRCCONF`, `KERNCONF` and
object paths for build and install. Check base configuration, loader, kernel,
modules, root mount, ownership, accounts, executable paths, shared libraries,
themes, fonts, service permissions and firmware in the staged root. Verify
the installed system without the source tree using the [boot test](Testing.md).
