# PolluxOS engineering and agent guide

This is the repository-wide entry point for coding agents. Keep shared policy in
the linked documents. Do not depend on a particular assistant, global skills,
private machine configuration or a sibling checkout.

## Project commitments

- PolluxOS targets FreeBSD stable/15, amd64 UEFI, a wlroots compositor and
  native Wayland dui clients. Preserve the build split and upstream boundaries
  in [Build](docs/Build.md). Run world and kernel builds on FreeBSD.
- Use English for new first-party code, identifiers, comments, diagnostics,
  documentation, default UI strings, tests and contribution text. Preserve
  translations, language data, external contracts and upstream sources. Migrate
  legacy material incrementally; never remove localization to satisfy this rule.
- Fix shared defects at the owning layer. Keep optional hardware and integrations
  optional. Treat accessibility, keyboard navigation, IME, multilingual text,
  scaling, privacy and recovery as normal behavior.
- Keep dui (official GUI framework) and [PolluxKit](docs/PolluxKit.md)
  (proposed GUI-independent system APIs) as peers. Neither may depend on
  the other. Connect them in applications or private PolluxDesk `common/`
  code. Do not introduce a PolluxUI framework or wrap basic dui controls.
- Keep dui independently maintained and released. Pin its upstream commit
  through the `userland/dui/` Git submodule. Use the public SDK for new
  client integrations; do not extend dependencies on dui source or build
  paths. Treat dui as a native platform: fix reusable behavior upstream, keep
  PolluxOS-specific defaults in the dui platform backend or profile, and avoid
  platform conditionals in generic controls. Keep compositor, system-service
  and application policy in the owning PolluxOS layer. Follow
  [dui integration](docs/DuiIntegration.md) for migration and review.
  State the concrete benefit of modernization and measure performance-sensitive changes.
- Change dui runtime behavior through public configuration and system settings
  rather than source patches. Do not maintain a long-lived PolluxOS branch.
- Follow the [staging layout](docs/Build.md#staging-layout). Keep project SDKs
  local to the build, separate from runtime files and the image root. Never
  install them into the build host's `/usr/local` as part of an OS build.
- Never edit `base/freebsd-src/` directly or merge upstream in-tree. Deliver base
  changes as numbered format-patches. Do not hand-edit generated or staged copies.
- Follow Upstream First, Platform Native, Zero Permanent Patches for dui:
  prefer a reviewed upstream fix on `main`, then a stable-branch backport,
  then a [temporary dui patch](docs/DuiIntegration.md#temporary-downstream-patches)
  only in an isolated build checkout, never in `userland/dui/`. Track upstream
  submission and remove each patch when the verified pin includes the fix.
  Do not maintain permanent patches or a long-lived PolluxOS fork.
- Preserve the contribution and commit requirements in
  [CONTRIBUTING.md](CONTRIBUTING.md). Commit, push, open a PR, tag or publish
  only when requested.

## Sources of truth

Read the relevant authorities for the task, expanding scope as needed.

| Area | Authority |
| --- | --- |
| Product overview and documentation | [README](README.md), [index](docs/Summary.md) |
| Runtime ownership, IPC, desktop and boot | [Architecture](docs/Architecture.md) |
| GUI collaboration, system APIs and design | [dui integration](docs/DuiIntegration.md), [PolluxKit system APIs](docs/PolluxKit.md), [desktop design](docs/DesktopDesign.md) |
| Build, pins, patches, staging and image | [Build](docs/Build.md) |
| Implementation standards | [C++](docs/standards/Cpp.md), [C](docs/standards/C.md), [Shell](docs/standards/Shell.md), [CMake](docs/standards/CMake.md) |
| Authentication, privilege and supply chain | [Security](SECURITY.md) |
| Checks and evidence | [Testing](docs/Testing.md), [Performance](docs/Performance.md), [CI/CD](docs/CiCd.md) |
| Compatibility, upgrades and releases | [Versioning](docs/Versioning.md), [changelog](CHANGELOG.md) |
| Editorial policy and priorities | [Documentation](docs/Documentation.md), [roadmap](docs/Roadmap.md) |

Current behavior comes from the checked-out sources, configuration, scripts,
installed artifacts and observed runs. Flag discrepancies with documentation.
Historical notes, proposed gates and roadmap items are not implementation evidence.

## Workflow

1. Identify the requested outcome, constraints, affected layers and acceptance
   evidence. For analysis-only requests, report findings without editing files.
2. Check `git status --short`, relevant submodule revisions, local conventions and
   tests. Preserve unrelated work. Inspect scripts before running them: a build
   may change submodule state, and setup scripts can modify the host.
3. For significant changes, document alternatives, dependencies, trust boundaries,
   compatibility, migration and rollback before implementation.
4. Make a focused change. Trace resource ownership through failure, cancellation,
   shutdown and restart. Keep unrelated formatting and dependency updates separate.
5. Run the smallest meaningful check, then expand by risk using the testing
   matrix. For defects, show how the regression check distinguishes old and new.
   Never weaken a check or treat missing measurements as success.
6. Update the owning documentation. Report the outcome, checks actually run,
   environment, skipped checks and limitations. Distinguish host checks, FreeBSD
   builds, VM boots, hardware results and release verification.
