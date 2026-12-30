# Shell and service standard

- Use FreeBSD `/bin/sh` syntax for system scripts. Keep zsh-specific behavior
  in explicitly selected zsh profiles. Quote expansions and use `"$@"` when
  forwarding arguments. Do not use `eval` to interpret configuration or IPC.
- Set a trusted `PATH` and restrictive `umask` in privileged scripts. Validate
  inputs, operation names and target directories before side effects. Keep
  credentials out of tracing and diagnostics.
- Check command outcomes explicitly, including pipeline stages that matter.
  `set -e` alone is insufficient. Distinguish an absent optional component from
  a failed required operation. Return meaningful exit codes.
- Use private temporary locations, cleanup traps and same-filesystem atomic
  replacement for configuration. Preserve required owner and mode. Bound retries
  and waits; make repeated setup safe. Guard destructive operations against
  empty, unexpected or host-root destinations.
- For rc.d scripts use `rc.subr`, explicit `PROVIDE` and dependency ordering,
  an enable knob and predictable start, status, stop and restart behavior.
  Treat startup, hotplug and repeated events as separate test cases.

Check syntax with the declared interpreter (`sh -n` or `zsh -n`). Run
ShellCheck where applicable and explain scoped exceptions. Validate FreeBSD
utility flags and rc ordering in a disposable FreeBSD environment.
