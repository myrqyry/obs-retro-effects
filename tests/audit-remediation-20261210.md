# Audit remediation — 2026-12-10

Reconciled the supplied Repomix report against the live fork at af0eded.
The local main was fast-forwarded to the existing origin/main; the CI pilot
branch and the older dirty MQR checkout were left intact.

- BUG-1: actual libobs converts double numeric defaults to integers, so the
  alleged default-to-zero behavior was not reproduced. Use integer defaults
  and integer slider suffixes anyway to maintain the intended settings contract.
- BUG-2: normalize signed settings before narrowing, clamp all bands to
  1–4000, order min/max, and fill logical grid lengths with guaranteed
  progress. Rebuild on geometry changes, including shrink.
- BUG-3: reset both deadlines on clock wrap and allow an immediate refresh.
- BUG-4: validate codec scaling input, destination, dimensions and effect
  before changing graphics state.
- Blur ambiguity: explicitly draw the intermediate horizontal-pass texture
  in the vertical pass. The real OpenGL impulse test already passed before
  the change; no reproduced blur defect on this backend.
- Shader loader: support whitespace and relative paths, Windows separators,
  checked quoted includes, missing-file propagation and bounded recursion.
  Callers no longer compile missing or partially expanded shader sources.

Verification: five new Linux libobs tests cover glitch defaults/ranges,
zero settings, rollover and resizing, actual codec blend-stack calls and
Gaussian impulse rendering, plus shader file handling. The initial tests
failed for settings types/ranges, rollover, blend balance and include
expansion. The zero-band regression was verified after the correction.
Full codec-enabled suite 30/30; codec-disabled 18/18. Both builds rebuilt
and the five focused tests passed again after changed-line formatting.
clang-format 18 changed-line and new-test checks passed; the prescribed
clang-format 19.1.1 and gersemi were unavailable. Windows/macOS runtime,
D3D11 and sanitizer qualification were not performed. No install or push.

## Follow-up qualification

The loaded plugin now has an integration regression in the foundation
OBS render test: create Digital Glitch with fresh defaults, update all
six band sizes to zero while attached to an active source, verify the
effect changes a patterned image while preserving opacity, then update
to reversed ranges and verify rendering continues. Both build variants
passed. The codec-enabled run reported 17,592 changed pixels and all
19,200 pixels opaque. This exercises the actual module, rather than
only the separately linked test helpers.

All five focused audit cases also passed when the directly linked
production source files and audit executable were built with Clang 18
AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection was
disabled for this run; libobs and the graphics driver were not
instrumented. This is targeted Linux coverage, not full-module sanitizer
or cross-platform qualification. Temporary sanitizer artifacts removed.
