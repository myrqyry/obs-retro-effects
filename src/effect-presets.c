#include "effect-presets.h"
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <util/bmem.h>
#include <util/platform.h>

#define PRESET_MAX_BYTES (64 * 1024)
#define PRESET_VERSION 1
#define PRESET_FORMAT "obs-retro-effects"

struct preset_context {
	obs_source_t *source;
	int effect;
};

/* Only effect parameters, not filter identity, filenames or source bindings.
 * Hidden controls are included so changing a technique does not lose values. */
static bool portable_property(obs_property_t *p)
{
	if (!p || !strcmp(obs_property_name(p), "filter_type"))
		return false;
	switch (obs_property_get_type(p)) {
	case OBS_PROPERTY_BOOL:
	case OBS_PROPERTY_INT:
	case OBS_PROPERTY_FLOAT:
	case OBS_PROPERTY_COLOR:
	case OBS_PROPERTY_COLOR_ALPHA:
		return true;
	case OBS_PROPERTY_LIST:
		return obs_property_list_format(p) == OBS_COMBO_FORMAT_INT;
	case OBS_PROPERTY_GROUP:
		return obs_property_group_type(p) == OBS_GROUP_CHECKABLE;
	default:
		return false;
	}
}

static bool copy_value(obs_property_t *p, obs_data_item_t *item, obs_data_t *dest)
{
	if (!portable_property(p) || !item)
		return false;
	const char *key = obs_property_name(p);
	enum obs_property_type type = obs_property_get_type(p);
	enum obs_data_type stored = obs_data_item_gettype(item);
	if (type == OBS_PROPERTY_BOOL || type == OBS_PROPERTY_GROUP) {
		if (stored != OBS_DATA_BOOLEAN)
			return false;
		obs_data_set_bool(dest, key, obs_data_item_get_bool(item));
		return true;
	}
	if (stored != OBS_DATA_NUMBER)
		return false;
	double value = obs_data_item_get_double(item);
	if (!isfinite(value))
		return false;
	if (type == OBS_PROPERTY_FLOAT) {
		if (value < obs_property_float_min(p) || value > obs_property_float_max(p))
			return false;
		obs_data_set_double(dest, key, value);
		return true;
	}
	if (obs_data_item_numtype(item) != OBS_DATA_NUM_INT)
		return false;
	long long integer = obs_data_item_get_int(item);
	if (type == OBS_PROPERTY_INT && (integer < obs_property_int_min(p) || integer > obs_property_int_max(p)))
		return false;
	if ((type == OBS_PROPERTY_COLOR || type == OBS_PROPERTY_COLOR_ALPHA) && (integer < 0 || integer > UINT32_MAX))
		return false;
	if (type == OBS_PROPERTY_LIST) {
		bool found = false;
		for (size_t i = 0; i < obs_property_list_item_count(p); ++i) {
			if (obs_property_list_item_int(p, i) == integer) {
				found = true;
				break;
			}
		}
		if (!found)
			return false;
	}
	obs_data_set_int(dest, key, integer);
	return true;
}

static bool collect_values(obs_properties_t *props, obs_data_t *settings, obs_data_t *dest)
{
	for (obs_property_t *p = obs_properties_first(props); p; obs_property_next(&p)) {
		if (portable_property(p)) {
			obs_data_item_t *item = obs_data_item_byname(settings, obs_property_name(p));
			/* Some legacy effects have implicit zero-valued settings. Use
			 * only values actually defined by the current source. */
			if (item) {
				bool ok = copy_value(p, item, dest);
				obs_data_item_release(&item);
				if (!ok)
					return false;
			}
		}
		if (obs_property_get_type(p) == OBS_PROPERTY_GROUP &&
		    !collect_values(obs_property_group_content(p), settings, dest))
			return false;
	}
	return true;
}

