# CMake and installation standard

## Current state

PolluxDesk and its separate compositor project declare CMake 3.18. The
top-level build prefers `cmake4` for dui. Check the pinned dui revision for
its actual minimum and exported targets. See [Build](../Build.md) for staging gaps.

## Required direction

- Declare the minimum actually exercised for each project. Test the floor before
  using newer commands. Keep base build logic out of CMake.
- Express includes, features, definitions, warnings and links on targets with
  correct `PRIVATE`, `PUBLIC` and `INTERFACE` scope. Prefer imported targets
  over global search paths. Use `cxx_std_20` and disable extensions for new clients.
- Migrate clients to `find_package(Dui CONFIG REQUIRED)` and the public targets
  of the pinned package. Verify names and usage requirements before migration.
  Avoid internal source includes, forced cache overrides and fixed Release paths.
- Keep optional dependencies conditional. Diagnose missing required dependencies
  at configure time. Document options, defaults, supported combinations and
  acquisition rules. Record compatibility workarounds and their removal condition.
- Use relative install destinations under the selected prefix. Cover binaries,
  runtime data, themes and helpers. Avoid source or build paths in installed
  artifacts. Respect staging and keep host installation separate.
- Provide shared Debug, Release and sanitizer presets as automation is added.
  Keep local toolchain paths out of shared presets.

## Acceptance

Configure from clean directories, rebuild incrementally and install to an
alternate prefix. Build an independent consumer against that installation with
the original build tree unavailable. Check dependency resolution and run the
installed application with the selected theme on FreeBSD.
