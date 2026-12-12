#include "retro-palette.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t dmg[] = {0x0f380f, 0x306230, 0x8bac0f, 0x9bbc0f};
/* CGA palette 1, high intensity. */
static const uint32_t cga[] = {0x000000, 0x55ffff, 0xff55ff, 0xffffff};
static const uint32_t pico8[] = {0x000000, 0x1d2b53, 0x7e2553, 0x008751, 0xab5236, 0x5f574f, 0xc2c3c7, 0xfff1e8,
				 0xff004d, 0xffa300, 0xffec27, 0x00e436, 0x29adff, 0x83769c, 0xff77a8, 0xffccaa};

/* Representative display palettes, not calibrated hardware colorimetry. */
static const uint32_t pocket[] = {0x181818, 0x606060, 0xa8a8a8, 0xe8e8e8};
static const uint32_t cga0[] = {0x000000, 0x55ff55, 0xff5555, 0xffff55};
static const uint32_t ega[] = {0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
			       0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff};
static const uint32_t c64[] = {0x000000, 0xffffff, 0x68372b, 0x70a4b2, 0x6f3d86, 0x588d43, 0x352879, 0xb8c76f,
			       0x6f4f25, 0x433900, 0x9a6759, 0x444444, 0x6c6c6c, 0x9ad284, 0x6c5eb5, 0x959595};
static const uint32_t nes[] = {0x666666, 0x002a88, 0x1412a7, 0x3b00a4, 0x5c007e, 0x6e0040, 0x6c0600, 0x561d00,
			       0x333500, 0x0b4800, 0x005200, 0x004f08, 0x00404d, 0x000000, 0xadadad, 0x155fd9,
			       0x4240ff, 0x7527fe, 0xa01acc, 0xb71e7b, 0xb53120, 0x994e00, 0x6b6d00, 0x388700,
			       0x0c9300, 0x008f32, 0x007c8d, 0xfffeff, 0x64b0ff, 0x9290ff, 0xc676ff, 0xf36aff,
			       0xfe6ecc, 0xfe8170, 0xea9e22, 0xbcbe00, 0x88d800, 0x5ce430, 0x45e082, 0x48cdde,
			       0x4f4f4f, 0xc0dfff, 0xd3d2ff, 0xe8c8ff, 0xfbc2ff, 0xfec4ea, 0xfeccc5, 0xf7d8a5,
			       0xe4e594, 0xcfef96, 0xbdf4ab, 0xb3f3cc, 0xb5ebf2, 0xb8b8b8};
static const uint32_t sweetie16[] = {0x1a1c2c, 0x5d275d, 0xb13e53, 0xef7d57, 0xffcd75, 0xa7f070, 0x38b764, 0x257179,
				     0x29366f, 0x3b5dc9, 0x41a6f6, 0x73eff7, 0xf4f4f4, 0x94b0c2, 0x566c86, 0x333c57};

bool retro_palette_colors(int palette, const uint32_t **rgb, size_t *count)
{
	if (!rgb || !count)
		return false;
	switch (palette) {
	case RETRO_PALETTE_DMG:
		*rgb = dmg;
		*count = sizeof(dmg) / sizeof(dmg[0]);
		return true;
	case RETRO_PALETTE_CGA:
		*rgb = cga;
		*count = sizeof(cga) / sizeof(cga[0]);
		return true;
	case RETRO_PALETTE_PICO8:
		*rgb = pico8;
		*count = sizeof(pico8) / sizeof(pico8[0]);
		return true;
	case RETRO_PALETTE_POCKET:
		*rgb = pocket;
		*count = sizeof(pocket) / sizeof(pocket[0]);
		return true;
	case RETRO_PALETTE_CGA0:
		*rgb = cga0;
		*count = sizeof(cga0) / sizeof(cga0[0]);
		return true;
	case RETRO_PALETTE_EGA:
		*rgb = ega;
		*count = sizeof(ega) / sizeof(ega[0]);
		return true;
	case RETRO_PALETTE_C64:
		*rgb = c64;
		*count = sizeof(c64) / sizeof(c64[0]);
		return true;
	case RETRO_PALETTE_NES:
		*rgb = nes;
		*count = sizeof(nes) / sizeof(nes[0]);
		return true;
	case RETRO_PALETTE_SWEETIE16:
		*rgb = sweetie16;
		*count = sizeof(sweetie16) / sizeof(sweetie16[0]);
		return true;
	default:
		*rgb = NULL;
		*count = 0;
		return false;
	}
}

