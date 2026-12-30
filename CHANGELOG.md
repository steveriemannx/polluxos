# PolluxOS changelog

Record shipped changes by release, newest first. Follow [Versioning](docs/Versioning.md).

## Unreleased

### Added

- Repository-wide engineering guide, implementation standards, verification
  requirements and a prioritized modernization roadmap.
- Portable review gate (`scripts/check.sh`, GitHub Actions workflow) with
  documentation-link, shell-syntax and path-hygiene checks plus header and
  mocked privileged-service regression tests.
- Install rules for every PolluxDesk client, the compositor, documentation and
  the Wi-Fi setup helper; `make userland` now stages a runnable `/usr/local`
  layout and `make world`/`make kernel` install into the image root.
- Portable runtime binary discovery (`POLLUXDESK_BINDIR`, executable directory,
  `/usr/local/bin`, `~/.local/bin`) replacing hard-coded developer paths, and
  installed documentation for the Help browser.

### Changed

- Updated the `userland/dui` pin from `6aff9935` to
  `ea1fd71db4dc2545fa3f5fe3a5dd4dcef13900f3` (41 upstream commits: ownership
  and RAII modernization, explicit owned/borrowed `Box` children, owned
  control factories, SDL backend removal, Catch2 tests, reorganized English
  documentation and install-package updates). All PolluxDesk control
  construction now uses `std::make_unique` and explicit ownership transfer
  (`AddOwnedItem`, `AttachBoxOwned`, `DetachOwnedItem`); no raw `new` control
  or legacy `AddItem`/`AttachBox` call remains, helper factories return
  `std::unique_ptr`, and window objects use `make_unique` before `release()`
  hands their lifecycle to dui. The Docs browser recursively lists the
  reorganized dui manual. `make dui` disables dui tests and CEF examples to
  keep the PolluxOS build offline. Host portable checks passed; FreeBSD builds
  and VM/session tests were not run on the macOS host.
- Atomic settings writes use a unique same-directory temporary, explicit mode
  and directory fsync; timestamp handling is portable across FreeBSD and macOS.
- Privileged service scripts use trusted `PATH`/`umask`, validate bounded
  requests and arguments, write zone files atomically, and expose testable
  command overrides.
- Session, build, image and setup scripts use English diagnostics, fail on
  unset variables and reject unsafe staging paths.
