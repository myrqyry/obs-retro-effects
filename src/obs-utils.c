#include "obs-utils.h"
#include <util/threading.h>

gs_texrender_t *create_or_reset_texrender(gs_texrender_t *render)
{
	if (!render) {
		render = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	} else {
		gs_texrender_reset(render);
	}
	return render;
}

gs_texrender_t *create_or_reset_texrender_format(gs_texrender_t *render,
						enum gs_color_format *current_format,
						enum gs_color_format desired_format)
{
	if (desired_format == GS_UNKNOWN)
		desired_format = GS_RGBA;
	if (render && current_format && *current_format != GS_UNKNOWN && *current_format != desired_format) {
		gs_texrender_destroy(render);
		render = NULL;
	}
	if (!render) {
		render = gs_texrender_create(desired_format, GS_ZS_NONE);
		if (!render && desired_format != GS_RGBA) {
			desired_format = GS_RGBA;
			render = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		}
	} else {
		gs_texrender_reset(render);
	}
	if (current_format)
		*current_format = render ? desired_format : GS_UNKNOWN;
	return render;
}


#define RETRO_SHADER_CACHE_MAX 32
struct retro_shader_cache_entry {
	char path[260];
	gs_effect_t *effect;
	int refcount;
};
static pthread_mutex_t g_shader_cache_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct retro_shader_cache_entry g_shader_cache[RETRO_SHADER_CACHE_MAX];

gs_effect_t *retro_effect_cache_acquire(const char *effect_file_path)
{
	if (!effect_file_path || !*effect_file_path)
		return NULL;
	pthread_mutex_lock(&g_shader_cache_mutex);
	int free_slot = -1;
	for (int i = 0; i < RETRO_SHADER_CACHE_MAX; ++i) {
		if (g_shader_cache[i].effect && strcmp(g_shader_cache[i].path, effect_file_path) == 0) {
			g_shader_cache[i].refcount++;
			gs_effect_t *eff = g_shader_cache[i].effect;
			pthread_mutex_unlock(&g_shader_cache_mutex);
			return eff;
		}
		if (!g_shader_cache[i].effect && free_slot < 0)
			free_slot = i;
	}
	pthread_mutex_unlock(&g_shader_cache_mutex);

	gs_effect_t *eff = load_shader_effect(NULL, effect_file_path);
	if (!eff)
		return NULL;

	pthread_mutex_lock(&g_shader_cache_mutex);
	for (int i = 0; i < RETRO_SHADER_CACHE_MAX; ++i) {
		if (g_shader_cache[i].effect && strcmp(g_shader_cache[i].path, effect_file_path) == 0) {
			g_shader_cache[i].refcount++;
			pthread_mutex_unlock(&g_shader_cache_mutex);
			obs_enter_graphics();
			gs_effect_destroy(eff);
			obs_leave_graphics();
			return g_shader_cache[i].effect;
		}
	}
	if (free_slot >= 0) {
		snprintf(g_shader_cache[free_slot].path, sizeof(g_shader_cache[free_slot].path), "%s", effect_file_path);
		g_shader_cache[free_slot].effect = eff;
		g_shader_cache[free_slot].refcount = 1;
	}
	pthread_mutex_unlock(&g_shader_cache_mutex);
	return eff;
}

void retro_effect_cache_release(gs_effect_t *effect)
{
	if (!effect)
		return;
	pthread_mutex_lock(&g_shader_cache_mutex);
	for (int i = 0; i < RETRO_SHADER_CACHE_MAX; ++i) {
		if (g_shader_cache[i].effect == effect) {
			if (g_shader_cache[i].refcount > 1) {
				g_shader_cache[i].refcount--;
				pthread_mutex_unlock(&g_shader_cache_mutex);
				return;
			}
			g_shader_cache[i].refcount = 0;
			g_shader_cache[i].effect = NULL;
			g_shader_cache[i].path[0] = 0;
			break;
		}
	}
	pthread_mutex_unlock(&g_shader_cache_mutex);
	obs_enter_graphics();
	gs_effect_destroy(effect);
	obs_leave_graphics();
}

void set_blending_parameters()
{
	gs_blend_state_push();
	gs_reset_blend_state();
	gs_enable_blending(false);
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
}

