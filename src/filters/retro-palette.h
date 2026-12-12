#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* 32x32x32 RGB lookup packed as 1024x32 RGBA8 textures. */
#define RETRO_PALETTE_LUT_WIDTH 1024
#define RETRO_PALETTE_LUT_HEIGHT 32
#define RETRO_PALETTE_MAX_COLORS 256
#define RETRO_PALETTE_MAX_FILE_BYTES (256 * 1024)

enum retro_palette_id {
	RETRO_PALETTE_NONE = 0,
	RETRO_PALETTE_DMG = 1,
	RETRO_PALETTE_CGA = 2,
	RETRO_PALETTE_PICO8 = 3,
	RETRO_PALETTE_POCKET = 4,
	RETRO_PALETTE_CGA0 = 5,
	RETRO_PALETTE_EGA = 6,
	RETRO_PALETTE_C64 = 7,
	RETRO_PALETTE_NES = 8,
	RETRO_PALETTE_SWEETIE16 = 9,
	RETRO_PALETTE_CUSTOM = 10,
};

bool retro_palette_colors(int palette, const uint32_t **rgb, size_t *count);
/* nearest RGB + probability of choosing second color in its alpha channel.
 * second texture contains second-nearest palette color. Caller owns buffers. */
bool retro_palette_build_lut(int palette, uint8_t *nearest, uint8_t *second);

enum retro_palette_metric { RETRO_PALETTE_RGB = 0, RETRO_PALETTE_OKLAB = 1 };
struct retro_palette {
	size_t count;
	uint32_t colors[RETRO_PALETTE_MAX_COLORS];
};
bool retro_palette_parse(const char *text, size_t bytes, struct retro_palette *out);
bool retro_palette_load_stream(FILE *file, struct retro_palette *out);
bool retro_palette_load_file(const char *path, struct retro_palette *out);
bool retro_palette_select(int id, struct retro_palette *out);
bool retro_palette_build_custom_lut(const struct retro_palette *palette, enum retro_palette_metric metric,
				    uint8_t *nearest, uint8_t *second);
