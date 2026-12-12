// Bounded codec worker adapted from framerot's asynchronous codec pipeline.
// GPL-2.0; see LICENSE. Standard C++17 threading for native host portability.
#include "codec-worker.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

struct codec_worker {
    retro_video_options options;
    size_t row;
    std::vector<uint8_t> pending, active, result, scratch;
    std::mutex lock;
    std::condition_variable wake;
    std::thread thread;
    bool stop = false, queued = false, ready = false, running = false;
    std::atomic<bool> fault{false}, retiring{false}, finished{false};
    std::atomic<uint64_t> dropped{0}, forced_keyframes{0};
    std::atomic<bool> force_next{false};
    struct codec_worker_stats stats{};
    explicit codec_worker(const retro_video_options &o)
        : options(o), row(size_t(o.width)*4),
          pending(row*size_t(o.height)), active(pending.size()),
          result(pending.size()), scratch(pending.size()) {}
};

static void run_worker(codec_worker *w)
{
    using clock=std::chrono::steady_clock;
    retro_video *codec=nullptr;
    auto retry=clock::time_point::min();
    bool recovering=false;
    std::unique_lock<std::mutex> guard(w->lock);
    while (!w->stop && !w->retiring.load()) {
	    w->wake.wait(guard, [&] { return w->stop || w->retiring.load() || w->queued; });
	    if (w->stop || w->retiring.load())
		    break;
	    w->pending.swap(w->active);
	    w->queued = false;
	    w->running = true;
	    guard.unlock();
	    const auto start = clock::now();
	    uint64_t bytes = 0, packets = 0, keyframes = 0;
	    bool attempted = codec || clock::now() >= retry;
	    bool restarted = false;
	    int rc = 0;
	    if (attempted) {
		    if (!codec) {
			    codec = retro_video_create(&w->options);
			    restarted = codec && recovering;
		    }
		    uint64_t before = retro_video_forced_keyframes(codec);
		    const auto before_bytes = retro_video_encoded_bytes(codec);
		    const auto before_packets = retro_video_encoded_packets(codec);
		    const auto before_keys = retro_video_encoded_keyframes(codec);
		    if (codec && w->force_next.exchange(false) && !retro_video_request_keyframe(codec))
			    w->force_next.store(true);
		    rc = codec ? retro_video_process(codec, w->active.data(), int(w->row), w->scratch.data(),
						     int(w->row))
			       : -1;
		    if (codec) {
			    w->forced_keyframes.fetch_add(retro_video_forced_keyframes(codec) - before);
			    bytes = retro_video_encoded_bytes(codec) - before_bytes;
			    packets = retro_video_encoded_packets(codec) - before_packets;
			    keyframes = retro_video_encoded_keyframes(codec) - before_keys;
		    }
		    if (rc < 0) {
			    retro_video_destroy(codec);
			    codec = nullptr;
			    retry = clock::now() + std::chrono::milliseconds(250);
			    recovering = true;
		    }
	    }
	    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - start).count();
	    guard.lock();
	    w->running = false;
	    if (attempted) {
		    w->stats.processing_ns += elapsed;
		    w->stats.last_processing_ns = elapsed;
		    w->stats.encoded_bytes += bytes;
		    w->stats.encoded_packets += packets;
		    w->stats.encoded_keyframes += keyframes;
	    }
	    if (w->stop || w->retiring.load())
		    break;
	    if (!attempted) {
		    ++w->dropped;
		    continue;
	    }
	    if (rc < 0) {
		    ++w->stats.errors;
		    w->ready = false;
		    w->fault.store(true);
	    } else {
		    ++w->stats.completed;
		    if (restarted) {
			    ++w->stats.recovered;
			    recovering = false;
		    }
		    if (rc == 1) {
			    w->result.swap(w->scratch);
			    w->ready = true;
			    w->fault.store(false);
		    }
	    }
    }
    guard.unlock();
    retro_video_destroy(codec);
    w->finished.store(true);
}
codec_worker *codec_worker_create(const retro_video_options *o)
{
    if(!o||!retro_video_supported_size(o->codec,o->width,o->height))return nullptr;
    try{
        auto w=std::make_unique<codec_worker>(*o);
        w->thread=std::thread(run_worker,w.get());
        return w.release();
    }catch(...){return nullptr;}
}
void codec_worker_destroy(codec_worker *w)
{
    if(!w)return;
    {std::lock_guard<std::mutex> guard(w->lock);w->stop=true;}
    w->wake.notify_one();w->thread.join();delete w;
}
bool codec_worker_try_stop(codec_worker *w)
{
	if (!w)
		return true;
	w->retiring.store(true);
	if (w->finished.load())
		return true;
	// Pair the wake with the wait mutex; never wait to acquire it on render.
	std::unique_lock<std::mutex> guard(w->lock, std::try_to_lock);
	if (guard.owns_lock()) {
		w->stop = true;
		w->queued = false;
		w->ready = false;
		guard.unlock();
		w->wake.notify_one();
	}
	return false;
}
bool codec_worker_request_keyframe(codec_worker *w)
{
	if (!w || w->retiring.load() || !retro_video_supports_forced_keyframe(w->options.codec))
		return false;
	bool expected = false;
	return w->force_next.compare_exchange_strong(expected, true);
}

