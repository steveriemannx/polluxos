# PolluxKit: GUI-independent system APIs

**Decision:** dui and PolluxKit are independent peers. **Status:** the
dependency rule applies now; extracting a library is conditional. PolluxKit
is not a shipped SDK or an existing CMake target. Keep current helpers in
`userland/polluxdesk/common/` until extraction has a demonstrated benefit.

## Dependency direction

```text
Desktop application ----> dui --------> GUI backend
                    +---> PolluxKit --> FreeBSD APIs or service IPC
Command-line tool ------> PolluxKit
Portable GUI client ----> dui
```

The arrows show allowed dependencies, not required links. Applications may
choose either or both. Neither library may depend on the other, directly or
transitively. Keep GUI types, event loops, toolkit headers, rendering libraries
and display connections out of system APIs. A CLI or another toolkit must be
able to use them without initializing a GUI.

Applications bind data to views. Keep one-off bindings local. Share substantial
repeated interactions privately in PolluxDesk `common/` without exporting them
as system APIs. There is no separate PolluxUI framework in this design.

## Proposed responsibilities

| Area | Client-facing behavior | Outside this library |
| --- | --- | --- |
| Appearance and localization | Read preferences and subscribe to changes | Theme selection in dui, translated views and input widgets |
| Power, audio and network | Query state, subscribe and request changes | Indicators, sliders, device pickers and policy enforcement |
| Settings and notifications | Typed operations, subscriptions and actionable failures | Persistent service state, notification history and policy |
| Storage and permissions | Query volumes and request authorized operations | File dialogs, granting access and performing privileged work |

Prefer native APIs for local operations and IPC for shared or privileged
services. Specify ownership, callback context, unsubscribe behavior, timeouts
and cancellation. Distinguish unavailable, denied, cancelled and failed
operations. Authorization remains server-side. Consumers handle UI dispatch
and window lifetime.

## Extraction criteria

1. Identify the same system operation in at least two real consumers, such
   as battery state queries in Settings and the shell. Record the concrete
   maintenance, correctness or performance benefit of sharing the operation.
2. Define the smallest common interface and test it against current settings
   and service behavior. Preserve defaults, existing keys and localization.
3. Migrate clients incrementally. Test late callbacks, service disconnect,
   missing settings and cancellation. Verify that each client can close safely.
4. Before publishing an SDK, build and run a standalone CLI against the installed
   package without a display, dui or private desktop headers. Inspect the
   target and runtime dependencies for accidental GUI links. Verify separately
   that a dui-only client still builds without PolluxKit. Apply
   [versioning](Versioning.md) to published contracts.

Use the [integration guide](DuiIntegration.md) when the pilot reveals a
missing framework capability. Do not move the whole common directory merely
to change its name.