void set_render_parameters()
{
	// Culling
	gs_set_cull_mode(GS_NEITHER);

	// Enable all colors.
	gs_enable_color(true, true, true, true);

	// Depth- No depth test.
	gs_enable_depth_test(false);
	gs_depth_function(GS_ALWAYS);

	// Setup Stencil- No test, no write.
	gs_enable_stencil_test(false);
	gs_enable_stencil_write(false);
	gs_stencil_function(GS_STENCIL_BOTH, GS_ALWAYS);
	gs_stencil_op(GS_STENCIL_BOTH, GS_ZERO, GS_ZERO, GS_ZERO);
}

bool add_source_to_list(void *data, obs_source_t *source)
{
	obs_property_t *p = data;
	const char *name = obs_source_get_name(source);
	size_t count = obs_property_list_item_count(p);
	size_t idx = 0;
	while (idx < count && strcmp(name, obs_property_list_item_string(p, idx)) > 0)
		idx++;
	obs_property_list_insert_string(p, idx, name, name);
	return true;
}

// Loads the shader file at `effect_file_path` into *effect
gs_effect_t *load_shader_effect(gs_effect_t *effect, const char *effect_file_path)
{
	if (effect != NULL) {
		obs_enter_graphics();
		gs_effect_destroy(effect);
		effect = NULL;
		obs_leave_graphics();
	}
	char *shader_text = NULL;
	struct dstr filename = {0};
	dstr_cat(&filename, obs_get_module_data_path(obs_current_module()));
	dstr_cat(&filename, effect_file_path);
	shader_text = load_shader_from_file(filename.array);
	char *errors = NULL;

	obs_enter_graphics();
	effect = (shader_text && *shader_text ? gs_effect_create(shader_text, NULL, &errors) : NULL);
	obs_leave_graphics();

	bfree(shader_text);

	if (effect == NULL) {
		blog(LOG_WARNING, "[obs-retro-effects] Unable to load .effect file.  Errors:\n%s",
		     (errors == NULL || strlen(errors) == 0 ? "(None)" : errors));
		bfree(errors);
	}

	dstr_free(&filename);

	return effect;
}

// Resolve local shader includes relative to the containing file. A depth
// limit prevents unbounded recursion if the include graph is invalid.
static char *load_shader_recursive(const char *file_name, unsigned depth)
{
	if (!file_name || !*file_name || depth >= 32)
		return NULL;
	char *file = os_quick_read_utf8_file(file_name);
	if (!file)
		return NULL;

	char **lines = strlist_split(file, '\n', true);
	struct dstr shader_file = {0};
	bool valid = lines != NULL;
	for (size_t i = 0; valid && lines[i]; ++i) {
		const char *line = lines[i];
		const char *directive = line + strspn(line, " \t\r");
		if (strncmp(directive, "#include", 8) != 0 || (directive[8] && !strchr(" \t\r\"", directive[8]))) {
			dstr_cat(&shader_file, line);
			dstr_cat(&shader_file, "\n");
			continue;
		}
		const char *start = directive + 8;
		start += strspn(start, " \t");
		if (*start != '"') {
			valid = false;
			break;
		}
		++start;
		const char *end = strchr(start, '"');
		if (!end || end == start) {
			valid = false;
			break;
		}
		const char *tail = end + 1;
		tail += strspn(tail, " \t\r");
		if (*tail && strncmp(tail, "//", 2) != 0) {
			valid = false;
			break;
		}

		const char *slash = strrchr(file_name, '/');
#ifdef _WIN32
		const char *backslash = strrchr(file_name, '\\');
		if (backslash && (!slash || backslash > slash))
			slash = backslash;
#endif
		struct dstr path = {0};
		if (slash)
			dstr_ncopy(&path, file_name, (size_t)(slash - file_name + 1));
		dstr_ncat(&path, start, (size_t)(end - start));
		char *included = load_shader_recursive(path.array, depth + 1);
		if (included) {
			dstr_cat(&shader_file, included);
			dstr_cat(&shader_file, "\n");
			bfree(included);
		} else {
			valid = false;
		}
		dstr_free(&path);
	}
	bfree(file);
	if (lines)
		strlist_free(lines);
	if (!valid) {
		dstr_free(&shader_file);
		return NULL;
	}
	return shader_file.array ? shader_file.array : bstrdup("");
}

char *load_shader_from_file(const char *file_name)
{
	char *text = load_shader_recursive(file_name, 0);
	if (!text)
		blog(LOG_WARNING, "[obs-retro-effects] Unable to expand shader includes: %s",
		     file_name ? file_name : "(null)");
	return text;
}

