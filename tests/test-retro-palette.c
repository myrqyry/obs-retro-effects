#include "../src/filters/retro-palette.h"
#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); return 1; } } while (0)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const size_t BYTES = (size_t)RETRO_PALETTE_LUT_WIDTH * RETRO_PALETTE_LUT_HEIGHT * 4;

static const uint8_t *lookup(const uint8_t *texture, int r, int g, int b)
{
	int rx = (r * 31 + 127) / 255;
	int gy = (g * 31 + 127) / 255;
	int bz = (b * 31 + 127) / 255;
	return texture + ((size_t)gy * RETRO_PALETTE_LUT_WIDTH + (size_t)bz * 32 + rx) * 4;
}

static int is_color(const uint8_t *p, unsigned int hex)
{
	return p[0] == (hex >> 16 & 255) && p[1] == (hex >> 8 & 255) && p[2] == (hex & 255);
}

int main(void)
{
	const uint32_t *colors = NULL;
	size_t count = 0;
	CHECK(retro_palette_colors(RETRO_PALETTE_DMG, &colors, &count) && count == 4);
	CHECK(colors[0] == 0x0f380f && colors[3] == 0x9bbc0f);
	CHECK(retro_palette_colors(RETRO_PALETTE_CGA, &colors, &count) && count == 4);
	CHECK(colors[0] == 0x000000 && colors[1] == 0x55ffff);
	CHECK(retro_palette_colors(RETRO_PALETTE_PICO8, &colors, &count) && count == 16);
	CHECK(colors[8] == 0xff004d);
	CHECK(!retro_palette_colors(RETRO_PALETTE_NONE, &colors, &count));
	CHECK(!retro_palette_colors(99, &colors, &count));
	uint8_t *near = malloc(BYTES), *second = malloc(BYTES);
	CHECK(near && second);
	CHECK(!retro_palette_build_lut(99, near, second));
	CHECK(!retro_palette_build_lut(RETRO_PALETTE_DMG, NULL, second));

	CHECK(retro_palette_build_lut(RETRO_PALETTE_CGA, near, second));
	// Exact palette endpoints stay unaltered, and must never dither away.
	const uint8_t *black = lookup(near, 0, 0, 0);
	CHECK(is_color(black, 0x000000) && black[3] == 0);
	const uint8_t *white = lookup(near, 255, 255, 255);
	CHECK(is_color(white, 0xffffff) && white[3] == 0);
	// LUT stores two *actual* palette colors: never an RGB intermediate.
	const uint8_t *middle = lookup(near, 128, 140, 155);
	const uint8_t *alternate = lookup(second, 128, 140, 155);
	CHECK(middle[3] <= 255);
	CHECK(is_color(middle, 0x000000) || is_color(middle, 0x55ffff) || is_color(middle, 0xff55ff) ||
	      is_color(middle, 0xffffff));
	CHECK(is_color(alternate, 0x000000) || is_color(alternate, 0x55ffff) || is_color(alternate, 0xff55ff) ||
	      is_color(alternate, 0xffffff));
	CHECK(memcmp(middle, alternate, 3) != 0);

	CHECK(retro_palette_build_lut(RETRO_PALETTE_DMG, near, second));
	CHECK(is_color(lookup(near, 0, 0, 0), 0x0f380f));
	const uint8_t *dmg = lookup(near, 150, 190, 25);
	CHECK(is_color(dmg, 0x8bac0f) || is_color(dmg, 0x9bbc0f) || is_color(dmg, 0x306230) || is_color(dmg, 0x0f380f));
	CHECK(retro_palette_build_lut(RETRO_PALETTE_PICO8, near, second));
	const uint8_t *red = lookup(near, 255, 0, 80);
	CHECK(is_color(red, 0xff004d));
	// Custom parser accepts HEX, GPL and JASC, rejects malformed/oversized data.
	struct retro_palette custom = {0};
	const char *hex = "#112233\nAABBCC\n112233\n";
	CHECK(retro_palette_parse(hex, strlen(hex), &custom) && custom.count == 2);
	CHECK(custom.colors[0] == 0x112233 && custom.colors[1] == 0xaabbcc);
	const char *gpl = "GIMP Palette\nName: Test\nColumns: 2\n# comment\n17 34 51 color\n170 187 204 color\n";
	CHECK(retro_palette_parse(gpl, strlen(gpl), &custom) && custom.count == 2);
	const char *pal = "JASC-PAL\n0100\n2\n17 34 51\n170 187 204\n";
	CHECK(retro_palette_parse(pal, strlen(pal), &custom) && custom.count == 2);
	CHECK(!retro_palette_parse("JASC-PAL\n0100\n2\n0 0 0\n", strlen("JASC-PAL\n0100\n2\n0 0 0\n"), &custom));
	CHECK(!retro_palette_parse("123456\nabcdefg\n", 15, &custom));
	CHECK(!retro_palette_parse("000000\n000000\n", 14, &custom));
	CHECK(!retro_palette_parse(hex, RETRO_PALETTE_MAX_FILE_BYTES + 1, &custom));
	custom.count = 256;
	for (size_t i = 0; i < 256; ++i)
		custom.colors[i] = (uint32_t)i * 0x010101;
	CHECK(retro_palette_build_custom_lut(&custom, RETRO_PALETTE_OKLAB, near, second));
	CHECK(is_color(lookup(near, 0, 0, 0), 0) && is_color(lookup(near, 255, 255, 255), 0xffffff));
	CHECK(lookup(near, 0, 0, 0)[3] == 0);
	custom.count = 2;
	custom.colors[0] = 0x000000;
	custom.colors[1] = 0xffffff;
	CHECK(retro_palette_build_custom_lut(&custom, RETRO_PALETTE_OKLAB, near, second));
	CHECK(is_color(lookup(near, 115, 115, 115), 0xffffff));
	CHECK(retro_palette_build_custom_lut(&custom, RETRO_PALETTE_RGB, near, second));
	CHECK(is_color(lookup(near, 115, 115, 115), 0x000000));
	for (int id = RETRO_PALETTE_POCKET; id <= RETRO_PALETTE_SWEETIE16; ++id) {
		CHECK(retro_palette_select(id, &custom));
		CHECK(custom.count >= 4 && custom.count <= 64);
		CHECK(retro_palette_build_custom_lut(&custom, RETRO_PALETTE_OKLAB, near, second));
	}
	// Bound rows, including repeated colors, before writing the fixed array.
	char oversized[257 * 7 + 1];
	for (int i = 0; i < 257; ++i)
		snprintf(oversized + i * 7, 8, "%06x\n", i);
	CHECK(!retro_palette_parse(oversized, sizeof(oversized) - 1, &custom) && custom.count == 0);
	free(near);
	free(second);
	puts("RETRO_PALETTE_LUT_OK");
	return 0;
}
