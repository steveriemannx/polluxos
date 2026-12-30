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

- Atomic settings writes use a unique same-directory temporary, explicit mode
  and directory fsync; timestamp handling is portable across FreeBSD and macOS.
- Privileged service scripts use trusted `PATH`/`umask`, validate bounded
  requests and arguments, write zone files atomically, and expose testable
  command overrides.
- Session, build, image and setup scripts use English diagnostics, fail on
  unset variables and reject unsafe staging paths.
