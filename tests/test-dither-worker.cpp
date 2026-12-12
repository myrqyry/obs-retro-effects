#include "../src/filters/dither-worker.h"
extern "C" {
#include "../src/filters/dither-diffusion.h"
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
	ok &= submit(1, 1, 100);
	const auto last_output = output;
	for (int i = 0; i < 1000 && !dither_worker_idle(worker); ++i) {
		ok &= !dither_worker_take(worker, output.data(), w, h, 101);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	ok &= dither_worker_idle(worker) && output == last_output;
	ok &= submit(2, 2, 101);
	ok &= take(101);
	// Teardown must own and join the worker, even with outstanding work.
	ok &= submit(1, 3, 102);
	dither_worker_destroy(worker);
	printf("DITHER_WORKER_PARITY_BOUNDED_STALE=%d\n", int(ok));
	return ok ? 0 : 2;
}
