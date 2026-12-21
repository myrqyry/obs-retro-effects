#include "codec.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../obs-utils.h"
#ifdef ENABLE_VIDEO_CODECS
#include "../codec/video-obs.h"
#endif

#ifdef ENABLE_VIDEO_CODECS
static void codec_clear_real_settings(obs_data_t *settings);
#endif
void codec_create(retro_effects_filter_data_t *filter)
{
	codec_filter_data_t *data = bzalloc(sizeof(codec_filter_data_t));
	filter->active_filter_data = data;
	data->reload_effect = false;
	data->time_since_keyframe = 0;
	codec_set_functions(filter);
	obs_data_t *settings = obs_source_get_settings(filter->base->context);
	codec_filter_defaults(settings);
	obs_data_release(settings);
	codec_load_effect(data);
}

void codec_destroy(retro_effects_filter_data_t *filter)
{
	codec_filter_data_t *data = filter->active_filter_data;
	obs_enter_graphics();
	if (data->effect_codec) {
		retro_effect_cache_release(data->effect_codec);
	}
	if (data->texrender_downsampled_input) {
		gs_texrender_destroy(data->texrender_downsampled_input);
	}
	if (data->texrender_previous_frame) {
		gs_texrender_destroy(data->texrender_previous_frame);
	}
	if (data->texrender_downsampled_output) {
		gs_texrender_destroy(data->texrender_downsampled_output);
	}
	obs_leave_graphics();
#ifdef ENABLE_VIDEO_CODECS
	retro_video_obs_destroy(data->video);
#endif

	bfree(filter->active_filter_data);
	filter->active_filter_data = NULL;
}

void codec_unset_settings(retro_effects_filter_data_t *filter)
{
	obs_data_t *settings = obs_source_get_settings(filter->base->context);
	obs_data_unset_user_value(settings, "codec_px_scale");
	obs_data_unset_user_value(settings, "codec_colors_per_channel");
	obs_data_unset_user_value(settings, "codec_quality");
	obs_data_unset_user_value(settings, "codec_keyframe_interval");
	obs_data_unset_user_value(settings, "codec_custom_thresholds");
	obs_data_unset_user_value(settings, "codec_rpza_threshold_prev_frame");
	obs_data_unset_user_value(settings, "codec_rpza_threshold_solid");
	obs_data_unset_user_value(settings, "codec_rpza_threshold_gradient");
#ifdef ENABLE_VIDEO_CODECS
	obs_data_unset_user_value(settings, "codec_video_fps");
	obs_data_unset_user_value(settings, "codec_h263_fps");
	obs_data_unset_user_value(settings, "codec_video_bitrate");
	obs_data_unset_user_value(settings, "codec_h263_bitrate");
	obs_data_unset_user_value(settings, "codec_video_gop");
	obs_data_unset_user_value(settings, "codec_h263_gop");
	codec_clear_real_settings(settings);
	obs_data_unset_user_value(settings, "codec_real_legacy_owner");
	obs_data_unset_user_value(settings, "codec_historical_profile");
	obs_data_unset_user_value(settings, "codec_video_framing");
	obs_data_unset_user_value(settings, "codec_video_wet");
	obs_data_unset_user_value(settings, "codec_video_alpha");
	obs_data_unset_user_value(settings, "codec_video_drop_keyframes");
	obs_data_unset_user_value(settings, "codec_video_pframe_repeat");
	obs_data_unset_user_value(settings, "codec_video_corrupt_rate");
#endif
	obs_data_release(settings);
}

float lerp(float x, float y, float a)
{
	return (1 - a) * x + a * y;
}

#ifdef ENABLE_VIDEO_CODECS
/* Preserve settings from the earlier H.263-only experimental build. */
static enum retro_video_codec codec_video_kind(uint32_t type)
{
	switch (type) {
	case CODEC_TYPE_H263:
		return RETRO_VIDEO_H263;
	case CODEC_TYPE_MPEG4_PART2:
		return RETRO_VIDEO_MPEG4_PART2;
	case CODEC_TYPE_CINEPAK:
		return RETRO_VIDEO_CINEPAK;
	case CODEC_TYPE_SVQ1:
		return RETRO_VIDEO_SVQ1;
	case CODEC_TYPE_MSVIDEO1:
		return RETRO_VIDEO_MSVIDEO1;
	case CODEC_TYPE_FLV1:
		return RETRO_VIDEO_FLV1;
	case CODEC_TYPE_MPEG1:
		return RETRO_VIDEO_MPEG1;
	case CODEC_TYPE_MJPEG:
		return RETRO_VIDEO_MJPEG;
	default:
		return 0;
	}
}

/* The limits are practical starting ranges for the tested input sizes, not
 * universal limitations of the bitstream standards. A zero minimum means
 * that option is unsupported by this particular FFmpeg encoder. */
