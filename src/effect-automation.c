#include "effect-automation.h"
#include "effect-presets.h"
#include "obs-retro-effects.h"
#include "filters/cathode-boot.h"
#include "filters/digital-glitch.h"
#include "filters/vhs.h"
#include "filters/codec.h"
#include "filters/dither.h"
#include "filters/dither-worker.h"
#include "codec/codec-worker.h"
#ifdef ENABLE_VIDEO_CODECS
#include "codec/video-obs.h"
#endif
#include <math.h>
#include <limits.h>
#include <string.h>
#include <util/threading.h>

enum action_kind {
	ACTION_NONE,
	ACTION_CATHODE_ON,
	ACTION_CATHODE_OFF,
	ACTION_GLITCH_BURST,
	ACTION_VHS_FLASH,
	ACTION_CODEC_KEYFRAME,
	ACTION_VHS_TRANSPORT,
};
struct action_spec {
	const char *name;
	int effect;
};
static const struct action_spec actions[] = {
	{"", 0},
	{"cathode_on", RETRO_FILTER_CATHODE_BOOT},
	{"cathode_off", RETRO_FILTER_CATHODE_BOOT},
	{"glitch_burst", RETRO_FILTER_DIGITAL_GLITCH},
	{"vhs_osd_flash", RETRO_FILTER_VHS},
	{"codec_force_keyframe", RETRO_FILTER_CODEC},
	{"vhs_transport", RETRO_FILTER_VHS},
};

/* Atomic single-slot mailbox. The idle token includes the active effect;
 * callbacks cannot replace queued/running work or touch effect objects.
 * The generation in the idle token also rejects a racing call spanning
 * an effect switch (including switching away and immediately back).
 * Duration is in milliseconds, up to 30 s. Only video tick owns runtime fields. */
#define SLOT_SCALE 1000000L
#define SLOT_BUSY 999999L
#define ACTION_SCALE 100000L
#define SLOT_EFFECTS 16L
#define SLOT_EPOCHS 100L

static int slot_effect(long slot)
{
	return (int)(slot / SLOT_SCALE % SLOT_EFFECTS);
}

static long slot_base(long slot)
{
	return slot - slot % SLOT_SCALE;
}
enum worker_kind { WORKER_NONE, WORKER_CODEC, WORKER_DIFFUSION };
struct worker_snapshot {
	long epoch;
	enum worker_kind kind;
	uint32_t frame;
	struct codec_worker_stats codec;
	struct dither_worker_stats diffusion;
};
struct retro_tween_state {
	bool active;
	int effect;
	long base;
	char key[64];
	char easing[24];
	double start_val;
	double target_val;
	float elapsed;
	float duration;
};
struct retro_automation {
	obs_source_t *source;
	volatile long slot;
	volatile long completed, cancelled, rejected;
	volatile long keyframe_supported, confirmed_keyframes;
	volatile long vhs_transport;
	pthread_mutex_t snapshot_lock;
	bool snapshot_lock_ready;
	struct worker_snapshot snapshot;
	enum action_kind running;
	float elapsed, duration, start;
	struct retro_tween_state tween;
};

static void emit_state(struct retro_automation *a, enum action_kind action, const char *state, int effect)
{
	calldata_t event;
	calldata_init(&event);
	calldata_set_string(&event, "action", actions[action].name);
	calldata_set_string(&event, "state", state);
	calldata_set_int(&event, "effect", effect);
	signal_handler_signal(obs_source_get_signal_handler(a->source), "retro_state_changed", &event);
	calldata_free(&event);
}