uint64_t codec_worker_forced_keyframes(codec_worker *w)
{
	return w ? w->forced_keyframes.load() : 0;
}

bool codec_worker_submit(codec_worker *w,const uint8_t *pixels,int stride)
{
	if (!w || !pixels || w->retiring.load() || stride < int(w->row))
		return false;
	std::unique_lock<std::mutex> guard(w->lock, std::try_to_lock);
	if (!guard.owns_lock()) {
		++w->dropped;
		return false;
	}
	if (w->retiring.load() || w->stop)
		return false;
	if (w->queued)
		++w->dropped;
	for (int y = 0; y < w->options.height; y++)
		std::memcpy(w->pending.data() + size_t(y) * w->row, pixels + size_t(y) * size_t(stride), w->row);
	w->queued = true;
	++w->stats.submitted;
	w->stats.max_pending = 1;
	guard.unlock();
	w->wake.notify_one();
	return true;
}
bool codec_worker_take(codec_worker *w,uint8_t *pixels)
{
	if (!w || !pixels || w->retiring.load())
		return false;
	std::unique_lock<std::mutex> guard(w->lock, std::try_to_lock);
	if (!guard.owns_lock() || !w->ready || w->retiring.load() || w->stop)
		return false;
	std::memcpy(pixels, w->result.data(), w->result.size());
	w->ready = false;
	return true;
}
bool codec_worker_faulted(codec_worker *w){return !w||w->fault.load();}
static struct codec_worker_stats snapshot_stats(codec_worker *w)
{
	auto s = w->stats;
	s.dropped = w->dropped.load();
	s.forced_keyframes = w->forced_keyframes.load();
	s.pending = w->queued ? 1 : 0;
	s.running = w->running;
	s.ready = w->ready;
	s.encoded_bitrate =
		s.encoded_packets ? 8.0 * double(s.encoded_bytes) * w->options.fps / double(s.encoded_packets) : 0.0;
	return s;
}

bool codec_worker_try_stats(codec_worker *w, struct codec_worker_stats *out)
{
	if (!w || !out)
		return false;
	std::unique_lock<std::mutex> guard(w->lock, std::try_to_lock);
	if (!guard.owns_lock())
		return false;
	*out = snapshot_stats(w);
	return true;
}

struct codec_worker_stats codec_worker_stats(codec_worker *w)
{
	if (!w)
		return {};
	std::lock_guard<std::mutex> guard(w->lock);
	return snapshot_stats(w);
}
