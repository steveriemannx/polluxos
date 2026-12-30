# PolluxOS modernization roadmap

This is a prioritized engineering backlog, not a support matrix. P0 blocks a
dependable distribution, P1 targets daily use, P2 expands product coverage and
P3 covers advanced capabilities. Close items only with [evidence](Testing.md).

## P0 — Reliable build, session and verification

| Work | Acceptance |
| --- | --- |
| Governance | One indexed guide, preserved upstream boundaries, checked links and a documented review process |
| Base and staging | A clean FreeBSD checkout builds and installs world, kernel and configuration consistently; repeated builds handle applied patches safely |
| Desktop installation | Clients consume installed dui, compositor and Wayst are staged, and installed binaries, themes and dependencies work without source paths |
| [SDK and runtime staging](Build.md#staging-layout) | Verify that a missing staged dui SDK fails configuration even with a host copy installed. Check the default image for unwanted dui headers, static archives and CMake exports, then launch clients without the SDK. |
| Bootable image | One documented build entry point produces an image that passes a UEFI boot and login test without manual staging or preset credentials |
| Accounts and lock | Provision a user, isolate greeter and user identities, reject failed authentication, require unlock after resume and clean up on logout |
| Privileged operations | Verify caller authorization, bounded requests, timeouts and denied operations for power, time, network and disk actions |
| Test and CI foundation | Repeatable native regression checks and a clean guest smoke test publish revision-linked results, including failures |

## P1 — Maintainability and everyday use

| Work | Acceptance |
| --- | --- |
| Module boundaries | Extract independently testable shell, compositor and settings responsibilities; verify cancellation, shutdown and restart |
| [dui joint development](DuiIntegration.md) | An explicitly selected candidate SDK can be tested without changing the release pin or leaking into release builds |
| [Temporary dui patch replay](../patches/dui/README.md) | Rebuild the same ordered series twice from the clean pin. Verify a failed patch stops the build, the submodule stays clean and removing the series restores the unpatched build. |
| Cross-repository dui CI | Run the same desktop smoke tests against the pinned and candidate SDKs in isolated builds. Report both revisions and results separately. |
| [Evaluate PolluxKit extraction](PolluxKit.md) | Require two real consumers and measurable benefit before extraction; verify a headless CLI without dui and a GUI client without PolluxKit |
| System services | Move blocking work off the UI thread; clients recover from service loss without freezing or losing settings |
| Desktop consistency | Shared theme and localization, keyboard navigation, accessible semantics and both IME paths pass representative interaction checks |
| Displays and devices | Validate mixed scales, hotplug, sleep, firmware, audio routing, Wi-Fi, Bluetooth and input on a published hardware matrix |
| Performance | Publish reproducible startup, idle, frame timing and memory baselines with measured variance |
| Install and recovery | Install to a disposable disk, create accounts, upgrade while preserving data and recover from interruption |

## P2 — Product integration

- Distribute the [dui SDK](DuiIntegration.md) through FreeBSD `pkg`. On a clean
  target, build and run a standalone Wayland client using the installed CMake
  package and theme resources without either source tree. Document API and
  ABI compatibility and verify upgrades against that policy.
- Verify application discovery, MIME defaults, notifications, portals, clipboard
  and drag-and-drop across native and third-party clients.
- Validate workspaces, gestures, search indexing and per-user settings across
  logout, device changes and application crashes.
- Demonstrate package installation, removal, backup and restore with documented
  authorization, failure behavior and recovery.

## P3 — Advanced support

Evaluate HDR, VRR and color management on capable hardware, including fallback
on unsupported outputs. Establish reproducibility targets and long-term support
commitments from release history. Apply [release requirements](Versioning.md)
to every published version regardless of roadmap phase.
