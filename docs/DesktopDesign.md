# PolluxOS desktop design requirements

These are review criteria for new or changed native UI. They do not imply
that every existing application or backend already implements each behavior.

## Design ownership

- The official basic control theme lives in dui under `themes/polluxos`.
  Change shared controls and reusable theme resources through
  [dui integration](DuiIntegration.md). Edit originals, not embedded output.
- PolluxOS defines desktop conventions and user preferences. Today
  `PolluxTheme.h` selects the embedded theme. Keep reusable desktop interactions
  private to PolluxDesk `common/`. For example, dui supplies a slider, a
  [system API](PolluxKit.md) supplies volume data, and the application connects
  them. A simple binding does not justify a new control or library.
- The compositor owns server-side chrome, window actions and effects involving
  other surfaces. A client owns its content, not pixels behind its window.

## Interaction and appearance

| Area | Requirement |
| --- | --- |
| Visual language | Reuse semantic colors, typography, spacing, icons, corners, elevation and motion from the theme. Propose shared values before duplicating literals. |
| Windows and menus | Provide one caption owner, consistent actions, meaningful enabled states and predictable focus restoration when a menu or dialog closes. |
| Layout | Measure translated text, accommodate font and output scaling, and test minimum sizes. Keep primary actions reachable without clipping. |
| Input | Provide keyboard equivalents, visible focus, accessible names and logical tab order. Preserve composition and selection during IME interaction. |
| Feedback | Distinguish empty, loading, denied and failed states. Explain consequences before destructive operations. Avoid color-only status cues. |
| Motion and effects | Preserve readable contrast without blur or transparency. Respect available accessibility and energy preferences. Avoid idle animation and unnecessary redraws. |

## Review scenarios

Compare light and dark appearance, short and long translations, keyboard-only
and pointer navigation, supported scales and compositor capabilities. Exercise
preference changes while a window is open. Check that dialogs restore focus,
effects have a readable fallback and input stays responsive during service
delays. Record observable state as well as visual differences using
[Testing](Testing.md). For animation and large lists include
[frame and resource measurements](Performance.md).
