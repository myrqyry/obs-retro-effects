#pragma once
#include <stdbool.h>

struct retro_effects_filter_data;
struct retro_automation;
struct retro_automation *retro_automation_create(struct retro_effects_filter_data *filter);
void retro_automation_destroy(struct retro_automation *automation);
void retro_automation_effect_changed(struct retro_effects_filter_data *filter);
void retro_automation_tick(struct retro_effects_filter_data *filter, float seconds);
bool retro_automation_trigger(struct retro_automation *automation, const char *action, float duration);
bool retro_automation_tween_param(struct retro_automation *automation, const char *key, float target, float duration, const char *easing);
