#pragma once
#include <graphics/graphics.h>
#include <stdbool.h>
#include "retro-palette.h"
#include <obs-module.h>

struct retro_palette_gpu {
	gs_texture_t *primary;
	gs_texture_t *alternate;
	struct retro_palette cached;
	enum retro_palette_metric metric;
};

/* Call inside OBS graphics context (video_render or explicit enter/leave). */
bool retro_palette_gpu_ensure(struct retro_palette_gpu *gpu, const struct retro_palette *palette,
			      enum retro_palette_metric metric);
void retro_palette_gpu_destroy(struct retro_palette_gpu *gpu);

void retro_palette_add_options(obs_property_t *list);
void retro_palette_read_settings(struct retro_palette *out, int id, const char *path);
