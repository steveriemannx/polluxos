# Documentation standard

## One owner per topic

- The root README introduces the product and links to current user guidance.
  [Summary](Summary.md) indexes technical documents. [AGENTS.md](../AGENTS.md)
  directs agents to the authorities; do not duplicate policy in tool-specific files.
- Keep architecture, build commands, standards and verification procedures in
  their respective documents. Link to them instead of copying instructions.
- The [roadmap](Roadmap.md) records proposed work and acceptance criteria.
  The [changelog](../CHANGELOG.md) records delivered changes. Historical plans
  and archived notes cannot establish current support.

## Editorial and review rules

Write new technical documentation in English. Preserve localized examples where
the language itself matters. Use repository-relative links with exact filename
case and stable headings. Use portable placeholders instead of personal paths.
Label the host, target, required privileges and working directory for commands.
Identify destructive or host-modifying actions before the command.

Distinguish observed behavior, requirements and proposals. When documentation
conflicts with sources, verify the implementation and record unresolved gaps.
Update owning documents with behavior changes. For new documents, add an index
link, resolve relative paths and anchors, check rendered tables and code blocks,
and review commands against the current tree. Mark unexecuted examples as such
when execution evidence matters.
