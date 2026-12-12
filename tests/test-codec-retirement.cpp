#include "../src/codec/codec-worker.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

// Controlled backend: hold both processing and destruction until explicitly
// released. This tests the actual worker handoff without timing FFmpeg.
static std::atomic<bool> processing{false}, release_process{false};
static std::atomic<bool> destroying{false}, release_destroy{false};
struct retro_video {};
extern "C" bool retro_video_supported_size(enum retro_video_codec, int w, int h)
{
	return w == 64 && h == 64;
}
extern "C" retro_video *retro_video_create(const retro_video_options *)
{
	return new retro_video;
}
extern "C" int retro_video_process(retro_video *, const uint8_t *, int, uint8_t *, int)
{
	processing = true;
	while (!release_process)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	return 1;
}
extern "C" bool retro_video_supports_forced_keyframe(enum retro_video_codec)
{
	return true;
}
extern "C" bool retro_video_request_keyframe(retro_video *)
{
	return true;
}
extern "C" uint64_t retro_video_forced_keyframes(const retro_video *)
{
	return 0;
}
extern "C" uint64_t retro_video_encoded_bytes(const retro_video *)
{
	return 0;
}
extern "C" uint64_t retro_video_encoded_packets(const retro_video *)
{
	return 0;
}
extern "C" uint64_t retro_video_encoded_keyframes(const retro_video *)
{
	return 0;
}
extern "C" void retro_video_destroy(retro_video *v)
{
	if (!v)
		return;
	destroying = true;
	while (!release_destroy)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	delete v;
}
static bool wait_for(const std::atomic<bool> &flag)
{
	for (int i = 0; i < 2000 && !flag; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	return flag;
}
int main()
{
	retro_video_options options{};
	options.codec = RETRO_VIDEO_MPEG4_PART2;
	options.width = options.height = 64;
	auto *worker = codec_worker_create(&options);
	if (!worker)
		return 1;
	std::vector<uint8_t> input(64 * 64 * 4), output(input.size());
	for (int i = 0; i < 1000 && !processing; ++i) {
		codec_worker_submit(worker, input.data(), 64 * 4);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!wait_for(processing))
		std::abort();
	// Processing is deliberately blocked. The poll must return without joining.
	if (codec_worker_try_stop(worker))
		std::abort();
	if (codec_worker_submit(worker, input.data(), 64 * 4) || codec_worker_take(worker, output.data()))
		std::abort();
	release_process = true;
	if (!wait_for(destroying))
		std::abort();
	// The codec backend's cleanup is also deliberately blocked.
	if (codec_worker_try_stop(worker))
		std::abort();
	release_destroy = true;
	for (int i = 0; i < 2000; ++i) {
		if (codec_worker_try_stop(worker)) {
			codec_worker_destroy(worker);
			puts("CODEC_RETIREMENT_NONBLOCKING=1");
			return 0;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return 2;
}
