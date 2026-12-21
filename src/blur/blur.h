#pragma once
#include <obs-module.h>
#include <util/darray.h>
#include "../obs-retro-effects.h"
#include "../obs-utils.h"
#include "gaussian-kernel.h"

#define MIN_GAUSSIAN_BLUR_RADIUS 0.01f
#define KAWASE_MAX_LEVELS 5

typedef DARRAY(float) fDarray;

struct blur_data;
typedef struct blur_data blur_data_t;

struct blur_data {
	gs_effect_t *gaussian_effect;
	gs_effect_t *dual_kawase_up_effect;
	gs_effect_t *dual_kawase_down_effect;

	gs_texrender_t *blur_buffer_1;
	gs_texrender_t *blur_output;
	enum gs_color_format blur_buffer_1_format;
	enum gs_color_format blur_output_format;

	uint32_t device_type;

	// Gaussuan Blur
	float radius;
	gs_eparam_t *param_kernel_size;
	size_t kernel_size;
	gs_eparam_t *param_offset;
	fDarray offset;
	gs_eparam_t *param_weight;
	fDarray kernel;
	gs_eparam_t *param_kernel_texture;
	gs_texture_t *kernel_texture;
	gs_eparam_t *param_texel_step;
	gs_eparam_t *param_uv_size;
	struct vec2 texel_step;
	float angle;

	// Kawase Blur
	gs_texrender_t *kawase_levels[KAWASE_MAX_LEVELS];
	enum gs_color_format kawase_levels_format[KAWASE_MAX_LEVELS];
	bool kawase_load_attempted;
};

extern void blur_create(retro_effects_filter_data_t *filter);
extern void blur_destroy(retro_effects_filter_data_t *filter);
extern bool dual_kawase_blur(gs_texture_t *texture, blur_data_t *data, float radius);
extern void gaussian_area_blur(gs_texture_t *texture, blur_data_t *data);
extern void gaussian_directional_blur(gs_texture_t *texture, blur_data_t *data);
extern void set_gaussian_radius(float radius, blur_data_t *filter);
static void load_1d_gaussian_effect(blur_data_t *filter);
static void sample_kernel(float radius, blur_data_t *filter);
