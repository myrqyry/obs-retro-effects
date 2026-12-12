#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct dither_worker;
struct dither_worker *dither_worker_create(void);
void dither_worker_destroy(struct dither_worker *worker);
bool dither_worker_idle(struct dither_worker *worker);
bool dither_worker_submit(struct dither_worker *worker, const uint8_t *pixels, int stride, int width, int height,
			  int levels, int method, uint64_t generation);
bool dither_worker_take(struct dither_worker *worker, uint8_t *pixels, int width, int height, uint64_t generation);

#ifdef __cplusplus
}
#endif