struct codec_ui_profile {
	enum retro_video_codec kind;
	const char *slug;
	int fps_min, fps_max;
	int kbps_min, kbps_max;
	int gop_min, gop_max;
};
static const struct codec_ui_profile real_codecs[] = {
	{RETRO_VIDEO_H263, "h263", 5, 25, 16, 256, 1, 120},
	{RETRO_VIDEO_MPEG4_PART2, "mpeg4", 5, 30, 16, 512, 1, 180},
	{RETRO_VIDEO_CINEPAK, "cinepak", 5, 20, 0, 0, 0, 0},
	{RETRO_VIDEO_SVQ1, "svq1", 5, 30, 0, 0, 0, 0},
	{RETRO_VIDEO_MSVIDEO1, "msvideo1", 5, 30, 0, 0, 0, 0},
	{RETRO_VIDEO_FLV1, "flv1", 5, 30, 32, 1000, 1, 180},
	{RETRO_VIDEO_MPEG1, "mpeg1", 5, 30, 150, 2000, 1, 30},
	{RETRO_VIDEO_MJPEG, "mjpeg", 5, 30, 0, 0, 0, 0},
};
static const struct codec_ui_profile *codec_profile(enum retro_video_codec kind)
{
	for (size_t i = 0; i < sizeof(real_codecs) / sizeof(real_codecs[0]); ++i)
		if (real_codecs[i].kind == kind)
			return &real_codecs[i];
	return NULL;
}
static void codec_key(char *buffer, size_t length, const struct codec_ui_profile *profile, const char *suffix)
{
	snprintf(buffer, length, "codec_real_%s_%s", profile->slug, suffix);
}
static void codec_clear_real_settings(obs_data_t *settings)
{
	const char *suffixes[] = {"fps", "kbps", "gop", "passes", "motion", "quantizer"};
	for (size_t i = 0; i < sizeof(real_codecs) / sizeof(real_codecs[0]); ++i)
		for (size_t k = 0; k < sizeof(suffixes) / sizeof(suffixes[0]); ++k) {
			char key[80];
			codec_key(key, sizeof(key), &real_codecs[i], suffixes[k]);
			obs_data_unset_user_value(settings, key);
		}
}
static int codec_clamp(int value, int lo, int hi)
{
	return value < lo ? lo : value > hi ? hi : value;
}
/* MPEG-1's supported framerates are discrete. Restrict the UI to the
 * integer subset explicitly supported by the selected encoder. */
static int codec_safe_fps(enum retro_video_codec kind, int value)
{
	if (kind != RETRO_VIDEO_MPEG1)
		return value;
	const int valid[] = {5, 10, 12, 15, 24, 25, 30};
	int best = valid[0];
	for (size_t i = 1; i < sizeof(valid) / sizeof(valid[0]); ++i)
		if (abs(valid[i] - value) < abs(best - value))
			best = valid[i];
	return best;
}

/* One-time migration of old shared settings into the SELECTED codec only.
 * All subsequent edits are isolated under this codec's own keys. */
static int codec_read_setting(obs_data_t *settings, const struct codec_ui_profile *profile, const char *suffix,
			      const char *old_key, const char *older_key, int fallback, int lo, int hi, bool old_bps)
{
	char key[80];
	codec_key(key, sizeof(key), profile, suffix);
	if (!obs_data_has_user_value(settings, key)) {
		int migrated = fallback;
		if (old_key && obs_data_has_user_value(settings, old_key))
			migrated = (int)obs_data_get_int(settings, old_key);
		else if (older_key && obs_data_has_user_value(settings, older_key))
			migrated = (int)obs_data_get_int(settings, older_key);
		if (old_bps && migrated != fallback)
			migrated = (migrated + 500) / 1000;
		obs_data_set_int(settings, key, codec_clamp(migrated, lo, hi));
	}
	int value = codec_clamp((int)obs_data_get_int(settings, key), lo, hi);
	if (strcmp(suffix, "fps") == 0)
		value = codec_safe_fps(profile->kind, value);
	if (value != obs_data_get_int(settings, key))
		obs_data_set_int(settings, key, value);
	return value;
}
static int codec_read_extra(obs_data_t *settings, const struct codec_ui_profile *profile, const char *suffix,
			    int fallback, int low, int high)
{
	return codec_read_setting(settings, profile, suffix, NULL, NULL, fallback, low, high, false);
}
#endif

bool codec_can_force_keyframe(uint32_t type)
{
	if (type == CODEC_TYPE_RPZA)
		return true;
#ifdef ENABLE_VIDEO_CODECS
	return retro_video_supports_forced_keyframe(codec_video_kind(type));
#else
	return false;
#endif
}

uint64_t codec_confirmed_keyframes(const codec_filter_data_t *filter)
{
#ifdef ENABLE_VIDEO_CODECS
	return filter ? retro_video_obs_forced_keyframes(filter->video) : 0;
#else
	UNUSED_PARAMETER(filter);
	return 0;
#endif
}

