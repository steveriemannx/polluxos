# C++ engineering standard

Applies to first-party PolluxDesk clients and shared C++ code. Target C++20
without compiler extensions for new targets. Follow the surrounding naming
and formatting. Keep headers self-contained and public APIs narrow.

## Boundaries and ownership

- Keep view construction and event binding separate from data acquisition,
  persistence and platform operations. Share domain logic across clients.
- Prefer values and scoped ownership. Use `std::unique_ptr` for exclusive
  ownership and `std::shared_ptr` only for a real shared lifetime. State the
  owner and invalidation point for borrowed pointers, spans and string views.
- Follow the pinned dui control-tree ownership contract. Do not introduce a
  second owner for adopted controls. Check failure before and after adoption.
  Migrate manual ownership within the affected path, not by bulk replacement.
- Wrap descriptors, child processes, timers, subscriptions and locks in scoped
  handles. Check errors at acquisition and release where they affect results.
  Never propagate exceptions through C callbacks.

## Threading and failure

Access controls on the UI thread. Move blocking I/O, process waits and scans to
cancellable work. Return owned results to the UI thread; reject stale generations
and expired windows. Avoid unguarded captures of `this` in deferred callbacks.
Stop producers, disconnect callbacks and join work before releasing state.
Do not hold a lock while calling unknown code or waiting on the UI thread.

Use explicit units and `std::chrono` for time. Distinguish cancellation,
permission denial, unavailable services and empty results. Localize visible
messages and keep diagnostic context free of secrets.

## Review

Build affected consumers in Debug and Release. Investigate new warnings rather
than suppressing them globally. For ownership changes exercise partial setup,
rapid close, delayed completion and repeated teardown with applicable sanitizers.
Document any retained manual lifetime and why cleanup is safe.
