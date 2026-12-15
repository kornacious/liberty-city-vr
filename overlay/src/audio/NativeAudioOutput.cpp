#ifdef __ANDROID__
#include "NativeAudioOutput.h"
#include "QuestAudioRt.h"
#include <aaudio/AAudio.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace NativeAudioOutput {
namespace {

std::mutex gStreamMutex;
AAudioStream *gStream = nullptr;
std::atomic<Callback> gCallback{nullptr};
std::atomic<void *> gUser{nullptr};
std::atomic<bool> gWantOpen{false};
std::atomic<bool> gRecovering{false};
std::thread gRecoveryThread;
QuestAudioRt::StereoOutputResampler gResampler;

bool openLocked();

void closeLocked()
{
	if(gStream){
		AAudioStream_requestStop(gStream);
		AAudioStream_close(gStream);
		gStream = nullptr;
	}
	gResampler.Reset();
}

void joinRecoveryThread()
{
	if(gRecoveryThread.joinable())
		gRecoveryThread.join();
}

void onAudioError(AAudioStream *, void *, aaudio_result_t error)
{
	if(error != AAUDIO_ERROR_DISCONNECTED && error != AAUDIO_ERROR_INVALID_STATE)
		return;
	if(!gWantOpen.load(std::memory_order_acquire))
		return;
	if(gRecovering.exchange(true, std::memory_order_acq_rel))
		return;
	// AAudio forbids closing/reopening streams directly from the error callback;
	// recover asynchronously with bounded backoff so Bluetooth / USB-C disconnects
	// seamlessly restore audio output without restarting the app.
	std::thread([]() {
		for(int attempt = 0; attempt < 8 && gWantOpen.load(std::memory_order_acquire); ++attempt){
			std::this_thread::sleep_for(std::chrono::milliseconds(120 + attempt * 150));
			std::lock_guard<std::mutex> lock(gStreamMutex);
			if(!gWantOpen.load(std::memory_order_acquire))
				break;
			closeLocked();
			if(openLocked())
				break;
		}
		gRecovering.store(false, std::memory_order_release);
	}).detach();
}

aaudio_data_callback_result_t
onAudioData(AAudioStream *, void *, void *data, int32_t frames)
{
	Callback cb = gCallback.load(std::memory_order_acquire);
	void *ctx = gUser.load(std::memory_order_acquire);
	if(!cb || !data || frames <= 0)
		return AAUDIO_CALLBACK_RESULT_CONTINUE;

	gResampler.Render(static_cast<int16_t *>(data), frames,
		[cb, ctx](int16_t *dst48k, int32_t n48k) {
			cb(ctx, dst48k, n48k);
		});
	return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

bool tryOpenStream(int32_t requestedRate)
{
	AAudioStreamBuilder *builder = nullptr;
	if(AAudio_createStreamBuilder(&builder) != AAUDIO_OK)
		return false;
	AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
	AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
	AAudioStreamBuilder_setChannelCount(builder, 2);
	if(requestedRate > 0)
		AAudioStreamBuilder_setSampleRate(builder, requestedRate);
	AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
	AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_SONIFICATION);
	AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
	AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
	AAudioStreamBuilder_setDataCallback(builder, onAudioData, nullptr);
	AAudioStreamBuilder_setErrorCallback(builder, onAudioError, nullptr);
	const aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &gStream);
	AAudioStreamBuilder_delete(builder);
	if(result != AAUDIO_OK || !gStream){
		closeLocked();
		return false;
	}
	const int32_t actualRate = AAudioStream_getSampleRate(gStream);
	if(actualRate < 8000 || actualRate > 192000){
		closeLocked();
		return false;
	}

	// Tune AAudio buffer size to 2x hardware burst (double-buffered low latency)
	// clamped safely within the stream's capacity.
	const int32_t burst = AAudioStream_getFramesPerBurst(gStream);
	const int32_t capacity = AAudioStream_getBufferCapacityInFrames(gStream);
	if(burst > 0 && capacity > 0){
		const int32_t targetBuffer = std::min(capacity, burst * 2);
		AAudioStream_setBufferSizeInFrames(gStream, targetBuffer);
	}

	gResampler.Configure(actualRate);
	if(AAudioStream_requestStart(gStream) != AAUDIO_OK){
		closeLocked();
		return false;
	}
	return true;
}

bool openLocked()
{
	if(!gCallback.load(std::memory_order_acquire))
		return false;
	// Prefer native 48 kHz (zero-copy passthrough), then transparently accept
	// device-native sample rates (e.g. 44.1 kHz Bluetooth or 96 kHz USB-C DAC)
	// via StereoOutputResampler instead of failing silently.
	if(tryOpenStream(48000))
		return true;
	return tryOpenStream(0);
}

} // namespace

void Close()
{
	gWantOpen.store(false, std::memory_order_release);
	std::lock_guard<std::mutex> lock(gStreamMutex);
	closeLocked();
	gCallback.store(nullptr, std::memory_order_release);
	gUser.store(nullptr, std::memory_order_release);
	joinRecoveryThread();
}

bool Open(Callback render, void *context)
{
	std::lock_guard<std::mutex> lock(gStreamMutex);
	closeLocked();
	gCallback.store(render, std::memory_order_release);
	gUser.store(context, std::memory_order_release);
	gWantOpen.store(true, std::memory_order_release);
	const bool ok = openLocked();
	if(!ok)
		gWantOpen.store(false, std::memory_order_release);
	return ok;
}

} // namespace NativeAudioOutput
#endif
