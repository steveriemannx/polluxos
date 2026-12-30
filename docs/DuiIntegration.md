# Working with dui

dui is the official GUI framework for PolluxOS. PolluxOS is a priority native
integration target and a real desktop workload for dui. The repositories
release independently. Upstream owns its platform rules in `docs/PlatformIntegration.md`
and `docs/platforms/PolluxOS.md` in the independent dui repository. This guide
owns downstream adoption. Neither checkout requires a particular sibling path.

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

## Build modes

**Current:** The [build](Build.md) uses a pinned submodule with native Wayland
and PolluxOS enabled. PolluxDesk still accesses dui source and build paths.
An installed library alone is not yet sufficient for all desktop clients.

**Required release path:** Build the pin, stage the SDK and consume
`find_package(Dui CONFIG REQUIRED)` with public targets and installed resources.
Verify the product definitions and embedded theme without source-tree access.
Do not mix headers, libraries, resources or CMake files from different revisions.

**Planned joint development path:** Allow an explicitly selected independent
SDK installation in a separate build directory. Reject an incompatible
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
