#pragma once

#include "video-roundtrip.h"
#include "codec-worker.h"

#include <obs-module.h>
#include <stdbool.h>
#include <stdint.h>

struct retro_video_obs;

struct retro_video_obs *retro_video_obs_create(const struct retro_video_options *options, bool full_frame);
void retro_video_obs_destroy(struct retro_video_obs *state);
/* Live reconfiguration: poll until backend teardown has completed. */
bool retro_video_obs_try_destroy(struct retro_video_obs *state);
bool retro_video_obs_matches(const struct retro_video_obs *state, const struct retro_video_options *options,
			     bool full_frame);

bool retro_video_obs_request_keyframe(struct retro_video_obs *state);
uint64_t retro_video_obs_forced_keyframes(struct retro_video_obs *state);
bool retro_video_obs_try_stats(struct retro_video_obs *state, struct codec_worker_stats *out);

/* Real video encode/decode. The output is the source-canvas-sized frame,
 * with selectable full-frame or historical 4:3 framing. Holds the last decoded frame until due.
 * false = unavailable/errored; caller may bypass.
 */
bool retro_video_obs_render(struct retro_video_obs *state, gs_texrender_t *input, gs_texrender_t *output,
			    uint32_t output_width, uint32_t output_height, bool encode_frame, int wet, bool alpha);
