#pragma once
#include <obs-module.h>

/* Adds local preset controls; the current effect's own properties define the
 * portable scalar settings and validation bounds. */
void retro_preset_add_properties(obs_properties_t *props, obs_source_t *source, int effect);