void codec_filter_update(retro_effects_filter_data_t *data, obs_data_t *settings)
{
	codec_filter_data_t *filter = data->active_filter_data;
	uint32_t previous_type = filter->codec_type;
	filter->codec_type = (uint32_t)obs_data_get_int(settings, "codec_type");
	if (filter->codec_type != previous_type)
		filter->automation_keyframe = false;
	filter->px_scale = (float)obs_data_get_double(settings, "codec_px_scale");
	filter->colors_per_channel = (int)obs_data_get_int(settings, "codec_colors_per_channel");
	filter->quality = (float)obs_data_get_double(settings, "codec_quality");
	filter->keyframe_interval = (float)obs_data_get_double(settings, "codec_keyframe_interval");
	filter->custom_thresholds = obs_data_get_bool(settings, "codec_custom_thresholds");
	filter->rpza_threshold_prev_frame = (float)obs_data_get_double(settings, "codec_rpza_threshold_prev_frame");
	filter->rpza_threshold_solid = (float)obs_data_get_double(settings, "codec_rpza_threshold_solid");
	filter->rpza_threshold_gradient = (float)obs_data_get_double(settings, "codec_rpza_threshold_gradient");
#ifdef ENABLE_VIDEO_CODECS
	const struct codec_ui_profile *profile = codec_profile(codec_video_kind(filter->codec_type));
	filter->historical_profile = obs_data_get_bool(settings, "codec_historical_profile");
	filter->video_framing = codec_clamp((int)obs_data_get_int(settings, "codec_video_framing"), 0, 2);
	filter->video_wet = codec_clamp((int)obs_data_get_int(settings, "codec_video_wet"), 0, 100);
	filter->video_alpha = obs_data_get_bool(settings, "codec_video_alpha");
	filter->video_drop_keyframes = obs_data_get_bool(settings, "codec_video_drop_keyframes");
	filter->video_pframe_repeat = codec_clamp((int)obs_data_get_int(settings, "codec_video_pframe_repeat"), 0, 8);
	const double corrupt_rate = obs_data_get_double(settings, "codec_video_corrupt_rate");
	const float corrupt_percent = isfinite(corrupt_rate) ? (float)corrupt_rate : 0.f;
	const float clamped_percent = corrupt_percent < 0.f ? 0.f : corrupt_percent > 100.f ? 100.f : corrupt_percent;
	filter->video_corrupt_rate = clamped_percent / 100.f;
	/* The old globally shared settings can represent only one codec. Mark
	 * their original owner once, so other modes start with honest defaults.
	 * When the filter currently uses RPZA, treat stale video settings as
	 * H.263-era values instead of imposing them on a new codec. */
	if (!obs_data_has_user_value(settings, "codec_real_legacy_owner") &&
	    (obs_data_has_user_value(settings, "codec_video_fps") ||
	     obs_data_has_user_value(settings, "codec_video_bitrate") ||
	     obs_data_has_user_value(settings, "codec_h263_fps"))) {
		obs_data_set_int(settings, "codec_real_legacy_owner", profile ? profile->kind : RETRO_VIDEO_H263);
	}
	if (profile) {
		const bool legacy = obs_data_get_int(settings, "codec_real_legacy_owner") == profile->kind;
		const struct retro_video_options defaults = retro_video_default_options(profile->kind);
		filter->video_fps = codec_read_setting(settings, profile, "fps", legacy ? "codec_video_fps" : NULL,
						       legacy ? "codec_h263_fps" : NULL, defaults.fps, profile->fps_min,
						       profile->fps_max, false);
		if (profile->kbps_min) {
			int kbps = codec_read_setting(settings, profile, "kbps", legacy ? "codec_video_bitrate" : NULL,
						      legacy ? "codec_h263_bitrate" : NULL, defaults.bitrate / 1000,
						      profile->kbps_min, profile->kbps_max, true);
			filter->video_bitrate = kbps * 1000;
		} else {
			filter->video_bitrate = defaults.bitrate;
		}
		filter->video_gop = profile->gop_min
					    ? codec_read_setting(settings, profile, "gop",
								 legacy ? "codec_video_gop" : NULL,
								 legacy ? "codec_h263_gop" : NULL, defaults.gop_size,
								 profile->gop_min, profile->gop_max, false)
					    : defaults.gop_size;
		filter->video_cinepak_passes = profile->kind == RETRO_VIDEO_CINEPAK
						       ? codec_read_extra(settings, profile, "passes", 2, 0, 5)
						       : 0;
		filter->video_svq1_motion =
			profile->kind == RETRO_VIDEO_SVQ1 ? codec_read_extra(settings, profile, "motion", 1, 0, 2) : 0;
		filter->video_mjpeg_quantizer = profile->kind == RETRO_VIDEO_MJPEG
							? codec_read_extra(settings, profile, "quantizer", 5, 2, 31)
							: 0;
		/* Same fixed starting profiles as framerot Codec Crush. The custom
		 * settings stay intact; this only changes effective encoder options. */
		if (filter->historical_profile) {
			filter->video_fps = defaults.fps;
			filter->video_bitrate = defaults.bitrate;
			filter->video_gop = defaults.gop_size;
			filter->video_cinepak_passes = defaults.cinepak_codebook_passes;
			filter->video_svq1_motion = defaults.svq1_motion_estimation;
			filter->video_mjpeg_quantizer = defaults.mjpeg_quantizer;
		}
	}
#endif

	if (!filter->custom_thresholds) {
		// Preserve the legacy RPZA approximation; custom thresholds override this curve.
		filter->rpza_threshold_prev_frame = lerp(0.5f, 0.0f, filter->quality);
		filter->rpza_threshold_solid = lerp(0.2f, 0.0f, filter->quality);
		filter->rpza_threshold_gradient = lerp(1.0f, 0.0f, filter->quality);
	}

	if (filter->reload_effect) {
		filter->reload_effect = false;
		codec_load_effect(filter);
	}
}

void codec_filter_defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "codec_type", CODEC_TYPE_RPZA);
	obs_data_set_default_double(settings, "codec_px_scale", 5.0);
	obs_data_set_default_int(settings, "codec_colors_per_channel", 32);
	obs_data_set_default_double(settings, "codec_quality", 0.85);
	obs_data_set_default_double(settings, "codec_keyframe_interval", 3.0);
	obs_data_set_default_bool(settings, "codec_custom_thresholds", false);
	obs_data_set_default_double(settings, "codec_rpza_threshold_prev_frame", 0.14);
	obs_data_set_default_double(settings, "codec_rpza_threshold_solid", 0.1);
	obs_data_set_default_double(settings, "codec_rpza_threshold_gradient", 0.18);
