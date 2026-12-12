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

## Timing and reset follow-up

Two additional regressions were reproduced against a5fb75a:
the effect-switch lifecycle retained the block minimum/maximum intervals
and RGB maximum drift as user overrides, and malformed numeric intervals
could create non-finite update deadlines. All thirteen Digital Glitch
settings now follow the existing clear-on-switch contract. Finite timing
values are clamped to the UI range (0–4 seconds), reversed bounds are
ordered, and non-finite values use the existing defaults. Changed timing
settings invalidate the old deadline; invalid frame deltas are ignored.
The real OBS switch-away-and-back test checks the cleared overrides,
restored defaults and continued rendering. Targeted ASan/UBSan rerun:
5/5, with the same instrumentation limits noted above.

Full suites after timing/reset changes: codec-enabled 30/30,
codec-disabled 18/18. Both module variants rebuilt successfully.

## Publication qualification

The pre-push check flagged two inherited codec comments. Preserved the
legacy RPZA quality curve and non-sRGB texture binding, with regression
checks for automatic/custom thresholds and an actual SDR color scaling
round trip (45,125,215,255 preserved exactly on Linux OpenGL). Replaced
the speculative comments with the verified behavior; no codec logic
changed. No hook bypass. This test does not qualify HDR or other backends.

## Shared render lifecycle — 2026-12-11

- E-31: a live switch from scanlines to Matrix Rain with no custom atlas
  reproduced stale output (including repeated rendering). All explicit effect
  bypass paths now mark the frame skipped, suppress the shared output pass,
  and repeat passthrough on subsequent renders. CRT stops its remaining passes
  after a skipped mask. Input capture clears the previous success flag.
- E-22: shared Gaussian blur/bloom is allocated only for CRT, Matrix Rain,
  and Bloom. It is retained across switches among these effects, released
  otherwise, and teardown tolerates an absent resource.
- Linux OpenGL (Xvfb/llvmpipe): codec-enabled 31/31, codec-disabled 19/19.
  Native tests cover missing-atlas passthrough, Bloom/CRT/Scanlines/Bloom
  switching, and existing Matrix Rain rendering. Allocation routing is
  additionally checked by a source contract; no GPU timing or VRAM benchmark
  was performed. Windows/macOS verification remains outstanding.
