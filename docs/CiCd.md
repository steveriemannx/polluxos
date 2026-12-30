# Continuous integration and delivery

## Current status

`.github/workflows/ci.yml` runs the portable review gate (`sh scripts/check.sh`)
for shell syntax, documentation links, path hygiene and mocked service tests.
Native FreeBSD builds, image assembly, boot tests and hardware gates are not
automated yet; use this matrix as a manual review checklist until those jobs
and results exist. See [Testing](Testing.md) for the evidence required at each
layer.

## Planned gates

| Trigger | Environment | Required work |
| --- | --- | --- |
| Change review | Portable host | Diff hygiene, links, interpreter syntax, applicable lint and source checks |
| Native code change | FreeBSD 15.x amd64 | Affected Debug and Release targets, regression cases and applicable sanitizer checks |
| Dependency or build change | Clean FreeBSD worker | Verify pins and patch replay, build and stage, test the installed consumer outside the source tree |
| Image or session change | FreeBSD builder and UEFI guest | Assemble a fresh image, validate contents, run boot and session smoke tests |
| Scheduled integration | Dedicated runners | Full build, coverage reports, visual comparisons, endurance and performance trends |
| Release candidate | Trusted builder and target hardware | Upgrade, recovery, driver matrix, provenance and [release review](Versioning.md) |

## Execution rules

- Do not run untrusted changes on a persistent privileged builder. Isolate
  workspaces, devices, credentials and signing jobs. Use disposable guests for
  system changes. Give each job only the access it needs.
- Key caches by platform, toolchain, dependency revisions, patch set and options.
  Include clean builds so caches cannot hide missing inputs.
- Keep sanitized logs, manifests, image digests and test reports tied to the
  exact revision. Record unsupported sanitizer or hardware combinations explicitly.
- Before merge, review relevant failures and missing results. Before publishing,
  require evidence for the exact artifact being distributed. A tag or successful
  compilation alone is insufficient. Publishing requires an explicit release action.