static bool enqueue_action(struct retro_automation *a, const char *name, double duration)
{
	enum action_kind action = ACTION_NONE;
	if (name) {
		for (size_t i = 1; i < sizeof(actions) / sizeof(*actions); ++i)
			if (!strcmp(name, actions[i].name)) {
				action = (enum action_kind)i;
				break;
			}
	}
	bool ok = false;
	if (action && action != ACTION_VHS_TRANSPORT && isfinite(duration) && duration > 0. && duration <= 30. &&
	    (action != ACTION_CODEC_KEYFRAME || os_atomic_load_long(&a->keyframe_supported))) {
		long idle = os_atomic_load_long(&a->slot);
		long ms = (long)fmax(1., round(duration * 1000.));
		if (slot_effect(idle) == actions[action].effect && idle % SLOT_SCALE == 0)
			ok = os_atomic_compare_swap_long(&a->slot, idle, idle + action * ACTION_SCALE + ms);
	}
	if (!ok)
		os_atomic_inc_long(&a->rejected);
	return ok;
}

bool retro_automation_trigger(struct retro_automation *a, const char *action, float duration)
{
	if (!a)
		return false;
	return enqueue_action(a, action, (double)duration);
}

static void trigger_action(void *data, calldata_t *call)
{
	struct retro_automation *a = data;
	const char *name = NULL;
	double duration = 0.;
	bool ok = calldata_get_string(call, "action", &name) &&
		  calldata_get_float(call, "duration", &duration) && enqueue_action(a, name, duration);
	calldata_set_bool(call, "ok", ok);
}

static void set_transport(void *data, calldata_t *call)
{
	struct retro_automation *a = data;
	long long mode = -1;
	long idle = os_atomic_load_long(&a->slot);
	bool ok = calldata_get_int(call, "transport", &mode) && mode >= VHS_OSD_STOP && mode <= VHS_OSD_REC &&
		  slot_effect(idle) == RETRO_FILTER_VHS && idle % SLOT_SCALE == 0 &&
		  os_atomic_compare_swap_long(&a->slot, idle,
					      idle + ACTION_VHS_TRANSPORT * ACTION_SCALE + (long)mode + 1);
	if (!ok)
		os_atomic_inc_long(&a->rejected);
	calldata_set_bool(call, "ok", ok);
}

static void apply_named_preset(void *data, calldata_t *call)
{
	struct retro_automation *a = data;
	const char *name = NULL;
	bool builtin = false;
	long slot = os_atomic_load_long(&a->slot);
	bool ok = slot_effect(slot) != 0 && slot % SLOT_SCALE == 0 && calldata_get_string(call, "name", &name) &&
		  calldata_get_bool(call, "builtin", &builtin) &&
		  retro_preset_apply_named(a->source, slot_effect(slot), name, builtin);
	if (!ok)
		os_atomic_inc_long(&a->rejected);
	calldata_set_bool(call, "ok", ok);
}

static void publish_worker_snapshot(struct retro_automation *a, retro_effects_filter_data_t *filter)
{
	if (!a->snapshot_lock_ready)
		return;
	struct worker_snapshot next = {0};
	next.epoch = slot_base(os_atomic_load_long(&a->slot));
	next.frame = filter->base->frame;
	if (filter->active_filter == RETRO_FILTER_DITHER) {
		dither_filter_data_t *dither = filter->active_filter_data;
		if (dither->dither_type >= DITHER_TYPE_FLOYD && dither->dither_type <= DITHER_TYPE_SIERRA_LITE &&
		    dither->diffusion_worker) {
			if (!dither_worker_try_stats(dither->diffusion_worker, &next.diffusion))
				return;
			next.kind = WORKER_DIFFUSION;
		}
	}
#ifdef ENABLE_VIDEO_CODECS
	else if (filter->active_filter == RETRO_FILTER_CODEC) {
		codec_filter_data_t *codec = filter->active_filter_data;
		if (codec->codec_type != CODEC_TYPE_RPZA && codec->video) {
			if (!retro_video_obs_try_stats(codec->video, &next.codec))
				return;
			next.kind = WORKER_CODEC;
		}
	}
#endif
	/* The video thread never waits for a caller, and the caller never
	 * receives a pointer to a worker that can be retired or destroyed. */
	if (pthread_mutex_trylock(&a->snapshot_lock) == 0) {
		a->snapshot = next;
		pthread_mutex_unlock(&a->snapshot_lock);
	}
}

