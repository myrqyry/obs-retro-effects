#include "dither.h"
#include "../obs-utils.h"
#include "dither-cpu-render.h"
#include "blue-noise-mask.generated.h"

void dither_create(retro_effects_filter_data_t *filter)
{
	dither_filter_data_t *data = bzalloc(sizeof(dither_filter_data_t));
	filter->active_filter_data = data;
	data->reload_effect = true;
	dither_set_functions(filter);
	obs_data_t *settings = obs_source_get_settings(filter->base->context);
	dither_filter_defaults(settings);
	dither_filter_update(filter, settings);
	obs_data_release(settings);
}

void dither_destroy(retro_effects_filter_data_t *filter)
{
	dither_filter_data_t *data = filter->active_filter_data;
	dither_cpu_stop_worker(data);
	obs_enter_graphics();
	if (data->effect_dither)
		gs_effect_destroy(data->effect_dither);
	dither_cpu_destroy(data);
	if (data->blue_noise_mask)
		gs_texture_destroy(data->blue_noise_mask);
	retro_palette_gpu_destroy(&data->palette_gpu);

	obs_leave_graphics();

	bfree(filter->active_filter_data);
	filter->active_filter_data = NULL;
}

void dither_unset_settings(retro_effects_filter_data_t *filter)
{
	obs_data_t *settings = obs_source_get_settings(filter->base->context);
	obs_data_unset_user_value(settings, "dither_size");
	obs_data_unset_user_value(settings, "dither_type");
	obs_data_unset_user_value(settings, "dither_bayer_size");
	obs_data_unset_user_value(settings, "dither_color_steps");
	obs_data_unset_user_value(settings, "dither_palette");
	obs_data_unset_user_value(settings, "dither_palette_file");
	obs_data_unset_user_value(settings, "dither_palette_metric");
	obs_data_unset_user_value(settings, "dither_mono");
	obs_data_unset_user_value(settings, "dither_round");
	obs_data_unset_user_value(settings, "dither_serpentine");
	obs_data_unset_user_value(settings, "dither_diffusion_strength");
	obs_data_unset_user_value(settings, "dither_contrast");
	obs_data_unset_user_value(settings, "dither_gamma");
	obs_data_unset_user_value(settings, "dither_offset_x");
	obs_data_unset_user_value(settings, "dither_offset_y");
	obs_data_release(settings);
}