#ifdef ENABLE_VIDEO_CODECS
	obs_data_set_default_bool(settings, "codec_historical_profile", false);
	obs_data_set_default_int(settings, "codec_video_framing", 0);
	obs_data_set_default_int(settings, "codec_video_wet", 100);
	obs_data_set_default_bool(settings, "codec_video_alpha", true);
	obs_data_set_default_bool(settings, "codec_video_drop_keyframes", false);
	obs_data_set_default_int(settings, "codec_video_pframe_repeat", 0);
	obs_data_set_default_double(settings, "codec_video_corrupt_rate", 0.0);
	obs_data_set_default_int(settings, "codec_video_fps", 10);
	obs_data_set_default_int(settings, "codec_video_bitrate", 64000);
	obs_data_set_default_int(settings, "codec_video_gop", 30);
	for (size_t i = 0; i < sizeof(real_codecs) / sizeof(real_codecs[0]); ++i) {
		const struct codec_ui_profile *profile = &real_codecs[i];
		struct retro_video_options defaults = retro_video_default_options(profile->kind);
		char key[80];
		codec_key(key, sizeof(key), profile, "fps");
		obs_data_set_default_int(settings, key, defaults.fps);
		if (profile->kbps_min) {
			codec_key(key, sizeof(key), profile, "kbps");
			obs_data_set_default_int(settings, key, defaults.bitrate / 1000);
		}
		if (profile->gop_min) {
			codec_key(key, sizeof(key), profile, "gop");
			obs_data_set_default_int(settings, key, defaults.gop_size);
		}
	}
	obs_data_set_default_int(settings, "codec_real_cinepak_passes", 2);
	obs_data_set_default_int(settings, "codec_real_svq1_motion", 1);
	obs_data_set_default_int(settings, "codec_real_mjpeg_quantizer", 5);
#endif
}

#ifdef ENABLE_VIDEO_CODECS
static const char *codec_group_key(enum retro_video_codec kind)
{
	const struct codec_ui_profile *profile = codec_profile(kind);
	if (!profile)
		return NULL;
	/* Group keys use the same stable slug as the dedicated settings. */
	static const char *names[] = {"codec_h263_controls",  "codec_mpeg4_controls",    "codec_cinepak_controls",
				      "codec_svq1_controls",  "codec_msvideo1_controls", "codec_flv1_controls",
				      "codec_mpeg1_controls", "codec_mjpeg_controls"};
	return names[kind - RETRO_VIDEO_H263];
}
static void codec_set_visibility(obs_properties_t *props, enum retro_video_codec kind, bool historical)
{
	obs_property_t *toggle = obs_properties_get(props, "codec_historical_profile");
	obs_property_t *details = obs_properties_get(props, "codec_historical_details");
	if (toggle)
		obs_property_set_visible(toggle, kind != 0);
	const char *presentation[] = {"codec_video_framing", "codec_video_wet", "codec_video_alpha"};
	for (size_t i = 0; i < sizeof(presentation) / sizeof(*presentation); i++) {
		obs_property_t *p = obs_properties_get(props, presentation[i]);
		if (p)
			obs_property_set_visible(p, kind != 0);
	}
	obs_property_t *datamosh = obs_properties_get(props, "codec_datamosh_group");
	if (datamosh)
		obs_property_set_visible(datamosh, kind != 0);
	if (details) {
		obs_property_set_visible(details, kind != 0 && historical);
		if (kind) {
			struct retro_video_options o = retro_video_default_options(kind);
			char label[128];
			snprintf(label, sizeof(label), "%d × %d · %d fps · %d kb/s encoder target", o.width, o.height,
				 o.fps, o.bitrate / 1000);
			obs_property_set_description(details, label);
		}
	}
	const char *rpza_keys[] = {"codec_px_scale", "codec_colors_per_channel", "codec_quality",
				   "codec_keyframe_interval", "codec_custom_thresholds"};
	for (size_t i = 0; i < sizeof(rpza_keys) / sizeof(rpza_keys[0]); ++i) {
		obs_property_t *p = obs_properties_get(props, rpza_keys[i]);
		if (p)
			obs_property_set_visible(p, kind == 0);
	}
	for (size_t i = 0; i < sizeof(real_codecs) / sizeof(real_codecs[0]); ++i) {
		obs_property_t *group = obs_properties_get(props, codec_group_key(real_codecs[i].kind));
		if (group)
			obs_property_set_visible(group, real_codecs[i].kind == kind && !historical);
	}
}
static const char *codec_group_label(enum retro_video_codec kind)
{
	switch (kind) {
	case RETRO_VIDEO_H263:
		return CODEC_TYPE_H263_LABEL;
	case RETRO_VIDEO_MPEG4_PART2:
		return CODEC_TYPE_MPEG4_PART2_LABEL;
	case RETRO_VIDEO_CINEPAK:
		return CODEC_TYPE_CINEPAK_LABEL;
	case RETRO_VIDEO_SVQ1:
		return CODEC_TYPE_SVQ1_LABEL;
	case RETRO_VIDEO_MSVIDEO1:
		return CODEC_TYPE_MSVIDEO1_LABEL;
	case RETRO_VIDEO_FLV1:
		return CODEC_TYPE_FLV1_LABEL;
	case RETRO_VIDEO_MPEG1:
		return CODEC_TYPE_MPEG1_LABEL;
	case RETRO_VIDEO_MJPEG:
		return CODEC_TYPE_MJPEG_LABEL;
	default:
		return CODEC_TYPE_H263_LABEL;
	}
}
static void codec_add_real_controls(obs_properties_t *props, const struct codec_ui_profile *profile)
{
	char key[80];
	obs_properties_t *group = obs_properties_create();
	codec_key(key, sizeof(key), profile, "fps");
	if (profile->kind == RETRO_VIDEO_MPEG1) {
		obs_property_t *fps = obs_properties_add_list(group, key,
							      obs_module_text("RetroEffects.Codec.Video.Fps"),
							      OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
		const int valid[] = {5, 10, 12, 15, 24, 25, 30};
		for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); ++i) {
			char label[10];
			snprintf(label, sizeof(label), "%d fps", valid[i]);
			obs_property_list_add_int(fps, label, valid[i]);
		}
	} else {
		obs_properties_add_int_slider(group, key, obs_module_text("RetroEffects.Codec.Video.Fps"),
					      profile->fps_min, profile->fps_max, 1);
	}
	if (profile->kbps_min) {
		codec_key(key, sizeof(key), profile, "kbps");
		obs_properties_add_int_slider(group, key, obs_module_text("RetroEffects.Codec.Video.BitrateKbps"),
					      profile->kbps_min, profile->kbps_max, profile->kbps_max <= 512 ? 1 : 5);
	}
	if (profile->gop_min) {
		codec_key(key, sizeof(key), profile, "gop");
		obs_properties_add_int_slider(group, key, obs_module_text("RetroEffects.Codec.Video.Gop"),
					      profile->gop_min, profile->gop_max, 1);
	}
	switch (profile->kind) {
	case RETRO_VIDEO_CINEPAK:
		codec_key(key, sizeof(key), profile, "passes");
		obs_properties_add_int_slider(group, key, obs_module_text("RetroEffects.Codec.Cinepak.Passes"), 0, 5,
					      1);
		break;
	case RETRO_VIDEO_SVQ1: {
		codec_key(key, sizeof(key), profile, "motion");
		obs_property_t *motion = obs_properties_add_list(group, key,
								 obs_module_text("RetroEffects.Codec.SVQ1.Motion"),
								 OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
		obs_property_list_add_int(motion, "Zero motion", 0);
		obs_property_list_add_int(motion, "EPZS", 1);
		obs_property_list_add_int(motion, "X1", 2);
		break;
	}
	case RETRO_VIDEO_MJPEG:
		codec_key(key, sizeof(key), profile, "quantizer");
		obs_properties_add_int_slider(group, key, obs_module_text("RetroEffects.Codec.MJPEG.Quantizer"), 2, 31,
					      1);
		break;
	default:
		break;
	}
	obs_properties_add_group(props, codec_group_key(profile->kind),
				 obs_module_text(codec_group_label(profile->kind)), OBS_GROUP_NORMAL, group);
}

