#include "dither-worker.h"
extern "C" {
#include "dither-diffusion.h"
}
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

namespace {
constexpr int max_axis = 1024;
enum class State { idle, queued, running, ready };
} // namespace

struct dither_worker {
	std::mutex mutex;
	std::condition_variable wake;
	std::thread thread;
	State state = State::idle;
	struct dither_worker_stats stats {};
	std::atomic<uint64_t> dropped{0};
	bool stop = false, succeeded = false;
	int width = 0, height = 0, levels = 1, method = 1;
	bool serpentine = false;
	float diffusion_strength = 1.0f;
	uint64_t generation = 0;
	uint8_t input[max_axis * max_axis * 4];
	uint8_t output[max_axis * max_axis * 4];
	float scratch[max_axis * 9];
	struct retro_palette palette {
	}, cached_palette{};
	enum retro_palette_metric metric = RETRO_PALETTE_RGB, cached_metric = RETRO_PALETTE_RGB;
	static constexpr size_t lut_bytes = RETRO_PALETTE_LUT_WIDTH * RETRO_PALETTE_LUT_HEIGHT * 4;
	uint8_t lut[lut_bytes], alternate[lut_bytes];

	bool process_palette()
	{
		if (cached_palette.count != palette.count || cached_metric != metric ||
		    memcmp(cached_palette.colors, palette.colors, palette.count * sizeof(uint32_t))) {
			if (!retro_palette_build_custom_lut(&palette, metric, lut, alternate))
				return false;
			cached_palette = palette;
			cached_metric = metric;
		}
		return retro_dither_diffuse_palette_ex(input, width, height, width * 4, output, width * 4,
						       static_cast<retro_dither_diffusion_method>(method), lut, scratch,
						       max_axis * 9, serpentine, diffusion_strength);
	}

	void run()
	{
		std::unique_lock<std::mutex> lock(mutex);
		for (;;) {
			wake.wait(lock, [&] { return stop || state == State::queued; });
			if (stop)
				return;
			state = State::running;
			lock.unlock();
			const auto start = std::chrono::steady_clock::now();
			bool ok;
			if (palette.count)
				ok = process_palette();
			else {
#ifdef RETRO_RUST_DITHER_KERNEL
				ok = retro_dither_diffuse(input, width, height, width * 4, output, width * 4, levels,
							  static_cast<retro_dither_diffusion_method>(method));
#else
				ok = retro_dither_diffuse_with_scratch_ex(
					input, width, height, width * 4, output, width * 4, levels,
					static_cast<retro_dither_diffusion_method>(method), scratch, max_axis * 9,
					serpentine, diffusion_strength);
#endif
			}
			const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
						     std::chrono::steady_clock::now() - start)
						     .count();
			lock.lock();
			stats.last_processing_ns = elapsed;
			stats.processing_ns += elapsed;
			if (ok)
				++stats.completed;
			else
				++stats.errors;
			succeeded = ok;
			state = State::ready;
		}
	}
};

dither_worker *dither_worker_create(void)
{
	dither_worker *worker = nullptr;
	try {
		worker = new dither_worker;
		worker->thread = std::thread([worker] { worker->run(); });
		return worker;
	} catch (...) {
		delete worker;
		return nullptr;
	}
}

void dither_worker_destroy(dither_worker *worker)
{
	if (!worker)
		return;
	{
		std::lock_guard<std::mutex> lock(worker->mutex);
		worker->stop = true;
	}
	worker->wake.notify_one();
	worker->thread.join();
	delete worker;
}

bool dither_worker_idle(dither_worker *worker)
{
	if (!worker)
		return false;
	std::unique_lock<std::mutex> lock(worker->mutex, std::try_to_lock);
	return lock.owns_lock() && worker->state == State::idle;
}

bool dither_worker_submit(dither_worker *worker, const uint8_t *pixels, int stride, int width, int height, int levels,
			  int method, uint64_t generation)
{
	return dither_worker_submit_palette(worker, pixels, stride, width, height, levels, method, generation, nullptr,
					    RETRO_PALETTE_RGB, false, 1.0f);
}

bool dither_worker_submit_palette(dither_worker *worker, const uint8_t *pixels, int stride, int width, int height,
				  int levels, int method, uint64_t generation, const struct retro_palette *palette,
				  enum retro_palette_metric metric, bool serpentine, float diffusion_strength)
{
	if (!worker || !pixels || width < 1 || height < 1 || width > max_axis || height > max_axis ||
	    stride < width * 4 || levels < 1 || levels > 255 || method < 1 || method > 3 ||
	    (palette && (palette->count < 2 || palette->count > RETRO_PALETTE_MAX_COLORS)))
		return false;
	std::unique_lock<std::mutex> lock(worker->mutex, std::try_to_lock);
	if (!lock.owns_lock() || worker->state != State::idle) {
		++worker->dropped;
		return false;
	}
	for (int y = 0; y < height; ++y)
		memcpy(worker->input + (size_t)y * width * 4, pixels + (size_t)y * stride, (size_t)width * 4);
	worker->width = width;
	worker->height = height;
	worker->levels = levels;
	worker->method = method;
	worker->generation = generation;
	worker->palette = palette ? *palette : retro_palette{};
	worker->metric = metric;
	worker->serpentine = serpentine;
	worker->diffusion_strength = diffusion_strength;
	worker->serpentine = serpentine;
	worker->diffusion_strength = diffusion_strength;
	worker->state = State::queued;
	++worker->stats.submitted;
	worker->stats.max_pending = 1;
	lock.unlock();
	worker->wake.notify_one();
	return true;
}

bool dither_worker_take(dither_worker *worker, uint8_t *pixels, int width, int height, uint64_t generation)
{
	if (!worker || !pixels)
		return false;
	std::unique_lock<std::mutex> lock(worker->mutex, std::try_to_lock);
	if (!lock.owns_lock() || worker->state != State::ready)
		return false;
	const bool ok = worker->succeeded && worker->width == width && worker->height == height &&
			worker->generation == generation;
	if (ok) {
		memcpy(pixels, worker->output, (size_t)width * height * 4);
		++worker->stats.consumed;
	} else if (worker->succeeded) {
		++worker->stats.stale;
	}
	worker->state = State::idle;
	return ok;
}

bool dither_worker_try_stats(dither_worker *worker, struct dither_worker_stats *out)
{
	if (!worker || !out)
		return false;
	std::unique_lock<std::mutex> lock(worker->mutex, std::try_to_lock);
	if (!lock.owns_lock())
		return false;
	auto snapshot = worker->stats;
	snapshot.dropped = worker->dropped.load();
	snapshot.pending = worker->state == State::queued ? 1 : 0;
	snapshot.running = worker->state == State::running;
	snapshot.ready = worker->state == State::ready;
	*out = snapshot;
	return true;
}