static bool integer_equals(obs_data_t *data, const char *key, long long value)
{
	obs_data_item_t *item = obs_data_item_byname(data, key);
	bool ok = item && obs_data_item_gettype(item) == OBS_DATA_NUMBER &&
		  obs_data_item_numtype(item) == OBS_DATA_NUM_INT && obs_data_item_get_int(item) == value;
	if (item)
		obs_data_item_release(&item);
	return ok;
}

static obs_data_t *read_preset(const char *path)
{
	if (!path || !*path)
		return NULL;
	FILE *file = os_fopen(path, "rb");
	if (!file)
		return NULL;
	char *buffer = bmalloc(PRESET_MAX_BYTES + 1);
	size_t length = fread(buffer, 1, PRESET_MAX_BYTES + 1, file);
	bool valid = !ferror(file) && length > 0 && length <= PRESET_MAX_BYTES && !memchr(buffer, 0, length);
	fclose(file);
	obs_data_t *result = NULL;
	if (valid) {
		buffer[length] = 0;
		result = obs_data_create_from_json(buffer);
	}
	bfree(buffer);
	return result;
}

static obs_data_t *snapshot_preset(obs_properties_t *props, obs_data_t *settings)
{
	obs_data_t *root = obs_data_create(), *values = obs_data_create();
	bool ok = collect_values(props, settings, values);
	if (ok) {
		obs_data_set_string(root, "format", PRESET_FORMAT);
		obs_data_set_int(root, "version", PRESET_VERSION);
		obs_data_set_int(root, "effect", obs_data_get_int(settings, "filter_type"));
		obs_data_set_obj(root, "settings", values);
	}
	obs_data_release(values);
	if (!ok) {
		obs_data_release(root);
		return NULL;
	}
	return root;
}

static bool save_preset_doc(obs_data_t *root, const char *path)
{
	if (!root || !path || !*path)
		return false;
	const char *json = obs_data_get_json_pretty(root);
	return json && strlen(json) <= PRESET_MAX_BYTES &&
	       obs_data_save_json_pretty_safe(root, path, "retro-tmp", NULL);
}

static bool export_preset(obs_properties_t *props, obs_data_t *settings, const char *path)
{
	obs_data_t *root = snapshot_preset(props, settings);
	bool ok = save_preset_doc(root, path);
	obs_data_release(root);
	return ok;
}

static bool apply_preset(obs_properties_t *props, obs_data_t *settings, obs_data_t *root, obs_source_t *source)
{
	if (!root)
		return false;
	obs_data_t *values = obs_data_get_obj(root, "settings");
	obs_data_t *validated = obs_data_create();
	bool ok = values && !strcmp(obs_data_get_string(root, "format"), PRESET_FORMAT) &&
		  integer_equals(root, "version", PRESET_VERSION) &&
		  integer_equals(root, "effect", obs_data_get_int(settings, "filter_type"));
	size_t count = 0;
	if (ok) {
		for (obs_data_item_t *item = obs_data_first(values); item; obs_data_item_next(&item)) {
			if (!copy_value(obs_properties_get(props, obs_data_item_get_name(item)), item, validated)) {
				ok = false;
				obs_data_item_release(&item);
				break;
			}
			++count;
		}
	}
	ok = ok && count > 0;
	if (ok)
		obs_source_update(source, validated);
	obs_data_release(validated);
	obs_data_release(values);
	return ok;
}

static obs_data_array_t *builtin_presets(void)
{
	char *path = obs_module_file("presets/retro-presets.json");
	obs_data_t *root = read_preset(path);
	bfree(path);
	obs_data_array_t *entries = root ? obs_data_get_array(root, "presets") : NULL;
	obs_data_release(root);
	return entries;
}

