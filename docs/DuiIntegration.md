# Working with dui

dui is the official GUI framework for PolluxOS. PolluxOS is a priority native
integration target and a real desktop workload for dui. The repositories
release independently. Upstream owns its platform rules in `docs/PlatformIntegration.md`
and `docs/platforms/PolluxOS.md` in the independent dui repository. This guide
owns downstream adoption. Neither checkout requires a particular sibling path.

## Repository and SDK boundary

Keep `userland/dui/` as a Git submodule. The parent commit records which
framework revision to build, while dui retains its own cross-platform history,
review and release cycle. Importing the sources into PolluxOS would create a
second place to maintain framework fixes. Relying on a host package alone
would make the OS build depend on the host's installed version.

The submodule selects source for the OS build. The installed SDK defines what
applications can use. For example, the SDK should export the link dependencies
needed by clients so PolluxDesk never has to locate `libskia.a` itself.
Future FreeBSD `pkg` distribution should expose that same SDK to third-party
developers without requiring a PolluxOS checkout. See the [roadmap](Roadmap.md).

## Maintenance and platform policy

Treat FreeBSD base and dui differently because PolluxOS owns dui but consumes
FreeBSD as an external upstream. FreeBSD keeps a pinned submodule and a
reviewed format-patch series. dui follows Upstream First, Platform Native,
Zero Permanent Patches: develop and release framework changes in the
independent dui repository, then update the PolluxOS pin. PolluxKit remains in
this repository until its extraction criteria are met; PolluxDesk evolves with
the OS; third-party libraries come from ports or packages when practical.

Maintain dui on `main` and release branches as needed. Do not create a
long-lived PolluxOS-only branch. PolluxOS is a native dui platform: put
generic defects and rendering behavior in dui core, protocol and platform
behavior in its backends, PolluxOS-only appearance and caption defaults in its
platform profile, and compositor or service policy in PolluxOS. Do not scatter
`DUI_OS_POLLUXOS` conditionals through generic controls.

Runtime behavior such as theme, fonts, animation, DPI and accessibility uses
public dui configuration and system settings. PolluxOS decides policy and dui
provides capabilities; neither dui nor PolluxKit depends on the other.

## Route a change

| Symptom or need | First owner to investigate |
| --- | --- |
| Text layout, control lifetime, generic animation, rendering cache or common widget defect | dui core or the responsible control |
| Client frame callbacks, scale events, text-input protocol or decoration negotiation | dui native backend |
| Default control appearance or caption selection for PolluxOS only | dui PolluxOS profile |
| Shared dialog, appearance binding or composite view | Owning application or private PolluxDesk `common/` code |
| Reusable system query, subscription or service client independent of GUI | System adapter; evaluate against [PolluxKit extraction criteria](PolluxKit.md) |
| Output arrangement, window policy, session lock, background sampling or global shortcuts | PolluxOS compositor |
| Authentication, power policy, system settings, dictionaries or notification delivery | PolluxOS session and services |
| Application workflow or view composition | Owning client, following [desktop design](DesktopDesign.md) |

For example, a missed repaint may originate in a control, the Wayland client
or compositor damage tracking. Compare a minimal dui client and a desktop
client, then trace the first incorrect event. Avoid a permanent repaint timer
in every application. Fix reusable behavior upstream; do not copy framework
internals or maintain a private framework fork.

## Coordination and adoption

1. Record the expected result, reproducer, PolluxOS and dui revisions, build
   options, compositor, renderer, scale and relevant logs. State the benefit
   and identify a regression check. Follow [Security](../SECURITY.md) for
   private reports.
2. Develop framework changes in an independent dui checkout under its own
   rules. Agree on public behavior, fallback and migration before implementing
   a cross-repository interface. Prefer additive changes so the old desktop
   works until the consumer is ready.
3. Validate the candidate against the current pin. Keep framework checks
   separate from desktop checks. A local experiment using uncommitted code
   must be labeled as such and repeated on the exact proposed revision.
4. After upstream review, use a retrievable commit for `userland/dui`. Record
   old and new SHAs, upstream reference, compatibility impact and test results
   in the adoption review. Keep the pin change and consumer migration easy to
   identify. Never track a moving branch during a release build.
5. Rebuild from clean inputs with the recorded pin. If adoption fails, restore
   the last verified pin and its matching consumer changes together, rebuild
   and repeat the failed scenario. Preserve unrelated work in both repositories.

## Temporary downstream patches

Use this order: a reviewed upstream fix on `main`, a fix backported to the
upstream stable branch when adopting a new release is unsafe, then a
temporary PolluxOS patch. When PolluxOS needs to validate a change on the
desktop or cannot wait for a usable upstream revision, the temporary patch
may bridge the gap. Keep lasting platform behavior in the upstream backend
or profile and desktop policy in PolluxOS.

