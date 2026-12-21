#include <obs-module.h>
#include <util/bmem.h>
#include <graphics/graphics.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../src/filters/digital-glitch.h"
#include "../src/filters/ntsc.h"
#include "../src/blur/blur.h"
#include "../src/filters/codec.h"

static obs_module_t *module;
obs_module_t *obs_current_module(void)
{
	return module;
}
const char *obs_module_text(const char *text)
{
	return text;
}

void codec_bilinear_downscale(gs_texrender_t *, gs_texrender_t *, int, int, int, int);
void codec_area_upscale(gs_texrender_t *, gs_texrender_t *, int, int, int, int);

static int blend_balance;
void __real_gs_blend_state_push(void);
void __real_gs_blend_state_pop(void);
void __wrap_gs_blend_state_push(void)
{
	++blend_balance;
	__real_gs_blend_state_push();
}
void __wrap_gs_blend_state_pop(void)
{
	--blend_balance;
	__real_gs_blend_state_pop();
}

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); ++failures; } } while(0)

static void glitch_test(bool zero, bool wrap)
{
	base_filter_data_t base = {.width = 64, .height = 48};
	digital_glitch_filter_data_t state = {0};
	retro_effects_filter_data_t data = {.base = &base, .active_filter_data = &state};
	obs_data_t *settings = obs_data_create();
	digital_glitch_filter_defaults(settings);
	CHECK(obs_data_get_int(settings, "digital_glitch_min_rgb_height") == 30);
	CHECK(obs_data_get_int(settings, "digital_glitch_max_rgb_height") == 200);
	obs_data_item_t *item = obs_data_item_byname(settings, "digital_glitch_min_rgb_height");
	CHECK(obs_data_item_numtype(item) == OBS_DATA_NUM_INT);
	obs_data_item_release(&item);
	obs_properties_t *props = obs_properties_create();
	digital_glitch_filter_properties(&data, props);
	const char *keys[] = {"digital_glitch_min_block_width",  "digital_glitch_max_block_width",
			      "digital_glitch_min_block_height", "digital_glitch_max_block_height",
			      "digital_glitch_min_rgb_height",   "digital_glitch_max_rgb_height"};
	for (size_t i = 0; i < 6; i++) {
		obs_property_t *p = obs_properties_get(props, keys[i]);
		CHECK(p && obs_property_int_min(p) == 1 && obs_property_int_suffix(p) &&
		      !strcmp(obs_property_int_suffix(p), "px"));
		if (zero)
			obs_data_set_int(settings, keys[i], 0);
	}
	obs_properties_destroy(props);
	if (!zero && !wrap) {
		obs_data_set_int(settings, keys[0], 200);
		obs_data_set_int(settings, keys[1], 50);
		obs_data_set_int(settings, keys[2], -1);
		obs_data_set_int(settings, keys[3], 5000);
	}
	digital_glitch_filter_update(&data, settings);
	if (!wrap) {
		CHECK(state.min_block_width == (zero ? 1 : 50) && state.max_block_width == (zero ? 1 : 200));
		CHECK(state.min_block_height == 1 && state.max_block_height == (zero ? 1 : 4000));
	}
	if (zero || wrap || !failures) {
		digital_glitch_filter_video_tick(&data, .016f);
		CHECK(state.horiz_grid.num == 64 && state.vert_grid.num == 48 && state.rgb_drift_grid.num == 48);
		base.width = 17;
		base.height = 13;
		state.local_time = 80000;
		state.grid_next_update = 80001;
		state.rgb_drift_next_update = 80001;
		digital_glitch_filter_video_tick(&data, 1.f);
		digital_glitch_filter_video_tick(&data, .016f);
		CHECK(state.grid_next_update < 10 && state.rgb_drift_next_update < 10);
		CHECK(state.horiz_grid.num == 17 && state.vert_grid.num == 13 && state.rgb_drift_grid.num == 13);
	}
	// Invalid saved values must not poison future update deadlines.
	obs_data_set_double(settings, "digital_glitch_min_block_interval", NAN);
	obs_data_set_double(settings, "digital_glitch_max_block_interval", INFINITY);
	obs_data_set_double(settings, "digital_glitch_min_rgb_interval", 9000.0);
	obs_data_set_double(settings, "digital_glitch_max_rgb_interval", -1.0);
	digital_glitch_filter_update(&data, settings);
	CHECK(fabsf(state.block_interval.x - .1f) < .0001f);
	CHECK(fabsf(state.block_interval.y - .3f) < .0001f);
	CHECK(state.rgb_drift_interval.x == 0.f && state.rgb_drift_interval.y == 4.f);
	state.grid_next_update = NAN;
	state.rgb_drift_next_update = INFINITY;
	obs_data_set_double(settings, "digital_glitch_min_block_interval", 0);
	obs_data_set_double(settings, "digital_glitch_max_block_interval", 0);
	obs_data_set_double(settings, "digital_glitch_min_rgb_interval", 0);
	obs_data_set_double(settings, "digital_glitch_max_rgb_interval", 0);
	digital_glitch_filter_update(&data, settings);
	digital_glitch_filter_video_tick(&data, .016f);
	CHECK(state.grid_next_update == state.local_time && state.rgb_drift_next_update == state.local_time);
	const float now = state.local_time;
	digital_glitch_filter_video_tick(&data, NAN);
	digital_glitch_filter_video_tick(&data, -1.f);
	CHECK(state.local_time == now);
	obs_enter_graphics();
	if (state.horiz_grid_texture)
		gs_texture_destroy(state.horiz_grid_texture);
	if (state.vert_grid_texture)
		gs_texture_destroy(state.vert_grid_texture);
	if (state.rgb_drift_texture)
		gs_texture_destroy(state.rgb_drift_texture);
	obs_leave_graphics();
	da_free(state.horiz_grid);
	da_free(state.vert_grid);
	da_free(state.rgb_drift_grid);
	obs_data_release(settings);
}
static void graphics_test(void)
{
	obs_enter_graphics();
	gs_texrender_t *src = gs_texrender_create(GS_RGBA, GS_ZS_NONE), *dst = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	codec_bilinear_downscale(src, dst, 64, 64, 32, 32);
	CHECK(blend_balance == 0);
	while (blend_balance > 0)
		__wrap_gs_blend_state_pop();
	codec_area_upscale(src, dst, 32, 32, 64, 64);
	CHECK(blend_balance == 0);
	while (blend_balance > 0)
		__wrap_gs_blend_state_pop();
	// A uniform encoded SDR color should survive down/upscaling without
	// an additional transfer-function conversion.
	uint8_t color[64 * 64 * 4];
	for (size_t i = 0; i < sizeof(color); i += 4) {
		color[i] = 45;
		color[i + 1] = 125;
		color[i + 2] = 215;
		color[i + 3] = 255;
	}
	const uint8_t *color_data = color;
	gs_texture_t *color_texture = gs_texture_create(64, 64, GS_RGBA, 1, &color_data, 0);
	CHECK(color_texture != NULL);
	texrender_set_texture(color_texture, src);
	codec_bilinear_downscale(src, dst, 64, 64, 32, 32);
	CHECK(blend_balance == 0);
	gs_texrender_reset(src);
	codec_area_upscale(dst, src, 32, 32, 64, 64);
	CHECK(blend_balance == 0);
	gs_stagesurf_t *color_stage = gs_stagesurface_create(64, 64, GS_RGBA);
	gs_stage_texture(color_stage, gs_texrender_get_texture(src));
	uint8_t *color_map = NULL;
	uint32_t color_pitch = 0;
	CHECK(gs_stagesurface_map(color_stage, &color_map, &color_pitch));
	if (color_map) {
		const uint8_t *center = color_map + 32 * color_pitch + 32 * 4;
		printf("CODEC_SDR_COLOR=%u,%u,%u,%u\n", center[0], center[1], center[2], center[3]);
		for (size_t c = 0; c < 4; ++c)
			CHECK(abs((int)center[c] - color[c]) <= 2);
		gs_stagesurface_unmap(color_stage);
	}
	gs_stagesurface_destroy(color_stage);
	gs_texture_destroy(color_texture);
	gs_texrender_destroy(src);
	gs_texrender_destroy(dst);
	// The original RPZA approximation uses a linear quality-to-error curve.
	codec_filter_data_t codec = {0};
	retro_effects_filter_data_t codec_data = {.active_filter_data = &codec};
	obs_data_t *codec_settings = obs_data_create();
	codec_filter_defaults(codec_settings);
	obs_data_set_double(codec_settings, "codec_quality", 0.5);
	codec_filter_update(&codec_data, codec_settings);
	CHECK(fabsf(codec.rpza_threshold_prev_frame - .25f) < .0001f);
	CHECK(fabsf(codec.rpza_threshold_solid - .1f) < .0001f);
	CHECK(fabsf(codec.rpza_threshold_gradient - .5f) < .0001f);
	obs_data_set_bool(codec_settings, "codec_custom_thresholds", true);
	obs_data_set_double(codec_settings, "codec_rpza_threshold_prev_frame", .17);
	codec_filter_update(&codec_data, codec_settings);
	CHECK(fabsf(codec.rpza_threshold_prev_frame - .17f) < .0001f);
	obs_data_release(codec_settings);
	retro_effects_filter_data_t data = {0};
	blur_create(&data);
	CHECK(data.blur_data->gaussian_effect != NULL);
	set_gaussian_radius(4.f, data.blur_data);
	uint8_t pixels[64 * 64 * 4] = {0};
	for (size_t i = 0; i < 64 * 64; i++)
		pixels[i * 4 + 3] = 255;
	pixels[(32 * 64 + 32) * 4] = 255;
	const uint8_t *ptr = pixels;
	gs_texture_t *texture = gs_texture_create(64, 64, GS_RGBA, 1, &ptr, 0);
	gaussian_area_blur(texture, data.blur_data);
	gs_stagesurf_t *stage = gs_stagesurface_create(64, 64, GS_RGBA);
	gs_stage_texture(stage, gs_texrender_get_texture(data.blur_data->blur_output));
	uint8_t *mapped = NULL;
	uint32_t pitch = 0;
	CHECK(gs_stagesurface_map(stage, &mapped, &pitch));
	if (mapped) {
		unsigned h = mapped[32 * pitch + 34 * 4], v = mapped[34 * pitch + 32 * 4],
			 diag = mapped[34 * pitch + 34 * 4];
		printf("BLUR_AXIS h=%u v=%u diagonal=%u\n", h, v, diag);
		CHECK(h > 0 && v > 0 && diag > 0 && abs((int)h - (int)v) <= 2);
		gs_stagesurface_unmap(stage);
	}
	gs_stagesurface_destroy(stage);
	gs_texture_destroy(texture);
	blur_destroy(&data);
	obs_leave_graphics();
}
static void shader_test(void)
{
	char tmp[] = "/tmp/retro-shader-test-XXXXXX";
	char cwd[4096];
	CHECK(getcwd(cwd, sizeof cwd) != NULL);
	CHECK(mkdtemp(tmp) != NULL);
	CHECK(chdir(tmp) == 0);
	FILE *f = fopen("child.effect", "w");
	fputs("child-token\n", f);
	fclose(f);
	f = fopen("parent.effect", "w");
	fputs("before\n  #include \"child.effect\"\nafter\n", f);
	fclose(f);
	char *out = load_shader_from_file("parent.effect");
	CHECK(out && strstr(out, "child-token") && strstr(out, "before") && strstr(out, "after"));
	bfree(out);
	f = fopen("parent.effect", "w");
	fputs("#include \"missing.effect\"\n", f);
	fclose(f);
	out = load_shader_from_file("parent.effect");
	CHECK(out == NULL);
	bfree(out);
	f = fopen("parent.effect", "w");
	fputs("#include \"child.effect\n", f);
	fclose(f);
	out = load_shader_from_file("parent.effect");
	CHECK(out == NULL);
	bfree(out);
	unlink("child.effect");
	unlink("parent.effect");
	CHECK(chdir(cwd) == 0);
	rmdir(tmp);
}
/* Exercise the same shipped shaders with explicitly selected packed storage.
 * This qualifies the fallback math without requiring unsupported float hardware. */