void dither_filter_update(retro_effects_filter_data_t *data, obs_data_t *settings)
{
	dither_filter_data_t *filter = data->active_filter_data;
	const dither_filter_data_t previous = *filter;
	/* OBS previously stored fractional size values. Quantize them at the
	 * settings boundary so UI, saved presets, and both render paths agree.
	 * Clamp before converting to int; NaN also falls back to the minimum. */
	double previous_size = obs_data_get_double(settings, "dither_size");
	int whole_size = previous_size >= 128.0 ? 128 : previous_size >= 1.0 ? (int)(previous_size + 0.5) : 1;
	filter->dither_size = (float)whole_size;
	if (obs_data_has_user_value(settings, "dither_size"))
		obs_data_set_int(settings, "dither_size", whole_size);
	/* Before the unified dropdown, mode 1 stored its actual Bayer size
	 * in a separate option. Migrate once, then remove the legacy key so
	 * choosing Bayer 4x4 later cannot be remapped unexpectedly. */
	int selected = (int)obs_data_get_int(settings, "dither_type");
	if (obs_data_has_user_value(settings, "dither_bayer_size")) {
		if (selected == DITHER_TYPE_ORDERED) {
			int legacy_size = (int)obs_data_get_int(settings, "dither_bayer_size");
			if (legacy_size == 2)
				selected = DITHER_TYPE_BAYER_2;
			else if (legacy_size == 8)
				selected = DITHER_TYPE_BAYER_8;
			obs_data_set_int(settings, "dither_type", selected);
		}
		/* Even a legacy Unordered preset can contain this key. Clear it
		 * now, rather than remapping a future deliberate Bayer selection. */
		obs_data_unset_user_value(settings, "dither_bayer_size");
	}
	/* Recompile only when the active ordered Bayer matrix changes.
	 * Dither Type IDs persist; 1 means the original 4x4 matrix. */
	uint32_t matrix_size = selected == DITHER_TYPE_BAYER_2 ? 2 : selected == DITHER_TYPE_BAYER_8 ? 8 : 4;
	if (filter->bayer_size != matrix_size)
		filter->reload_effect = true;
	filter->bayer_size = matrix_size;
	filter->dither_type = (uint32_t)selected;
	filter->color_steps = (uint32_t)obs_data_get_int(settings, "dither_color_steps");
	int palette_id = (int)obs_data_get_int(settings, "dither_palette");
	filter->palette_id = palette_id >= RETRO_PALETTE_DMG && palette_id <= RETRO_PALETTE_CUSTOM ? palette_id
												   : RETRO_PALETTE_NONE;
	filter->palette_metric = obs_data_get_int(settings, "dither_palette_metric") == RETRO_PALETTE_OKLAB
					 ? RETRO_PALETTE_OKLAB
					 : RETRO_PALETTE_RGB;
	retro_palette_read_settings(&filter->palette, filter->palette_id,
				    obs_data_get_string(settings, "dither_palette_file"));
	filter->monochromatic = obs_data_get_bool(settings, "dither_mono");
	filter->round_to_pixel = obs_data_get_bool(settings, "dither_round");
	filter->serpentine = obs_data_get_bool(settings, "dither_serpentine");
	filter->diffusion_strength = (float)obs_data_get_double(settings, "dither_diffusion_strength");
	filter->contrast = (float)obs_data_get_double(settings, "dither_contrast") * 255.0f;
	filter->gamma = (float)obs_data_get_double(settings, "dither_gamma");
	filter->offset.x = (float)obs_data_get_double(settings, "dither_offset_x");
	filter->offset.y = (float)obs_data_get_double(settings, "dither_offset_y");
	if (previous.dither_type != filter->dither_type || previous.dither_size != filter->dither_size ||
	    previous.color_steps != filter->color_steps || previous.monochromatic != filter->monochromatic ||
	    previous.contrast != filter->contrast || previous.gamma != filter->gamma ||
	    previous.offset.x != filter->offset.x || previous.offset.y != filter->offset.y ||
	    previous.round_to_pixel != filter->round_to_pixel ||
	    previous.serpentine != filter->serpentine ||
	    previous.diffusion_strength != filter->diffusion_strength ||
	    previous.serpentine != filter->serpentine ||
	    previous.diffusion_strength != filter->diffusion_strength ||
	    previous.palette_id != filter->palette_id ||
	    previous.palette_metric != filter->palette_metric || previous.palette.count != filter->palette.count ||
	    memcmp(previous.palette.colors, filter->palette.colors, filter->palette.count * sizeof(uint32_t)))
		dither_cpu_invalidate(filter);
	if (filter->reload_effect) {
		filter->reload_effect = false;
		dither_load_effect(filter);
	}
}

void dither_filter_defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "dither_color_steps", 1);
	obs_data_set_default_int(settings, "dither_palette", RETRO_PALETTE_NONE);
	obs_data_set_default_int(settings, "dither_palette_metric", RETRO_PALETTE_RGB);
	obs_data_set_default_string(settings, "dither_palette_file", "");
	obs_data_set_default_int(settings, "dither_type", DITHER_TYPE_ORDERED);
	obs_data_set_default_bool(settings, "dither_mono", false);
	obs_data_set_default_bool(settings, "dither_round", true);
	obs_data_set_default_int(settings, "dither_size", 1);
	obs_data_set_default_double(settings, "dither_contrast", 0.0);
	obs_data_set_default_double(settings, "dither_gamma", 1.0);
	obs_data_set_default_double(settings, "dither_offset_x", 0.0);
	obs_data_set_default_double(settings, "dither_offset_y", 1.0);
}

