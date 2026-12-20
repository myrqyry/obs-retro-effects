#pragma once
#include <obs-module.h>
#include "effect-automation.h"
#include "obs-retro-effects.h"

struct effect_hotkey_ctx {
	obs_source_t *source;
	struct retro_automation *automation;
	obs_hotkey_id cathode_toggle;
	obs_hotkey_id glitch_burst;
	obs_hotkey_id vhs_osd_flash;
	obs_hotkey_id codec_keyframe;
};

/* Source-scoped bindings persist in OBS's own scene collection.
 * Their callbacks borrow the source only until the owning pair is
 * unregistered, and never change any shader parameters or other sources. */
static inline bool effect_enable_pressed(void *data, obs_hotkey_pair_id id,
                                         obs_hotkey_t *key, bool pressed)
{
    UNUSED_PARAMETER(id);
    UNUSED_PARAMETER(key);
    obs_source_t *source = data;
    if (!pressed || obs_source_enabled(source))
        return false;
    obs_source_set_enabled(source, true);
    return true;
}

static inline bool effect_disable_pressed(void *data, obs_hotkey_pair_id id,
                                          obs_hotkey_t *key, bool pressed)
{
    UNUSED_PARAMETER(id);
    UNUSED_PARAMETER(key);
    obs_source_t *source = data;
    if (!pressed || !obs_source_enabled(source))
        return false;
    obs_source_set_enabled(source, false);
    return true;
}

static inline void effect_hotkey_cathode_toggle(void *data, obs_hotkey_id id, obs_hotkey_t *key, bool pressed)
{
	UNUSED_PARAMETER(id);
	UNUSED_PARAMETER(key);
	struct effect_hotkey_ctx *ctx = data;
	if (!pressed || !ctx || !ctx->automation)
		return;
	const char *action = "cathode_on";
	if (ctx->source) {
		obs_data_t *settings = obs_source_get_settings(ctx->source);
		if (settings) {
			if (obs_data_get_double(settings, "cathode_boot_progress") < 0.5)
				action = "cathode_off";
			obs_data_release(settings);
		}
	}
	retro_automation_trigger(ctx->automation, action, 1.0f);
}

static inline void effect_hotkey_glitch_burst(void *data, obs_hotkey_id id, obs_hotkey_t *key, bool pressed)
{
	UNUSED_PARAMETER(id);
	UNUSED_PARAMETER(key);
	struct effect_hotkey_ctx *ctx = data;
	if (pressed && ctx && ctx->automation)
		retro_automation_trigger(ctx->automation, "glitch_burst", 0.5f);
}

static inline void effect_hotkey_vhs_flash(void *data, obs_hotkey_id id, obs_hotkey_t *key, bool pressed)
{
	UNUSED_PARAMETER(id);
	UNUSED_PARAMETER(key);
	struct effect_hotkey_ctx *ctx = data;
	if (pressed && ctx && ctx->automation)
		retro_automation_trigger(ctx->automation, "vhs_osd_flash", 3.0f);
}

static inline void effect_hotkey_codec_keyframe(void *data, obs_hotkey_id id, obs_hotkey_t *key, bool pressed)
{
	UNUSED_PARAMETER(id);
	UNUSED_PARAMETER(key);
	struct effect_hotkey_ctx *ctx = data;
	if (pressed && ctx && ctx->automation)
		retro_automation_trigger(ctx->automation, "codec_force_keyframe", 0.1f);
}

static inline obs_hotkey_pair_id effect_hotkeys_register_ex(obs_source_t *source, struct retro_automation *automation,
							   struct effect_hotkey_ctx **out_ctx)
{
	struct effect_hotkey_ctx *ctx = bzalloc(sizeof(*ctx));
	ctx->source = source;
	ctx->automation = automation;
	ctx->cathode_toggle = obs_hotkey_register_source(source, "retro.cathode_toggle",
							 obs_module_text("Effect.CathodeToggle"),
							 effect_hotkey_cathode_toggle, ctx);
	ctx->glitch_burst = obs_hotkey_register_source(source, "retro.glitch_burst",
						       obs_module_text("Effect.GlitchBurst"),
						       effect_hotkey_glitch_burst, ctx);
	ctx->vhs_osd_flash = obs_hotkey_register_source(source, "retro.vhs_osd_flash",
							obs_module_text("Effect.VhsOsdFlash"),
							effect_hotkey_vhs_flash, ctx);
	ctx->codec_keyframe = obs_hotkey_register_source(source, "retro.codec_keyframe",
							 obs_module_text("Effect.CodecKeyframe"),
							 effect_hotkey_codec_keyframe, ctx);
	if (out_ctx)
		*out_ctx = ctx;
	return obs_hotkey_pair_register_source(
		source, "effect.enable", obs_module_text("Effect.Enable"),
		"effect.disable", obs_module_text("Effect.Disable"),
		effect_enable_pressed, effect_disable_pressed, source, source);
}

static inline obs_hotkey_pair_id effect_hotkeys_register(obs_source_t *source)
{
	return obs_hotkey_pair_register_source(
		source, "effect.enable", obs_module_text("Effect.Enable"),
		"effect.disable", obs_module_text("Effect.Disable"),
		effect_enable_pressed, effect_disable_pressed, source, source);
}

static inline void effect_hotkeys_unregister_ex(obs_hotkey_pair_id pair, struct effect_hotkey_ctx *ctx)
{
	if (pair != OBS_INVALID_HOTKEY_PAIR_ID)
		obs_hotkey_pair_unregister(pair);
	if (ctx) {
		if (ctx->cathode_toggle != OBS_INVALID_HOTKEY_ID)
			obs_hotkey_unregister(ctx->cathode_toggle);
		if (ctx->glitch_burst != OBS_INVALID_HOTKEY_ID)
			obs_hotkey_unregister(ctx->glitch_burst);
		if (ctx->vhs_osd_flash != OBS_INVALID_HOTKEY_ID)
			obs_hotkey_unregister(ctx->vhs_osd_flash);
		if (ctx->codec_keyframe != OBS_INVALID_HOTKEY_ID)
			obs_hotkey_unregister(ctx->codec_keyframe);
		bfree(ctx);
	}
}

static inline void effect_hotkeys_unregister(obs_hotkey_pair_id pair)
{
	if (pair != OBS_INVALID_HOTKEY_PAIR_ID)
		obs_hotkey_pair_unregister(pair);
}
