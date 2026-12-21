# OBS Retro Effects

*Bringing the totally rad '80s and '90s back to life.*

> **Experimental fork of [FiniteSingularity/obs-retro-effects](https://github.com/FiniteSingularity/obs-retro-effects).**
> These source changes are **not** an official upstream release. The
> [upstream release downloads](https://github.com/FiniteSingularity/obs-retro-effects/releases)
> do **not** contain the fork additions described below. The module ID
> is unchanged, so **do not install both builds side by side**.
> Fork-specific behavior has been tested locally on Linux, not certified
> across the versions/platforms supported by upstream.

The baseline filters, original images, and plugin architecture belong to
[FiniteSingularity's upstream project](https://github.com/FiniteSingularity/obs-retro-effects).
[Upstream issues](https://github.com/FiniteSingularity/obs-retro-effects/issues)
are for upstream releases; report fork-specific changes to the fork maintainer.

## Fork showcase

Actual OBS renders of the same source footage using the additions in this fork.

<table>
  <tr><th>Original</th><th>True blue noise</th></tr>
  <tr><td><img src="docs/showcase/clean.webp" width="400" alt="Original footage"></td><td><img src="docs/showcase/blue-noise.webp" width="400" alt="True blue noise dithering"></td></tr>
  <tr><th>H.263 historical profile</th><th>VHS VCR display</th></tr>
  <tr><td><img src="docs/showcase/codec-h263.webp" width="400" alt="Real H.263 encode/decode output"></td><td><img src="docs/showcase/vhs-vcr.webp" width="400" alt="VHS tape distortion and VCR status display"></td></tr>
</table>

**[Explore the complete animated gallery](docs/SHOWCASE.md)** — all 12 dithering modes,
8 authentic codecs and both VHS display styles. The source clip was generated
with Gemini; the effects were captured from the actual Linux OBS plugin.

## Effect hotkeys (fork)

Every Retro Effects filter instance exposes **Enable effect** and
**Disable effect** under its name in OBS Settings > Hotkeys. Assign
both to one key for a toggle, or bind them separately. No default key
is assigned. Bindings follow the filter when renamed or when its retro
effect type changes, and are saved by OBS with the scene collection.

The native `effect_hotkeys_obs` regression verifies independent
instances, paired-key toggle, repeat/release, save/reload and removal.
It also covers removing a filter before its first deferred update,
which previously could dereference a null cleanup callback.
Inspired by Spectrum's [source hooks](https://github.com/Voidscape-Development/Spectrum/blob/8af962d220c23e7ee3bf1bd78808887203a85950/src/common/source-hooks.c),
using this fork's existing filter lifecycle rather than a global wrapper.

## Introduction

Retro Effects is an OBS plug-in that provides several filters to simulate retro hardware (e.g.- CRTs, NTSC Signals, etc...) giving your OBS sources an authentic retro look/feel. Retro Effects provides the following filters.

Every effect has a shared **Effect mix** slider (0–100%): 0% displays the live input, 100% retains the original effect output, and intermediate values blend in linear color space. The effect continues processing at 0% to retain temporal state, and the mix remains set when changing effect types. This fork extends Dither, Retro Codec, and VHS while retaining the upstream filters.


- [Chromatic Aberration](#chromatic-aberration)
- [Frame Skip](#frame-skip)
- [Interlace](#interlace)
- [Posterize](#posterize)
- [Dither](#dither)
- [CRT](#crt)
- [NTSC](#ntsc)
- [Cathode Boot](#cathode-boot)
- [Matrix Rain](#matrix-rain)
- [Retro Codec](#retro-codec)
- [VHS](#vhs)
- [Bloom](#bloom)
- [Scanlines](#scanlines)
- [Digital Glitch](#digital-glitch)
- [Analog Glitch](#analog-glitch)
- [Fork additions](#fork-additions)
- [Building and testing](#building-and-testing)
- [Local installation and existing assets](#local-installation-and-existing-assets)
- [Validation and limitations](#validation-and-limitations)
- [Conclusion](#conclusion)

## Fork additions

Only the additions **tracked in this source branch** are summarized here,
not changes from other local OBS installations.

| Filter | What's new | Scope |
| --- | --- | --- |
| [Dither](#dither) | Twelve modes in a single dropdown: None/Posterize, Bayer 2×2/4×4/8×8, three directional 2×2 patterns, quasi-random, true void-and-cluster blue noise, and Floyd–Steinberg/Atkinson/Sierra Lite | GPU modes plus genuine CPU error diffusion; integer-only pixel size **1–128 px** |
| [Retro Codec](#retro-codec) | Eight real FFmpeg encode/decode pipelines: H.263, MPEG-4 Part 2, Cinepak, Sorenson Video 1, Microsoft Video 1, FLV1, MPEG-1, Motion JPEG | Optional FFmpeg build, **off by default**; original shader RPZA retained |
| [VHS](#vhs) | Optional VCR and camcorder-style bitmap OSD: transport status, tape speed, channel and simulated tape counter | **Off by default**; composited after upstream tape distortion |

These are not complete recreations of particular cameras, VCR firmware,
analog signals, or historical file/container formats.

## Effect presets

Choose the effect first, then open **Effect presets** in its filter properties.

- **Built-in look:** choose one of ten bundled starting points and click Apply.
  These are artistic starting points, not calibrated hardware emulations.
- **Saved looks:** name the current look and click Save new look. Load or delete
  a selected saved look; duplicate names within an effect are rejected.
  The user library lives in the OBS module config directory as `presets.json`.
- **Import/Export:** choose a local JSON file and explicitly click Import or
  Export. Import validates schema version, effect identity, and parameter
  types/ranges/list values before applying any settings.

Presets carry portable scalar controls, including effect mix and the bloom
algorithm where applicable. Local paths (including custom palette/font files)
and scene/source bindings are deliberately excluded and must be configured
locally. Presets merge into the selected effect; built-in looks override the
listed controls, not every possible control. Preset application does not
switch effect types or serialize internal animation history. JSON documents
are limited to 64 KiB and the named library to 128 entries. Built-ins remain
read-only; user saves use OBS's safe JSON file replacement.

## Native action automation (fork)

Native OBS plugins and scripts with libobs procedure-handler access can call
the procedures on an **individual Retro Effects filter source** (not its parent).
No new network listener or websocket vendor is registered.

| Procedure | Arguments | Result |
| --- | --- | --- |
| `retro_trigger_action` | string `action`, float `duration` in seconds | bool `ok` (accepted, not yet executed) |
| `retro_get_telemetry` | none | string `json` |
| `retro_set_vhs_transport` | int `transport` (0–5) | bool `ok` (accepted) |
| `retro_apply_preset` | string `name`, bool `builtin` | bool `ok` (validated settings submitted) |

Supported actions:

| Action | Selected effect | Behavior |
| --- | --- | --- |
| `cathode_on` | Cathode Boot | Animate runtime progress toward 0% |
| `cathode_off` | Cathode Boot | Animate runtime progress toward 100% |
| `glitch_burst` | Digital Glitch | Reroll bands and temporarily use full glitch amount |
| `vhs_osd_flash` | VHS | Temporarily show full device status, even when OSD is hidden |
| `codec_force_keyframe` | Codec, supported modes | Arm a fresh RPZA frame or request an encoder I picture |

Durations must be finite and greater than zero, up to 30 seconds. The codec keyframe
action validates duration but does not use it as a timer. Each filter accepts
at most one queued or running action; other calls fail immediately. Actions
are consumed on the video tick, not on the calling thread. A filter type
switch cancels pending or running actions. Cathode progress is transient
runtime state; the next ordinary settings update can restore its saved value.
Burst and OSD overrides do not rewrite saved scene settings.

Subscribe to the per-source `retro_state_changed` signal for `action`,
`state` (started, completed, cancelled), and numeric `effect`. Signals
run on the OBS video/update thread: handlers should remain short and
marshal UI work to the frontend thread. Codec completion means the keyframe
request has been armed, not that output pixels have already been presented.
Telemetry version 1 reports `effect`, `busy`, `completed`, `cancelled`,
and `rejected` action counters since filter creation; it is not codec or
diffusion performance telemetry.

VHS transport values are 0 Stop, 1 Play, 2 Pause, 3 Rewind, 4 Fast Forward,
and 5 Record. The procedure queues a transient device-state change and
refreshes the timed OSD; it does not change playback of upstream media.
The `vhs_transport` action emits the same start/completion signals as other
actions. Telemetry includes the effective `vhs_transport` while VHS is
selected. An ordinary settings update restores the saved transport.

Named preset application selects either the bundled (`builtin=true`) or
user library (`builtin=false`), by exact name and current effect.
It validates through the existing property definitions and submits a normal
OBS settings update; missing names and mismatched effects fail. Unlike
timed actions, it performs bounded file I/O synchronously and does not emit
an action completion signal. Call this procedure on a serialized control
thread (normally the frontend UI thread), not from video/render or signal
callbacks, and do not overlap it with an effect switch or another controller
settings edit. The idle check is not a transaction across independent callers.

The keyframe action supports RPZA plus real H.263, MPEG-4 Part 2, FLV1 and
MPEG-1 when native codecs are enabled. The worker requests an I picture
on the next input it processes, without recreating the encoder. The
actual packet PTS and key flag confirm the request. Requests can coalesce
or be lost on encoder failure/reconfiguration; action completion means
armed, not packet confirmation. Codec telemetry adds
`codec_keyframe_supported` and `codec_confirmed_keyframes` (confirmed
requested packets from the current worker, reset on replacement). SVQ1
did not honor the request in qualification; Cinepak and MS Video 1 are
not qualified, and MJPEG is already intra-only. Unsupported modes reject
the action.

### Worker performance telemetry

The existing telemetry procedure also returns an optional `worker` object
when a real codec or CPU diffusion worker is active. It is a cached,
nonblocking video-tick snapshot (not a synchronous query of the worker).

- Common: `kind`, `sample_frame`, `submitted`, `completed`, `dropped`,
  `errors`, `pending`, `max_pending`, `running`, `ready`,
  `processing_ms` (cumulative), and `last_processing_ms`.
- Codec: `recovered`, `encoded_bytes`, `encoded_packets`,
  `encoded_keyframes`, `forced_keyframes`, and `encoded_bitrate_bps`.
  The bitrate is the mean encoded packet size times configured encoder
  FPS, in bits/s; it is not measured wall-clock throughput or a network rate.
  Processing time includes encode/decode and backend initialization/recovery.
- Diffusion: `consumed` counts results accepted for upload and `stale`
  counts successful results discarded because their dimensions or generation
  no longer match. Processing time includes palette LUT construction.

Counters describe the current worker lifetime, not the entire OBS session.
Codec drops include replaced pending inputs and rejected submissions, and
diffusion drops count rejected busy submissions, not every video frame
skipped while waiting for a worker. Queue occupancy counts pending inputs,
excluding the running job and ready output. Contended snapshots may be
skipped, so check the sample frame and allow for a delayed snapshot around
reconfiguration. The worker section is omitted when no applicable worker
has been sampled. A separate obs-websocket vendor bridge is not implemented.

## Building and testing

[Build checks](https://github.com/myrqyry/obs-retro-effects/actions) ·
[README integrity](.github/workflows/readme.yml) ·
[OBS 33 compatibility](.github/workflows/obs33-compatibility.yml)

All eight platform/SDK jobs passed at source checkpoint `3594549` in the [verified Actions run](https://github.com/myrqyry/obs-retro-effects/actions/runs/46096644136) (OBS 32.2.0 and 33.0.3; Linux x86_64, Windows x64, macOS Intel and Apple Silicon). The run produced eight downloadable test packages. Choose the package matching your installed OBS and architecture; CI artifacts are not tagged releases and may expire.

The Linux shared verifier requires 25 registered native tests, including
the Matrix Rain custom glyph-atlas check and eight native codec rendering
cases. Native Windows and macOS packages include FFmpeg codecs, with the
optional Rust dither path disabled. The fork's original CI, formatting/README
and OBS33 compatibility workflows also passed at this merge checkpoint.
These results are not equivalent to running every effect on each platform.

Use a **source checkout with this branch's commits**, not an upstream
release download. The Linux build needs CMake 3.28+, Ninja, C/C++
compilers, libobs development headers and libraries, and a compatible OBS
runtime. Headless OBS rendering tests also need `xvfb-run` and a working
OpenGL implementation.

Dither and VHS additions (default build, **no FFmpeg required**):

```bash
cmake --preset ubuntu-x86_64 -DBUILD_TESTING=ON -DENABLE_VIDEO_CODECS=OFF
cmake --build --preset ubuntu-x86_64 -j4
ctest --test-dir build_x86_64 --output-on-failure
```

For the eight authentic video codec paths, additionally install the
`libavcodec`, `libavutil`, and `libswscale` development libraries:

```bash
cmake --preset ubuntu-x86_64 -DBUILD_TESTING=ON -DENABLE_VIDEO_CODECS=ON
cmake --build --preset ubuntu-x86_64 -j4
ctest --test-dir build_x86_64 --output-on-failure
```

`ENABLE_H263_CODEC=ON` remains a legacy alias for enabling all eight
codecs. No FFmpeg dependency is needed for the Dither or VHS additions.
These Linux tests exercise native algorithms and real, headless OBS
shader rendering/UI; enabling codecs adds round-trips and all eight
codec OBS render tests. Compilation alone does not demonstrate that
effects display correctly.

## Experimental Rust error diffusion (Linux only)

The **default** CPU dithering kernel is still C on every platform.
A Linux-only, opt-in Rust implementation of Floyd–Steinberg, Atkinson,
and Sierra Lite can replace that kernel without changing OBS graphics
integration, shaders, saved settings, or the other filters.
Only `rustc` is needed (tested with 1.75); no Cargo dependencies.

```bash
cmake -S . -B build_rust_dither -G Ninja -DBUILD_TESTING=ON \
  -DENABLE_RUST_DITHER=ON -DENABLE_VIDEO_CODECS=OFF
cmake --build build_rust_dither --parallel 2
ctest --test-dir build_rust_dither --output-on-failure
./build_rust_dither/test_dither_rust_parity --bench
```

`dither_rust_parity` compares the Rust and existing C kernels byte-for-byte
across dimensions, strides, color depths, alpha values, and all three modes.
The regular headless `dither_obs_render` test exercises the opt-in Rust
implementation through the actual OBS filter.

**This is a correctness experiment, not a performance upgrade.**
On the Linux development PC, initial standalone 512×288 and 1024×576
benchmarks found Rust consistently slower than C (timings varied
with kernel, resolution, and run). Its static Rust runtime also makes
the experimental plugin binary significantly larger.
That excludes GPU readback/upload and has not been validated for long
OBS streaming sessions. Rust support is not enabled in regular
cross-platform packaging; do not install this over a working plugin
without explicitly testing and backing up the installed version.

## Local installation and existing assets

The fork and upstream share **the same OBS plugin ID**. Back up your
OBS configuration, plugin binary, and **entire plugin data directory**,
including custom shaders/locales/fonts, before replacing anything.
Shut down OBS when doing a manual install and restart it afterward;
the running application does not reload plugin binaries.

The verified development PC uses this user-local **legacy layout**:

```text
~/.config/obs-studio/plugins/obs-retro-effects/
├── bin/64bit/obs-retro-effects.so
└── data/
    ├── locale/en-US.ini
    └── shaders/...
```

The built binary is at `build_x86_64/obs-retro-effects.so` and
matching resource files are in the checkout's `data/` directory.
The plugin needs both the binary **and** matching data resources.
Other OBS versions/packages and operating systems may use different
installation layouts; see the CMake packaging definitions.

**Do not blindly overwrite existing data.** Some local installations
also include a separate, uncommitted VCR font-atlas and Macrovision
experiment from another checkout. That older work is **not part of this
branch**, even if its shader/assets are present in an installed copy.
Back up and explicitly merge custom resources if needed.

## Validation and limitations

At the **October 30, 2026** local checkpoint, the codec-enabled Linux
build passed **16/16 automated tests**, and the FFmpeg-disabled build
passed **6/6**. Installed-path checks covered OSD, dithering, H.263
and MJPEG. This is **not** a public release or cross-platform
certification.

- CPU error diffusion uses a bounded background worker and deferred GPU
  staging. Mapping and upload can still stall on the graphics driver;
  the codec gallery also uses a bounded worker with deferred staging and
  asynchronous backend retirement during settings changes.
  Long-session streaming performance and latency remain unverified.
- The VHS OSD counter and transport are **simulated**, not linked to
  playback of the underlying OBS source. The glyphs/layout are
  generic hardware-inspired designs, not a specific vendor's firmware.
- The eight real codecs require FFmpeg (enabled in the shared test packages). Windows/macOS packages were built and verified; interactive codec rendering on those platforms remains unqualified.
- Existing screenshots below are **upstream** illustrations, not images
  of the new fork-only modes.

See the filter-specific sections for settings, implementation details,
and caveats.

---

## Chromatic Aberration
This filter provides the abilility to shift the red, green, and blue color channels, either manually using the `Manual` type, or by simulating lens CA using the `Lens` type.

In Manual mode, each color channel can be individually shifted by a user specified distance and direction.

In Lens mode, color channels are shifted radially from the source's center by a user specified per-channel amount.

![chromatic aberration filter preview](.github/assets/images/chromatic-aberration.png)

## Frame Skip
The frame skip filter allows the user to replicate skipped frames or lower framerates.  It provides a single slider to specify the number of frames skipped between frame renders.

![frame skip filter preview](.github/assets/images/frame-skip.png)

## Interlace
Interlacing is a technique where alternating lines of an image are displayed in two sequential fields, creating a complete frame that refreshes half of the lines at a time, commonly used in older television broadcasts.  This leads to characteristic combing artifacts that are seen when converting interlaced video to modern progressive scan displays.

The interlacing filter allows the user to specify the interlace line thickness, brightness reduction of the alternating field lines, and alpha reduction of the alternating field lines.

![interlace filter preview](.github/assets/images/interlace.png)

## Posterize
Posterizing is a process to reduce the number of colors in an image to create a simplified, graphic-like effect, often resembling a poster or comic book style.

Users have the ability to adjust the number of color levels used in the posterization process as well as options for how color palette sampling is handled.  Options for sampling include the original image colors, a user specified 2-color gradient, or the horizontal center line of any OBS source or scene.

The **Hardware Palette** option matches colors using a shared 32³ lookup
table. Choose Game Boy DMG, Game Boy Pocket, CGA Palette 0 or 1, EGA,
Commodore 64, NES (representative display colors), PICO-8, Sweetie-16,
or a custom palette file. **Color matching** offers RGB (classic), the
compatibility default, and OKLab (perceptual). These are full-color
matches, not luminance-gradient sampling.

Custom palettes accept Lospec-style HEX (one six-digit RGB value per
line, optional #), GIMP GPL, and JASC PAL files, with 2–256 distinct
colors and a 256 KiB file limit. Duplicate entries are deduplicated;
malformed files bypass the filter rather than reusing stale colors.
The file is reread on settings updates, not watched continuously.
Reapply or change a palette setting after editing a file in place.
The original color-handling options remain unchanged.

![posterize filter preview](.github/assets/images/posterize.png)

## Dither
Send your video back to Windows 3.1 with the dithering filter.  Dithering is a technique used on lower bit-depth displays to smooth transitions between different colors or shades by adding noise or patterns, thereby reducing the appearance of banding or color stepping.

All twelve modes, captured from the real OBS filter using the same footage, **2 color steps per channel** and **2 px** logical pixels:

<table>
  <tr>
    <th>None / Posterize</th>
    <th>Bayer 2×2</th>
    <th>Bayer 4×4</th>
  </tr>
  <tr>
    <td align="center"><img src="docs/showcase/posterize.webp" alt="None / Posterize dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/bayer2.webp" alt="Bayer 2×2 dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/bayer4.webp" alt="Bayer 4×4 dithering preview" width="300"></td>
  </tr>
  <tr>
    <th>Bayer 8×8</th>
    <th>Directional horizontal</th>
    <th>Directional vertical</th>
  </tr>
  <tr>
    <td align="center"><img src="docs/showcase/bayer8.webp" alt="Bayer 8×8 dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/directional-h.webp" alt="Directional horizontal dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/directional-v.webp" alt="Directional vertical dithering preview" width="300"></td>
  </tr>
  <tr>
    <th>Directional diagonal</th>
    <th>Quasi-random</th>
    <th>True blue noise</th>
  </tr>
  <tr>
    <td align="center"><img src="docs/showcase/directional-d.webp" alt="Directional diagonal dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/quasi-random.webp" alt="Quasi-random dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/blue-noise.webp" alt="True blue noise dithering preview" width="300"></td>
  </tr>
  <tr>
    <th>Floyd–Steinberg</th>
    <th>Atkinson</th>
    <th>Sierra Lite</th>
  </tr>
  <tr>
    <td align="center"><img src="docs/showcase/floyd-steinberg.webp" alt="Floyd–Steinberg dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/atkinson.webp" alt="Atkinson dithering preview" width="300"></td>
    <td align="center"><img src="docs/showcase/sierra-lite.webp" alt="Sierra Lite dithering preview" width="300"></td>
  </tr>
</table>

[Original footage, capture details, and the other effect galleries](docs/SHOWCASE.md).

All **12 options** live in the single **Dither Type** dropdown:

- **None (Posterize), GPU:** nearest-level RGB quantization *without* noise,
  ordered thresholds, or error propagation. This is different from bypassing
  the filter: color steps, monochrome, contrast and gamma still work.
- **Bayer and directional, GPU:** Bayer 2×2, 4×4, 8×8; directional 2×2
  Horizontal, Vertical and Diagonal masks from noita-chat
  (utils/colorScience.ts). These intentionally repeat threshold ranks and
  are **not** ordinary Bayer permutations.
- **Blue noise (void-and-cluster), GPU:** a genuine, deterministic and
  **tileable 64×64** blue-noise threshold mask generated using Ulichney's
  three-phase void-and-cluster procedure. The R8 mask is generated once and
  embedded in the plugin; the shader point-samples it per logical pixel.
  There is no per-frame CPU mask generation or added random flickering.
- **Quasi-random, GPU:** the retained original Hilbert R1/triangular noise
  mode (previously "Unordered"). **Not** the same algorithm as blue noise.
- **True sequential error diffusion, CPU:** Floyd–Steinberg, Atkinson,
  Sierra Lite; actual neighbor-error propagation weights from noita-chat,
  not ordered masks relabeled as diffusion.

The optional **Palette** dropdown supports the same nine built-in and
custom palettes as Posterize in every GPU dithering mode. The original
**No Palette** setting keeps per-channel RGB quantization.
The shader uses a point-sampled, precomputed 32×32×32 RGB lookup to
choose between two actual palette colors at each Bayer/blue-noise/
quasi-random threshold; **None (Posterize)** selects the nearest palette
color without dithering. Lookup textures are rebuilt when palette
content or matching metric changes, not on every frame.

Floyd–Steinberg, Atkinson, and Sierra Lite also support built-in and custom
palettes and either matching metric. The worker selects a nearest palette
color from the shared 32³ lookup and propagates the actual RGB vector error
through the existing diffusion weights. Palette lookup construction and
diffusion run on the worker, with generation checks preventing stale frames
after palette edits. **No Palette** retains the original per-channel diffusion.
Existing CPU scenes with a previously hidden palette selection now honor
that selection; choose No Palette to restore the previous appearance.
Experimental Rust builds use Rust for uniform diffusion and the shared C
kernel for palette diffusion.
Dither size, monochrome, gamma, contrast and color depth remain configurable.
**Dither Size** is an integer-only slider from 1–128 px for every mode.
The default remains 1 px; larger values create chunkier logical pixels.
Old fractional values are converted to the nearest whole pixel and
clamped to that range when the filter loads. Dither method choices
and other settings are preserved.

The Bayer matrix size is integrated into the single dropdown. Saved Bayer
sizes from the older two-control interface migrate without changing their
visual result. Noise offsets apply to both the original Hilbert method and
the tileable blue-noise mask. Pixel rounding is hidden only for CPU diffusion.

The blue-noise mask can be regenerated with Python, NumPy and SciPy
(developer-only dependencies):

```bash
PYTHONNOUSERSITE=1 python3 scripts/generate-blue-noise-mask.py
```

The script validates 256 equal-population levels and low-frequency spectral
suppression against a shuffled white-noise threshold mask at 25%, 50%, and
75% coverage. The file src/filters/blue-noise-mask.generated.h is checked
in so the installed plugin has **no runtime Python dependencies**.

Reference: R. Ulichney, "Filter Design for Void-and-Cluster Dither Arrays",
SID 1994, https://cv.ulichney.com/papers/1994-filter-design.pdf.

**Performance:** GPU ordered modes are single-pass. Error diffusion
uses deferred GPU readback, a sequential CPU propagation pass on a
worker thread, and nearest-neighbor texture upload of completed results.
The pipeline retains at most one staged frame and one worker job/result.
While busy it repeats the most recent compatible processed output; until
the first compatible result arrives it passes through the current source.
Changing diffusion settings or source dimensions discards outdated results.
The worker never calls graphics APIs, and resizing does not join it.
Filter destruction joins the bounded outstanding job. Dither size
is at least 1 px in these CPU modes, and processing resolution is capped
to 1024 logical pixels on either axis to limit work on high-resolution
sources. The default C kernel now keeps a persistent three-scanline RGB
error buffer (**36 KiB** for 1024 logical pixels wide, versus **6.75 MiB**
of temporary full-frame float storage previously). No per-frame CPU scratch
allocation is required by the OBS C path; the optional Rust kernel is
unchanged. Its pixel results remain byte-for-byte equal to Rust across 384
parity fixtures. On the development PC, native 1024×576 CPU-only diffusion
measured roughly 16–23 ms per frame (not including OBS readback/upload).
This is historical kernel-only timing, not a measurement of the new pipeline.
Do not assume 60 fps or zero latency: staging and mapping occur on separate
video ticks, but driver mapping/upload may block. Use larger dither pixels
to reduce CPU work.
The GPU-based modes have no CPU readback requirement.

Older ordered/unordered mode IDs and their saved settings are preserved.
These methods are available without enabling the optional FFmpeg codecs.

## CRT
The CRT Filter simulates various effects/artifacts as seen on older Cathode Ray Tube displays. Taste the static.

This filter provides 24 different phosphor mask layouts, and the ability to change the mask intensity. Also provides phosphor bloom with adjustable bloom size and threshold, CRT Geometry including corner radius, barrel distortion, and vignetting, and black and white level color correction.

![crt filter preview](.github/assets/images/crt.png)

## NTSC
NTSC is a video broadcast standard used in North America and parts of South America and Asia, defining how color and monochrome video signals are transmitted and displayed on analog televisions. NTSC comes with its fair share of issues, leading to some calling it "Never The Same Color."

The NTSC filter simulates encoding and decoding a source introducing adjustable artifacts commonly experienced on older analog TVs. The signal intermediate stores signed Cartesian YIQ in RGBA16F, avoiding false hue fringes from interpolating wrapped phase angles and repeated trigonometric chroma decoding. If the float target cannot be created, a biased RGBA8 Cartesian representation is used instead (lower precision and clipped luma headroom). Tuning attenuates chroma without rotating its hue. User adjustable parameters include:

- Tuning Offset: simulates errors in tuning in an NTSC signal; vertical roll and recovery are consistent across canvas frame rates (60 FPS reference).
- Luma noise: adds static noise to the NTSC luma signal
- Luma banding: adjustable size, strength and luma band/ring count.
- Chroma bleed size, steps and strength
- Brightness and saturation adjustment performed in the same way as done on an analog TV.
 
![ntsc filter preview](.github/assets/images/ntsc.png)

## Cathode Boot
When turning a CRT on and off, a characteristic vertical and horizontal collapse effect is commonly seen.

The CRT Boot filter provides the user with a progress slider (animatable with the move value plugin) that simulates CRT horizontal and vertical collapse.  The user can adjust geometry through the horizontal thickness, vertical thickness, and glow parameters.  Additionally the horizontal and vertical collapse as well as final fadout timing can be modified.

![cathode boot filter preview](.github/assets/images/cathode-boot.png)

## Matrix Rain
You are now in The Matrix! The matrix rain filter uses the luminosity of a source, and animates the Matrix asthetic as seen in the iconic movie franchise of the same name.

It might not teach the user Kung-Fu but it will definitely make them say "Woahh!" by giving plenty of options to make the perfect rain effect, including:

- Several built-in character/font sets, and the ability to generate your own.
- Character scaling
- Noise shift to horizontally shift the rain
- Option to use source colors for the rain particles, or a user specified font and background color
- Black- and White-level adjustment to increase/decrease contrast.
- Minimum fade value for rain trails
- Active rain character brightness
- Rain Trail fade distance
- Rain drop speed
- Charcater bloom radius, threshold, and intensity.

You can also [generate a custom character atlas locally](docs/MATRIX_RAIN_GLYPHS.md)
from an installed font and a string of glyphs, without using the external web
generator. The local script outputs a PNG for the existing **Custom Character
Texture** control; optionally, it registers a named built-in set for the next build.
- If you've read this far, you realize it is not just a movie file running in the background.

![matrix rain filter preview](.github/assets/images/matrix-rain.png)

## Retro Codec
Video conference like its 1995 and you've got a sweet new Connectix QuickCam!  The Retro Codec filter simulates RPZA video codec in all its blocky, noisy, dithered glory.

User adjustable parameters include pixel scale, colors per channel, quality, keyframe interval, and custom thresholds.

![Upstream shader RPZA preview; new FFmpeg gallery not shown](.github/assets/images/retro-codec.png)

### Authentic video codec gallery (this fork; optional)

[Watch all eight real codec profiles on the same footage.](docs/SHOWCASE.md#retro-codec)

The **Retro Codec** filter supports eight real FFmpeg encoder/decoder
pipelines, alongside the original shader-based RPZA. Each real mode
actually compresses the source and displays its decoded frames.
These are different algorithms, not random-noise/block-edge shaders.

| Video codec | Starter format | Encoder input | Era |
| --- | --- | --- | --- |
| H.263 Baseline | 176×144, 10 fps | YUV 4:2:0 | Early 3GP phones |
| MPEG-4 Visual Part 2 Simple | 176×144, 10 fps | YUV 4:2:0 | Later 3GP phones |
| Cinepak | 320×240, 15 fps | RGB24 | 1990s CD-ROM and QuickTime |
| Sorenson Video 1 (SVQ1) | 320×240, 15 fps | YUV 4:1:0 | QuickTime web clips |
| Microsoft Video 1 | 160×120, 15 fps | RGB555LE (15-bit color) | Video for Windows / AVI |
| Sorenson Spark / FLV1 | 320×240, 15 fps | YUV 4:2:0 | Early Flash web video |
| MPEG-1 | 352×288, 25 fps | YUV 4:2:0 | PAL Video CD-era |
| Motion JPEG | 320×240, 15 fps | Full-range YUV 4:2:2 | Early digital cameras |

Enable **Historical profile** after selecting any real codec to use its
fixed era-inspired compression settings (the profiles used by framerot's
Codec Crush). Custom encoder controls hide while this is enabled; turn it
off to return to your previously adjusted settings. The original RPZA
shader is unaffected. Historical profile uses full-source framing by
default, matching framerot's Codec Crush presentation. Choose **4:3 center
crop** for the original TV-shaped composition, or **Full frame** to fill
the original source even in custom mode. Auto uses 4:3 in custom mode and
full frame in historical mode. The encoder retains its actual low-resolution
pixel lattice; the full-frame option maps it back across the source.

**Wet mix** blends decoded RGB with the live image; **Preserve live source
alpha** (on by default) uses the current source transparency instead of
opaque codec output. Both controls remain available with historical
profiles or custom settings.

**Bitstream datamosh** exposes packet-level controls for real codecs:
**Drop keyframes after the first**, **Repeat P-frames**, and **Corrupt
packet rate (%)**. These alter locally encoded packets before decoding;
all default to off so ordinary codec rendering is unchanged.

These dimensions are **illustrative starter profiles**, not claims about
every historical device. Each codec now has its own remembered controls,
rather than sharing and overwriting one generic panel:

| Codec | Available controls and practical UI ranges |
| --- | --- |
| H.263 | 5–25 fps, 16–256 kbps target, 1–120 frame GOP |
| MPEG-4 Part 2 | 5–30 fps, 16–512 kbps target, 1–180 frame GOP |
| Cinepak | 5–20 fps, 0–5 codebook refinement passes |
| Sorenson Video 1 | 5–30 fps, motion estimation (Zero / EPZS / X1) |
| Microsoft Video 1 | 5–30 fps; fixed RGB555 video |
| Sorenson Spark | 5–30 fps, 32–1000 kbps target, 1–180 frame GOP |
| MPEG-1 | 5/10/12/15/24/25/30 fps only, 150–2000 kbps target, 1–30 frame GOP |
| Motion JPEG | 5–30 fps, actual JPEG quantizer 2–31 (2 = higher quality) |

The values are bounded to the current experimental capture formats, not
the maximum limits of the underlying video standards. Bitrates are shown
in **kbps** rather than raw bits/second; they are still only encoder targets.
Cinepak, SVQ1, Microsoft Video 1, and Motion JPEG instead expose controls
that FFmpeg actually implements. GOP is absent for independent-frame codecs.
The Cinepak, SVQ1 and JPEG options connect directly to their real encoders.
The encoder's output size still depends on scene complexity, and certain
old formats ignore bitrate settings entirely.

Settings from an earlier version with shared H.263 controls are migrated
once to their original codec, not copied into every other mode. Switching
back and forth preserves each codec's settings. MPEG-1 uses no B-frames
in this low-latency implementation; its PAL dimensions and bitrate do
**not** imply fully VCD-compliant output.

In 4:3 crop mode, the plugin centers a 4:3 capture and displays it with
appropriate bars. Full-frame mode uses the entire source without cropping.
QCIF MPEG-4 explicitly signals a 12:11 sample aspect ratio for 4:3 display.
Alpha is composited live, not encoded in the historical bitstream.

**3GP, AVI, MOV, FLV and VCD are containers/packaging, not codecs.**
These filters process raw video pictures. They do not mux historical
formats, recreate audio, simulate network errors, or emulate optics,
camera sensors or particular consumer hardware.

The gallery is opt-in; see [Building and testing](#building-and-testing)
for FFmpeg requirements and build/test commands. With codecs disabled,
the filter retains its original shader RPZA behavior. Windows/macOS
codec-enabled packages are not yet qualified. See [native codec qualification](docs/NATIVE_CODECS.md)
for the FFmpeg SDK and platform-testing path.

**Unverified:** continuous streaming performance, latency (especially
Cinepak CPU cost), how close output looks to specific hardware captures,
and whether bitrate controls meaningfully influence each encoder.
Encode/decode runs on a bounded per-filter worker (one queued input,
one in flight, latest decoded result). During warmup or codec failure the
live source is used; invalid encoder initialization is retried with a
250 ms cooldown. Codec or framing changes retire the old backend without
waiting for its in-flight encode or cleanup; live input is shown until the
latest settings can start a new worker. GPU mapping, resource creation and
final filter teardown may still stall. Passing tests do not
establish reliable long-running use.

## VHS
Be kind, please rewind. The VHS filter emulates many artifacts seen when playing VHS tapes including tape wrinkle, frame jitter, pop lines, and head switching noise.  It gives the user many tweakable options:
- Frame Jitter: min/max size, min/max period, min/max random interval.
- Tape Wrinkle: occurrence probability, wrinkle size, duration.
- Pop Lines: amount
- Head Switching Noise: Primary noise thickness, amount, Secondary noise thickness, horizontal offset, and amount.

### VCR / Camcorder On-Screen Display (optional)

[Compare both OSD styles in motion.](docs/SHOWCASE.md#vhs-on-screen-display)

The original tape-distortion behavior is preserved. **Display Mode defaults
to Off** on sources without an explicit OSD setting, so no new overlay
appears until you enable it.

- **Status for 5 s, then counter** (selectable hardware-inspired mode):
  changing display style, tape transport, channel or speed starts the status
  display for five seconds, then leaves the tape counter visible.
- **Always show status:** persistent transport indicator, tape counter, speed,
  and VCR channel; **Counter only:** shows just the counter.
- **Character Generator:** VCR (PLAY / STOP / PAUSE / FF / REW / REC, CH, SP/LP/EP,
  counter), or a more restrained **camcorder viewfinder** layout (transport,
  speed and counter). No fake blinking REC circle or viewfinder crosshairs.
- The text is rendered using a purpose-built **5×7 monochrome bitmap**
  character set with a one-pixel black stroke, on a fixed **320×240** OSD
  texture. Point sampling keeps the original hard glyph edges.
- The VCR generates the OSD *after* the tape effects in the shader, so tape
  wrinkles, jitter and head switching do not warp the OSD lettering.
- The counter is **simulated**, advancing during PLAY/REC, holding during
  STOP/PAUSE, and moving at an approximate 4× during FF/REW. It is
  **not synchronized** to the source video timeline or to a physical VCR.
  **Set Counter (seconds)** explicitly changes its start position.
  Switching simulated transport does not change the OBS source playback.

This is a generic, period-inspired hardware display—not an exact font dump
or firmware emulation of a specific Sony, Panasonic or JVC model.
Behavior reference: JVC SR-TS1U operating manual (OSD briefly shows status,
then retains the counter): https://pro.jvc.com/pro/attributes/vhs/manual/srts1u.pdf.

![Upstream VHS tape-effects preview; new OSD not shown](.github/assets/images/vhs.png)

## Bloom
When is too bright not bright enough? When you want the bloom! The bloom filter will blow out those pesky highlights to give that Glam Cam feel to any OBS source.

Glamourous adjustments include bloom intensity, size, and threshold, a application to luminance, individual color channels, or a custom mix of channels.

**Bloom algorithm** is shared by Bloom, CRT and Matrix Rain. Gaussian
(classic) remains the default for existing scenes. Dual Kawase uses up to
five half-resolution downsample levels followed by filtered upsampling,
with the existing size control setting the approximate spread. Very small
radii retain Gaussian behavior. The original brightness threshold, channel
mix, intensity and source alpha remain unchanged. Intermediate textures are
reused while the shared bloom pipeline is active. The two algorithms are
not pixel-equivalent; GPU speedups have not yet been benchmarked.

![bloom filter preview](.github/assets/images/bloom.png)

## Scanlines
Bring your video back to the terminal displays of old with the scanline filter. Adds animated scanlines to your source, with more adjustable parameters than a DEC VT101 Terminal:

- Scanline profile types including sine wave, square, sawtooth, smoothstep, or triangular.
- Scanline period
- Speed
- Intensity

![scanlines filter preview](.github/assets/images/scanlines.png)

## Digital Glitch
D-d-d-d-digital glitch. Channel your innner Max Headroom and experience the glitchiness of the digital world.  The digital glitch filter emulates artifacts seen in corrupted video formats, including random block displacement and color drift.

User changable fields include:
- Block Geometry: maximum displacement, width and height range, interval range.
- Color Drift: maximum drift distance, height range, interval range.

![digital gitch filter preview](.github/assets/images/digital-glitch.png)

## Analog Glitch
This broadcast has been interrupted by analog glitch! Unlike the block digital glitch effect, analog glitch shifts and adds noise to your source in a smooth/contiunous way, much like noisy broadcasts back in the days of analog.

Adjust to your hearts content:
- Maximum random displacement
- Primary Wave speed, scale, and threshold
- Secondary Wave speed, scale, threshold, and influence
- Interference magnitude, line magnitude, and interference alpha
- Color drift maximum distance
- Desaturation Amount

## Conclusion
Grab the retro effects plugin today (as seen on TV) and party like its 1999.
