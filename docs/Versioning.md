# Versioning, compatibility and release

## Identity

PolluxOS does not yet declare a stable release cadence or support lifetime.
Identify development builds by the PolluxOS commit, effective FreeBSD and dui
revisions, local patch set, target architecture and build configuration.
FreeBSD's version is not the PolluxOS product version.

For future releases use `MAJOR.MINOR.PATCH`, with `-rc.N` for candidates.
Increment major for incompatible supported contracts, minor for compatible
features and patch for compatible fixes. Document the supported upgrade sources
and maintenance window for each release. Never reuse a published version.

## Compatibility requirements

- Inventory affected command options, desktop entries, settings, file formats,
  IPC messages, service operations, Wayland protocol versions and installed paths.
- Prefer additive changes and explicit defaults. Preserve unknown configuration
  fields. For incompatible changes describe detection, migration, deprecation,
  removal version and recovery. Test old data and mixed-version peers.
- Keep the kernel, external modules and userland compatible. Record package and
  firmware revisions. Recheck dependent binaries after a base or dui update.
  Record each dui pin change in the
  [adoption record](DuiIntegration.md#adoption-record) with old/new SHAs,
  compatibility impact and verification gaps.
- Migrations must tolerate interruption and repeated execution. Document whether
  data written by the new version can be read after rollback.

## Release acceptance

1. Freeze revisions and record build inputs, licenses, dependency inventory
   (SBOM), toolchain and target ABI. Review the [changelog](../CHANGELOG.md).
2. Build from clean inputs, compare independent builds and explain differences.
   Complete [applicable gates](CiCd.md), including fresh boot, upgrade from each
   supported release, interrupted update and recovery on representative hardware.
3. Publish known limitations, supported devices, install and rollback instructions,
   image checksums, signatures and verification instructions. Verify the final
   artifact independently before publication. Record how to withdraw a bad release.

These are acceptance criteria, not a claim that an updater, signing pipeline,
installer or rollback mechanism is available today.
