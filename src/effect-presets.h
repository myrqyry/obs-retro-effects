#pragma once
#include <obs-module.h>

/* Adds local preset controls; the current effect's own properties define the
 * portable scalar settings and validation bounds. */
void retro_preset_add_properties(obs_properties_t *props, obs_source_t *source, int effect);

/* Control-thread entry point; serialize with ordinary source settings edits. */
bool retro_preset_apply_named(obs_source_t *source, int effect, const char *name, bool builtin);