bool retro_palette_select(int id, struct retro_palette *out)
{
	if (!out)
		return false;
	const uint32_t *colors;
	size_t count;
	out->count = 0;
	if (!retro_palette_colors(id, &colors, &count))
		return false;
	memcpy(out->colors, colors, count * sizeof(*colors));
	out->count = count;
	return true;
}

static int hex_digit(unsigned char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static bool decimal(const char **p, unsigned max, unsigned *value)
{
	while (isspace((unsigned char)**p))
		++*p;
	if (!isdigit((unsigned char)**p))
		return false;
	unsigned n = 0;
	while (isdigit((unsigned char)**p)) {
		unsigned d = (unsigned)(*(*p)++ - '0');
		if (n > max / 10 || (n == max / 10 && d > max % 10))
			return false;
		n = n * 10 + d;
	}
	if (**p && !isspace((unsigned char)**p))
		return false;
	*value = n;
	return true;
}

bool retro_palette_parse(const char *text, size_t bytes, struct retro_palette *out)
{
	if (!out)
		return false;
	out->count = 0;
	if (!text || !bytes || bytes > RETRO_PALETTE_MAX_FILE_BYTES || memchr(text, 0, bytes))
		return false;
	char *copy = malloc(bytes + 1);
	if (!copy)
		return false;
	memcpy(copy, text, bytes);
	copy[bytes] = 0;
	struct retro_palette parsed = {0};
	char *line = copy;
	if (bytes >= 3 && (unsigned char)line[0] == 0xef && (unsigned char)line[1] == 0xbb &&
	    (unsigned char)line[2] == 0xbf)
		line += 3;
	enum { HEX, GPL, JASC } format = HEX;
	unsigned jasc_count = 0, rows = 0, header = 0;
	bool first = true, ok = true;
	while (line && ok) {
		char *next = strchr(line, '\n');
		if (next)
			*next++ = 0;
		while (isspace((unsigned char)*line))
			++line;
		size_t len = strlen(line);
		while (len && isspace((unsigned char)line[len - 1]))
			line[--len] = 0;
		if (!len) {
			line = next;
			continue;
		}
		if (first) {
			first = false;
			if (!strcmp(line, "GIMP Palette")) {
				format = GPL;
				line = next;
				continue;
			}
			if (!strcmp(line, "JASC-PAL")) {
				format = JASC;
				line = next;
				continue;
			}
		}
		if (format == GPL && (*line == '#' || !strncmp(line, "Name:", 5) || !strncmp(line, "Columns:", 8))) {
			line = next;
			continue;
		}
		if (format == JASC && header < 2) {
			const char *p = line;
			ok = header == 0 ? !strcmp(line, "0100")
					 : decimal(&p, 256, &jasc_count) && !*p && jasc_count >= 2;
			++header;
			line = next;
			continue;
		}
		uint32_t rgb = 0;
		if (format == HEX) {
			if (*line == '#') {
				++line;
				--len;
			}
			if (len != 6) {
				ok = false;
				break;
			}
			for (size_t i = 0; i < 6; ++i) {
				int d = hex_digit((unsigned char)line[i]);
				if (d < 0) {
					ok = false;
					break;
				}
				rgb = (rgb << 4) | (uint32_t)d;
			}
		} else {
			const char *p = line;
			unsigned r, g, b;
			ok = decimal(&p, 255, &r) && decimal(&p, 255, &g) && decimal(&p, 255, &b);
			if (!ok)
				break;
			while (isspace((unsigned char)*p))
				++p;
			if (format == JASC && *p) {
				ok = false;
				break;
			}
			rgb = (r << 16) | (g << 8) | b;
		}
		if (!ok || ++rows > RETRO_PALETTE_MAX_COLORS) {
			ok = false;
			break;
		}
		bool duplicate = false;
		for (size_t i = 0; i < parsed.count; ++i)
			duplicate |= parsed.colors[i] == rgb;
		if (!duplicate)
			parsed.colors[parsed.count++] = rgb;
		line = next;
	}
	ok = ok && parsed.count >= 2 && (format != JASC || (header == 2 && rows == jasc_count));
	if (ok)
		*out = parsed;
	free(copy);
	return ok;
}

bool retro_palette_load_stream(FILE *file, struct retro_palette *out)
{
	if (!out)
		return false;
	out->count = 0;
	if (!file)
		return false;
	char *buf = malloc(RETRO_PALETTE_MAX_FILE_BYTES + 1);
	if (!buf)
		return false;
	size_t n = fread(buf, 1, RETRO_PALETTE_MAX_FILE_BYTES + 1, file);
	bool ok = !ferror(file) && retro_palette_parse(buf, n, out);
	free(buf);
	return ok;
}

bool retro_palette_load_file(const char *path, struct retro_palette *out)
{
	FILE *file = path ? fopen(path, "rb") : NULL;
	bool ok = retro_palette_load_stream(file, out);
	if (file)
		fclose(file);
	return ok;
}

static void oklab(const float linear[256], const int rgb[3], float out[3])
{
	float r = linear[rgb[0]], g = linear[rgb[1]], b = linear[rgb[2]];
	float l = cbrtf(.4122214708f * r + .5363325363f * g + .0514459929f * b);
	float m = cbrtf(.2119034982f * r + .6806995451f * g + .1073969566f * b);
	float s = cbrtf(.0883024619f * r + .2817188376f * g + .6299787005f * b);
	out[0] = .2104542553f * l + .7936177850f * m - .0040720468f * s;
	out[1] = 1.9779984951f * l - 2.4285922050f * m + .4505937099f * s;
	out[2] = .0259040371f * l + .7827717662f * m - .8086757660f * s;
}

bool retro_palette_build_custom_lut(const struct retro_palette *palette, enum retro_palette_metric metric,
				    uint8_t *nearest, uint8_t *second)
{
	if (!palette || !nearest || !second || palette->count < 2 || palette->count > RETRO_PALETTE_MAX_COLORS)
		return false;
	int rgb[RETRO_PALETTE_MAX_COLORS][3];
	float coords[RETRO_PALETTE_MAX_COLORS][3], linear[256];
	for (int i = 0; i < 256; ++i) {
		float v = i / 255.f;
		linear[i] = v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f);
	}
	for (size_t i = 0; i < palette->count; ++i) {
		uint32_t c = palette->colors[i];
		rgb[i][0] = (c >> 16) & 255;
		rgb[i][1] = (c >> 8) & 255;
		rgb[i][2] = c & 255;
		if (metric == RETRO_PALETTE_OKLAB)
			oklab(linear, rgb[i], coords[i]);
		else
			for (int k = 0; k < 3; ++k)
				coords[i][k] = (float)rgb[i][k];
	}
	for (int g = 0; g < 32; ++g)
		for (int b = 0; b < 32; ++b)
			for (int r = 0; r < 32; ++r) {
				int pixel[3] = {r * 255 / 31, g * 255 / 31, b * 255 / 31};
				float p[3];
				if (metric == RETRO_PALETTE_OKLAB)
					oklab(linear, pixel, p);
				else
					for (int k = 0; k < 3; ++k)
						p[k] = (float)pixel[k];
				int first = -1, alt = -1;
				float d1 = INFINITY, d2 = INFINITY;
				for (size_t i = 0; i < palette->count; ++i) {
					float x = p[0] - coords[i][0], y = p[1] - coords[i][1], z = p[2] - coords[i][2];
					float d = x * x + y * y + z * z;
					if (d < d1) {
						alt = first;
						d2 = d1;
						first = (int)i;
						d1 = d;
					} else if (d < d2) {
						alt = (int)i;
						d2 = d;
					}
				}
				float num = 0.f, den = 0.f;
				for (int k = 0; k < 3; ++k) {
					float delta = coords[alt][k] - coords[first][k];
					num += (p[k] - coords[first][k]) * delta;
					den += delta * delta;
				}
				float mix = den > 0.f ? fminf(1.f, fmaxf(0.f, num / den)) : 0.f;
				size_t at = ((size_t)g * RETRO_PALETTE_LUT_WIDTH + (size_t)b * 32 + r) * 4;
				for (int k = 0; k < 3; ++k) {
					nearest[at + k] = (uint8_t)rgb[first][k];
					second[at + k] = (uint8_t)rgb[alt][k];
				}
				nearest[at + 3] = (uint8_t)(mix * 255.f + .5f);
				second[at + 3] = 255;
			}
	return true;
}

bool retro_palette_build_lut(int id, uint8_t *nearest, uint8_t *second)
{
	struct retro_palette p;
	return retro_palette_select(id, &p) && retro_palette_build_custom_lut(&p, RETRO_PALETTE_RGB, nearest, second);
}
