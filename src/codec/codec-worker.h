#pragma once
#include "video-roundtrip.h"
#ifdef __cplusplus
extern "C" {
#endif
struct codec_worker;
struct codec_worker_stats {
	uint64_t submitted, completed, dropped, errors, recovered, forced_keyframes;
	uint64_t encoded_bytes, encoded_packets, encoded_keyframes, processing_ns, last_processing_ns;
	double encoded_bitrate;
	unsigned max_pending, pending;
	bool running, ready;
};
struct codec_worker *codec_worker_create(const struct retro_video_options *);
void codec_worker_destroy(struct codec_worker *);
/* Request retirement and poll without waiting. True means backend cleanup
 * is complete; the caller may then destroy the worker. */
bool codec_worker_try_stop(struct codec_worker *);
/* Coalesced next-input request; actual confirmed packets are counted separately. */
bool codec_worker_request_keyframe(struct codec_worker *);
uint64_t codec_worker_forced_keyframes(struct codec_worker *);
bool codec_worker_submit(struct codec_worker *, const uint8_t *, int stride);
bool codec_worker_take(struct codec_worker *, uint8_t *);
bool codec_worker_faulted(struct codec_worker *);
/* Nonblocking snapshot; false leaves destination unchanged. */
bool codec_worker_try_stats(struct codec_worker *, struct codec_worker_stats *);
struct codec_worker_stats codec_worker_stats(struct codec_worker *);
#ifdef __cplusplus
}
#endif