void setting_visibility(const char *prop_name, bool visible, obs_properties_t *props)
{
	obs_property_t *p = obs_properties_get(props, prop_name);
	obs_property_set_enabled(p, visible);
	obs_property_set_visible(p, visible);
}

void texrender_set_texture(gs_texture_t *source, gs_texrender_t *dest)
{
	gs_effect_t *pass_through = obs_get_base_effect(OBS_EFFECT_DEFAULT);

	uint32_t w = gs_texture_get_width(source);
	uint32_t h = gs_texture_get_height(source);

	gs_eparam_t *image = gs_effect_get_param_by_name(pass_through, "image");
	gs_effect_set_texture(image, source);
	set_blending_parameters();
	if (gs_texrender_begin(dest, w, h)) {
		gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
		while (gs_effect_loop(pass_through, "Draw"))
			gs_draw_sprite(source, 0, w, h);
		gs_texrender_end(dest);
	}
	gs_blend_state_pop();
}

void skip_filter_frame(base_filter_data_t *base)
{
	base->skipped = true;
	obs_source_skip_video_filter(base->context);
}

void get_input_source(base_filter_data_t *base)
{
	base->input_texture_generated = false;
	// Use the OBS default effect file as our effect.
	gs_effect_t *pass_through = obs_get_base_effect(OBS_EFFECT_DEFAULT);

	// Set up our color space info.
	const enum gs_color_space preferred_spaces[] = {
		GS_CS_SRGB,
		GS_CS_SRGB_16F,
		GS_CS_709_EXTENDED,
	};

	const enum gs_color_space source_space = obs_source_get_color_space(
		obs_filter_get_target(base->context), OBS_COUNTOF(preferred_spaces), preferred_spaces);

	const enum gs_color_format format = gs_get_format_from_space(source_space);

	// Set up our input_texrender to catch the output texture.
	base->input_texrender =
		create_or_reset_texrender_format(base->input_texrender, &base->input_texrender_format, format);

	// Start the rendering process with our correct color space params,
	// And set up your texrender to recieve the created texture.
	if (obs_source_process_filter_begin_with_color_space(base->context, format, source_space,
							     OBS_NO_DIRECT_RENDERING) &&
	    gs_texrender_begin(base->input_texrender, base->width, base->height)) {

		set_blending_parameters();
		gs_ortho(0.0f, (float)base->width, 0.0f, (float)base->height, -100.0f, 100.0f);
		// The incoming source is pre-multiplied alpha, so use the
		// OBS default effect "DrawAlphaDivide" technique to convert
		// the colors back into non-pre-multiplied space.
		obs_source_process_filter_tech_end(base->context, pass_through, base->width, base->height,
						   "DrawAlphaDivide");
		gs_texrender_end(base->input_texrender);
		gs_blend_state_pop();
		base->input_texture_generated = true;
	}
}

void draw_output(retro_effects_filter_data_t *filter)
{
	base_filter_data_t *base = filter->base;
	gs_texture_t *texture = base->output_texrender ? gs_texrender_get_texture(base->output_texrender) : NULL;
	if (base->wet_mix <= 0.f || !texture || !base->output_effect || !base->param_output_image) {
		obs_source_skip_video_filter(base->context);
		return;
	}

	const enum gs_color_space preferred_spaces[] = {
		GS_CS_SRGB,
		GS_CS_SRGB_16F,
		GS_CS_709_EXTENDED,
	};

	const enum gs_color_space source_space = obs_source_get_color_space(
		obs_filter_get_target(filter->base->context), OBS_COUNTOF(preferred_spaces), preferred_spaces);

	const enum gs_color_format format = gs_get_format_from_space(source_space);

	if (!obs_source_process_filter_begin_with_color_space(filter->base->context, format, source_space,
							      OBS_NO_DIRECT_RENDERING)) {
		return;
	}

	gs_effect_t *pass_through = filter->base->output_effect;

	if (filter->base->param_output_image) {
		gs_effect_set_texture(filter->base->param_output_image, texture);
	}

	if (base->wet_mix < 1.f && base->param_wet_mix) {
		gs_effect_set_float(base->param_wet_mix, base->wet_mix);
		obs_source_process_filter_tech_end(base->context, pass_through, base->width, base->height, "DrawMix");
	} else {
		obs_source_process_filter_end(base->context, pass_through, base->width, base->height);
	}
}
