#include <obs.h>
#include <obs-module.h>
#include <graphics/graphics.h>
#include <chrono>
#include <thread>
#include <vector>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <unistd.h>
#include <string>
#include <util/bmem.h>

static constexpr int W = 160, H = 120;
struct TestInput {
	gs_texture_t *texture = nullptr;
};
static TestInput *test_video_input = nullptr;

static const char *input_name(void *)
{
	return "Retro foundation input";
}
static uint32_t input_width(void *)
{
	return W;
}
static uint32_t input_height(void *)
{
	return H;
}
static void *input_create(obs_data_t *, obs_source_t *)
{
	auto *in = new TestInput;
	if (!test_video_input)
		test_video_input = in;
	std::vector<uint8_t> rgba(W * H * 4, 255);
	obs_enter_graphics();
	in->texture = gs_texture_create(W, H, GS_RGBA, 1, nullptr, GS_DYNAMIC);
	if (in->texture)
		gs_texture_set_image(in->texture, rgba.data(), W * 4, false);
	obs_leave_graphics();
	return in;
}
static void input_destroy(void *data)
{
	auto *in = (TestInput *)data;
	if (test_video_input == in)
		test_video_input = nullptr;
	obs_enter_graphics();
	if (in->texture)
		gs_texture_destroy(in->texture);
	obs_leave_graphics();
	delete in;
}
static void input_render(void *data, gs_effect_t *)
{
	auto *in = (TestInput *)data;
	if (in->texture)
		obs_source_draw(in->texture, 0, 0, W, H, false);
}
static obs_source_info input_info = {
	.id = "retro_foundation_input",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO,
	.get_name = input_name,
	.create = input_create,
	.destroy = input_destroy,
	.get_width = input_width,
	.get_height = input_height,
	.video_render = input_render,
};
static bool render_pixels(obs_source_t *source, std::vector<uint8_t> &pixels)
{
	obs_enter_graphics();
	auto *target = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	auto *stage = gs_stagesurface_create(W, H, GS_RGBA);
	bool ok = target && stage && gs_texrender_begin_with_color_space(target, W, H, GS_CS_SRGB);
	if (ok) {
		struct vec4 clear{};
		gs_clear(GS_CLEAR_COLOR, &clear, 1, 0);
		gs_projection_push();
		gs_ortho(0, W, 0, H, -100, 100);
		obs_source_video_render(source);
		gs_projection_pop();
		gs_texrender_end(target);
		gs_stage_texture(stage, gs_texrender_get_texture(target));
		uint8_t *mapped = nullptr;
		uint32_t pitch = 0;
		ok = gs_stagesurface_map(stage, &mapped, &pitch);
		if (ok) {
			pixels.resize(W * H * 4);
			for (int y = 0; y < H; ++y)
				memcpy(pixels.data() + y * W * 4, mapped + y * pitch, W * 4);
			gs_stagesurface_unmap(stage);
		}
	}
	if (stage)
		gs_stagesurface_destroy(stage);
	if (target)
		gs_texrender_destroy(target);
	obs_leave_graphics();
	return ok;
}
static void set_video_color(uint8_t r, uint8_t g, uint8_t b)
{
	std::vector<uint8_t> rgba(W * H * 4, 255);
	for (size_t i = 0; i < rgba.size(); i += 4) {
		rgba[i] = r;
		rgba[i + 1] = g;
		rgba[i + 2] = b;
	}
	obs_enter_graphics();
	gs_texture_set_image(test_video_input->texture, rgba.data(), W * 4, false);
	obs_leave_graphics();
}
static bool pixel_is(const std::vector<uint8_t> &frame, unsigned int rgb, int tolerance = 12)
{
	if (frame.size() != W * H * 4)
		return false;
	size_t at = (H / 2 * W + W / 2) * 4;
	return abs((int)frame[at] - (int)(rgb >> 16 & 255)) <= tolerance &&
	       abs((int)frame[at + 1] - (int)(rgb >> 8 & 255)) <= tolerance &&
	       abs((int)frame[at + 2] - (int)(rgb & 255)) <= tolerance;
}
static void settle()
{
	std::this_thread::sleep_for(std::chrono::milliseconds(150));
}
static bool wait_for_effect(obs_source_t *source, int effect)
{
	auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
	do {
		calldata_t call;
		calldata_init(&call);
		bool ready = false;
		if (proc_handler_call(obs_source_get_proc_handler(source), "retro_get_telemetry", &call)) {
			const char *json = calldata_string(&call, "json");
			obs_data_t *doc = json ? obs_data_create_from_json(json) : nullptr;
			ready = doc && obs_data_get_int(doc, "effect") == effect;
			obs_data_release(doc);
		}
		calldata_free(&call);
		if (ready)
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(30));
	} while (std::chrono::steady_clock::now() < deadline);
	printf("EFFECT_READY_%d=0\n", effect);
	return false;
}
int main(int argc, char **argv)
{
	if (argc != 3)
		return 2;
	setbuf(stdout, nullptr);
	char config_path[] = "/tmp/retro-preset-config-XXXXXX";
	if (!mkdtemp(config_path))
		return 2;
	if (!obs_startup("en-US", config_path, nullptr))
		return 3;
	obs_video_info info{};
	info.graphics_module = "libobs-opengl";
	info.fps_num = 30;
	info.fps_den = 1;
	info.base_width = W;
	info.base_height = H;
	info.output_width = W;
	info.output_height = H;
	info.output_format = VIDEO_FORMAT_RGBA;
	info.scale_type = OBS_SCALE_DISABLE;
	if (obs_reset_video(&info) != OBS_VIDEO_SUCCESS)
		return 4;
	obs_register_source(&input_info);
	obs_module_t *module = nullptr;
	if (obs_open_module(&module, argv[1], argv[2]) != MODULE_SUCCESS || !obs_init_module(module))
		return 5;
	bool passed = true;

	// A new VHS filter starts with a visible wrinkle probability.
	auto *fresh = obs_data_create();
	obs_data_set_int(fresh, "filter_type", 11);
	auto *fresh_vhs = obs_source_create("obs_retro_effects_filter", "retro-fresh-vhs", fresh, nullptr);
	obs_data_release(fresh);
	settle();
	auto *fresh_values = fresh_vhs ? obs_source_get_settings(fresh_vhs) : nullptr;
	bool default_ok = fresh_values && obs_data_get_double(fresh_values, "vhs_wrinkle_occurrence") == 10.0 &&
			  !obs_data_has_user_value(fresh_values, "vhs_wrinkle_occurrence");
	printf("VHS_WRINKLE_FRESH_DEFAULT=%d\n", int(default_ok));
	passed &= default_ok;
	if (fresh_values)
		obs_data_release(fresh_values);
	if (fresh_vhs)
		obs_source_release(fresh_vhs);

	// Real settings migration, including an explicit legacy user value.
	auto *legacy = obs_data_create();
	obs_data_set_int(legacy, "filter_type", 11);
	obs_data_set_double(legacy, "vhs_wrinkle_occurrence_prob", 23.0);
	auto *vhs = obs_source_create("obs_retro_effects_filter", "retro-legacy-vhs", legacy, nullptr);
	obs_data_release(legacy);
	settle();
	auto *vhs_settings = vhs ? obs_source_get_settings(vhs) : nullptr;
	bool migrated = vhs_settings && obs_data_get_double(vhs_settings, "vhs_wrinkle_occurrence") == 23.0 &&
			!obs_data_has_user_value(vhs_settings, "vhs_wrinkle_occurrence_prob");
	printf("VHS_WRINKLE_MIGRATION=%d\n", int(migrated));
	passed &= migrated;
	if (vhs_settings)
		obs_data_release(vhs_settings);
	if (vhs)
		obs_source_release(vhs);

	// A newer explicit setting must win over conflicting legacy data.
	auto *both = obs_data_create();
	obs_data_set_int(both, "filter_type", 11);
	obs_data_set_double(both, "vhs_wrinkle_occurrence_prob", 23.0);
	obs_data_set_double(both, "vhs_wrinkle_occurrence", 7.0);
	auto *both_vhs = obs_source_create("obs_retro_effects_filter", "retro-both-vhs", both, nullptr);
	obs_data_release(both);
	settle();
	auto *both_values = both_vhs ? obs_source_get_settings(both_vhs) : nullptr;
	bool current_wins = both_values && obs_data_get_double(both_values, "vhs_wrinkle_occurrence") == 7.0 &&
			    !obs_data_has_user_value(both_values, "vhs_wrinkle_occurrence_prob");
	printf("VHS_CURRENT_SETTING_PRESERVED=%d\n", int(current_wins));
	passed &= current_wins;
	if (both_values)
		obs_data_release(both_values);
	if (both_vhs)
		obs_source_release(both_vhs);

	auto *input = obs_source_create("retro_foundation_input", "retro-foundation-video", nullptr, nullptr);
	auto *palette = obs_source_create("retro_foundation_input", "retro-foundation-palette", nullptr, nullptr);
	auto *settings = obs_data_create();
	obs_data_set_int(settings, "filter_type", 13);
	obs_data_set_int(settings, "scanlines_profile", 0);
	obs_data_set_double(settings, "scanlines_period", 16.0);
	obs_data_set_double(settings, "scanlines_intensity", 100.0);
	obs_data_set_double(settings, "scanlines_speed", 0.0);
	auto *filter = obs_source_create("obs_retro_effects_filter", "retro-foundation-filter", settings, nullptr);
	obs_data_release(settings);
	if (!input || !palette || !filter)
		return 6;
	obs_source_filter_add(input, filter);
	obs_set_output_source(0, input);
	settle();

	std::vector<uint8_t> sine, sawtooth;
	bool renders = render_pixels(input, sine);
	auto *new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "scanlines_profile", 2);
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	renders &= render_pixels(input, sawtooth);
	size_t changed = 0, visible = 0;
	if (renders)
		for (size_t i = 0; i < sine.size(); i += 4) {
			changed += abs((int)sine[i] - (int)sawtooth[i]) > 5;
			visible += sawtooth[i] > 10;
		}
	bool sawtooth_works = renders && changed > 1000 && visible > 1000;
	printf("SCANLINES_SAWTOOTH_RENDERED=%d DIFFERENT_PIXELS=%zu VISIBLE=%zu\n", int(sawtooth_works), changed,
	       visible);
	passed &= sawtooth_works;

	// Global effect strength is independent of the selected effect.
	auto *mix_props = obs_source_properties(filter);
	auto *mix_prop = mix_props ? obs_properties_get(mix_props, "retro_wet_mix") : nullptr;
	bool mix_ok = mix_prop && obs_property_get_type(mix_prop) == OBS_PROPERTY_FLOAT;
	if (mix_props)
		obs_properties_destroy(mix_props);
	auto set_mix = [&](double amount) {
		auto *values = obs_source_get_settings(filter);
		obs_data_set_double(values, "retro_wet_mix", amount);
		obs_source_update(filter, values);
		obs_data_release(values);
		settle();
	};
	auto *mix_defaults = obs_source_get_settings(filter);
	mix_ok &= obs_data_get_double(mix_defaults, "retro_wet_mix") == 100.0;
	obs_data_release(mix_defaults);
	std::vector<uint8_t> dry, half, full;
	set_mix(0);
	mix_ok &= render_pixels(input, dry) && pixel_is(dry, 0xffffff);
	set_mix(50);
	mix_ok &= render_pixels(input, half);
	set_mix(100);
	mix_ok &= render_pixels(input, full) && full == sawtooth;
	auto linear = [](double v) {
		v /= 255.;
		return v <= .04045 ? v / 12.92 : pow((v + .055) / 1.055, 2.4);
	};
	size_t mixed = 0;
	if (dry.size() == full.size() && half.size() == full.size()) {
		for (size_t i = 0; i < full.size(); i += 4) {
			if (full[i] < 180 && dry[i] > 245 &&
			    fabs(linear(half[i]) - (linear(dry[i]) + linear(full[i])) * .5) < .025)
				++mixed;
		}
	}
	mix_ok &= mixed > 1000;
	printf("GLOBAL_WET_DRY=%d MATCHED_PIXELS=%zu\n", int(mix_ok), mixed);
	passed &= mix_ok;

	// Frame Skip holds the processed frame, but the dry half must remain live.
	set_video_color(255, 0, 0);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "filter_type", 1);
	obs_data_set_int(new_settings, "skip_frames", 600);
	obs_data_set_double(new_settings, "retro_wet_mix", 50);
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	std::vector<uint8_t> held;
	bool held_ok = render_pixels(input, held) && pixel_is(held, 0xff0000);
	set_video_color(0, 0, 255);
	settle();
	held_ok &= render_pixels(input, held) && pixel_is(held, 0xbc00bc);
	set_mix(0);
	held_ok &= render_pixels(input, held) && pixel_is(held, 0x0000ff);
	set_mix(100);
	held_ok &= render_pixels(input, held) && pixel_is(held, 0xff0000);
	printf("FRAME_SKIP_LIVE_DRY=%d\n", int(held_ok));
	passed &= held_ok;

	// An unavailable effect must bypass every draw, including subsequent renders in the same tick.
	set_video_color(42, 112, 201);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "filter_type", 9);
	obs_data_set_int(new_settings, "matrix_char_set", 0);
	obs_data_set_string(new_settings, "matrix_rain_texture", "");
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	std::vector<uint8_t> bypass;
	bool bypass_ok = true;
	for (int i = 0; i < 3; ++i) {
		bypass_ok &= render_pixels(input, bypass) && pixel_is(bypass, 0x2a70c9);
	}
	printf("MATRIX_MISSING_ATLAS_BYPASS=%d\n", int(bypass_ok));
	passed &= bypass_ok;
	set_video_color(255, 255, 255);

	// Allocate, reuse and release the shared bloom resources across live switches.
	bool bloom_switch_ok = true;
	for (int mode : {12, 6, 13, 12}) {
		new_settings = obs_source_get_settings(filter);
		obs_data_set_int(new_settings, "filter_type", mode);
		obs_data_set_double(new_settings, "bloom_threshold", 0);
		obs_data_set_double(new_settings, "bloom_intensity", 50);
		obs_data_set_double(new_settings, "crt_bloom_intensity", 50);
		obs_data_set_int(new_settings, "retro_bloom_algorithm", 1);
		obs_source_update(filter, new_settings);
		obs_data_release(new_settings);
		settle();
		std::vector<uint8_t> frame;
		bool rendered = render_pixels(input, frame);
		size_t visible = 0;
		for (size_t i = 0; i + 3 < frame.size(); i += 4)
			visible += frame[i + 3] > 200 && frame[i] > 10;
		bloom_switch_ok &= rendered && visible > W * H / 4;
	}
	printf("BLOOM_RESOURCE_SWITCH=%d\n", int(bloom_switch_ok));
	passed &= bloom_switch_ok;

	// Dual Kawase must create a spatial halo, not just expose a dropdown.
	std::vector<uint8_t> patch(W * H * 4, 0);
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x) {
			size_t i = (y * W + x) * 4;
			patch[i + 3] = 255;
			if (abs(x - W / 2) < 9 && abs(y - H / 2) < 9)
				patch[i] = patch[i + 1] = patch[i + 2] = 200;
		}
	obs_enter_graphics();
	gs_texture_set_image(test_video_input->texture, patch.data(), W * 4, false);
	obs_leave_graphics();
	auto *bloom_props = obs_source_properties(filter);
	auto *algorithm = obs_properties_get(bloom_props, "retro_bloom_algorithm");
	bool kawase_ok = algorithm && obs_property_list_item_count(algorithm) == 2;
	obs_properties_destroy(bloom_props);
	auto render_bloom = [&](int mode, double radius, double threshold, std::vector<uint8_t> &pixels) {
		auto *values = obs_source_get_settings(filter);
		obs_data_set_int(values, "retro_bloom_algorithm", mode);
		obs_data_set_double(values, "bloom_size", radius);
		obs_data_set_double(values, "bloom_threshold", threshold);
		obs_data_set_double(values, "bloom_intensity", 100);
		obs_source_update(filter, values);
		obs_data_release(values);
		settle();
		return render_pixels(input, pixels);
	};
	std::vector<uint8_t> gaussian, kawase, narrow, zero, rejected, restored, maximum, flat;
	kawase_ok &= render_bloom(0, 24, 20, gaussian);
	kawase_ok &= render_bloom(1, 24, 20, kawase);
	kawase_ok &= render_bloom(1, 6, 20, narrow);
	kawase_ok &= render_bloom(1, 0, 20, zero);
	kawase_ok &= render_bloom(1, 24, 100, rejected);
	kawase_ok &= render_bloom(0, 24, 20, restored);
	kawase_ok &= render_bloom(1, 100, 20, maximum);
	set_video_color(64, 64, 64);
	kawase_ok &= render_bloom(1, 100, 0, flat) && pixel_is(flat, 0x808080, 4);
	auto halo = [&](const std::vector<uint8_t> &pixels) {
		size_t count = 0;
		if (pixels.size() == patch.size())
			for (int y = 0; y < H; ++y)
				for (int x = 0; x < W; ++x) {
					size_t i = (y * W + x) * 4;
					count += patch[i] == 0 && pixels[i] > 2;
				}
		return count;
	};
	kawase_ok &= kawase != gaussian && halo(kawase) > halo(narrow) && halo(narrow) > 0 && halo(zero) == 0 &&
		     halo(rejected) == 0 && gaussian == restored && halo(maximum) > 0;
	printf("DUAL_KAWASE=%d HALO_WIDE=%zu NARROW=%zu ZERO=%zu REJECTED=%zu\n", int(kawase_ok), halo(kawase),
	       halo(narrow), halo(zero), halo(rejected));
	passed &= kawase_ok;
	set_video_color(255, 255, 255);

	// Exercise source-map target reuse, switching to passthrough and back.
	new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "filter_type", 4);
	obs_data_set_int(new_settings, "posterize_technique", 2);
	obs_data_set_string(new_settings, "posterize_map_source", "retro-foundation-palette");
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	std::vector<uint8_t> mapped;
	bool posterize_works = render_pixels(input, mapped) && render_pixels(input, mapped);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_string(new_settings, "posterize_map_source", "");
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	posterize_works &= render_pixels(input, mapped);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_string(new_settings, "posterize_map_source", "retro-foundation-palette");
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	posterize_works &= render_pixels(input, mapped);
	printf("POSTERIZE_SOURCE_RESELECT_RENDER=%d\n", int(posterize_works));
	passed &= posterize_works;

	// Hardware palettes use actual RGB nearest-neighbor matching, not luma ramps.
	set_video_color(255, 255, 255);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "posterize_technique", 3);
	obs_data_set_int(new_settings, "posterize_palette", 1);
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	bool dmg = render_pixels(input, mapped) && pixel_is(mapped, 0x9bbc0f);
	printf("POSTERIZE_DMG_GREEN=%d PIXEL=%u,%u,%u\n", int(dmg), mapped[(H / 2 * W + W / 2) * 4],
	       mapped[(H / 2 * W + W / 2) * 4 + 1], mapped[(H / 2 * W + W / 2) * 4 + 2]);
	passed &= dmg;
	auto *posterize_props = obs_source_properties(filter);
	auto *posterize_mode = posterize_props ? obs_properties_get(posterize_props, "posterize_technique") : nullptr;
	auto *posterize_palette = posterize_props ? obs_properties_get(posterize_props, "posterize_palette") : nullptr;
	auto *posterize_levels = posterize_props ? obs_properties_get(posterize_props, "posterize_levels") : nullptr;
	bool posterize_ui = posterize_mode && posterize_palette && posterize_levels &&
			    obs_property_list_item_count(posterize_mode) == 4 &&
			    obs_property_visible(posterize_palette) && !obs_property_visible(posterize_levels);
	auto *posterize_ui_values = obs_source_get_settings(filter);
	obs_data_set_int(posterize_ui_values, "posterize_technique", 0);
	if (posterize_mode)
		obs_property_modified(posterize_mode, posterize_ui_values);
	posterize_ui &= posterize_palette && !obs_property_visible(posterize_palette) && posterize_levels &&
			obs_property_visible(posterize_levels);
	obs_data_release(posterize_ui_values);
	if (posterize_props)
		obs_properties_destroy(posterize_props);
	printf("POSTERIZE_PALETTE_UI=%d\n", int(posterize_ui));
	passed &= posterize_ui;

	// Custom file selection, matching mode, and edited file content must
	// all reach the actual OBS shader and invalidate its cached textures.
	char palette_path[] = "/tmp/retro-palette-test-XXXXXX";
	int palette_fd = mkstemp(palette_path);
	bool custom_ok = palette_fd >= 0;
	if (palette_fd >= 0)
		close(palette_fd);
	auto write_palette = [&](const char *content) {
		FILE *f = fopen(palette_path, "wb");
		if (!f)
			return false;
		bool ok = fputs(content, f) >= 0;
		return fclose(f) == 0 && ok;
	};
	custom_ok &= write_palette("000000\nffffff\n");
	auto set_custom = [&](int metric) {
		auto *settings = obs_source_get_settings(filter);
		obs_data_set_int(settings, "posterize_technique", 3);
		obs_data_set_int(settings, "posterize_palette", 10);
		obs_data_set_string(settings, "posterize_palette_file", palette_path);
		obs_data_set_int(settings, "posterize_palette_metric", metric);
		obs_source_update(filter, settings);
		obs_data_release(settings);
		settle();
	};
	set_video_color(115, 115, 115);
	set_custom(0);
	custom_ok &= render_pixels(input, mapped) && pixel_is(mapped, 0x000000);
	set_custom(1);
	custom_ok &= render_pixels(input, mapped) && pixel_is(mapped, 0xffffff);
	custom_ok &= write_palette("000000\nff0000\n");
	set_video_color(255, 0, 0);
	set_custom(1);
	custom_ok &= render_pixels(input, mapped) && pixel_is(mapped, 0xff0000);
	custom_ok &= write_palette("not a palette\n");
	set_video_color(42, 112, 201);
	set_custom(1);
	custom_ok &= render_pixels(input, mapped) && pixel_is(mapped, 0x2a70c9);
	printf("POSTERIZE_CUSTOM_FILE_RELOAD=%d\n", int(custom_ok));
	passed &= custom_ok;

	// Ordered GPU Dither should mix only actual CGA colors on mid-tone gray.
	set_video_color(128, 128, 128);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "filter_type", 5);
	obs_data_set_int(new_settings, "dither_type", 1);
	obs_data_set_int(new_settings, "dither_palette", 2);
	obs_data_set_int(new_settings, "dither_size", 1);
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	bool dither_renders = render_pixels(input, mapped);
	const unsigned int cga_colors[] = {0x000000, 0x55ffff, 0xff55ff, 0xffffff};
	size_t matches[4] = {}, outside = 0;
	if (dither_renders) {
		for (size_t i = 0; i < mapped.size(); i += 4) {
			int matched = -1;
			for (int c = 0; c < 4; ++c) {
				int r = (cga_colors[c] >> 16) & 255, g = (cga_colors[c] >> 8) & 255;
				int b = cga_colors[c] & 255;
				if (abs((int)mapped[i] - r) < 12 && abs((int)mapped[i + 1] - g) < 12 &&
				    abs((int)mapped[i + 2] - b) < 12) {
					matched = c;
					break;
				}
			}
			if (matched == -1)
				++outside;
			else
				++matches[matched];
		}
	}
	size_t distinct = 0;
	for (size_t n : matches)
		distinct += n > 100;
	bool cga_dither = dither_renders && distinct >= 2 && outside < 100;
	printf("DITHER_CGA_COUNTS=%zu,%zu,%zu,%zu OUTSIDE=%zu PASS=%d\n", matches[0], matches[1], matches[2],
	       matches[3], outside, int(cga_dither));
	passed &= cga_dither;
	set_video_color(255, 0, 77);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "dither_type", 11);
	obs_data_set_int(new_settings, "dither_palette", 3);
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	bool pico8 = render_pixels(input, mapped) && pixel_is(mapped, 0xff004d);
	printf("DITHER_PICO8_PALETTE=%d PIXEL=%u,%u,%u\n", int(pico8), mapped[(H / 2 * W + W / 2) * 4],
	       mapped[(H / 2 * W + W / 2) * 4 + 1], mapped[(H / 2 * W + W / 2) * 4 + 2]);
	passed &= pico8;
	// The same custom palette loader and matching policy is used by GPU Dither.
	bool custom_dither = write_palette("GIMP Palette\nName: Test\n#\n0 0 0\n255 0 0 red\n");
	set_video_color(255, 0, 0);
	new_settings = obs_source_get_settings(filter);
	obs_data_set_int(new_settings, "dither_palette", 10);
	obs_data_set_string(new_settings, "dither_palette_file", palette_path);
	obs_data_set_int(new_settings, "dither_palette_metric", 1);
	obs_source_update(filter, new_settings);
	obs_data_release(new_settings);
	settle();
	custom_dither &= render_pixels(input, mapped) && pixel_is(mapped, 0xff0000);
	unlink(palette_path);
	printf("DITHER_CUSTOM_FILE=%d\n", int(custom_dither));
	passed &= custom_dither;
	// CPU diffusion exposes the same palette controls as GPU modes.
	auto *dither_props = obs_source_properties(filter);
	auto *dither_mode = dither_props ? obs_properties_get(dither_props, "dither_type") : nullptr;
	auto *palette_prop = dither_props ? obs_properties_get(dither_props, "dither_palette") : nullptr;
	auto *color_steps = dither_props ? obs_properties_get(dither_props, "dither_color_steps") : nullptr;
	bool palette_ui = dither_mode && palette_prop && color_steps &&
			  obs_property_list_item_count(palette_prop) == 11 && obs_property_visible(palette_prop) &&
			  !obs_property_visible(color_steps);
	auto *ui_values = obs_source_get_settings(filter);
	obs_data_set_int(ui_values, "dither_type", 6); // Floyd-Steinberg CPU
	if (dither_mode)
		obs_property_modified(dither_mode, ui_values);
	palette_ui &= palette_prop && obs_property_visible(palette_prop) && color_steps &&
		      !obs_property_visible(color_steps);
	obs_data_set_int(ui_values, "dither_type", 11);
	obs_data_set_int(ui_values, "dither_palette", 0);
	if (dither_mode)
		obs_property_modified(dither_mode, ui_values);
	palette_ui &= palette_prop && obs_property_visible(palette_prop) && color_steps &&
		      obs_property_visible(color_steps);
	obs_data_release(ui_values);
	if (dither_props)
		obs_properties_destroy(dither_props);
	printf("DITHER_PALETTE_UI_MODE_SWITCH=%d\n", int(palette_ui));
	passed &= palette_ui;

	// All CPU diffusion methods must emit only selected colors after the
	// asynchronous worker has produced a frame for the current generation.
	set_video_color(122, 122, 122);
	auto set_cpu = [&](int mode, int palette_id, int metric) {
		auto *settings = obs_source_get_settings(filter);
		obs_data_set_int(settings, "dither_type", mode);
		obs_data_set_int(settings, "dither_palette", palette_id);
		obs_data_set_int(settings, "dither_palette_metric", metric);
		obs_data_set_int(settings, "dither_size", 1);
		obs_source_update(filter, settings);
		obs_data_release(settings);
		settle();
	};
	std::vector<uint8_t> cpu_original, cpu_with_palette;
	set_cpu(6, 0, 0);
	bool cpu_ok = render_pixels(input, cpu_original);
	for (int mode : {6, 7, 8}) {
		set_cpu(mode, 2, 1);
		bool valid = false;
		for (int attempt = 0; attempt < 20 && !valid; ++attempt) {
			settle();
			if (!render_pixels(input, cpu_with_palette))
				continue;
			size_t seen[4] = {};
			size_t other = 0;
			for (size_t i = 0; i < cpu_with_palette.size(); i += 4) {
				int match = -1;
				for (int c = 0; c < 4; ++c)
					if (abs(int(cpu_with_palette[i]) - int(cga_colors[c] >> 16 & 255)) < 5 &&
					    abs(int(cpu_with_palette[i + 1]) - int(cga_colors[c] >> 8 & 255)) < 5 &&
					    abs(int(cpu_with_palette[i + 2]) - int(cga_colors[c] & 255)) < 5)
						match = c;
				if (match < 0)
					++other;
				else
					++seen[match];
			}
			int distinct = 0;
			for (size_t n : seen)
				distinct += n > 0;
			valid = other == 0 && distinct >= 2 && cpu_with_palette != cpu_original;
		}
		printf("DITHER_CPU_PALETTE_MODE_%d=%d\n", mode, int(valid));
		cpu_ok &= valid;
	}
	set_cpu(6, 0, 0);
	settle();
	std::vector<uint8_t> restored_cpu;
	cpu_ok &= render_pixels(input, restored_cpu) && restored_cpu == cpu_original;
	passed &= cpu_ok;
	obs_source_filter_remove(input, filter);
	obs_source_release(filter);

	// Presets are actual property-button actions on a real loaded source.
	char preset_path[] = "/tmp/retro-preset-test-XXXXXX";
	int preset_fd = mkstemp(preset_path);
	bool preset_ok = preset_fd >= 0;
	if (preset_fd >= 0)
		close(preset_fd);
	auto *preset_settings = obs_data_create();
	obs_data_set_int(preset_settings, "filter_type", 13);
	obs_data_set_double(preset_settings, "scanlines_intensity", 23);
	obs_data_set_double(preset_settings, "scanlines_period", 17);
	obs_data_set_double(preset_settings, "scanlines_speed", 0);
	obs_data_set_double(preset_settings, "retro_wet_mix", 74);
	obs_data_set_double(preset_settings, "crt_bloom", 87);
	obs_data_set_string(preset_settings, "retro_preset_export_path", preset_path);
	obs_data_set_string(preset_settings, "retro_preset_import_path", preset_path);
	auto *preset_filter = obs_source_create("obs_retro_effects_filter", "retro-preset", preset_settings, nullptr);
	obs_data_release(preset_settings);
	if (!preset_filter)
		return 19;
	obs_source_filter_add(input, preset_filter);
	settle();
	auto click_preset = [&](const char *name) {
		auto *props = obs_source_properties(preset_filter);
		auto *button = props ? obs_properties_get(props, name) : nullptr;
		bool ok = button && obs_property_get_type(button) == OBS_PROPERTY_BUTTON;
		if (ok)
			obs_property_button_clicked(button, preset_filter);
		if (props)
			obs_properties_destroy(props);
		settle();
		return ok;
	};
	std::vector<uint8_t> before_preset, after_preset;
	set_video_color(255, 255, 255);
	settle();
	preset_ok &= render_pixels(input, before_preset);
	preset_ok &= click_preset("retro_preset_export");
	auto *saved = obs_data_create_from_json_file(preset_path);
	auto *payload = saved ? obs_data_get_obj(saved, "settings") : nullptr;
	preset_ok &= saved && payload && obs_data_get_int(saved, "version") == 1 &&
		     obs_data_get_int(saved, "effect") == 13 &&
		     obs_data_get_double(payload, "scanlines_intensity") == 23 &&
		     !obs_data_has_user_value(payload, "crt_bloom") &&
		     !obs_data_has_user_value(payload, "retro_preset_export_path");
	if (payload)
		obs_data_release(payload);
	if (saved)
		obs_data_release(saved);
	auto *mutated = obs_source_get_settings(preset_filter);
	obs_data_set_double(mutated, "scanlines_intensity", 90);
	obs_data_set_double(mutated, "retro_wet_mix", 100);
	obs_source_update(preset_filter, mutated);
	obs_data_release(mutated);
	settle();
	preset_ok &= click_preset("retro_preset_import");
	auto *preset_restored = obs_source_get_settings(preset_filter);
	preset_ok &= obs_data_get_double(preset_restored, "scanlines_intensity") == 23 &&
		     obs_data_get_double(preset_restored, "retro_wet_mix") == 74 &&
		     obs_data_get_double(preset_restored, "crt_bloom") == 87;
	obs_data_release(preset_restored);
	preset_ok &= render_pixels(input, after_preset) && before_preset == after_preset;
	// Wrong effect, wrong value type, unknown key, and malformed JSON cannot mutate the source.
	for (const char *bad :
	     {"{\"format\":\"obs-retro-effects\",\"version\":1,\"effect\":6,\"settings\":{\"retro_wet_mix\":0}}",
	      "{\"format\":\"obs-retro-effects\",\"version\":1,\"effect\":13,\"settings\":{\"scanlines_intensity\":\"oops\"}}",
	      "{\"format\":\"obs-retro-effects\",\"version\":1,\"effect\":13,\"settings\":{\"retro_wet_mix\":0,\"crt_bloom\":0}}",
	      "{\"format\":\"obs-retro-effects\",\"version\":2,\"effect\":13,\"settings\":{\"retro_wet_mix\":0}}",
	      "{\"format\":\"obs-retro-effects\",\"version\":1,\"effect\":13,\"settings\":{\"scanlines_period\":0}}",
	      "{\"format\":\"obs-retro-effects\",\"version\":1,\"effect\":13,\"settings\":{\"scanlines_profile\":999}}",
	      "{not json"}) {
		FILE *f = fopen(preset_path, "wb");
		if (!f) {
			preset_ok = false;
			break;
		}
		fputs(bad, f);
		fclose(f);
		preset_ok &= click_preset("retro_preset_import");
		auto *after = obs_source_get_settings(preset_filter);
		preset_ok &= obs_data_get_double(after, "scanlines_intensity") == 23 &&
			     obs_data_get_double(after, "retro_wet_mix") == 74 &&
			     obs_data_get_double(after, "crt_bloom") == 87;
		obs_data_release(after);
	}
	// Save into an isolated module config directory, load onto a fresh
	// instance, reject duplicate names, and delete only the chosen user entry.
	auto *named_settings = obs_source_get_settings(preset_filter);
	obs_data_set_string(named_settings, "retro_preset_name", "Native roundtrip");
	obs_source_update(preset_filter, named_settings);
	obs_data_release(named_settings);
	settle();
	preset_ok &= click_preset("retro_preset_save_user");
	char *library_file = obs_module_get_config_path(module, "presets.json");
	auto count_library = [&]() {
		auto *doc = obs_data_create_from_json_file(library_file);
		auto *entries = doc ? obs_data_get_array(doc, "presets") : nullptr;
		size_t count = entries ? obs_data_array_count(entries) : size_t(-1);
		if (entries)
			obs_data_array_release(entries);
		if (doc)
			obs_data_release(doc);
		return count;
	};
	preset_ok &= count_library() == 1;
	preset_ok &= click_preset("retro_preset_save_user") && count_library() == 1;
	obs_source_filter_remove(input, preset_filter);
	obs_source_release(preset_filter);
	named_settings = obs_data_create();
	obs_data_set_int(named_settings, "filter_type", 13);
	obs_data_set_string(named_settings, "retro_preset_user", "Native roundtrip");
	// Freeze the initial phase so the comparison measures saved settings, not elapsed animation.
	obs_data_set_double(named_settings, "scanlines_speed", 0);
	preset_filter = obs_source_create("obs_retro_effects_filter", "preset-fresh", named_settings, nullptr);
	obs_data_release(named_settings);
	if (!preset_filter)
		return 20;
	obs_source_filter_add(input, preset_filter);
	settle();
	calldata_t named_call;
	calldata_init(&named_call);
	calldata_set_string(&named_call, "name", "Native roundtrip");
	calldata_set_bool(&named_call, "builtin", false);
	preset_ok &= proc_handler_call(obs_source_get_proc_handler(preset_filter), "retro_apply_preset", &named_call) &&
		     calldata_bool(&named_call, "ok");
	calldata_free(&named_call);
	settle();
	preset_ok &= render_pixels(input, after_preset) && after_preset == before_preset;
	preset_ok &= click_preset("retro_preset_delete_user") && count_library() == 0;
	unlink(library_file);
	bfree(library_file);
	char *library_dir = obs_module_get_config_path(module, "");
	rmdir(library_dir);
	bfree(library_dir);
	rmdir(config_path);
	unlink(preset_path);
	obs_source_filter_remove(input, preset_filter);
	obs_source_release(preset_filter);
	printf("RETRO_PRESET_ROUNDTRIP_REJECT=%d\n", int(preset_ok));
	passed &= preset_ok;

	// Every effect's fresh defaults must export a portable preset.
	bool all_presets = true;
	size_t builtin_count = 0;
	for (int mode = 1; mode <= 15; ++mode) {
		auto *values = obs_data_create();
		obs_data_set_int(values, "filter_type", mode);
		obs_data_set_string(values, "retro_preset_export_path", preset_path);
		auto *effect_source = obs_source_create("obs_retro_effects_filter", "preset-defaults", values, nullptr);
		obs_data_release(values);
		if (!effect_source) {
			all_presets = false;
			continue;
		}
		obs_source_filter_add(input, effect_source);
		all_presets &= wait_for_effect(effect_source, mode);
		auto *props = obs_source_properties(effect_source);
		auto *button = props ? obs_properties_get(props, "retro_preset_export") : nullptr;
		if (button)
			obs_property_button_clicked(button, effect_source);
		auto *doc = obs_data_create_from_json_file(preset_path);
		bool exported = doc && obs_data_get_int(doc, "effect") == mode;
		printf("PRESET_DEFAULT_EFFECT_%d=%d\n", mode, int(exported));
		all_presets &= exported;
		auto *list = props ? obs_properties_get(props, "retro_preset_builtin") : nullptr;
		auto *apply = props ? obs_properties_get(props, "retro_preset_load_builtin") : nullptr;
		if (list && apply) {
			for (size_t n = 1; n < obs_property_list_item_count(list); ++n) {
				auto *select = obs_source_get_settings(effect_source);
				obs_data_set_string(select, "retro_preset_builtin",
						    obs_property_list_item_string(list, n));
				obs_source_update(effect_source, select);
				obs_data_release(select);
				settle();
				obs_property_button_clicked(apply, effect_source);
				settle();
				auto *status = obs_properties_get(props, "retro_preset_status");
				bool applied = status && obs_property_text_info_type(status) == OBS_TEXT_INFO_NORMAL &&
					       !strcmp(obs_property_description(status), "Preset imported.");
				printf("PRESET_BUILTIN_%s=%d\n", obs_property_list_item_string(list, n), int(applied));
				all_presets &= applied;
				++builtin_count;
			}
		}

		if (doc)
			obs_data_release(doc);
		if (props)
			obs_properties_destroy(props);
		unlink(preset_path);
		obs_source_filter_remove(input, effect_source);
		obs_source_release(effect_source);
	}
	passed &= all_presets && builtin_count == 10;

	// Exercise the real source procedure handler, including transient visual
	// actions, invalid requests, completion notification and JSON telemetry.
	auto *automation_settings = obs_data_create();
	obs_data_set_int(automation_settings, "filter_type", 8);
	obs_data_set_double(automation_settings, "cathode_boot_progress", 0);
	auto *automated =
		obs_source_create("obs_retro_effects_filter", "retro-automation", automation_settings, nullptr);
	obs_data_release(automation_settings);
	if (!automated)
		return 21;
	obs_source_filter_add(input, automated);
	set_video_color(255, 255, 255);
	settle();
	auto *procedures = obs_source_get_proc_handler(automated);
	auto *signals = obs_source_get_signal_handler(automated);
	std::atomic<int> completed{0};
	auto on_state = [](void *data, calldata_t *event) {
		const char *state = calldata_string(event, "state");
		if (state && !strcmp(state, "completed"))
			++*static_cast<std::atomic<int> *>(data);
	};
	signal_handler_connect(signals, "retro_state_changed", on_state, &completed);
	auto trigger = [&](const char *action, double duration) {
		calldata_t call;
		calldata_init(&call);
		calldata_set_string(&call, "action", action);
		calldata_set_float(&call, "duration", duration);
		bool ok = proc_handler_call(procedures, "retro_trigger_action", &call) && calldata_bool(&call, "ok");
		calldata_free(&call);
		return ok;
	};
	auto telemetry = [&]() {
		calldata_t call;
		calldata_init(&call);
		obs_data_t *result = nullptr;
		if (proc_handler_call(procedures, "retro_get_telemetry", &call)) {
			const char *json = calldata_string(&call, "json");
			if (json)
				result = obs_data_create_from_json(json);
		}
		calldata_free(&call);
		return result;
	};
	bool automation_ok = !trigger("unknown", .1) && !trigger("vhs_osd_flash", .1) && !trigger("cathode_off", -1) &&
			     trigger("cathode_off", .1);
	for (int n = 0; n < 8 && completed.load() < 1; ++n)
		settle();
	std::vector<uint8_t> powered;
	automation_ok &= completed.load() == 1 && render_pixels(input, powered) && pixel_is(powered, 0x000000);
	auto *telemetry_doc = telemetry();
	automation_ok &= telemetry_doc && obs_data_get_int(telemetry_doc, "effect") == 8 &&
			 obs_data_get_int(telemetry_doc, "completed") >= 1;
	obs_data_release(telemetry_doc);
	automation_ok &= trigger("cathode_on", .1);
	for (int n = 0; n < 8 && completed.load() < 2; ++n)
		settle();
	automation_ok &= completed.load() == 2 && render_pixels(input, powered) && pixel_is(powered, 0xffffff);
	// Use the same live filter instance across effect switches.
	auto switch_effect = [&](int effect, auto configure) {
		auto *settings = obs_source_get_settings(automated);
		obs_data_set_int(settings, "filter_type", effect);
		configure(settings);
		obs_source_update(automated, settings);
		obs_data_release(settings);
		automation_ok &= wait_for_effect(automated, effect);
		settle();
	};
	auto wait_complete = [&](int count) {
		for (int n = 0; n < 20 && completed.load() < count; ++n)
			settle();
		return completed.load() == count;
	};
	switch_effect(11, [](obs_data_t *settings) {
		obs_data_set_int(settings, "vhs_osd_mode", 0);
		obs_data_set_int(settings, "vhs_osd_transport", 0);
		for (const char *key :
		     {"vhs_wrinkle_occurrence", "vhs_wrinkle_size", "vhs_pop_lines_amount",
		      "vhs_head_switch_primary_thickness", "vhs_head_switch_primary_offset",
		      "vhs_head_switch_secondary_thickness", "vhs_head_switch_secondary_horiz_offset",
		      "vhs_head_switch_secondary_vert_amount", "vhs_jitter_min_size", "vhs_jitter_max_size"})
			obs_data_set_double(settings, key, 0);
	});
	set_video_color(30, 30, 30);
	settle();
	std::vector<uint8_t> baseline, during, afterwards;
	bool vhs_action = render_pixels(input, baseline) && trigger("vhs_osd_flash", .7);
	vhs_action &= !trigger("vhs_osd_flash", .7);
	settle();
	vhs_action &= render_pixels(input, during) && during != baseline;
	vhs_action &= wait_complete(3);
	settle();
	vhs_action &= render_pixels(input, afterwards) && afterwards == baseline;
	printf("RETRO_AUTOMATION_VHS_FLASH=%d\n", int(vhs_action));
	automation_ok &= vhs_action;
	switch_effect(14, [](obs_data_t *settings) {
		obs_data_set_double(settings, "digital_glitch_amount", 0);
		obs_data_set_double(settings, "digital_glitch_max_disp", 80);
		obs_data_set_double(settings, "digital_glitch_max_rgb_drift", 40);
		obs_data_set_int(settings, "digital_glitch_min_block_width", 8);
		obs_data_set_int(settings, "digital_glitch_max_block_width", 32);
	});
	std::vector<uint8_t> stripes(W * H * 4, 255);
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x) {
			size_t at = (y * W + x) * 4;
			stripes[at] = (x / 8 % 2) ? 255 : 0;
			stripes[at + 1] = 40;
			stripes[at + 2] = 100;
		}
	obs_enter_graphics();
	gs_texture_set_image(test_video_input->texture, stripes.data(), W * 4, false);
	obs_leave_graphics();
	settle();
	bool burst = render_pixels(input, baseline) && trigger("glitch_burst", .7);
	settle();
	burst &= render_pixels(input, during) && during != baseline;
	burst &= wait_complete(4);
	settle();
	burst &= render_pixels(input, afterwards) && afterwards == baseline;
	printf("RETRO_AUTOMATION_GLITCH_BURST=%d\n", int(burst));
	automation_ok &= burst;
	// Switch while an action is active. No stale burst or completion may
	// leak into the replacement effect.
	automation_ok &= trigger("glitch_burst", 5);
	settle();
	switch_effect(13, [](obs_data_t *settings) { obs_data_set_double(settings, "scanlines_speed", 0); });
	auto *cancelled_doc = telemetry();
	automation_ok &= cancelled_doc && obs_data_get_int(cancelled_doc, "cancelled") == 1 &&
			 !obs_data_get_bool(cancelled_doc, "busy") && obs_data_get_int(cancelled_doc, "effect") == 13 &&
			 completed.load() == 4 && !trigger("glitch_burst", .1);
	obs_data_release(cancelled_doc);
	auto apply_named = [&](const char *name, bool builtin) {
		calldata_t call;
		calldata_init(&call);
		calldata_set_string(&call, "name", name);
		calldata_set_bool(&call, "builtin", builtin);
		bool ok = proc_handler_call(procedures, "retro_apply_preset", &call) && calldata_bool(&call, "ok");
		calldata_free(&call);
		settle();
		return ok;
	};
	bool named_ok = !apply_named("Game Boy DMG", true) && !apply_named("missing", true) &&
			apply_named("Arcade Scanline Cabinet", true);
	auto *named_values = obs_source_get_settings(automated);
	named_ok &= obs_data_get_double(named_values, "scanlines_period") == 4 &&
		    obs_data_get_double(named_values, "scanlines_intensity") == 65;
	obs_data_release(named_values);
	printf("RETRO_AUTOMATION_NAMED_PRESET=%d\n", int(named_ok));
	automation_ok &= named_ok;
	// Parameter tween must validate the target property, reach its final
	// value, and stop writing once the effect switches away.
	auto tween = [&](const char *key, double target, double duration, const char *easing) {
		calldata_t call;
		calldata_init(&call);
		calldata_set_string(&call, "key", key);
		calldata_set_float(&call, "target", target);
		calldata_set_float(&call, "duration", duration);
		calldata_set_string(&call, "easing", easing);
		bool ok = proc_handler_call(procedures, "retro_tween_param", &call) && calldata_bool(&call, "ok");
		calldata_free(&call);
		return ok;
	};
	bool tween_ok = !tween("scanlines_missing", 10, .1, "linear") && !tween("scanlines_profile", 1, .1, "linear") &&
			!tween("scanlines_intensity", 500, .1, "linear") &&
			!tween("scanlines_intensity", 60, -1, "linear") &&
			tween("scanlines_intensity", 120, .2, "ease_out");
	double tweened = 0;
	for (int n = 0; n < 40; ++n) {
		std::this_thread::sleep_for(std::chrono::milliseconds(30));
		render_pixels(input, during);
		auto *values = obs_source_get_settings(automated);
		tweened = obs_data_get_double(values, "scanlines_intensity");
		obs_data_release(values);
		if (tweened == 120)
			break;
	}
	tween_ok &= tweened == 120;
	tween_ok &= tween("scanlines_intensity", 10, 5, "linear");
	settle();
	switch_effect(14, [](obs_data_t *settings) { obs_data_set_double(settings, "digital_glitch_amount", 0); });
	settle();
	switch_effect(13, [](obs_data_t *settings) { obs_data_set_double(settings, "scanlines_speed", 0); });
	auto *tween_values = obs_source_get_settings(automated);
	const double after_switch = obs_data_get_double(tween_values, "scanlines_intensity");
	obs_data_release(tween_values);
	settle();
	settle();
	auto *tween_later = obs_source_get_settings(automated);
	tween_ok &= after_switch == obs_data_get_double(tween_later, "scanlines_intensity") &&
		    !obs_data_has_user_value(tween_later, "scanlines_intensity");
	obs_data_release(tween_later);
	printf("RETRO_AUTOMATION_TWEEN=%d VALUE=%.1f\n", int(tween_ok), tweened);
	automation_ok &= tween_ok;
	// RPZA: hold a similar but changed color with a high inter-frame
	// threshold, then force the shader to encode a fresh frame.
	set_video_color(60, 60, 60);
	switch_effect(10, [](obs_data_t *settings) {
		obs_data_set_int(settings, "codec_type", 1);
		obs_data_set_int(settings, "codec_colors_per_channel", 32);
		obs_data_set_double(settings, "codec_px_scale", 2);
		obs_data_set_double(settings, "codec_keyframe_interval", 0);
		obs_data_set_bool(settings, "codec_custom_thresholds", true);
		obs_data_set_double(settings, "codec_rpza_threshold_prev_frame", .9);
		obs_data_set_double(settings, "codec_rpza_threshold_solid", .2);
		obs_data_set_double(settings, "codec_rpza_threshold_gradient", .2);
	});
	bool baseline_ok = render_pixels(input, baseline) && pixel_is(baseline, 0x3c3c3c, 16);
	set_video_color(90, 90, 90);
	settle();
	bool frame_held = render_pixels(input, during) && during == baseline;
	bool requested = trigger("codec_force_keyframe", .1) && wait_complete(5);
	settle();
	bool refreshed = render_pixels(input, afterwards) && afterwards != baseline &&
			 pixel_is(afterwards, 0x5a5a5a, 16);
	bool keyframe = baseline_ok && frame_held && requested && refreshed;
	printf("RETRO_AUTOMATION_RPZA_KEYFRAME=%d BASELINE=%d HELD=%d REQUESTED=%d REFRESHED=%d\n", int(keyframe),
	       int(baseline_ok), int(frame_held), int(requested), int(refreshed));
	automation_ok &= keyframe;
	auto transport = [&](int mode) {
		calldata_t call;
		calldata_init(&call);
		calldata_set_int(&call, "transport", mode);
		bool ok = proc_handler_call(procedures, "retro_set_vhs_transport", &call) && calldata_bool(&call, "ok");
		calldata_free(&call);
		return ok;
	};
	bool transport_ok = !transport(1);
	switch_effect(11, [](obs_data_t *settings) {
		obs_data_set_int(settings, "vhs_osd_mode", 2);
		obs_data_set_int(settings, "vhs_osd_transport", 0);
		for (const char *key : {"vhs_wrinkle_occurrence", "vhs_wrinkle_size", "vhs_pop_lines_amount",
					"vhs_head_switch_primary_thickness", "vhs_head_switch_secondary_thickness",
					"vhs_jitter_min_size", "vhs_jitter_max_size"})
			obs_data_set_double(settings, key, 0);
	});
	set_video_color(30, 30, 30);
	settle();
	transport_ok &= render_pixels(input, baseline) && !transport(-1) && !transport(6) && transport(1);
	transport_ok &= wait_complete(6);
	settle();
	transport_ok &= render_pixels(input, during) && during != baseline;
	auto *playing = telemetry();
	transport_ok &= playing && obs_data_get_int(playing, "vhs_transport") == 1;
	obs_data_release(playing);
	transport_ok &= transport(0) && wait_complete(7);
	settle();
	auto *stopped = telemetry();
	transport_ok &= stopped && obs_data_get_int(stopped, "vhs_transport") == 0;
	// All device modes use the same bounded mailbox. Runtime transport
	// must not silently change the scene's saved transport setting.
	for (int mode : {2, 3, 4, 5}) {
		transport_ok &= transport(mode) && wait_complete(mode + 6);
		auto *state = telemetry();
		transport_ok &= state && obs_data_get_int(state, "vhs_transport") == mode;
		obs_data_release(state);
	}
	auto *saved_transport = obs_source_get_settings(automated);
	transport_ok &= obs_data_get_int(saved_transport, "vhs_osd_transport") == 0;
	obs_source_update(automated, saved_transport);
	obs_data_release(saved_transport);
	settle();
	auto *reset_transport = telemetry();
	transport_ok &= reset_transport && obs_data_get_int(reset_transport, "vhs_transport") == 0;
	obs_data_release(reset_transport);
	obs_data_release(stopped);
	printf("RETRO_AUTOMATION_VHS_TRANSPORT=%d\n", int(transport_ok));
	automation_ok &= transport_ok;
	// Check the actual worker's packet-confirmation telemetry, not just the
	// automation mailbox's completion acknowledgement.
	switch_effect(10, [](obs_data_t *settings) { obs_data_set_int(settings, "codec_type", 1); });
	auto *codec_props = obs_source_properties(automated);
	auto *codec_choices = codec_props ? obs_properties_get(codec_props, "codec_type") : nullptr;
	bool native_codecs = codec_choices && obs_property_list_item_count(codec_choices) > 1;
	if (codec_props)
		obs_properties_destroy(codec_props);
	if (native_codecs) {
		switch_effect(10, [](obs_data_t *settings) {
			obs_data_set_int(settings, "codec_type", 3);
			obs_data_set_bool(settings, "codec_historical_profile", false);
		});
		bool forced_ok = render_pixels(input, baseline);
		auto *before_force = telemetry();
		forced_ok &= before_force && obs_data_get_bool(before_force, "codec_keyframe_supported") &&
			     obs_data_get_int(before_force, "codec_confirmed_keyframes") == 0;
		obs_data_release(before_force);
		forced_ok &= trigger("codec_force_keyframe", .1) && wait_complete(12);
		long long confirmed = 0;
		for (int n = 0; n < 20 && !confirmed; ++n) {
			settle();
			forced_ok &= render_pixels(input, afterwards);
			auto *doc = telemetry();
			confirmed = doc ? obs_data_get_int(doc, "codec_confirmed_keyframes") : 0;
			obs_data_release(doc);
		}
		forced_ok &= confirmed == 1;
		auto *performance = telemetry();
		auto *worker = performance ? obs_data_get_obj(performance, "worker") : nullptr;
		forced_ok &=
			worker && !strcmp(obs_data_get_string(worker, "kind"), "codec") &&
			obs_data_get_int(worker, "submitted") > 0 && obs_data_get_int(worker, "encoded_bytes") > 0 &&
			obs_data_get_int(worker, "encoded_packets") > 0 &&
			obs_data_get_double(worker, "encoded_bitrate_bps") > 0 &&
			obs_data_get_double(worker, "processing_ms") > 0 && obs_data_get_int(worker, "pending") <= 1;
		obs_data_release(worker);
		obs_data_release(performance);

		auto *datamosh_props = obs_source_properties(automated);
		auto *datamosh_group = datamosh_props ? obs_properties_get(datamosh_props, "codec_datamosh_group")
						      : nullptr;
		bool datamosh_ok = datamosh_group && obs_property_get_type(datamosh_group) == OBS_PROPERTY_GROUP &&
				   obs_property_visible(datamosh_group);
		auto *datamosh_values = obs_source_get_settings(automated);
		datamosh_ok &= !obs_data_get_bool(datamosh_values, "codec_video_drop_keyframes") &&
			       obs_data_get_int(datamosh_values, "codec_video_pframe_repeat") == 0 &&
			       obs_data_get_double(datamosh_values, "codec_video_corrupt_rate") == 0.0;
		obs_data_set_bool(datamosh_values, "codec_video_drop_keyframes", true);
		obs_data_set_int(datamosh_values, "codec_video_pframe_repeat", 2);
		obs_data_set_double(datamosh_values, "codec_video_corrupt_rate", 5.0);
		obs_source_update(automated, datamosh_values);
		obs_data_release(datamosh_values);
		settle();
		auto *datamosh_read = obs_source_get_settings(automated);
		datamosh_ok &= obs_data_get_bool(datamosh_read, "codec_video_drop_keyframes") &&
			       obs_data_get_int(datamosh_read, "codec_video_pframe_repeat") == 2 &&
			       obs_data_get_double(datamosh_read, "codec_video_corrupt_rate") == 5.0;
		obs_data_release(datamosh_read);
		settle();
		datamosh_ok &= render_pixels(input, afterwards);
		switch_effect(13, [](obs_data_t *settings) { obs_data_set_double(settings, "scanlines_speed", 0); });
		switch_effect(10, [](obs_data_t *settings) { obs_data_set_int(settings, "codec_type", 3); });
		auto *datamosh_reset = obs_source_get_settings(automated);
		datamosh_ok &= !obs_data_has_user_value(datamosh_reset, "codec_video_drop_keyframes") &&
			       !obs_data_has_user_value(datamosh_reset, "codec_video_pframe_repeat") &&
			       !obs_data_has_user_value(datamosh_reset, "codec_video_corrupt_rate");
		obs_data_release(datamosh_reset);
		if (datamosh_props)
			obs_properties_destroy(datamosh_props);
		printf("RETRO_AUTOMATION_CODEC_DATAMOSH=%d\n", int(datamosh_ok));
		automation_ok &= datamosh_ok;

		switch_effect(10, [](obs_data_t *settings) { obs_data_set_int(settings, "codec_type", 5); });
		auto *unsupported = telemetry();
		forced_ok &= unsupported && !obs_data_get_bool(unsupported, "codec_keyframe_supported") &&
			     !trigger("codec_force_keyframe", .1);
		obs_data_release(unsupported);
		printf("RETRO_AUTOMATION_REAL_KEYFRAME=%d CONFIRMED=%lld\n", int(forced_ok), confirmed);
		automation_ok &= forced_ok;
	}
	switch_effect(5, [](obs_data_t *settings) {
		obs_data_set_int(settings, "dither_type", 6);
		obs_data_set_int(settings, "dither_palette", 0);
	});
	bool diffusion_stats = false;
	for (int n = 0; n < 20 && !diffusion_stats; ++n) {
		settle();
		render_pixels(input, afterwards);
		auto *doc = telemetry();
		auto *worker = doc ? obs_data_get_obj(doc, "worker") : nullptr;
		diffusion_stats =
			worker && !strcmp(obs_data_get_string(worker, "kind"), "diffusion") &&
			obs_data_get_int(worker, "submitted") > 0 && obs_data_get_int(worker, "consumed") > 0 &&
			obs_data_get_double(worker, "processing_ms") > 0 && obs_data_get_int(worker, "pending") <= 1;
		obs_data_release(worker);
		obs_data_release(doc);
	}
	switch_effect(5, [](obs_data_t *settings) { obs_data_set_int(settings, "dither_type", 11); });
	auto *gpu_doc = telemetry();
	auto *gpu_worker = gpu_doc ? obs_data_get_obj(gpu_doc, "worker") : nullptr;
	diffusion_stats &= gpu_doc && !gpu_worker;
	obs_data_release(gpu_worker);
	obs_data_release(gpu_doc);
	printf("RETRO_AUTOMATION_DIFFUSION_TELEMETRY=%d\n", int(diffusion_stats));
	automation_ok &= diffusion_stats;
	signal_handler_disconnect(signals, "retro_state_changed", on_state, &completed);
	obs_source_filter_remove(input, automated);
	obs_source_release(automated);
	printf("RETRO_AUTOMATION_ACTIONS=%d\n", int(automation_ok));
	passed &= automation_ok;

	// NTSC must decode its encoded signal rather than treating RGB as YIQ.
	auto *ntsc_settings = obs_data_create();
	obs_data_set_int(ntsc_settings, "filter_type", 7);
	obs_data_set_double(ntsc_settings, "ntsc_tuning_offset", 0);
	obs_data_set_double(ntsc_settings, "ntsc_luma_band_strength", 0);
	obs_data_set_double(ntsc_settings, "ntsc_chroma_bleed_strength", 0);
	obs_data_set_double(ntsc_settings, "ntsc_dot_crawl_amount", 0);
	auto *ntsc = obs_source_create("obs_retro_effects_filter", "retro-ntsc-roundtrip", ntsc_settings, nullptr);
	obs_data_release(ntsc_settings);
	if (!ntsc)
		return 9;
	obs_source_filter_add(input, ntsc);
	set_video_color(224, 32, 64);
	settle();
	std::vector<uint8_t> ntsc_frame;
	bool ntsc_ok = render_pixels(input, ntsc_frame) && pixel_is(ntsc_frame, 0xe02040);
	ntsc_settings = obs_source_get_settings(ntsc);
	obs_data_set_double(ntsc_settings, "ntsc_saturation", 0);
	obs_source_update(ntsc, ntsc_settings);
	obs_data_release(ntsc_settings);
	settle();
	ntsc_ok &= render_pixels(input, ntsc_frame) && pixel_is(ntsc_frame, 0x5d5d5d);
	printf("NTSC_SIGNAL_ROUNDTRIP=%d\n", int(ntsc_ok));
	passed &= ntsc_ok;
	// Fractional sampling across the old +/-pi hue seam must not produce
	// a false red fringe between two similar blue/cyan colors.
	std::vector<uint8_t> seam(W * H * 4, 255);
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x) {
			size_t i = (y * W + x) * 4;
			seam[i] = 0;
			seam[i + 1] = x < W / 2 ? 160 : 140;
		}
	obs_enter_graphics();
	gs_texture_set_image(test_video_input->texture, seam.data(), W * 4, false);
	obs_leave_graphics();
	ntsc_settings = obs_source_get_settings(ntsc);
	obs_data_set_double(ntsc_settings, "ntsc_saturation", 100);
	obs_data_set_double(ntsc_settings, "ntsc_chroma_bleed_strength", 100);
	obs_data_set_double(ntsc_settings, "ntsc_chroma_bleed_directionality", 0);
	obs_data_set_double(ntsc_settings, "ntsc_chroma_bleed_size", 1.5);
	obs_data_set_int(ntsc_settings, "ntsc_chroma_bleed_steps", 2);
	obs_source_update(ntsc, ntsc_settings);
	obs_data_release(ntsc_settings);
	settle();
	bool seam_ok = render_pixels(input, ntsc_frame);
	int max_red = 0, min_blue = 255;
	if (seam_ok)
		for (int y = 20; y < H - 20; ++y)
			for (int x = W / 2 - 2; x <= W / 2 + 1; ++x) {
				size_t i = (y * W + x) * 4;
				max_red = std::max(max_red, int(ntsc_frame[i]));
				min_blue = std::min(min_blue, int(ntsc_frame[i + 2]));
			}
	seam_ok &= max_red <= 8 && min_blue >= 245;
	printf("NTSC_CARTESIAN_SEAM=%d MAX_RED=%d MIN_BLUE=%d\n", int(seam_ok), max_red, min_blue);
	passed &= seam_ok;

	obs_source_filter_remove(input, ntsc);
	obs_source_release(ntsc);

	// Exercise the loaded plugin, not just the separately linked audit helpers.
	auto *glitch_settings = obs_data_create();
	obs_data_set_int(glitch_settings, "filter_type", 14);
	auto *glitch =
		obs_source_create("obs_retro_effects_filter", "retro-glitch-lifecycle", glitch_settings, nullptr);
	obs_data_release(glitch_settings);
	if (!glitch)
		return 8;
	obs_source_filter_add(input, glitch);
	set_video_color(45, 125, 215);
	settle();
	auto *glitch_values = obs_source_get_settings(glitch);
	bool glitch_defaults = obs_data_get_int(glitch_values, "digital_glitch_min_rgb_height") == 30 &&
			       obs_data_get_int(glitch_values, "digital_glitch_max_rgb_height") == 200;
	std::vector<uint8_t> glitch_frame;
	bool glitch_ok = glitch_defaults && render_pixels(input, glitch_frame) && pixel_is(glitch_frame, 0x2d7dd7);
	const char *band_keys[] = {"digital_glitch_min_block_width",  "digital_glitch_max_block_width",
				   "digital_glitch_min_block_height", "digital_glitch_max_block_height",
				   "digital_glitch_min_rgb_height",   "digital_glitch_max_rgb_height"};
	for (auto key : band_keys)
		obs_data_set_int(glitch_values, key, 0);
	obs_data_set_double(glitch_values, "digital_glitch_min_block_interval", 0);
	obs_data_set_double(glitch_values, "digital_glitch_max_block_interval", 0);
	obs_data_set_double(glitch_values, "digital_glitch_min_rgb_interval", 0);
	obs_data_set_double(glitch_values, "digital_glitch_max_rgb_interval", 0);
	obs_source_update(glitch, glitch_values);
	settle();
	std::vector<uint8_t> pattern(W * H * 4, 255);
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x) {
			size_t i = (y * W + x) * 4;
			pattern[i] = uint8_t(x * 255 / (W - 1));
			pattern[i + 1] = uint8_t((x / 8 % 2) * 255);
			pattern[i + 2] = uint8_t(y * 255 / (H - 1));
		}
	obs_enter_graphics();
	gs_texture_set_image(test_video_input->texture, pattern.data(), W * 4, false);
	obs_leave_graphics();
	obs_data_set_double(glitch_values, "digital_glitch_amount", 100);
	obs_data_set_double(glitch_values, "digital_glitch_max_disp", 60);
	obs_data_set_double(glitch_values, "digital_glitch_max_rgb_drift", 25);
	obs_source_update(glitch, glitch_values);
	settle();
	size_t changed_pixels = 0, opaque_pixels = 0;
	bool zero_renders = render_pixels(input, glitch_frame);
	if (zero_renders)
		for (size_t i = 0; i < pattern.size(); i += 4) {
			changed_pixels += abs(int(glitch_frame[i]) - int(pattern[i])) > 5 ||
					  abs(int(glitch_frame[i + 1]) - int(pattern[i + 1])) > 5;
			opaque_pixels += glitch_frame[i + 3] >= 250;
		}
	glitch_ok &= zero_renders && changed_pixels > 1000 && opaque_pixels > W * H * 9 / 10;
	// Reversed ranges are also accepted during an active filter update.
	for (size_t i = 0; i < 6; ++i)
		obs_data_set_int(glitch_values, band_keys[i], i % 2 ? 5 : 60);
	obs_source_update(glitch, glitch_values);
	obs_data_release(glitch_values);
	settle();
	glitch_ok &= render_pixels(input, glitch_frame) && glitch_frame.size() == pattern.size();
	printf("DIGITAL_GLITCH_LIFECYCLE=%d DEFAULTS=%d CHANGED=%zu OPAQUE=%zu\n", int(glitch_ok), int(glitch_defaults),
	       changed_pixels, opaque_pixels);
	passed &= glitch_ok;
	// The existing filter-switch contract clears old effect-specific settings.
	glitch_values = obs_source_get_settings(glitch);
	obs_data_set_int(glitch_values, "filter_type", 13);
	obs_source_update(glitch, glitch_values);
	obs_data_release(glitch_values);
	settle();
	glitch_values = obs_source_get_settings(glitch);
	obs_data_set_int(glitch_values, "filter_type", 14);
	obs_source_update(glitch, glitch_values);
	obs_data_release(glitch_values);
	settle();
	glitch_values = obs_source_get_settings(glitch);
	const char *all_glitch_keys[] = {"digital_glitch_amount",
					 "digital_glitch_max_disp",
					 "digital_glitch_min_block_width",
					 "digital_glitch_max_block_width",
					 "digital_glitch_min_block_height",
					 "digital_glitch_max_block_height",
					 "digital_glitch_min_block_interval",
					 "digital_glitch_max_block_interval",
					 "digital_glitch_max_rgb_drift",
					 "digital_glitch_min_rgb_height",
					 "digital_glitch_max_rgb_height",
					 "digital_glitch_min_rgb_interval",
					 "digital_glitch_max_rgb_interval"};
	bool reset_ok = true;
	for (auto key : all_glitch_keys)
		reset_ok &= !obs_data_has_user_value(glitch_values, key);
	reset_ok &= obs_data_get_double(glitch_values, "digital_glitch_min_block_interval") == .1 &&
		    obs_data_get_double(glitch_values, "digital_glitch_max_block_interval") == .3 &&
		    obs_data_get_double(glitch_values, "digital_glitch_max_rgb_drift") == 50.0;
	obs_data_release(glitch_values);
	reset_ok &= render_pixels(input, glitch_frame) && glitch_frame.size() == pattern.size();
	printf("DIGITAL_GLITCH_SWITCH_RESET=%d\n", int(reset_ok));
	passed &= reset_ok;
	obs_set_output_source(0, nullptr);
	obs_source_filter_remove(input, glitch);
	obs_source_release(glitch);

	// Shared shader cache: two instances reuse one compiled effect, and the
	// survivor keeps rendering after the first instance is destroyed.
	set_video_color(255, 255, 255);
	auto make_scanlines = [&](const char *name) {
		auto *values = obs_data_create();
		obs_data_set_int(values, "filter_type", 13);
		obs_data_set_int(values, "scanlines_profile", 0);
		obs_data_set_double(values, "scanlines_period", 16);
		obs_data_set_double(values, "scanlines_intensity", 100);
		obs_data_set_double(values, "scanlines_speed", 0);
		auto *created = obs_source_create("obs_retro_effects_filter", name, values, nullptr);
		obs_data_release(values);
		return created;
	};
	auto *cache_a = make_scanlines("cache-a");
	auto *cache_b = make_scanlines("cache-b");
	bool cache_ok = cache_a && cache_b;
	if (cache_ok) {
		obs_source_filter_add(input, cache_a);
		settle();
		std::vector<uint8_t> cache_before, cache_after;
		cache_ok &= render_pixels(input, cache_before);
		obs_source_filter_add(input, cache_b);
		settle();
		obs_source_filter_remove(input, cache_a);
		obs_source_release(cache_a);
		cache_a = nullptr;
		settle();
		cache_ok &= render_pixels(input, cache_after) && cache_after == cache_before;
		obs_source_filter_remove(input, cache_b);
		obs_source_release(cache_b);
	} else {
		if (cache_a)
			obs_source_release(cache_a);
		if (cache_b)
			obs_source_release(cache_b);
	}
	// Device/type #define variants must compile separately in the cache.
	auto render_crt_layout = [&](int layout, std::vector<uint8_t> &frame) {
		auto *values = obs_data_create();
		obs_data_set_int(values, "filter_type", 6);
		obs_data_set_int(values, "crt_phosphor_type", layout);
		obs_data_set_double(values, "crt_mask_intensity", 100);
		obs_data_set_double(values, "crt_bloom_intensity", 0);
		obs_data_set_double(values, "crt_bloom", 0);
		obs_data_set_double(values, "crt_barrel_distort", 0);
		obs_data_set_double(values, "crt_vignette", 0);
		obs_data_set_double(values, "crt_corner_radius", 0);
		auto *created = obs_source_create("obs_retro_effects_filter", "crt-cache", values, nullptr);
		obs_data_release(values);
		if (!created)
			return false;
		obs_source_filter_add(input, created);
		settle();
		bool ok = render_pixels(input, frame);
		obs_source_filter_remove(input, created);
		obs_source_release(created);
		settle();
		return ok;
	};
	std::vector<uint8_t> crt_layout_a, crt_layout_b;
	bool crt_cache_ok = render_crt_layout(17, crt_layout_a) && render_crt_layout(0, crt_layout_b) &&
			    crt_layout_a != crt_layout_b;
	printf("SHADER_CACHE_SHARED=%d CRT_VARIANT_SPLIT=%d\n", int(cache_ok), int(crt_cache_ok));
	passed &= cache_ok && crt_cache_ok;
	obs_source_release(palette);
	obs_source_release(input);
	obs_shutdown();
	return passed ? 0 : 7;
}