static long long json_counter(uint64_t value)
{
	return value > LLONG_MAX ? LLONG_MAX : (long long)value;
}

static void append_worker_snapshot(struct retro_automation *a, obs_data_t *doc, long slot)
{
	if (!a->snapshot_lock_ready)
		return;
	pthread_mutex_lock(&a->snapshot_lock);
	struct worker_snapshot snapshot = a->snapshot;
	pthread_mutex_unlock(&a->snapshot_lock);
	if (snapshot.epoch != slot_base(slot) || snapshot.kind == WORKER_NONE)
		return;
	obs_data_t *worker = obs_data_create();
	obs_data_set_int(worker, "sample_frame", snapshot.frame);
#define COUNTER(stats, field) obs_data_set_int(worker, #field, json_counter((stats).field))
#define STATE(stats, field) obs_data_set_bool(worker, #field, (stats).field)
#define COMMON(stats) do { 	COUNTER(stats, submitted); COUNTER(stats, completed); COUNTER(stats, dropped); COUNTER(stats, errors); 	COUNTER(stats, pending); COUNTER(stats, max_pending); STATE(stats, running); STATE(stats, ready); 	obs_data_set_double(worker, "processing_ms", (double)(stats).processing_ns / 1000000.0); 	obs_data_set_double(worker, "last_processing_ms", (double)(stats).last_processing_ns / 1000000.0); } while (0)
	if (snapshot.kind == WORKER_CODEC) {
		obs_data_set_string(worker, "kind", "codec");
		COMMON(snapshot.codec);
		COUNTER(snapshot.codec, recovered);
		COUNTER(snapshot.codec, encoded_bytes);
		COUNTER(snapshot.codec, encoded_packets);
		COUNTER(snapshot.codec, encoded_keyframes);
		COUNTER(snapshot.codec, forced_keyframes);
		obs_data_set_double(worker, "encoded_bitrate_bps", snapshot.codec.encoded_bitrate);
	} else {
		obs_data_set_string(worker, "kind", "diffusion");
		COMMON(snapshot.diffusion);
		COUNTER(snapshot.diffusion, consumed);
		COUNTER(snapshot.diffusion, stale);
	}
#undef COMMON
#undef STATE
#undef COUNTER
	obs_data_set_obj(doc, "worker", worker);
	obs_data_release(worker);
}

static void get_telemetry(void *data, calldata_t *call)
{
	struct retro_automation *a = data;
	long slot = os_atomic_load_long(&a->slot);
	obs_data_t *doc = obs_data_create();
	obs_data_set_int(doc, "version", 1);
	obs_data_set_int(doc, "effect", slot_effect(slot));
	obs_data_set_bool(doc, "busy", slot % SLOT_SCALE != 0);
	if (slot_effect(slot) == RETRO_FILTER_CODEC) {
		obs_data_set_bool(doc, "codec_keyframe_supported", os_atomic_load_long(&a->keyframe_supported) != 0);
		obs_data_set_int(doc, "codec_confirmed_keyframes", os_atomic_load_long(&a->confirmed_keyframes));
	}
	obs_data_set_int(doc, "completed", os_atomic_load_long(&a->completed));
	obs_data_set_int(doc, "cancelled", os_atomic_load_long(&a->cancelled));
	obs_data_set_int(doc, "rejected", os_atomic_load_long(&a->rejected));
	if (slot_effect(slot) == RETRO_FILTER_VHS)
		obs_data_set_int(doc, "vhs_transport", os_atomic_load_long(&a->vhs_transport));
	append_worker_snapshot(a, doc, slot);
	calldata_set_string(call, "json", obs_data_get_json(doc));
	obs_data_release(doc);
}