static bool apply_builtin(obs_properties_t *props, obs_data_t *settings, obs_source_t *source)
{
	const char *name = obs_data_get_string(settings, "retro_preset_builtin");
	obs_data_array_t *entries = builtin_presets();
	bool ok = false;
	for (size_t i = 0; entries && i < obs_data_array_count(entries); ++i) {
		obs_data_t *entry = obs_data_array_item(entries, i);
		if (entry && !strcmp(name, obs_data_get_string(entry, "name")) &&
		    integer_equals(entry, "effect", obs_data_get_int(settings, "filter_type"))) {
			ok = apply_preset(props, settings, entry, source);
			obs_data_release(entry);
			break;
		}
		obs_data_release(entry);
	}
	obs_data_array_release(entries);
	return ok;
}

static bool import_preset(obs_properties_t *props, obs_data_t *settings, const char *path, obs_source_t *source)
{
	obs_data_t *root = read_preset(path);
	bool ok = apply_preset(props, settings, root, source);
	obs_data_release(root);
	return ok;
}

/* A single library file in the OBS module config directory, never written by the render thread.
 * Reject duplicate names and corrupt/unsupported documents rather than clobbering
 * existing user entries. Built-ins have a separate, read-only data source. */
static obs_data_array_t *read_user_library(const char *path)
{
	if (!path || !*path)
		return NULL;
	if (!os_file_exists(path))
		return obs_data_array_create();
	obs_data_t *root = read_preset(path);
	obs_data_array_t *entries = root && !strcmp(obs_data_get_string(root, "format"), PRESET_FORMAT) &&
						    integer_equals(root, "version", PRESET_VERSION)
					    ? obs_data_get_array(root, "presets")
					    : NULL;
	obs_data_release(root);
	return entries;
}

static bool write_user_library(const char *path, obs_data_array_t *entries)
{
	char *dir = obs_module_config_path("");
	bool ok = dir && os_mkdirs(dir) >= 0;
	bfree(dir);
	if (!ok)
		return false;
	obs_data_t *root = obs_data_create();
	obs_data_set_string(root, "format", PRESET_FORMAT);
	obs_data_set_int(root, "version", PRESET_VERSION);
	obs_data_set_array(root, "presets", entries);
	ok = save_preset_doc(root, path);
	obs_data_release(root);
	return ok;
}

static size_t user_index(obs_data_array_t *entries, const char *name, int effect)
{
	if (!name || !*name)
		return SIZE_MAX;
	for (size_t i = 0; i < obs_data_array_count(entries); ++i) {
		obs_data_t *entry = obs_data_array_item(entries, i);
		bool match = entry && integer_equals(entry, "effect", effect) &&
			     !strcmp(obs_data_get_string(entry, "name"), name);
		obs_data_release(entry);
		if (match)
			return i;
	}
	return SIZE_MAX;
}

bool retro_preset_apply_named(obs_source_t *source, int effect, const char *name, bool builtin)
{
	if (!source || !name || !*name || strlen(name) > 128)
		return false;
	obs_data_array_t *entries;
	if (builtin) {
		entries = builtin_presets();
	} else {
		char *path = obs_module_config_path("presets.json");
		entries = read_user_library(path);
		bfree(path);
	}
	if (!entries)
		return false;
	size_t index = user_index(entries, name, effect);
	bool ok = false;
	if (index != SIZE_MAX) {
		obs_data_t *entry = obs_data_array_item(entries, index);
		obs_data_t *settings = obs_source_get_settings(source);
		obs_properties_t *props = NULL;
		if (obs_data_get_int(settings, "filter_type") == effect)
			props = obs_source_properties(source);
		if (props) {
			obs_property_t *group = obs_properties_get(props, "retro_preset_group");
			struct preset_context *context =
				group ? obs_properties_get_param(obs_property_group_content(group)) : NULL;
			if (context && context->effect == effect && obs_data_get_int(settings, "filter_type") == effect)
				ok = apply_preset(props, settings, entry, source);
			obs_properties_destroy(props);
		}
		obs_data_release(settings);
		obs_data_release(entry);
	}
	obs_data_array_release(entries);
	return ok;
}