#endif

void codec_filter_properties(retro_effects_filter_data_t *data, obs_properties_t *props)
{
	UNUSED_PARAMETER(data);

	// Codec Type
	obs_property_t *codec_type = obs_properties_add_list(props, "codec_type",
							     obs_module_text("RetroEffects.Codec.Type"),
							     OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(codec_type, obs_module_text(CODEC_TYPE_RPZA_LABEL), CODEC_TYPE_RPZA);
#ifdef ENABLE_VIDEO_CODECS
	obs_property_list_add_int(codec_type, obs_module_text(CODEC_TYPE_H263_LABEL), CODEC_TYPE_H263);
	obs_property_list_add_int(codec_type, obs_module_text(CODEC_TYPE_MPEG4_PART2_LABEL), CODEC_TYPE_MPEG4_PART2);
	const struct {
		const char *label;
		int id;
	} gallery[] = {{CODEC_TYPE_CINEPAK_LABEL, CODEC_TYPE_CINEPAK},   {CODEC_TYPE_SVQ1_LABEL, CODEC_TYPE_SVQ1},
		       {CODEC_TYPE_MSVIDEO1_LABEL, CODEC_TYPE_MSVIDEO1}, {CODEC_TYPE_FLV1_LABEL, CODEC_TYPE_FLV1},
		       {CODEC_TYPE_MPEG1_LABEL, CODEC_TYPE_MPEG1},       {CODEC_TYPE_MJPEG_LABEL, CODEC_TYPE_MJPEG}};
	for (size_t i = 0; i < sizeof(gallery) / sizeof(gallery[0]); ++i)
		obs_property_list_add_int(codec_type, obs_module_text(gallery[i].label), gallery[i].id);
#endif
	obs_property_set_modified_callback(codec_type, codec_type_modified);

	obs_properties_add_float_slider(props, "codec_px_scale", obs_module_text("RetroEffects.Codec.PxScale"), 1.0f,
					16.0f, 0.01f);
	obs_properties_add_int_slider(props, "codec_colors_per_channel",
				      obs_module_text("RetroEffects.Codec.ColorsPerChannel"), 1, 256, 1);
	obs_properties_add_float_slider(props, "codec_quality", obs_module_text("RetroEffects.Codec.Quality"), 0.0f,
					1.0f, 0.01f);
	obs_properties_add_float_slider(props, "codec_keyframe_interval",
					obs_module_text("RetroEffects.Codec.KeyframeInterval"), 0.0f, 10.0f, 0.01f);

	obs_properties_t *thresholds_group = obs_properties_create();

	obs_properties_add_float_slider(thresholds_group, "codec_rpza_threshold_prev_frame",
					obs_module_text("RetroEffects.Codec.ThresholdPrevFrame"), 0.0f, 1.0f, 0.01f);
	obs_properties_add_float_slider(thresholds_group, "codec_rpza_threshold_solid",
					obs_module_text("RetroEffects.Codec.ThresholdSolid"), 0.0f, 1.0f, 0.01f);
	obs_properties_add_float_slider(thresholds_group, "codec_rpza_threshold_gradient",
					obs_module_text("RetroEffects.Codec.ThresholdGradient"), 0.0f, 1.0f, 0.01f);

	obs_properties_add_group(props, "codec_custom_thresholds",
				 obs_module_text("RetroEffects.Codec.CustomThresholds"), OBS_GROUP_CHECKABLE,
				 thresholds_group);
#ifdef ENABLE_VIDEO_CODECS
	obs_property_t *historical = obs_properties_add_bool(props, "codec_historical_profile",
							     obs_module_text("RetroEffects.Codec.HistoricalProfile"));
	obs_property_set_modified_callback(historical, codec_type_modified);
	obs_property_set_long_description(historical,
					  obs_module_text("RetroEffects.Codec.HistoricalProfile.Description"));
	obs_properties_add_text(props, "codec_historical_details", "", OBS_TEXT_INFO);
	obs_property_t *framing = obs_properties_add_list(props, "codec_video_framing",
							  obs_module_text("RetroEffects.Codec.Framing"),
							  OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(framing, obs_module_text("RetroEffects.Codec.Framing.Auto"), 0);
	obs_property_list_add_int(framing, obs_module_text("RetroEffects.Codec.Framing.Full"), 1);
	obs_property_list_add_int(framing, obs_module_text("RetroEffects.Codec.Framing.Crop"), 2);
	obs_properties_add_int_slider(props, "codec_video_wet", obs_module_text("RetroEffects.Codec.Wet"), 0, 100, 1);
	obs_properties_add_bool(props, "codec_video_alpha", obs_module_text("RetroEffects.Codec.Alpha"));
	obs_properties_t *datamosh = obs_properties_create();
	obs_properties_add_bool(datamosh, "codec_video_drop_keyframes",
				obs_module_text("RetroEffects.Codec.Datamosh.DropKeyframes"));
	obs_properties_add_int_slider(datamosh, "codec_video_pframe_repeat",
				      obs_module_text("RetroEffects.Codec.Datamosh.PFrameRepeat"), 0, 8, 1);
	obs_property_t *p = obs_properties_add_float_slider(datamosh, "codec_video_corrupt_rate",
							    obs_module_text("RetroEffects.Codec.Datamosh.CorruptRate"),
							    0.0, 100.0, 0.5);
	obs_property_float_set_suffix(p, "%");
	obs_properties_add_group(props, "codec_datamosh_group", obs_module_text("RetroEffects.Codec.Datamosh"),
				 OBS_GROUP_NORMAL, datamosh);

	for (size_t i = 0; i < sizeof(real_codecs) / sizeof(real_codecs[0]); ++i)
		codec_add_real_controls(props, &real_codecs[i]);
	enum retro_video_codec current =
		data && data->active_filter_data
			? codec_video_kind(((codec_filter_data_t *)data->active_filter_data)->codec_type)
			: 0;
	codec_set_visibility(props, current,
			     current && ((codec_filter_data_t *)data->active_filter_data)->historical_profile);
#endif
}

void codec_bilinear_downscale(gs_texrender_t *src, gs_texrender_t *dest, int srcWidth, int srcHeight, int destWidth,
			      int destHeight)
{
	gs_texture_t *src_tex = src ? gs_texrender_get_texture(src) : NULL;
	if (!src_tex || !dest || srcWidth <= 0 || srcHeight <= 0 || destWidth <= 0 || destHeight <= 0) {
		return;
	}

	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	if (!effect)
		return;

	set_render_parameters();
	set_blending_parameters();

	// Set upscale params
	{
		gs_eparam_t *image_param = gs_effect_get_param_by_name(effect, "image");
		if (image_param) {
			// The intermediate RGBA targets preserve encoded SDR values.
			// Do not add an extra sRGB decode to this legacy codec path.
			gs_effect_set_texture(image_param, src_tex);
		}
		gs_eparam_t *multiplier_param = gs_effect_get_param_by_name(effect, "multiplier");
		if (multiplier_param) {
			gs_effect_set_float(multiplier_param, 1.0f);
		}
	}

	if (gs_texrender_begin(dest, destWidth, destHeight)) {
		gs_ortho(0.0f, (float)destWidth, 0.0f, (float)destHeight, -100.0f, 100.0f);
		while (gs_effect_loop(effect, "Draw"))
			gs_draw_sprite(src_tex, 0, destWidth, destHeight);
		gs_texrender_end(dest);
	}

	gs_blend_state_pop(); // matches gs_blend_state_push in set_blending_parameters()
}

void codec_area_upscale(gs_texrender_t *src, gs_texrender_t *dest, int srcWidth, int srcHeight, int destWidth,
			int destHeight)
{
	gs_texture_t *src_tex = src ? gs_texrender_get_texture(src) : NULL;
	if (!src_tex || !dest || srcWidth <= 0 || srcHeight <= 0 || destWidth <= 0 || destHeight <= 0) {
		return;
	}

	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_AREA);
	if (!effect)
		return;

	set_render_parameters();
	set_blending_parameters();

	// Set upscale params
	{
		gs_eparam_t *image_param = gs_effect_get_param_by_name(effect, "image");
		if (image_param) {
			gs_effect_set_texture(image_param, src_tex);
		}
		gs_eparam_t *bdim_param = gs_effect_get_param_by_name(effect, "base_dimension");
		if (bdim_param) {
			struct vec2 bdim;
			vec2_set(&bdim, (float)srcWidth, (float)srcHeight);
			gs_effect_set_vec2(bdim_param, &bdim);
		}
		gs_eparam_t *bdim_i_param = gs_effect_get_param_by_name(effect, "base_dimension_i");
		if (bdim_i_param) {
			struct vec2 bdim_i;
			vec2_set(&bdim_i, 1.0f / (float)srcWidth, 1.0f / (float)srcHeight);
			gs_effect_set_vec2(bdim_i_param, &bdim_i);
		}
		gs_eparam_t *multiplier_param = gs_effect_get_param_by_name(effect, "multiplier");
		if (multiplier_param) {
			gs_effect_set_float(multiplier_param, 1.0f);
		}
	}

	if (gs_texrender_begin(dest, destWidth, destHeight)) {
		gs_ortho(0.0f, (float)destWidth, 0.0f, (float)destHeight, -100.0f, 100.0f);
		while (gs_effect_loop(effect, "DrawUpscale"))
			gs_draw_sprite(src_tex, 0, destWidth, destHeight);
		gs_texrender_end(dest);
	}

	gs_blend_state_pop(); // matches gs_blend_state_push in set_blending_parameters()
}

void codec_filter_video_render(retro_effects_filter_data_t *data)
{
	base_filter_data_t *base = data->base;
	codec_filter_data_t *filter = data->active_filter_data;

	get_input_source(base);
#ifdef ENABLE_VIDEO_CODECS
	enum retro_video_codec kind = codec_video_kind(filter->codec_type);
	if (!kind && filter->video && retro_video_obs_try_destroy(filter->video))
		filter->video = NULL;
	if (kind && base->input_texture_generated) {
		struct retro_video_options preset = retro_video_default_options(kind);
		struct retro_video_options options = preset;
		options.fps = filter->video_fps;
		options.bitrate = filter->video_bitrate;
		options.gop_size = filter->video_gop;
		options.cinepak_codebook_passes = filter->video_cinepak_passes;
		options.svq1_motion_estimation = filter->video_svq1_motion;
		options.mjpeg_quantizer = filter->video_mjpeg_quantizer;
		options.drop_keyframes = filter->video_drop_keyframes;
		options.pframe_repeat = filter->video_pframe_repeat;
		options.packet_corrupt_rate = filter->video_corrupt_rate;
		const bool full_frame = filter->video_framing == 1 ||
					(filter->video_framing == 0 && filter->historical_profile);
		if (!retro_video_obs_matches(filter->video, &options, full_frame)) {
			// Do not join a running encoder or decoder from video_render.
			// Keep at most one retiring state, and apply the latest settings
			// once its backend has finished cleanup.
			if (!retro_video_obs_try_destroy(filter->video)) {
				skip_filter_frame(base);
				return;
			}
			filter->video = retro_video_obs_create(&options, full_frame);
			filter->video_due = true;
			filter->video_elapsed = 0.0f;
		}
		if (filter->automation_keyframe && retro_video_obs_request_keyframe(filter->video)) {
			filter->automation_keyframe = false;
			filter->video_due = true;
		}
		base->output_texrender = create_or_reset_texrender_format(
			base->output_texrender, &base->output_texrender_format, base->input_texrender_format);
		if (!retro_video_obs_render(filter->video, base->input_texrender, base->output_texrender, base->width,
					    base->height, filter->video_due, filter->video_wet, filter->video_alpha)) {
			skip_filter_frame(base);
		} else {
			filter->video_due = false;
		}
		return;
	}
#endif
	if (!base->input_texture_generated || filter->loading_effect) {
		skip_filter_frame(base);
		return;
	}

	gs_texture_t *input_tex = gs_texrender_get_texture(base->input_texrender);
	if (!input_tex) {
		return;
	}

	gs_effect_t *effect = filter->effect_codec;
	if (!effect) {
		return;
	}

	base->output_texrender = create_or_reset_texrender_format(
		base->output_texrender, &base->output_texrender_format, base->input_texrender_format);

	filter->texrender_downsampled_input = create_or_reset_texrender(filter->texrender_downsampled_input);
	filter->texrender_previous_frame = create_or_reset_texrender(filter->texrender_previous_frame);
	filter->texrender_downsampled_output = create_or_reset_texrender(filter->texrender_downsampled_output);

	const int pxWidth = (int)(base->width / filter->px_scale);
	const int pxHeight = (int)(base->height / filter->px_scale);

	// Downscale current input frame (bilinear downscale)
	// IN: base->input_texrender
	// OUT: filter->texrender_downsampled_input
	codec_bilinear_downscale(base->input_texrender, filter->texrender_downsampled_input, base->width, base->height,
				 pxWidth, pxHeight);

	// Check for previous frame.
	// If none available (due to first frame or resize etc), copy in downscaled frame just so we have something the right size
	// OUT: filter->texrender_previous_frame

	bool is_keyframe = filter->automation_keyframe;
	filter->automation_keyframe = false;
	gs_texture_t *prev_frame_tex = gs_texrender_get_texture(filter->texrender_previous_frame);
	if (!prev_frame_tex) {
		is_keyframe = true;
		codec_bilinear_downscale(filter->texrender_downsampled_input, filter->texrender_previous_frame, pxWidth,
					 pxHeight, pxWidth, pxHeight);
	}

	if (filter->keyframe_interval > 0.0f && filter->time_since_keyframe > filter->keyframe_interval) {
		is_keyframe = true;
	}

	if (is_keyframe) {
		// Note: Our keyframe interval timing calcs are all inexact and subject to drift
		filter->time_since_keyframe = 0;
	}

	// Render FMV effect
	// IN: filter->texrender_downsampled_input
	// IN: filter->texrender_previous_frame
	// OUT: filter->texrender_downsampled_output
	// Set FMV effect params

	if (filter->param_uv_size) {
		struct vec2 uv_size;
		uv_size.x = (float)pxWidth;
		uv_size.y = (float)pxHeight;
		gs_effect_set_vec2(filter->param_uv_size, &uv_size);
	}
	if (filter->param_image) {
		gs_texture_t *downsampled_input_tex = gs_texrender_get_texture(filter->texrender_downsampled_input);
		gs_effect_set_texture(filter->param_image, downsampled_input_tex);
	}
	if (filter->param_prev_frame) {
		gs_texture_t *prev_frame_tex = gs_texrender_get_texture(filter->texrender_previous_frame);
		gs_effect_set_texture(filter->param_prev_frame, prev_frame_tex);
	}
	if (filter->param_is_keyframe) {
		gs_effect_set_float(filter->param_is_keyframe, is_keyframe);
	}
	if (filter->param_colors_per_channel) {
		gs_effect_set_float(filter->param_colors_per_channel, (float)filter->colors_per_channel);
	}
	if (filter->param_rpza_threshold_prev_frame) {
		gs_effect_set_float(filter->param_rpza_threshold_prev_frame, filter->rpza_threshold_prev_frame);
	}
	if (filter->param_rpza_threshold_solid) {
		gs_effect_set_float(filter->param_rpza_threshold_solid, filter->rpza_threshold_solid);
	}
	if (filter->param_rpza_threshold_gradient) {
		gs_effect_set_float(filter->param_rpza_threshold_gradient, filter->rpza_threshold_gradient);
	}

	set_render_parameters();
	set_blending_parameters();

	gs_texture_t *downsampled_input_tex = gs_texrender_get_texture(filter->texrender_downsampled_input);

	// Once we have multiple codec types, select between different techniques instead of just "Draw"

	if (gs_texrender_begin(filter->texrender_downsampled_output, pxWidth, pxHeight)) {
		gs_ortho(0.0f, (float)pxWidth, 0.0f, (float)pxHeight, -100.0f, 100.0f);
		while (gs_effect_loop(effect, "DrawRPZA"))
			gs_draw_sprite(downsampled_input_tex, 0, pxWidth, pxHeight);
		gs_texrender_end(filter->texrender_downsampled_output);
	}

	gs_blend_state_pop(); // matches gs_blend_state_push in set_blending_parameters()

	// Copy this frame to prev frame
	// IN: filter->texrender_downsampled_output
	// OUT: filter->texrender_previous_frame
	codec_bilinear_downscale(filter->texrender_downsampled_output, filter->texrender_previous_frame, pxWidth,
				 pxHeight, pxWidth, pxHeight);

	// Upscale to output tex (area upscale)
	// IN: filter->texrender_downsampled_output
	// OUT: base->output_texrender
	codec_area_upscale(filter->texrender_downsampled_output, base->output_texrender, pxWidth, pxHeight, base->width,
			   base->height);
}

void codec_filter_video_tick(retro_effects_filter_data_t *data, float seconds)
{
	codec_filter_data_t *filter = data->active_filter_data;
	filter->time_since_keyframe += seconds;
#ifdef ENABLE_VIDEO_CODECS
	if (codec_video_kind(filter->codec_type) && filter->video_fps > 0) {
		filter->video_elapsed += seconds;
		const float interval = 1.0f / filter->video_fps;
		if (filter->video_elapsed >= interval) {
			filter->video_due = true;
			filter->video_elapsed = fmodf(filter->video_elapsed, interval);
		}
	}
#endif
}

static void codec_set_functions(retro_effects_filter_data_t *filter)
{
	filter->filter_properties = codec_filter_properties;
	filter->filter_video_render = codec_filter_video_render;
	filter->filter_destroy = codec_destroy;
	filter->filter_defaults = codec_filter_defaults;
	filter->filter_update = codec_filter_update;
	filter->filter_video_tick = codec_filter_video_tick;
	filter->filter_unset_settings = codec_unset_settings;
}

static void codec_load_effect(codec_filter_data_t *filter)
{
	filter->loading_effect = true;
	if (filter->effect_codec != NULL) {
		retro_effect_cache_release(filter->effect_codec);
		filter->effect_codec = NULL;
	}
	filter->effect_codec = retro_effect_cache_acquire("/shaders/codec.effect", retro_effect_device_defines());
	if (filter->effect_codec != NULL) {
		size_t effect_count = gs_effect_get_num_params(filter->effect_codec);
		for (size_t effect_index = 0; effect_index < effect_count; effect_index++) {
			gs_eparam_t *param = gs_effect_get_param_by_idx(filter->effect_codec, effect_index);
			struct gs_effect_param_info info;
			gs_effect_get_param_info(param, &info);
			if (strcmp(info.name, "image") == 0) {
				filter->param_image = param;
			} else if (strcmp(info.name, "uv_size") == 0) {
				filter->param_uv_size = param;
			} else if (strcmp(info.name, "prev_frame") == 0) {
				filter->param_prev_frame = param;
			} else if (strcmp(info.name, "is_keyframe") == 0) {
				filter->param_is_keyframe = param;
			} else if (strcmp(info.name, "colors_per_channel") == 0) {
				filter->param_colors_per_channel = param;
			} else if (strcmp(info.name, "rpza_threshold_prev_frame") == 0) {
				filter->param_rpza_threshold_prev_frame = param;
			} else if (strcmp(info.name, "rpza_threshold_solid") == 0) {
				filter->param_rpza_threshold_solid = param;
			} else if (strcmp(info.name, "rpza_threshold_gradient") == 0) {
				filter->param_rpza_threshold_gradient = param;
			}
		}
	}
	filter->loading_effect = false;
}

static bool codec_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
#ifdef ENABLE_VIDEO_CODECS
	enum retro_video_codec selected = codec_video_kind((uint32_t)obs_data_get_int(settings, "codec_type"));
	codec_set_visibility(props, selected, obs_data_get_bool(settings, "codec_historical_profile"));
#else
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(settings);
#endif
	return true;
}