static bool signal_draw(gs_effect_t *effect, gs_texture_t *source, gs_texrender_t *target)
{
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), source);
	set_render_parameters();
	set_blending_parameters();
	bool ok = gs_texrender_begin(target, 64, 64);
	if (ok) {
		gs_ortho(0.f, 64.f, 0.f, 64.f, -100.f, 100.f);
		while (gs_effect_loop(effect, "Draw"))
			gs_draw_sprite(source, 0, 64, 64);
		gs_texrender_end(target);
	}
	gs_blend_state_pop();
	return ok;
}

static void ntsc_packed_test(void)
{
	obs_enter_graphics();
	gs_effect_t *encode = retro_effect_cache_acquire("/shaders/ntsc-encode.effect", retro_effect_device_defines());
	gs_effect_t *decode = retro_effect_cache_acquire("/shaders/ntsc-decode.effect", retro_effect_device_defines());
	CHECK(encode && decode);
	if (!encode || !decode)
		goto done;
	uint8_t pixels[64 * 64 * 4];
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x) {
			size_t i = (y * 64 + x) * 4;
			pixels[i] = 0;
			pixels[i + 1] = x < 32 ? 160 : 140;
			pixels[i + 2] = pixels[i + 3] = 255;
		}
	const uint8_t *bytes = pixels;
	gs_texture_t *input = gs_texture_create(64, 64, GS_RGBA, 1, &bytes, 0);
	gs_texrender_t *signal = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_texrender_t *output = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(64, 64, GS_RGBA);
	CHECK(input && signal && output && stage);
	if (input && signal && output && stage) {
		struct vec2 uv;
		vec2_set(&uv, 64.f, 64.f);
		gs_effect_set_vec2(gs_effect_get_param_by_name(encode, "uv_size"), &uv);
		gs_effect_set_vec2(gs_effect_get_param_by_name(decode, "uv_size"), &uv);
		const char *zero_encode[] = {"frame", "y_offset", "tuning_offset", "luma_noise"};
		for (size_t i = 0; i < sizeof(zero_encode) / sizeof(*zero_encode); ++i)
			gs_effect_set_float(gs_effect_get_param_by_name(encode, zero_encode[i]), 0.f);
		const char *zero_decode[] = {"luma_band_size",         "luma_band_strength",
					     "luma_band_asymmetry",    "chroma_bleed_directionality",
					     "chroma_bleed_hue_shift", "dot_crawl_speed",
					     "dot_crawl_amount",       "elapsed_time"};
		for (size_t i = 0; i < sizeof(zero_decode) / sizeof(*zero_decode); ++i)
			gs_effect_set_float(gs_effect_get_param_by_name(decode, zero_decode[i]), 0.f);
		const char *ones[] = {
			"packed_signal",           "saturation",          "brightness", "chroma_bleed_strength",
			"chroma_bleed_saturation", "comb_filter_strength"};
		for (size_t i = 0; i < sizeof(ones) / sizeof(*ones); ++i)
			gs_effect_set_float(gs_effect_get_param_by_name(decode, ones[i]), 1.f);
		gs_effect_set_float(gs_effect_get_param_by_name(encode, "packed_signal"), 1.f);
		gs_effect_set_float(gs_effect_get_param_by_name(decode, "chroma_bleed_size"), 1.5f);
		gs_effect_set_int(gs_effect_get_param_by_name(decode, "chroma_bleed_steps"), 2);
		gs_effect_set_int(gs_effect_get_param_by_name(decode, "luma_band_count"), 1);
		bool drawn = signal_draw(encode, input, signal) &&
			     signal_draw(decode, gs_texrender_get_texture(signal), output);
		CHECK(drawn);
		if (drawn) {
			gs_stage_texture(stage, gs_texrender_get_texture(output));
			uint8_t *map = NULL;
			uint32_t pitch = 0;
			CHECK(gs_stagesurface_map(stage, &map, &pitch));
			if (map) {
				int red = 0, blue = 255;
				for (int y = 10; y < 54; ++y)
					for (int x = 30; x <= 33; ++x) {
						uint8_t *p = map + y * pitch + x * 4;
						red = p[0] > red ? p[0] : red;
						blue = p[2] < blue ? p[2] : blue;
						CHECK(p[3] == 255);
					}
				printf("NTSC_PACKED_MAX_RED=%d MIN_BLUE=%d\n", red, blue);
				CHECK(red <= 8 && blue >= 245);
				gs_stagesurface_unmap(stage);
			}
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(output);
	gs_texrender_destroy(signal);
	gs_texture_destroy(input);
done:
	if (encode)
		retro_effect_cache_release(encode);
	if (decode)
		retro_effect_cache_release(decode);
	obs_leave_graphics();
}

static void ntsc_timing_test(void)
{
	base_filter_data_t base = {.width = 1920, .height = 1080};
	ntsc_filter_data_t states[3] = {0};
	const int rates[] = {30, 60, 120};
	for (size_t i = 0; i < 3; ++i) {
		states[i].tuning_offset = 24.f;
		retro_effects_filter_data_t data = {.base = &base, .active_filter_data = &states[i]};
		for (int frame = 0; frame < rates[i]; ++frame)
			ntsc_filter_video_tick(&data, 1.f / rates[i]);
		CHECK(fabsf(states[i].y_offset - 712.8f) < .01f);
		states[i].tuning_offset = 0.f;
		for (int frame = 0; frame < rates[i] / 10; ++frame)
			ntsc_filter_video_tick(&data, 1.f / rates[i]);
		CHECK(fabsf(states[i].y_offset - 712.8f * powf(1.8f, -6.f)) < .01f);
		const float offset = states[i].y_offset, elapsed = states[i].elapsed_time;
		ntsc_filter_video_tick(&data, NAN);
		ntsc_filter_video_tick(&data, -1.f);
		CHECK(states[i].y_offset == offset && states[i].elapsed_time == elapsed);
		base.height = 0;
		states[i].tuning_offset = 24.f;
		ntsc_filter_video_tick(&data, 1.f / rates[i]);
		CHECK(isfinite(states[i].y_offset));
		base.height = 1080;
	}
}

int main(int argc, char **argv)
{
	if (argc != 4)
		return 2;
	setbuf(stdout, NULL);
	if (!obs_startup("en-US", NULL, NULL))
		return 3;
	struct obs_video_info info = {.graphics_module = "libobs-opengl",
				      .fps_num = 30,
				      .fps_den = 1,
				      .base_width = 64,
				      .base_height = 64,
				      .output_width = 64,
				      .output_height = 64,
				      .output_format = VIDEO_FORMAT_RGBA,
				      .scale_type = OBS_SCALE_DISABLE};
	if (obs_reset_video(&info) != OBS_VIDEO_SUCCESS)
		return 4;
	if (obs_open_module(&module, argv[1], argv[2]) != MODULE_SUCCESS)
		return 5;
	if (!strcmp(argv[3], "glitch"))
		glitch_test(false, false);
	if (!strcmp(argv[3], "zero"))
		glitch_test(true, false);
	if (!strcmp(argv[3], "wrap"))
		glitch_test(false, true);
	if (!strcmp(argv[3], "ntsc_packed"))
		ntsc_packed_test();
	if (!strcmp(argv[3], "ntsc_timing"))
		ntsc_timing_test();
	if (!strcmp(argv[3], "graphics"))
		graphics_test();
	if (!strcmp(argv[3], "shader"))
		shader_test();
	obs_shutdown();
	printf("audit %s failures=%d\n", argv[3], failures);
	return failures ? 1 : 0;
}