static void refresh_user_list(obs_properties_t *props, int effect, obs_data_array_t *entries)
{
	obs_property_t *list = obs_properties_get(props, "retro_preset_user");
	if (!list)
		return;
	obs_property_list_clear(list);
	obs_property_list_add_string(list, obs_module_text("RetroEffects.Preset.Choose"), "");
	for (size_t i = 0; entries && i < obs_data_array_count(entries); ++i) {
		obs_data_t *entry = obs_data_array_item(entries, i);
		if (entry && integer_equals(entry, "effect", effect)) {
			const char *name = obs_data_get_string(entry, "name");
			if (*name)
				obs_property_list_add_string(list, name, name);
		}
		obs_data_release(entry);
	}
}

static bool user_action(obs_properties_t *props, obs_data_t *settings, obs_source_t *source, const char *action)
{
	char *path = obs_module_config_path("presets.json");
	obs_data_array_t *entries = read_user_library(path);
	int effect = (int)obs_data_get_int(settings, "filter_type");
	bool ok = false;
	if (!entries)
		goto done;
	if (!strcmp(action, "retro_preset_save_user")) {
		const char *name = obs_data_get_string(settings, "retro_preset_name");
		if (*name && strlen(name) <= 128 && obs_data_array_count(entries) < 128 &&
		    user_index(entries, name, effect) == SIZE_MAX) {
			obs_data_t *entry = snapshot_preset(props, settings);
			if (entry) {
				obs_data_set_string(entry, "name", name);
				obs_data_array_push_back(entries, entry);
				ok = write_user_library(path, entries);
				obs_data_release(entry);
			}
		}
	} else {
		size_t index = user_index(entries, obs_data_get_string(settings, "retro_preset_user"), effect);
		if (index != SIZE_MAX) {
			if (!strcmp(action, "retro_preset_delete_user")) {
				obs_data_array_erase(entries, index);
				ok = write_user_library(path, entries);
			} else {
				obs_data_t *entry = obs_data_array_item(entries, index);
				ok = apply_preset(props, settings, entry, source);
				obs_data_release(entry);
			}
		}
	}
	if (ok)
		refresh_user_list(props, effect, entries);
done:
	obs_data_array_release(entries);
	bfree(path);
	return ok;
}

static bool preset_button(obs_properties_t *props, obs_property_t *button, void *data)
{
	struct preset_context *context = data;
	obs_source_t *source = context ? context->source : NULL;
	if (!source)
		return false;
	obs_data_t *settings = obs_source_get_settings(source);
	const char *action = obs_property_name(button);
	bool exporting = !strcmp(action, "retro_preset_export");
	bool user = !strcmp(action, "retro_preset_save_user") || !strcmp(action, "retro_preset_load_user") ||
		    !strcmp(action, "retro_preset_delete_user");
	bool ok = false;
	if (obs_data_get_int(settings, "filter_type") != context->effect) {
		/* Property layout is stale during a deferred effect switch. */
	} else if (exporting)
		ok = export_preset(props, settings, obs_data_get_string(settings, "retro_preset_export_path"));
	else if (user)
		ok = user_action(props, settings, source, action);
	else if (!strcmp(action, "retro_preset_load_builtin"))
		ok = apply_builtin(props, settings, source);
	else
		ok = import_preset(props, settings, obs_data_get_string(settings, "retro_preset_import_path"), source);
	obs_data_release(settings);
	const char *label = ok ? (exporting ? "RetroEffects.Preset.Exported" : "RetroEffects.Preset.Imported")
			       : (exporting ? "RetroEffects.Preset.ExportFailed" : "RetroEffects.Preset.ImportFailed");
	if (user) {
		if (!ok)
			label = "RetroEffects.Preset.LibraryFailed";
		else if (!strcmp(action, "retro_preset_save_user"))
			label = "RetroEffects.Preset.Saved";
		else if (!strcmp(action, "retro_preset_delete_user"))
			label = "RetroEffects.Preset.Deleted";
	}
	const char *message = obs_module_text(label);
	obs_property_t *status = obs_properties_get(props, "retro_preset_status");
	if (status) {
		obs_property_set_description(status, message);
		obs_property_text_set_info_type(status, ok ? OBS_TEXT_INFO_NORMAL : OBS_TEXT_INFO_WARNING);
	}
	blog(ok ? LOG_INFO : LOG_WARNING, "[obs-retro-effects] %s", message);
	return true;
}

