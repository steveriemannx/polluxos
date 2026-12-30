# Contributing to PolluxOS

Start with the [documentation index](docs/Summary.md). Use English for proposals,
reviews and commits. Follow the [security policy](SECURITY.md) for sensitive issues.

## From issue to merge

1. Describe the expected outcome, observed result, reproduction steps, revision,
   FreeBSD version and relevant hardware. Redact logs. Record design trade-offs
   and a migration path for changes to public or persistent behavior.
2. Branch from the intended integration revision. Keep one reviewable purpose per
   change. Follow [Build](docs/Build.md) for pins, patches and generated artifacts.
3. Use a short imperative subject with a component prefix, e.g.
   `shell: Restore keyboard focus after closing Spotlight`. Explain why the
   change is needed and any compatibility impact in the body.
4. Every commit in this repository must end with this exact trailer:

   ```text
   Co-Authored-By: Claude <noreply@anthropic.com>
   ```

5. Include scope, test evidence, outstanding gaps, relevant visual comparisons,
   dependency or privilege changes and rollback steps in the PR. Link the issue
   if one exists. Update the [changelog](CHANGELOG.md) for user-visible changes.
6. Review the diff and [applicable gates](docs/CiCd.md) before merge. Seek
   review from the affected subsystem maintainer for boot, privilege, data
   migration or dependency changes. Resolve failures or document an explicit
   exception with its scope, owner and follow-up. Do not report exceptions as passes.
