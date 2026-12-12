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

## Universal effect mix — 2026-12-11

- Shared `retro_wet_mix` setting defaults to 100%, clamps finite values
  to 0–100%, and retains the value across effect switches. The native
  output shader interpolates the current upstream frame and processed
  output in linear color space; the legacy Draw path remains at 100%.
  At 0%, passthrough retains temporal effect processing. No new mix texture.
- Frame Skip captures its first valid frame and recaptures after geometry
  changes rather than holding a previous effect's texture.
- Native regression first failed before the mix implementation and then
  matched 13,600 scanline pixels against a linear interpolation oracle.
  The held-frame regression also failed before the Frame Skip correction;
  red wet and blue live dry inputs then produced the expected purple mix,
  with exact endpoint behavior within the test tolerance.
- Full Linux OpenGL/Xvfb suites: 31/31 codec-enabled, 19/19 codec-disabled.
  Existing full-strength rendering is unchanged for the tested effects.
  Partial-alpha compositing, HDR, Windows/macOS and hardware-GPU timing
  were not separately qualified.

## Asynchronous CPU diffusion — 2026-12-11

- E-21: Floyd–Steinberg, Atkinson and Sierra Lite now run their unchanged
  C or opt-in Rust kernel on a per-filter worker. CPU handoff uses
  try-locks, owned buffers, one worker job/result and one staged frame;
  busy filters hold the last compatible result rather than wait for CPU
  processing. Before a compatible result exists, the input passes through.
- Stage and map occur on different video ticks. Only the render thread
  accesses textures and graphics APIs. Settings and geometry invalidate
  old generations; resize never joins a worker. Destroy joins outstanding
  bounded work. Driver mapping/upload and destruction may still block.
- Worker tests compare every diffusion method to the synchronous kernel
  with padded stride, alpha, input ownership, backpressure and stale-result
  rejection. The native OBS render suite exercises all 12 dither modes,
  large logical pixels and the Rust implementation when enabled.
- Codec-enabled Linux: 32/32. Rust Linux: 21/21. Codec-disabled parallel
  run: 19/20; its existing codec SDR graphics test returned black once,
  then passed five consecutive isolated reruns and the complete serial suite
  (20/20). Hardware-GPU latency,
  throughput, long-session performance and Windows/macOS are unqualified.

## Nonblocking codec reconfiguration — 2026-12-11

- E-24: live codec option and framing changes mark the previous worker
  retiring, discard staged/decoded frames, and poll without blocking for
  backend cleanup. Only one old state is retained; the latest settings
  are applied when it is safe to reclaim, and the source passes through
  meanwhile. Switching to the legacy approximation also retires the real
  codec. Encoder construction and destruction remain worker-owned.
- A controlled worker test holds processing and backend destruction
  behind independent gates, verifies retirement polling returns before
  either is released, and rejects further submissions/output retrieval.
  It then verifies normal completion and join. The complete real-codec
  OBS suite passed 33/33, including all eight codec render cases,
  historical framing, live alpha, and portrait rendering. Codec-disabled
  suite passed 20/20; standalone native codec project passed 4/4.
- GPU resource creation/destruction, staging maps and the final filter
  destruction can still block; no hardware latency benchmark or
  Windows/macOS verification is claimed.

## Dual-Kawase bloom — 2026-12-11

- E-23: shared Bloom algorithm dropdown in Bloom, CRT and Matrix Rain;
  Gaussian remains the default. Dual Kawase reuses the bundled normalized
  down/up kernels with a bounded five-level pyramid, source-texel sample
  offsets and cached targets. Radii below two pixels use Gaussian.
- Native rendered-pixel regression failed before implementation, then
  passed: wide halo 2,153 pixels, narrow halo 304 pixels, zero radius and
  rejected threshold both zero halo pixels. Gaussian output matched
  after switching back; uniform-field normalization and maximum size
  passed. Native Matrix Rain produced distinct Kawase output and live
  Bloom/CRT/Scanlines/Bloom switches passed.
- Linux OpenGL/Xvfb: codec-enabled 33/33, codec-disabled 20/20. No
  hardware GPU benchmark or Windows/macOS qualification. The radius is
  approximate and Gaussian/Kawase output is not pixel-equivalent.

## Cartesian YIQ NTSC — 2026-12-11

- E-25: signed RGBA16F YIQ signal, affine RGBA8 fallback, direct
  Cartesian interpolation and chroma attenuation without phase rotation.
  Removed polar encode and per-tap trigonometric reconstruction. Failed
  encode/decode target creation now bypasses instead of using stale output.
- Native hue-seam regression: before max red 51 / min blue 165;
  after max red 2 / min blue 253. Explicit packed shader test gave
  max red 3 / min blue 253. Existing roundtrip and saturation tests passed.
- Linux OpenGL/Xvfb: codec-enabled 34/34, codec-disabled 21/21.
  Packed shader math exercised directly; actual float allocation failure
  was not injected. Hardware timing, full artifact appearance equivalence,
  and Windows/macOS remain unqualified.

## Custom palettes and OKLab — 2026-12-11

- E-14: six additional built-in palettes, stable existing IDs, shared
  bounded HEX/GPL/JASC parser, up to 256 entries, duplicate removal,
  selectable OKLab or legacy RGB matching and content-keyed GPU cache.
- Standalone palette tests cover all formats, malformed input, row and
  file limits, 256 colors, distinct perceptual matching and built-ins.
  Native OBS tests cover custom Posterize file edits at the same path,
  switching RGB/OKLab, invalid-file passthrough and custom GPL Dither.
- Linux OpenGL/Xvfb: codec-enabled 34/34, codec-disabled 21/21.
  Files are reread on settings updates (no watcher); LUT construction
  remains synchronous on cache misses. CPU palette diffusion is E-05,
  not delivered here. Hardware color calibration, latency and other
  platforms remain unqualified.