static double retro_tween_ease(const char *easing, double t)
{
	if (t <= 0.0)
		return 0.0;
	if (t >= 1.0)
		return 1.0;
	if (easing && strcmp(easing, "ease_in") == 0)
		return t * t;
	if (easing && strcmp(easing, "ease_out") == 0)
		return 1.0 - (1.0 - t) * (1.0 - t);
	if (easing && strcmp(easing, "ease_in_out") == 0)
		return t < 0.5 ? 2.0 * t * t : 1.0 - pow(-2.0 * t + 2.0, 2.0) / 2.0;
	return t;
}

static obs_property_t *find_property_recursive(obs_properties_t *props, const char *key)
{
	if (!props || !key)
		return NULL;
	for (obs_property_t *p = obs_properties_first(props); p; obs_property_next(&p)) {
		if (!strcmp(obs_property_name(p), key))
			return p;
		if (obs_property_get_type(p) == OBS_PROPERTY_GROUP) {
			obs_property_t *found = find_property_recursive(obs_property_group_content(p), key);
			if (found)
				return found;
		}
	}
	return NULL;
}

bool retro_automation_tween_param(struct retro_automation *a, const char *key, float target, float duration,
				  const char *easing)
{
	bool ok = false;
	if (a && key && *key && strlen(key) < sizeof(a->tween.key) && isfinite(target) && isfinite(duration) &&
	    duration > 0.f && duration <= 30.f) {
		long slot = os_atomic_load_long(&a->slot);
		int effect = slot_effect(slot);
		if (effect != 0 && slot % SLOT_SCALE == 0 && a->snapshot_lock_ready) {
			obs_data_t *settings = obs_source_get_settings(a->source);
			obs_properties_t *props = NULL;
			if (settings && (int)obs_data_get_int(settings, "filter_type") == effect)
				props = obs_source_properties(a->source);
			obs_property_t *prop = props ? find_property_recursive(props, key) : NULL;
			bool valid = false;
			if (prop && obs_property_get_type(prop) == OBS_PROPERTY_FLOAT) {
				const double minimum = obs_property_float_min(prop);
				const double maximum = obs_property_float_max(prop);
				valid = target >= minimum && target <= maximum;
			}
			double start_val = valid ? obs_data_get_double(settings, key) : 0.0;
			if (props)
				obs_properties_destroy(props);
			if (settings)
				obs_data_release(settings);
			if (valid && pthread_mutex_trylock(&a->snapshot_lock) == 0) {
				a->tween.active = true;
				a->tween.effect = effect;
				a->tween.base = slot_base(slot);
				snprintf(a->tween.key, sizeof(a->tween.key), "%s", key);
				snprintf(a->tween.easing, sizeof(a->tween.easing), "%s",
					 easing && *easing ? easing : "linear");
				a->tween.start_val = start_val;
				a->tween.target_val = target;
				a->tween.elapsed = 0.0f;
				a->tween.duration = duration;
				ok = true;
				pthread_mutex_unlock(&a->snapshot_lock);
			}
		}
	}
	if (!ok)
		os_atomic_inc_long(&a->rejected);
	return ok;
}

static void tween_param_proc(void *data, calldata_t *call)
{
	struct retro_automation *a = data;
	const char *key = NULL;
	const char *easing = NULL;
	double target = 0.0;
	double duration = 0.0;
	bool ok = false;
	if (calldata_get_string(call, "key", &key) && calldata_get_float(call, "target", &target) &&
	    calldata_get_float(call, "duration", &duration)) {
		if (!calldata_get_string(call, "easing", &easing))
			easing = NULL;
		ok = retro_automation_tween_param(a, key, (float)target, (float)duration, easing);
	} else {
		os_atomic_inc_long(&a->rejected);
	}
	calldata_set_bool(call, "ok", ok);
}

