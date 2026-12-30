# Testing and evidence

## Current state

The portable review gate is `sh scripts/check.sh` (or `make check` on FreeBSD):
it checks shell syntax, Markdown links, path hygiene, header-only C++ logic and
the privileged service scripts with mocked commands. The same checks run in
`.github/workflows/ci.yml`. There is no coverage baseline and no native FreeBSD
or boot-test runner yet; the checks below remain review requirements. A
framework test alone cannot validate a desktop image.

## Latest dui pin verification

For the dui `ea1fd71d` adoption recorded in [DuiIntegration](DuiIntegration.md):

| Check | Environment | Result |
| --- | --- | --- |
| Portable review gate (`sh scripts/check.sh`) | macOS host, Python 3, C++20 host compiler | pass |
| FreeBSD `make dui` / `make userland` Debug and Release builds | FreeBSD 15.x amd64 | not run (requires FreeBSD host) |
| Installed-SDK consumer check | FreeBSD host without source tree | not run |
| VM boot and session smoke, including IME candidate strip and dynamic menu/panel rebuilds | FreeBSD UEFI guest | not run |
| Physical-device and hardware checks | Supported hardware | not run |

The PolluxOS build disables dui's own Catch2 tests; framework test evidence
comes from the at-pin upstream dui CI or a separate dui checkout at
`ea1fd71d`. Do not report the FreeBSD or VM rows as passed until they are
run and recorded with host, compiler, renderer, scale and compositor details.

## Select checks by impact

| Change | Minimum evidence |
| --- | --- |
| Documentation | Run `sh scripts/check.sh` for link checks, then verify paths and commands against current sources and conflicting guidance |
| Pure logic | Add cases to `tests/` for normal, boundary, invalid and unavailable inputs; show the failing case before a fix |
| C/C++ resource ownership | Partial initialization, cancellation, late callbacks, repeated teardown; applicable ASan and UBSan runs |
| Desktop UI | Observable state, mouse and keyboard interaction, focus, accessibility, IME, high DPI and relevant visual comparisons |
| Wayland compositor | Client map/unmap, output changes, focus transfer, frame callbacks, damage, disconnect and restart |
| Service or IPC | Allowed and denied requests, malformed input, timeout, concurrent clients, restart and cleanup in a disposable system |
| Build or packaging | Clean and incremental builds, alternate prefix, independent installed consumer, staged runtime dependencies |
| Boot, login or driver | UEFI guest boot plus affected physical hardware; record driver and firmware revisions |
| Upgrade or persistence | Existing data, missing and unknown keys, interrupted migration, recovery and rollback |
| Performance-sensitive code | Comparable before/after [measurements](Performance.md) |

## Boot and session smoke test

1. Record source and submodule revisions, image digest, guest firmware, CPU,
   memory, graphics backend and account provisioning. Use a fresh writable
   snapshot without the host checkout mounted. Label manual staging explicitly.
2. Confirm UEFI loads the intended kernel, mounts the expected root and starts
   the required services. Capture boot errors and the actual display backend.
3. Verify the greeter receives keyboard input. Reject invalid credentials, then
   authenticate with a test account. Check the active identity, focus, wallpaper,
   menu bar and Dock. Look for stale frames during the transition.
4. Launch a terminal and Settings. Change an appearance setting, reopen the
   client and verify persistence. Exercise a shortcut and a clipboard round trip.
5. Log out and back in. Check that prior clients, credentials and input focus
   do not leak between sessions. Shut down cleanly and verify the next boot.

## Evidence record

Report revision, environment, exact command or steps, expected and observed
results, status (`pass`, `fail`, `blocked`, `not run`) and sanitized artifacts.
Record theme, locale, fonts, output size and scale for visual comparisons.
Review intentional image changes; never refresh reference images blindly.
Track total and changed-line coverage separately once instrumentation exists.
Separate generated and vendored code from first-party measurements and document
exclusions. Establish baselines before introducing numerical thresholds.
