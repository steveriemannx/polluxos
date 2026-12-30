# C engineering standard

Applies to first-party C, especially the wlroots compositor. Follow local style
and the pinned dependency headers. Keep upstream and vendored conventions intact.

- Group state by lifetime: server, output, seat, surface and transient interaction.
  Keep helpers private unless a documented module boundary requires export.
- Document owned and borrowed handles. Initialize state before registering
  listeners. Check allocations, size arithmetic and return values. Use ordered
  cleanup labels for partially initialized resources; release each resource once.
- Pair each `wl_listener`, event source and timer with its removal. Handle
  callbacks that destroy a surface or output during iteration. Do not retain
  borrowed protocol data beyond its documented lifetime.
- Keep scene and protocol mutations on the owning event loop. Avoid blocking
  I/O in frame and input handlers. Keep signal handlers async-signal-safe.
- Validate client requests, coordinate transforms, buffer dimensions and scale.
  Respect protocol versions and send errors through the correct protocol path.
- Track damage for both old and new geometry. Test focus and visibility during
  map, unmap, output removal, session swap and client crash. Verify idle and
  frame timing after changes to repaint scheduling.

The compositor opts into unstable wlroots APIs. Review source and runtime
compatibility together on every dependency update.