struct retro_automation *retro_automation_create(retro_effects_filter_data_t *filter)
{
	struct retro_automation *a = bzalloc(sizeof(*a));
	a->source = filter->base->context;
	a->snapshot_lock_ready = pthread_mutex_init(&a->snapshot_lock, NULL) == 0;
	proc_handler_t *ph = obs_source_get_proc_handler(a->source);
	signal_handler_t *sh = obs_source_get_signal_handler(a->source);
	signal_handler_add(sh, "void retro_state_changed(string action, string state, int effect)");
	proc_handler_add(ph, "void retro_trigger_action(in string action, in float duration, out bool ok)",
			 trigger_action, a);
	proc_handler_add(ph, "void retro_get_telemetry(out string json)", get_telemetry, a);
	proc_handler_add(ph, "void retro_set_vhs_transport(in int transport, out bool ok)", set_transport, a);
	proc_handler_add(ph, "void retro_apply_preset(in string name, in bool builtin, out bool ok)",
			 apply_named_preset, a);
	proc_handler_add(ph, "void retro_tween_param(in string key, in float target, in float duration, in string easing, out bool ok)",
			 tween_param_proc, a);
	return a;
}

void retro_automation_destroy(struct retro_automation *a)
{
	if (a && a->snapshot_lock_ready)
		pthread_mutex_destroy(&a->snapshot_lock);
	bfree(a);
}

void retro_automation_effect_changed(retro_effects_filter_data_t *filter)
{
	struct retro_automation *a = filter->automation;
	if (!a)
		return;
	int effect = filter->active_filter;
	if (effect < 1 || effect >= SLOT_EFFECTS)
		effect = 0;
	bool supported = effect == RETRO_FILTER_CODEC && filter->active_filter_data &&
			 codec_can_force_keyframe(((codec_filter_data_t *)filter->active_filter_data)->codec_type);
	os_atomic_store_long(&a->keyframe_supported, supported);
	if (effect == RETRO_FILTER_VHS && filter->active_filter_data)
		os_atomic_store_long(&a->vhs_transport,
				     ((vhs_filter_data_t *)filter->active_filter_data)->osd.transport);
	long previous = os_atomic_load_long(&a->slot);
	if (slot_effect(previous) == effect)
		return;
	long epoch = (previous / SLOT_SCALE / SLOT_EFFECTS + 1) % SLOT_EPOCHS;
	previous = os_atomic_exchange_long(&a->slot, (epoch * SLOT_EFFECTS + effect) * SLOT_SCALE);
	long pending = previous % SLOT_SCALE;
	if (pending) {
		enum action_kind cancelled = a->running;
		if (pending != SLOT_BUSY)
			cancelled = (enum action_kind)(pending / ACTION_SCALE);
		a->running = ACTION_NONE;
		os_atomic_inc_long(&a->cancelled);
		emit_state(a, cancelled, "cancelled", slot_effect(previous));
	}
}

static void finish(struct retro_automation *a, int effect)
{
	enum action_kind action = a->running;
	a->running = ACTION_NONE;
	os_atomic_inc_long(&a->completed);
	os_atomic_store_long(&a->slot, slot_base(os_atomic_load_long(&a->slot)));
	emit_state(a, action, "completed", effect);
}