void dither_filter_properties(retro_effects_filter_data_t *data, obs_properties_t *props)
{

	// Dither Type
	obs_property_t *dither_type = obs_properties_add_list(props, "dither_type",
							      obs_module_text("RetroEffects.Dither.Type"),
							      OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	/* One Dither Type dropdown; persisted IDs 1–10 remain unchanged. */
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_NONE_LABEL), DITHER_TYPE_NONE);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_BAYER_2_LABEL), DITHER_TYPE_BAYER_2);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_ORDERED_LABEL), DITHER_TYPE_ORDERED);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_BAYER_8_LABEL), DITHER_TYPE_BAYER_8);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_DIRECTIONAL_H_LABEL),
				  DITHER_TYPE_DIRECTIONAL_H);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_DIRECTIONAL_V_LABEL),
				  DITHER_TYPE_DIRECTIONAL_V);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_DIRECTIONAL_D_LABEL),
				  DITHER_TYPE_DIRECTIONAL_D);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_TRUE_BLUE_NOISE_LABEL),
				  DITHER_TYPE_TRUE_BLUE_NOISE);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_UNORDERED_LABEL), DITHER_TYPE_UNORDERED);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_FLOYD_LABEL), DITHER_TYPE_FLOYD);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_ATKINSON_LABEL), DITHER_TYPE_ATKINSON);
	obs_property_list_add_int(dither_type, obs_module_text(DITHER_TYPE_SIERRA_LITE_LABEL), DITHER_TYPE_SIERRA_LITE);
	obs_property_set_modified_callback(dither_type, dither_type_modified);

	// Dither Size
	obs_property_t *p = obs_properties_add_int_slider(props, "dither_size",
							  obs_module_text("RetroEffects.Dither.Size"), 1, 128, 1);
	obs_property_int_set_suffix(p, " px");

	obs_properties_add_int_slider(props, "dither_color_steps", obs_module_text("RetroEffects.Dither.ColorSteps"), 1,
				      32, 1);

	obs_property_t *palette = obs_properties_add_list(props, "dither_palette",
							  obs_module_text("RetroEffects.Palette"), OBS_COMBO_TYPE_LIST,
							  OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(palette, obs_module_text("RetroEffects.Palette.None"), RETRO_PALETTE_NONE);
	retro_palette_add_options(palette);
	obs_properties_add_path(props, "dither_palette_file", obs_module_text("RetroEffects.Palette.File"),
				OBS_PATH_FILE, "Palette files (*.hex *.gpl *.pal);;All files (*.*)", NULL);
	obs_property_t *metric = obs_properties_add_list(props, "dither_palette_metric",
							 obs_module_text("RetroEffects.Palette.Metric"),
							 OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(metric, obs_module_text("RetroEffects.Palette.RGB"), RETRO_PALETTE_RGB);
	obs_property_list_add_int(metric, obs_module_text("RetroEffects.Palette.OKLab"), RETRO_PALETTE_OKLAB);
	obs_property_set_modified_callback(palette, dither_type_modified);

	obs_properties_add_bool(props, "dither_mono", obs_module_text("RetroEffects.Dither.Monochromatic"));

	obs_property_t *dither_round =
		obs_properties_add_bool(props, "dither_round", obs_module_text("RetroEffects.Dither.RoundToPixel"));
	obs_properties_add_bool(props, "dither_serpentine", obs_module_text("RetroEffects.Dither.Serpentine"));
	obs_property_t *ds = obs_properties_add_float_slider(props, "dither_diffusion_strength",
						       obs_module_text("RetroEffects.Dither.DiffusionStrength"),
						       0.0, 1.0, 0.05);
	UNUSED_PARAMETER(ds);
	obs_property_set_modified_callback2(dither_round, dither_round_to_pixel_modified, data->active_filter_data);

	// Contrast
	obs_properties_add_float_slider(props, "dither_contrast", obs_module_text("RetroEffects.Dither.Contrast"), -1.0,
					1.0, 0.1);
	// Gamma
	obs_properties_add_float_slider(props, "dither_gamma", obs_module_text("RetroEffects.Dither.Gamma"), 0.25, 2.0,
					0.025);

	p = obs_properties_add_float_slider(props, "dither_offset_x", obs_module_text("RetroEffects.Dither.OffsetX"),
					    -4000.0, 4000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_float_slider(props, "dither_offset_y", obs_module_text("RetroEffects.Dither.OffsetY"),
					    -4000.0, 4000.0, 1.0);
	obs_property_float_set_suffix(p, "px");
	obs_data_t *current = obs_source_get_settings(data->base->context);
	if (current) {
		dither_type_modified(props, dither_type, current);
		obs_data_release(current);
	}
}

void dither_filter_video_render(retro_effects_filter_data_t *data)
{
	base_filter_data_t *base = data->base;
	dither_filter_data_t *filter = data->active_filter_data;

	get_input_source(base);
	if (!base->input_texture_generated || filter->loading_effect) {
		base->rendering = false;
		skip_filter_frame(base);
		return;
	}

	gs_texture_t *image = gs_texrender_get_texture(base->input_texrender);
	gs_effect_t *effect = filter->effect_dither;

	if (!effect || !image) {
		return;
	}

	base->output_texrender = create_or_reset_texrender(base->output_texrender);

	if (filter->param_uv_size) {
		struct vec2 uv_size;
		uv_size.x = (float)base->width;
		uv_size.y = (float)base->height;
		gs_effect_set_vec2(filter->param_uv_size, &uv_size);
	}
	if (filter->param_image) {
		gs_effect_set_texture(filter->param_image, image);
	}
	if (filter->param_offset) {
		gs_effect_set_vec2(filter->param_offset, &filter->offset);
	}
	if (filter->param_dither_size) {
		gs_effect_set_float(filter->param_dither_size, filter->dither_size);
	}
	if (filter->param_contrast) {
		gs_effect_set_float(filter->param_contrast, filter->contrast);
	}
	if (filter->param_gamma) {
		gs_effect_set_float(filter->param_gamma, filter->gamma);
	}
	if (filter->param_color_steps) {
		gs_effect_set_float(filter->param_color_steps, (float)filter->color_steps);
	}

	if (filter->param_dither_variant)
		gs_effect_set_float(filter->param_dither_variant, (float)filter->dither_type);
	if (filter->dither_type == DITHER_TYPE_TRUE_BLUE_NOISE) {
		/* The exact 64x64 void-and-cluster mask is embedded at build time.
		 * Create the R8 texture once, not on every frame. */
		if (!filter->blue_noise_mask) {
			const uint8_t *pixels[] = {retro_blue_noise_r8};
			filter->blue_noise_mask =
				gs_texture_create(RETRO_BLUE_NOISE_SIZE, RETRO_BLUE_NOISE_SIZE, GS_R8, 1, pixels, 0);
		}
		if (!filter->blue_noise_mask || !filter->param_blue_noise_mask) {
			blog(LOG_WARNING, "[obs-retro-effects] Real blue-noise mask unavailable, skipping filter");
			skip_filter_frame(base);
			return;
		}
		gs_effect_set_texture(filter->param_blue_noise_mask, filter->blue_noise_mask);
	}
	/* GPU modes use textures; CPU diffusion uses a worker-owned lookup. */
	bool gpu_palette =
		filter->palette_id != RETRO_PALETTE_NONE &&
		!(filter->dither_type >= DITHER_TYPE_FLOYD && filter->dither_type <= DITHER_TYPE_SIERRA_LITE);
	if (filter->param_palette_enabled)
		gs_effect_set_float(filter->param_palette_enabled, gpu_palette ? 1.f : 0.f);
	if (gpu_palette) {
		if (!filter->param_palette_primary || !filter->param_palette_second ||
		    !retro_palette_gpu_ensure(&filter->palette_gpu, &filter->palette, filter->palette_metric)) {
			skip_filter_frame(base);
			return;
		}
		gs_effect_set_texture(filter->param_palette_primary, filter->palette_gpu.primary);
		gs_effect_set_texture(filter->param_palette_second, filter->palette_gpu.alternate);
	}
	if (filter->dither_type >= DITHER_TYPE_FLOYD && filter->dither_type <= DITHER_TYPE_SIERRA_LITE) {
		if (!dither_cpu_render(filter, base, image, effect))
			skip_filter_frame(base);
		return;
	}
	if (filter->param_diffusion_prepass)
		gs_effect_set_float(filter->param_diffusion_prepass, 0.f);
	set_render_parameters();
	set_blending_parameters();

	//const char *technique = filter->monochromatic ? "DrawMonoOrdered" : "DrawColorOrdered";
	struct dstr technique;
	dstr_init_copy(&technique, "Draw");
	dstr_cat(&technique, filter->monochromatic ? "Mono" : "Color");
	const char *method = filter->dither_type == DITHER_TYPE_UNORDERED         ? "BN"
			     : filter->dither_type == DITHER_TYPE_TRUE_BLUE_NOISE ? "BlueNoiseMask"
			     : filter->dither_type == DITHER_TYPE_NONE            ? "Posterize"
										  : "Ordered";
	dstr_cat(&technique, method);

	if (gs_texrender_begin(base->output_texrender, base->width, base->height)) {
		gs_ortho(0.0f, (float)base->width, 0.0f, (float)base->height, -100.0f, 100.0f);
		while (gs_effect_loop(effect, technique.array))
			gs_draw_sprite(image, 0, base->width, base->height);
		gs_texrender_end(base->output_texrender);
	}
	dstr_free(&technique);
	gs_blend_state_pop();
}

static void dither_set_functions(retro_effects_filter_data_t *filter)
{
	filter->filter_properties = dither_filter_properties;
	filter->filter_video_render = dither_filter_video_render;
	filter->filter_destroy = dither_destroy;
	filter->filter_defaults = dither_filter_defaults;
	filter->filter_update = dither_filter_update;
	filter->filter_video_tick = NULL;
	filter->filter_unset_settings = dither_unset_settings;
}

static void dither_load_effect(dither_filter_data_t *filter)
{
	filter->loading_effect = true;
	if (filter->effect_dither != NULL) {
		obs_enter_graphics();
		gs_effect_destroy(filter->effect_dither);
		filter->effect_dither = NULL;
		obs_leave_graphics();
	}

	/* A shader reload must not leave dangling parameter references. */
	filter->param_image = NULL;
	filter->param_uv_size = NULL;
	filter->param_dither_size = NULL;
	filter->param_contrast = NULL;
	filter->param_gamma = NULL;
	filter->param_offset = NULL;
	filter->param_color_steps = NULL;
	filter->param_dither_variant = NULL;
	filter->param_diffusion_prepass = NULL;
	filter->param_processed_image = NULL;
	filter->param_blue_noise_mask = NULL;
	filter->param_palette_enabled = NULL;
	filter->param_palette_primary = NULL;
	filter->param_palette_second = NULL;
	char *shader_text = NULL;
	struct dstr filename = {0};
	dstr_cat(&filename, obs_get_module_data_path(obs_current_module()));
	dstr_cat(&filename, "/shaders/dither-blue-noise.effect");
	shader_text = load_shader_from_file(filename.array);
	char *errors = NULL;
	dstr_free(&filename);

	struct dstr shader_dstr = {0};
	dstr_init_copy(&shader_dstr, "#define USE_BAYER");
	int bayer_size = filter->bayer_size > 0 ? filter->bayer_size : 4;
	dstr_catf(&shader_dstr, "%i\n", bayer_size);

	if (filter->round_to_pixel) {
		dstr_cat(&shader_dstr, "#define ROUND_UV_TO_PIXEL\n");
	}

	dstr_cat(&shader_dstr, shader_text ? shader_text : "");

	obs_enter_graphics();
	int device_type = gs_get_device_type();
	if (device_type == GS_DEVICE_OPENGL) {
		dstr_insert(&shader_dstr, 0, "#define OPENGL 1\n");
	}
	filter->effect_dither =
		(shader_text && *shader_text ? gs_effect_create(shader_dstr.array, NULL, &errors) : NULL);
	obs_leave_graphics();

	dstr_free(&shader_dstr);
	bfree(shader_text);
	if (filter->effect_dither == NULL) {
		blog(LOG_WARNING, "[obs-retro-effects] Unable to load dither-blue-noise.effect file.  Errors:\n%s",
		     (errors == NULL || strlen(errors) == 0 ? "(None)" : errors));
		bfree(errors);
	} else {
		size_t effect_count = gs_effect_get_num_params(filter->effect_dither);
		for (size_t effect_index = 0; effect_index < effect_count; effect_index++) {
			gs_eparam_t *param = gs_effect_get_param_by_idx(filter->effect_dither, effect_index);
			struct gs_effect_param_info info;
			gs_effect_get_param_info(param, &info);
			if (strcmp(info.name, "image") == 0) {
				filter->param_image = param;
			} else if (strcmp(info.name, "uv_size") == 0) {
				filter->param_uv_size = param;
			} else if (strcmp(info.name, "dither_size") == 0) {
				filter->param_dither_size = param;
			} else if (strcmp(info.name, "contrast") == 0) {
				filter->param_contrast = param;
			} else if (strcmp(info.name, "gamma") == 0) {
				filter->param_gamma = param;
			} else if (strcmp(info.name, "offset") == 0) {
				filter->param_offset = param;
			} else if (strcmp(info.name, "color_steps") == 0) {
				filter->param_color_steps = param;
			} else if (strcmp(info.name, "dither_variant") == 0) {
				filter->param_dither_variant = param;
			} else if (strcmp(info.name, "dither_diffusion_prepass") == 0) {
				filter->param_diffusion_prepass = param;
			} else if (strcmp(info.name, "processed_image") == 0) {
				filter->param_processed_image = param;
			} else if (strcmp(info.name, "real_blue_noise_mask") == 0) {
				filter->param_blue_noise_mask = param;
			} else if (strcmp(info.name, "palette_enabled") == 0) {
				filter->param_palette_enabled = param;
			} else if (strcmp(info.name, "palette_primary") == 0) {
				filter->param_palette_primary = param;
			} else if (strcmp(info.name, "palette_second") == 0) {
				filter->param_palette_second = param;
			}
		}
	}
	filter->loading_effect = false;
}

static bool dither_round_to_pixel_modified(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(settings);
	dither_filter_data_t *filter = data;
	filter->reload_effect = true;
	return false;
}

static bool dither_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);

	int dither_type = (int)obs_data_get_int(settings, "dither_type");
	bool diffusion = dither_type >= DITHER_TYPE_FLOYD && dither_type <= DITHER_TYPE_SIERRA_LITE;
	setting_visibility("dither_round", !diffusion, props);
	setting_visibility("dither_palette", true, props);
	setting_visibility("dither_palette_file", obs_data_get_int(settings, "dither_palette") == RETRO_PALETTE_CUSTOM,
			   props);
	setting_visibility("dither_palette_metric", obs_data_get_int(settings, "dither_palette") != RETRO_PALETTE_NONE,
			   props);
	setting_visibility("dither_color_steps", obs_data_get_int(settings, "dither_palette") == RETRO_PALETTE_NONE,
			   props);
	obs_property_t *size = obs_properties_get(props, "dither_size");
	if (size)
		obs_property_int_set_limits(size, 1, 128, 1);
	switch (dither_type) {
	case DITHER_TYPE_NONE:
	case DITHER_TYPE_ORDERED:
	case DITHER_TYPE_BAYER_2:
	case DITHER_TYPE_BAYER_8:
		setting_visibility("dither_offset_x", false, props);
		setting_visibility("dither_offset_y", false, props);
		break;
	case DITHER_TYPE_UNORDERED:
	case DITHER_TYPE_TRUE_BLUE_NOISE:
		setting_visibility("dither_offset_x", true, props);
		setting_visibility("dither_offset_y", true, props);
		break;
	case DITHER_TYPE_DIRECTIONAL_H:
	case DITHER_TYPE_DIRECTIONAL_V:
	case DITHER_TYPE_DIRECTIONAL_D:
		setting_visibility("dither_offset_x", false, props);
		setting_visibility("dither_offset_y", false, props);
		break;
	case DITHER_TYPE_FLOYD:
	case DITHER_TYPE_ATKINSON:
	case DITHER_TYPE_SIERRA_LITE:
		setting_visibility("dither_offset_x", false, props);
		setting_visibility("dither_offset_y", false, props);
		break;
	}
	return true;
}
