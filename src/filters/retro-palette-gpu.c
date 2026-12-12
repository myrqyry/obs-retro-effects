#include "retro-palette-gpu.h"
#include "retro-palette.h"
#include <stdlib.h>
#include <string.h>
#include <util/platform.h>

void retro_palette_gpu_destroy(struct retro_palette_gpu *gpu)
{
	if (!gpu)
		return;
	if (gpu->primary)
		gs_texture_destroy(gpu->primary);
	if (gpu->alternate)
		gs_texture_destroy(gpu->alternate);
	gpu->primary = NULL;
	gpu->alternate = NULL;
	gpu->cached.count = 0;
}

bool retro_palette_gpu_ensure(struct retro_palette_gpu *gpu, const struct retro_palette *palette,
			      enum retro_palette_metric metric)
{
	if (!gpu || !palette || palette->count < 2 || palette->count > RETRO_PALETTE_MAX_COLORS)
		return false;
	if (gpu->cached.count == palette->count && gpu->metric == metric && gpu->primary && gpu->alternate &&
	    !memcmp(gpu->cached.colors, palette->colors, palette->count * sizeof(uint32_t)))
		return true;

	const size_t bytes = (size_t)RETRO_PALETTE_LUT_WIDTH * RETRO_PALETTE_LUT_HEIGHT * 4;
	uint8_t *pixels = malloc(bytes * 2);
	if (!pixels)
		return false;
	if (!retro_palette_build_custom_lut(palette, metric, pixels, pixels + bytes)) {
		free(pixels);
		return false;
	}

	const uint8_t *primary_pixels[] = {pixels};
	const uint8_t *alternate_pixels[] = {pixels + bytes};
	gs_texture_t *primary =
		gs_texture_create(RETRO_PALETTE_LUT_WIDTH, RETRO_PALETTE_LUT_HEIGHT, GS_RGBA, 1, primary_pixels, 0);
	gs_texture_t *alternate =
		gs_texture_create(RETRO_PALETTE_LUT_WIDTH, RETRO_PALETTE_LUT_HEIGHT, GS_RGBA, 1, alternate_pixels, 0);
	free(pixels);
	if (!primary || !alternate) {
		if (primary)
			gs_texture_destroy(primary);
		if (alternate)
			gs_texture_destroy(alternate);
		return false;
	}

	retro_palette_gpu_destroy(gpu);
	gpu->primary = primary;
	gpu->alternate = alternate;
	gpu->cached = *palette;
	gpu->metric = metric;
	return true;
}

void retro_palette_read_settings(struct retro_palette *out, int id, const char *path)
{
	if (id != RETRO_PALETTE_CUSTOM) {
		retro_palette_select(id, out);
		return;
	}
	FILE *f = path && *path ? os_fopen(path, "rb") : NULL;
	retro_palette_load_stream(f, out);
	if (f)
		fclose(f);
}
void retro_palette_add_options(obs_property_t *list)
{
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.DMG"), RETRO_PALETTE_DMG);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.CGA"), RETRO_PALETTE_CGA);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.PICO8"), RETRO_PALETTE_PICO8);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.Pocket"), RETRO_PALETTE_POCKET);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.CGA0"), RETRO_PALETTE_CGA0);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.EGA"), RETRO_PALETTE_EGA);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.C64"), RETRO_PALETTE_C64);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.NES"), RETRO_PALETTE_NES);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.Sweetie16"), RETRO_PALETTE_SWEETIE16);
	obs_property_list_add_int(list, obs_module_text("RetroEffects.Palette.Custom"), RETRO_PALETTE_CUSTOM);
}
