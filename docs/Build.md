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
| `make world` | Fetch, inject `config/KERNCONF/POLLUXOS`, apply patches, build and install world into `build/root` |
| `make kernel` | Build and install the kernel after world |
| `make dui` | Build and install native Wayland dui with `DUI_OS_POLLUXOS=ON`; dui tests and CEF examples are disabled |
| `make wayst` | Build and stage the patched terminal |
| `make userland` | Build dui, Wayst and desktop clients; invoke CMake install |
| `make image` or `make` | Request kernel, userland and image assembly |
| `make qemu` | Request the image target and launch the QEMU wrapper |
| `make check` | Run portable syntax, documentation, hygiene and regression checks |

Use `make fetch` before standalone component builds in a fresh clone. The
desktop tree includes the compositor. For a standalone compositor build
with wlroots 0.20, use:

```sh
cmake -S userland/polluxdesk/compositor -B build/polluxdesk/compositor \
  -DDUI_ROOT="$PWD/build/polluxdesk"
cmake --build build/polluxdesk/compositor
```

Use `cmake4` in place of `cmake` if required by the selected toolchain.
For an existing image, the [QEMU wrapper](../scripts/run-qemu.sh) accepts
additional QEMU arguments. Supply compatible UEFI firmware explicitly and use
a disposable copy or `-snapshot`; the wrapper does not select firmware.

## Staging layout

**Current:** `make dui` and `make userland` share `build/prefix` by default.
Image assembly copies the entire prefix into `build/root/usr/local`. Any
development files installed there also enter the image.

**Target layout for official and CI builds:** Keep the following directories
under the build directory. Paths below use the default `build/` location.

| Path | Purpose | Image treatment |
| --- | --- | --- |
| `build/dui/`, `build/polluxdesk/` | CMake build trees | Never copy directly |
| `build/sdk/dui/` | Installed SDK for the pinned revision, including headers, libraries, CMake exports and resources | Never copy wholesale |
| `build/prefix/` | Applications, required shared libraries, external resources and other runtime files | Install under the target's `/usr/local` |
| `build/root/` | Target filesystem with base, staged userland and overlays | Assemble the image from this tree |

Stage runtime files from the same build as the SDK using install components
or an explicit file manifest. Keep development headers, static archives and
CMake exports out of the default userland payload. The target's `/usr/local`
is inside the image root, not the build host's `/usr/local`.

## Known integration gaps

The Makefile installs world and kernel into `build/root` and stages userland.
After copying the prefix, [mkimage.sh](../scripts/mkimage.sh) applies `overlay/`
and `config/rc.conf` and assembles a GPT image. A successful
`mkimg` invocation is not a boot test. PolluxDesk still configures against the
dui source/build tree for embedded resources instead of consuming only an
installed `find_package(Dui)` package. See [dui integration](DuiIntegration.md)
for the package migration and candidate validation requirements.
Account provisioning and deployment of
runtime packages and firmware require separate verification.

[scripts/build.sh](../scripts/build.sh) is now a thin wrapper around
`make image`; keep changes in the Makefile rather than duplicating the build
sequence.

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
- Update dui through a reviewed upstream commit and parent gitlink. Follow
  the [temporary patch policy](DuiIntegration.md#temporary-downstream-patches)
  when a fix cannot yet be adopted. `make dui` currently builds directly from
  `userland/dui/` and does not apply a patch series. The FreeBSD patch script
  handles only top-level `patches/*.patch`. `make dui` passes
  `-DDUI_BUILD_TESTS=OFF` and `-DDUI_BUILD_CEF_EXAMPLES=OFF`: dui's own tests
  fetch Catch2 at configure time, while PolluxOS builds stay offline. Run dui
  tests in an independent dui checkout when validating a framework change or
  pin. The pinned dui package also installs its licenses, documentation and
  Wayland package dependency metadata under the selected prefix.
- Preserve [Wayst port flags](../userland/wayst/README.polluxos.md). Regenerate derived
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