## Palette-aware CPU diffusion — 2026-12-11

- E-05: all three diffusion modes use the shared nearest-color LUT and
  propagate RGB error against the selected palette color. Worker owns
  palette snapshot, caches both metric and content, and computes the LUT
  off the render thread. Palette changes invalidate old generations.
- Worker tests verify palette ownership, transparent pixel preservation,
  actual error propagation, and unchanged uniform diffusion parity.
  Native OBS tests verify all three CPU palette modes and restoration of
  original no-palette output.
- Linux codec-enabled 34/34, codec-disabled 21/21, Rust-enabled 22/22.
  Rust builds retain the Rust uniform kernel and use C for palette jobs.
  Matching is approximate on a 32-cubed LUT; no hardware latency or
  Windows/macOS qualification. Previously ignored saved CPU palettes now
  take effect; No Palette restores prior behavior.

## Effect preset library — 2026-12-11

- E-03: ten curated bundled JSON looks, named user Save/Load/Delete in
  the module config directory, and portable JSON import/export.
  Uses libobs serialization and current effect property definitions for
  scalar validation; local paths and source bindings excluded. Same-effect
  application only, unlike the report's proposed automatic type switch.
- Native property-button tests first failed without the feature, then
  passed: static scanline export/import and fresh-instance saved look
  render equivalence, duplicate rejection, deletion, malformed/wrong-
  schema/effect/type/range/list/unknown-key rejection, all 15 fresh
  effect exports and all 10 built-in loads. The fresh render test
  freezes animation from creation; runtime phase is not a preset value.
- Linux codec-enabled 34/34 and codec-disabled 21/21. No GUI visual
  inspection, Windows/macOS qualification or multi-process concurrent
  library editing test. Built-ins are starting points, not complete
  calibrated hardware profiles.

## Native action automation MVP — 2026-12-11

- E-71 partial: source-local retro_trigger_action, retro_get_telemetry,
  and retro_state_changed. Bounded atomic mailbox, generation-tagged
  effect identity, video-tick dispatch, invalid/busy rejection and
  cancellation on effect switch. No direct caller-thread GPU mutations.
- Native OBS regression failed before implementation, then passed:
  cathode off/on pixels, VHS OSD flash and restoration, digital glitch
  burst and restoration, RPZA forced frame replacing retained color,
  action completion, busy rejection and effect-switch cancellation.
- Linux codec-enabled 34/34 and codec-disabled 21/21. Formatting and
  diff checks clean. RPZA completion means armed; cathode runtime state
  can reset on a normal settings update. FFmpeg keyframe forcing,
  named preset procedure, VHS transport, worker timing/bitrate telemetry,
  and websocket/Soma integration are not delivered. No cross-platform
  or thread-sanitizer qualification.

## Native preset and transport procedures — 2026-12-11

- E-71 continuation: retro_apply_preset (exact name, explicit built-in/user
  selection) reuses the existing property validator and normal OBS update.
  Serialized control-thread callers only; synchronous bounded file reads;
  no concurrent effect switch/settings transaction or completion signal.
- retro_set_vhs_transport queues all six device states using the existing
  atomic action slot. Updates runtime OSD and counter behavior; telemetry
  reports effective transport and normal settings updates restore saved
  values. Does not control upstream media.
- Native tests failed before implementation and passed afterwards: named
  user preset on fresh instance, built-in matching/rejection, invalid and
  wrong-effect transport rejection, changed OSD pixels, all six states,
  preserved saved settings and normal-update reset. Linux codec-enabled
  34/34 and codec-disabled 21/21; formatting and diff checks clean.
- Still open: native real-codec keyframe forcing, worker telemetry,
  cross-plugin/websocket integration, and lifecycle concurrency qualification.

## Authentic codec keyframe automation — 2026-12-11

- E-71 continuation: request actual FFmpeg I pictures in H.263, MPEG-4
  Part 2, FLV1 and MPEG-1. Confirmation matches packet PTS to the
  requested input PTS and requires AV_PKT_FLAG_KEY. No codec restart.
- Worker owns the request and publishes confirmed counts atomically.
  OBS procedure arms the request; current-worker confirmation is separate
  telemetry. Requests may coalesce or be lost on error/reconfiguration.
- Direct regression initially failed to compile without the API; tests
  then confirmed one additional keyframe per supported encoder. SVQ1
  ignored the request and is explicitly unsupported; Cinepak/MS Video 1
  unqualified, MJPEG already intra-only. Worker and native MPEG-4 OBS
  procedure-to-confirmed-packet paths passed, including rejection of SVQ1.
- Linux codec-enabled 34/34, codec-disabled 21/21, formatting/diff clean.
  Cross-platform qualification and general worker telemetry remain open.

## Native worker performance telemetry — 2026-12-12

- E-71 continuation: codec and CPU diffusion workers expose try-lock statistics;
  the video tick publishes copied snapshots without waiting on worker or caller
  locks. Procedure callers receive JSON and never access worker pointers.
- Both workers report counts, pending/running/ready state, cumulative and last
  processing duration; codec reports actual encoded bytes/packets/keyframes
  and estimated media bitrate, diffusion reports consumed and stale results.
- Worker tests initially failed to compile before API implementation; native
  procedure regression failed before snapshot integration and passed afterward.
  Linux codec-enabled 34/34, codec-disabled 21/21, Rust diffusion 22/22.
- Statistics are per-worker and sampled; dropped submissions are not every
  missed video frame. Bitrate is bytes/packet times configured FPS, not
  wall-clock throughput. Platform/thread-sanitizer qualification, Soma
  integration and websocket vendor bridge remain outstanding.