void retro_preset_add_properties(obs_properties_t *props, obs_source_t *source, int effect)
{
	obs_properties_t *group = obs_properties_create();
	struct preset_context *context = bzalloc(sizeof(*context));
	context->source = source;
	context->effect = effect;
	obs_properties_set_param(group, context, bfree);
	obs_property_t *builtin = obs_properties_add_list(group, "retro_preset_builtin",
							  obs_module_text("RetroEffects.Preset.Builtin"),
							  OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(builtin, obs_module_text("RetroEffects.Preset.Choose"), "");
	obs_data_t *settings = obs_source_get_settings(source);
	obs_data_array_t *entries = builtin_presets();
	for (size_t i = 0; entries && i < obs_data_array_count(entries); ++i) {
		obs_data_t *entry = obs_data_array_item(entries, i);
		if (entry && integer_equals(entry, "effect", obs_data_get_int(settings, "filter_type"))) {
			const char *name = obs_data_get_string(entry, "name");
			obs_property_list_add_string(builtin, name, name);
		}
		obs_data_release(entry);
	}
	obs_data_array_release(entries);
	obs_data_release(settings);
	obs_property_t *load = obs_properties_add_button2(group, "retro_preset_load_builtin",
							  obs_module_text("RetroEffects.Preset.LoadBuiltin"),
							  preset_button, context);
	obs_property_set_enabled(load, obs_property_list_item_count(builtin) > 1);
	obs_properties_add_list(group, "retro_preset_user", obs_module_text("RetroEffects.Preset.User"),
				OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	char *library_path = obs_module_config_path("presets.json");
	entries = read_user_library(library_path);
	bfree(library_path);
	refresh_user_list(group, effect, entries);
	obs_data_array_release(entries);
	obs_properties_add_button2(group, "retro_preset_load_user", obs_module_text("RetroEffects.Preset.LoadUser"),
				   preset_button, context);
	obs_properties_add_button2(group, "retro_preset_delete_user", obs_module_text("RetroEffects.Preset.DeleteUser"),
				   preset_button, context);
	obs_properties_add_text(group, "retro_preset_name", obs_module_text("RetroEffects.Preset.Name"),
				OBS_TEXT_DEFAULT);
	obs_properties_add_button2(group, "retro_preset_save_user", obs_module_text("RetroEffects.Preset.SaveUser"),
				   preset_button, context);
	const char *pattern = "JSON (*.json)";
	obs_properties_add_path(group, "retro_preset_import_path", obs_module_text("RetroEffects.Preset.ImportPath"),
				OBS_PATH_FILE, pattern, NULL);
	obs_properties_add_button2(group, "retro_preset_import", obs_module_text("RetroEffects.Preset.Import"),
				   preset_button, context);
	obs_properties_add_path(group, "retro_preset_export_path", obs_module_text("RetroEffects.Preset.ExportPath"),
				OBS_PATH_FILE_SAVE, pattern, NULL);
	obs_properties_add_button2(group, "retro_preset_export", obs_module_text("RetroEffects.Preset.Export"),
				   preset_button, context);
	obs_property_t *status = obs_properties_add_text(group, "retro_preset_status",
							 obs_module_text("RetroEffects.Preset.Help"), OBS_TEXT_INFO);
	obs_property_text_set_info_word_wrap(status, true);
	obs_properties_add_group(props, "retro_preset_group", obs_module_text("RetroEffects.Preset"), OBS_GROUP_NORMAL,
				 group);
}
