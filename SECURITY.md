# PolluxOS security policy

## Reporting

Report suspected vulnerabilities privately to the repository maintainers.
Use GitHub private vulnerability reporting if enabled; otherwise request a
private contact without posting sensitive details. No dedicated mailbox,
response deadline or supported release window is currently declared.

Include affected revisions, prerequisites, observed impact and a minimal
reproduction using synthetic data. Agree on disclosure timing privately.
Never publish credentials, personal paths, raw memory dumps or session logs.

## Engineering requirements

- Treat files, application entries, translations, network replies, Wayland
  clients and IPC messages as untrusted. Bound input sizes, validate types,
  paths and ranges, and reject malformed requests before side effects.
- Run applications unprivileged. Privileged services must authenticate the
  caller, authorize the specific operation and target, and use fixed operations
  and argument lists. Protect endpoints and temporary files against replacement.
  A caller-supplied username is not proof of identity.
- Keep secrets out of command arguments, logs, image defaults and source control.
  Use restricted storage and minimize retention. Redact diagnostics before sharing.
- Separate greeter and authenticated session lifetimes. Fail closed on lock or
  authentication failure. Test denied access, disconnect, suspend/resume and
  teardown. See [current limitations](docs/Architecture.md).
- Record source, revision, integrity evidence, license and runtime cost for new
  dependencies. Review upstream changes and patch applicability when updating
  pins. Match kernel modules to the target ABI.
- Before distribution, verify provenance, dependency inventory, image digest,
  signature and recovery procedure per [Versioning](docs/Versioning.md).
  Keep signing material outside builds and untrusted jobs.