void retro_automation_tick(retro_effects_filter_data_t *filter, float seconds)
{
	struct retro_automation *a = filter->automation;
	if (!a || !filter->active_filter_data || !isfinite(seconds) || seconds < 0.f)
		return;
	int effect = filter->active_filter;
	bool run_tween = false;
	struct retro_tween_state tw = {0};
	long current_slot = os_atomic_load_long(&a->slot);
	if (a->snapshot_lock_ready && pthread_mutex_trylock(&a->snapshot_lock) == 0) {
		if (a->tween.active && (a->tween.effect != effect || a->tween.base != slot_base(current_slot)))
			a->tween.active = false;
		if (a->tween.active) {
			a->tween.elapsed += seconds;
			tw = a->tween;
			if (a->tween.elapsed >= a->tween.duration)
				a->tween.active = false;
			run_tween = true;
		}
		pthread_mutex_unlock(&a->snapshot_lock);
	}
	if (run_tween) {
		double t = tw.duration > 0.f ? (double)(tw.elapsed / tw.duration) : 1.0;
		double val = tw.start_val + (tw.target_val - tw.start_val) * retro_tween_ease(tw.easing, t);
		obs_data_t *settings = obs_source_get_settings(a->source);
		if (settings) {
			obs_data_set_double(settings, tw.key, val);
			obs_source_update(a->source, settings);
			obs_data_release(settings);
		}
	}
	publish_worker_snapshot(a, filter);
	if (effect == RETRO_FILTER_CODEC) {
		uint64_t count = codec_confirmed_keyframes(filter->active_filter_data);
		os_atomic_store_long(&a->confirmed_keyframes, count > LONG_MAX ? LONG_MAX : (long)count);
	}
	long slot = os_atomic_load_long(&a->slot);
	long idle = slot_base(slot);
	if (slot_effect(slot) != effect || slot == idle)
		return;
	if (!a->running) {
		if (slot % SLOT_SCALE == SLOT_BUSY || !os_atomic_compare_swap_long(&a->slot, slot, idle + SLOT_BUSY))
			return;
		a->running = (enum action_kind)((slot % SLOT_SCALE) / ACTION_SCALE);
		a->duration = (float)(slot % ACTION_SCALE) / 1000.f;
		a->elapsed = 0.f;
		switch (a->running) {
		case ACTION_CATHODE_ON:
		case ACTION_CATHODE_OFF:
			a->start = ((cathode_boot_filter_data_t *)filter->active_filter_data)->progress;
			break;
		case ACTION_GLITCH_BURST: {
			digital_glitch_filter_data_t *glitch = filter->active_filter_data;
			glitch->automation_burst = true;
			glitch->grid_next_update = 0.f;
			glitch->rgb_drift_next_update = 0.f;
			break;
		}
		case ACTION_VHS_FLASH: {
			vhs_filter_data_t *vhs = filter->active_filter_data;
			vhs->automation_flash = true;
			vhs->osd_dirty = true;
			break;
		}
		case ACTION_VHS_TRANSPORT: {
			vhs_filter_data_t *vhs = filter->active_filter_data;
			int mode = (int)(slot % ACTION_SCALE) - 1;
			vhs->osd.transport = mode;
			vhs->osd_last_status_change = vhs->local_time;
			vhs->osd_dirty = true;
			os_atomic_store_long(&a->vhs_transport, mode);
			emit_state(a, a->running, "started", effect);
			finish(a, effect);
			return;
		}
		case ACTION_CODEC_KEYFRAME: {
			codec_filter_data_t *codec = filter->active_filter_data;
			if (!codec_can_force_keyframe(codec->codec_type)) {
				a->running = ACTION_NONE;
				os_atomic_inc_long(&a->cancelled);
				os_atomic_store_long(&a->slot, idle);
				emit_state(a, ACTION_CODEC_KEYFRAME, "cancelled", effect);
				return;
			}
			codec->automation_keyframe = true;
			emit_state(a, a->running, "started", effect);
			finish(a, effect);
			return;
		}
		default:
			break;
		}
		emit_state(a, a->running, "started", effect);
		/* The first frame starts at t=0. */
		return;
	}
	a->elapsed = fminf(a->duration, a->elapsed + seconds);
	if (a->running == ACTION_CATHODE_ON || a->running == ACTION_CATHODE_OFF) {
		float target = a->running == ACTION_CATHODE_OFF ? 1.f : 0.f;
		((cathode_boot_filter_data_t *)filter->active_filter_data)->progress =
			a->start + (target - a->start) * (a->elapsed / a->duration);
	}
	if (a->elapsed >= a->duration) {
		if (a->running == ACTION_GLITCH_BURST)
			((digital_glitch_filter_data_t *)filter->active_filter_data)->automation_burst = false;
		if (a->running == ACTION_VHS_FLASH) {
			vhs_filter_data_t *vhs = filter->active_filter_data;
			vhs->automation_flash = false;
			vhs->osd_dirty = true;
		}
		finish(a, effect);
	}
}
