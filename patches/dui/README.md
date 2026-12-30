# Temporary dui patch register

No active patches. Follow the [upstream and removal policy](../../docs/DuiIntegration.md#temporary-downstream-patches).
The `ea1fd71d` pin review found no downstream patch required.

For each active patch record its filename, base dui SHA, rationale, owner,
status, upstream reference (or submission plan), regression results and
removal condition. Keep sensitive details out of the public register.

Export `NNNN-description.patch` with `git format-patch` from an independent
dui checkout. With the first patch, add `series` listing one filename per
line in application order. Version the series and patches together.

For validation, start with a fresh checkout of the exact pin under
`build/sources/dui/`. Apply the listed patches in order, stopping on any
failure. Build the candidate from that checkout. Record the pin and ordered
patch checksums with the results. Never apply patches to `userland/dui/`.
The [current build](../../docs/Build.md#source-and-dependency-rules) does
not automate this workflow.
