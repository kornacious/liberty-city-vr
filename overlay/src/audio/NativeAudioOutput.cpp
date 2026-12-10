#ifdef __ANDROID__
#include "NativeAudioOutput.h"
#include <aaudio/AAudio.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace NativeAudioOutput {
namespace {

std::mutex gStreamMutex;
AAudioStream *gStream = nullptr;
Callback gCallback = nullptr;
void *gUser = nullptr;
std::atomic<bool> gWantOpen{false};
std::atomic<bool> gRecovering{false};

bool openLocked();

void closeLocked()
{
	if(gStream){
		AAudioStream_requestStop(gStream);
		AAudioStream_close(gStream);
		gStream = nullptr;
	}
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

bool openLocked()
{
	if(!gCallback)
		return false;
	AAudioStreamBuilder *builder = nullptr;
	if(AAudio_createStreamBuilder(&builder) != AAUDIO_OK)
		return false;
	AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
	AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
	AAudioStreamBuilder_setChannelCount(builder, 2);
	AAudioStreamBuilder_setSampleRate(builder, 48000);
	AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
	AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_SONIFICATION);
	AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
	AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
	AAudioStreamBuilder_setDataCallback(builder,
		[](AAudioStream *, void *, void *data, int32_t frames) -> aaudio_data_callback_result_t {
			Callback cb = gCallback;
			void *ctx = gUser;
			if(cb)
				cb(ctx, data, frames);
			return AAUDIO_CALLBACK_RESULT_CONTINUE;
		}, nullptr);
	AAudioStreamBuilder_setErrorCallback(builder, onAudioError, nullptr);
	const aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &gStream);
	AAudioStreamBuilder_delete(builder);
	if(result != AAUDIO_OK || !gStream || AAudioStream_getSampleRate(gStream) != 48000){
		closeLocked();
		return false;
	}
	if(AAudioStream_requestStart(gStream) != AAUDIO_OK){
		closeLocked();
		return false;
	}
	return true;
}

} // namespace

void Close()
{
	gWantOpen.store(false, std::memory_order_release);
	std::lock_guard<std::mutex> lock(gStreamMutex);
	closeLocked();
	gCallback = nullptr;
	gUser = nullptr;
}

bool Open(Callback render, void *context)
{
	std::lock_guard<std::mutex> lock(gStreamMutex);
	closeLocked();
	gCallback = render;
	gUser = context;
	gWantOpen.store(true, std::memory_order_release);
	const bool ok = openLocked();
	if(!ok)
		gWantOpen.store(false, std::memory_order_release);
	return ok;
}

} // namespace NativeAudioOutput
#endif
