#include "../src/filters/dither-worker.h"
extern "C" {
#include "../src/filters/dither-diffusion.h"
#include "../src/filters/retro-palette.h"
}
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

int main()
{
	const int w = 79, h = 37, stride = w * 4 + 16;
	std::vector<uint8_t> source(stride * h, 0);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			auto *p = source.data() + y * stride + x * 4;
			p[0] = (x * 13 + y * 7) % 256;
			p[1] = (x * 17 + y * 11) % 256;
			p[2] = (x * 23 + y * 3) % 256;
			p[3] = (x % 9) ? 255 : 0;
		}
	std::vector<uint8_t> expected(w * h * 4), output(expected.size());
	auto *worker = dither_worker_create();
	if (!worker)
		return 1;
	bool ok = !dither_worker_submit(worker, source.data(), stride, 1025, h, 1, 1, 1);
	auto submit = [&](int levels, int method, uint64_t generation) {
		for (int i = 0; i < 1000; ++i) {
			if (dither_worker_submit(worker, source.data(), stride, w, h, levels, method, generation))
				return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	};
	auto take = [&](uint64_t generation) {
		for (int i = 0; i < 1000; ++i) {
			if (dither_worker_take(worker, output.data(), w, h, generation))
				return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	};
	for (int mode = 1; mode <= 3; ++mode) {
		ok &= retro_dither_diffuse(source.data(), w, h, stride, expected.data(), w * 4, 3,
					   static_cast<retro_dither_diffusion_method>(mode));
		ok &= submit(3, mode, mode);
		// The worker owns the input even if the staging memory is immediately reused.
		const auto original = source;
		std::fill(source.begin(), source.end(), 255);
		// A second submission cannot enqueue or overwrite the owned frame.
		ok &= !dither_worker_submit(worker, source.data(), stride, w, h, 1, mode, mode);
		ok &= take(mode) && output == expected;
		source = original;
	}
	// Palette jobs own the settings snapshot and use real RGB-vector diffusion.
	struct retro_palette palette = {};
	palette.count = 2;
	palette.colors[0] = 0x112233;
	palette.colors[1] = 0xaabbcc;
	for (int mode = 1; mode <= 3; ++mode) {
		bool accepted = false;
		for (int i = 0; i < 1000 && !accepted; ++i) {
			accepted = dither_worker_submit_palette(worker, source.data(), stride, w, h, 3, mode, 50 + mode,
								&palette, RETRO_PALETTE_OKLAB, false, 1.0f);
			if (!accepted)
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		ok &= accepted;
		palette.colors[0] = 0;
		ok &= take(50 + mode);
		palette.colors[0] = 0x112233;
		int first = 0, second = 0;
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) {
				const auto *p = output.data() + (y * w + x) * 4;
				const auto *in = source.data() + y * stride + x * 4;
				if (!in[3]) {
					ok &= std::equal(p, p + 4, in);
					continue;
				}
				unsigned rgb = (p[0] << 16) | (p[1] << 8) | p[2];
				first += rgb == 0x112233;
				second += rgb == 0xaabbcc;
				ok &= (rgb == 0x112233 || rgb == 0xaabbcc) && p[3] == in[3];
			}
		ok &= first > 0 && second > 0;
	}
	// Two equal midtones should diverge when the first pixel's error is
	// propagated. Plain nearest-color posterization would leave both black.
	struct retro_palette bw {};
	bw.count = 2;
	bw.colors[1] = 0xffffff;
	constexpr size_t bytes = RETRO_PALETTE_LUT_WIDTH * RETRO_PALETTE_LUT_HEIGHT * 4;
	std::vector<uint8_t> lut(bytes), alternate(bytes);
	ok &= retro_palette_build_custom_lut(&bw, RETRO_PALETTE_RGB, lut.data(), alternate.data());
	const uint8_t pair[] = {120, 120, 120, 255, 120, 120, 120, 255};
	uint8_t quantized[8] = {};
	float scratch[18];
	for (int mode = 1; mode <= 3; ++mode) {
		ok &= retro_dither_diffuse_palette(pair, 2, 1, 8, quantized, 8,
						   static_cast<retro_dither_diffusion_method>(mode), lut.data(),
						   scratch, 18);
		ok &= quantized[0] == 0 && quantized[1] == 0 && quantized[2] == 0 && quantized[4] == 255 &&
		      quantized[5] == 255 && quantized[6] == 255 && quantized[3] == 255 && quantized[7] == 255;
	}
	ok &= submit(1, 1, 100);
	const auto last_output = output;
	for (int i = 0; i < 1000 && !dither_worker_idle(worker); ++i) {
		ok &= !dither_worker_take(worker, output.data(), w, h, 101);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	ok &= dither_worker_idle(worker) && output == last_output;
	ok &= submit(2, 2, 101);
	ok &= take(101);
	struct dither_worker_stats stats = {};
	ok &= dither_worker_try_stats(worker, &stats);
	ok &= stats.submitted == 8 && stats.completed == 8 && stats.consumed == 7 && stats.stale == 1 &&
	      stats.dropped >= 3 && stats.errors == 0 && stats.processing_ns > 0 && stats.max_pending == 1 &&
	      stats.pending == 0;
	// Teardown must own and join the worker, even with outstanding work.
	ok &= submit(1, 3, 102);
	dither_worker_destroy(worker);
	printf("DITHER_WORKER_PARITY_BOUNDED_STALE=%d\n", int(ok));
	return ok ? 0 : 2;
}
