#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "retro-palette.h"
struct dither_worker;
struct dither_worker_stats {
	uint64_t submitted, completed, consumed, stale, dropped, errors, processing_ns, last_processing_ns;
	unsigned pending, max_pending;
	bool running, ready;
};
/* Nonblocking snapshot; false leaves destination unchanged. */
bool dither_worker_try_stats(struct dither_worker *worker, struct dither_worker_stats *out);
struct dither_worker *dither_worker_create(void);
void dither_worker_destroy(struct dither_worker *worker);
bool dither_worker_idle(struct dither_worker *worker);
bool dither_worker_submit(struct dither_worker *worker, const uint8_t *pixels, int stride, int width, int height,
			  int levels, int method, uint64_t generation);
bool dither_worker_submit_palette(struct dither_worker *worker, const uint8_t *pixels, int stride, int width,
				  int height, int levels, int method, uint64_t generation,
				  const struct retro_palette *palette, enum retro_palette_metric metric,
				  bool serpentine, float diffusion_strength);
bool dither_worker_take(struct dither_worker *worker, uint8_t *pixels, int width, int height, uint64_t generation);

#ifdef __cplusplus
}
#endif