Track each patch in [the patch register](../patches/dui/README.md):

1. **Testing:** Reproduce the issue on the clean pin, then repeat the same
   check with the patch in an isolated checkout. Record both results.
2. **Submitted:** Send the reusable change and regression evidence upstream.
   Record the review reference. Follow [Security](../SECURITY.md) for private
   reports. If declined, revise or retire the patch rather than carrying it
   indefinitely.
3. **Accepted:** Record the upstream commit. Review every active patch at
   each pin update; an upstream merge alone does not fix an older pin.
4. **Removed:** Verify the new pin passes the regression check without the
   patch. Update the gitlink, series and register together, deleting the
   redundant patch. For rollback, restore the matching pin, series and
   consumer changes together.

## Adoption record

### 2026-12-31: dui `ea1fd71d`

- **Pinned revision:** `ea1fd71db4dc2545fa3f5fe3a5dd4dcef13900f3`, an
  upstream commit on `main`; previous pin `6aff9935` (41 commits behind).
- **Upstream reference:** `https://github.com/steveriemannx/dui` commit
  `ea1fd71d` (`docs: refresh ownership audit after final RAII pass`).
- **Compatibility impact:** dui keeps its legacy raw-pointer and
  `AttachBox`/`AddItem` adapters, so existing PolluxDesk construction remains
  valid. The update changes default ownership paths, removes the SDL backend,
  reorganizes the documentation tree and defaults `DUI_BUILD_TESTS` to `ON`
  with a Catch2 download. PolluxOS keeps no upstream fork or temporary patch.
- **PolluxDesk changes:** every control is constructed with
  `std::make_unique` and transferred with explicit owned APIs
  (`AddOwnedItem`, `AttachBoxOwned`, and `DetachOwnedItem` for dynamic
  removals); helper factories return `std::unique_ptr`, and no legacy
  `AddItem`/`AttachBox` call or raw `new` control remains. Window objects use
  `make_unique` before `release()` hands their lifecycle to dui. The Docs
  browser recursively lists the reorganized dui manual; `make dui` passes
  `-DDUI_BUILD_TESTS=OFF -DDUI_BUILD_CEF_EXAMPLES=OFF` to remain offline;
  installed dui docs exclude JSON audit ledgers.
- **Verification:** host portable checks (`sh scripts/check.sh`: shell syntax,
  Markdown links, path hygiene, header and mocked-service tests) passed on
  macOS. FreeBSD Debug/Release builds, installed-SDK consumer verification,
  VM boot/session tests and physical-device runs were not run on this host
  and remain required evidence before release. Rotation: restore the
  previous pin and PolluxDesk/doc changes together if adoption fails.

## Build modes

**Current:** The [build](Build.md) uses a pinned submodule with native Wayland
and PolluxOS enabled. PolluxDesk still accesses dui source and build paths.
It includes `dui_common.cmake` from the checkout and locates Skia in the
build tree. An installed library alone is not yet sufficient for all clients.

**Required release path:** Build the pin and install its SDK into
`build/sdk/dui/` by default, following the [staging layout](Build.md#staging-layout).
Use `find_package(Dui CONFIG REQUIRED)` with public targets and installed
resources. Fail configuration if Dui resolves outside the selected SDK;
`CMAKE_PREFIX_PATH` alone does not prevent fallback to a host installation.
Verify the product definitions and embedded theme without source-tree access.
Do not mix headers, libraries, resources or CMake files from different revisions.

**Planned joint development path:** Allow an explicitly selected independent
SDK installation (for example, `~/.local/sdk/dui/debug/`) in a separate
client build directory. Reject an incompatible
profile or missing resources rather than silently falling back. Report the
resolved package path and revision. Do not discover neighboring checkouts,
modify the gitlink or reuse candidate caches in official builds. No development
prefix switch is promised until implemented and tested.

## Downstream evidence

Run the checks affected by the change against both the pin and candidate:

- Start the installed greeter and shell; open Settings and Files. Check launch,
  repeated close, login/logout, missing resources and theme changes.
- For window changes exercise focus, resizing, decoration ownership, scaled
  outputs and frame delivery. For input, compare a dui control with a native
  text-input client and check commit, cancellation and focus transfer.
- For hot paths compare startup, scrolling, idle wakeups, memory and frame
  timing under the same workload using [Performance](Performance.md).

Return the exact results and any gaps to upstream. An SDK build, guest smoke
test and physical-device run provide different evidence; label them separately
under [Testing](Testing.md).
