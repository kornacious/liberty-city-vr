#ifdef __ANDROID__
#include "NativeAudioOutput.h"
#include "PlatformServices.h"
#include "QuestAudioRt.h"
#include <aaudio/AAudio.h>
#include <algorithm>
#include <array>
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

namespace {

constexpr size_t kMicRingSize = 8192u; // power of 2 (~512 ms @ 16 kHz)
constexpr size_t kMicRingMask = kMicRingSize - 1u;

std::mutex gMicMutex;
AAudioStream *gMicStream = nullptr;
std::atomic<bool> gMicActive{false};
std::array<int16_t, kMicRingSize> gMicRing{};
std::atomic<uint32_t> gMicWriteIdx{0};
std::atomic<uint32_t> gMicReadIdx{0};
int32_t gMicHwRate = 16000;
int32_t gMicHwChannels = 1;
double gMicResamplePhase = 0.0;
int16_t gMicPrevSample = 0;
float gMicAntiAliasLpf = 0.0f;

void pushMicSample16k(int16_t sample)
{
	const uint32_t w = gMicWriteIdx.load(std::memory_order_relaxed);
	const uint32_t r = gMicReadIdx.load(std::memory_order_acquire);
	if((w - r) >= kMicRingSize)
		return; // Drop newest on overrun rather than blocking RT audio callback.
	gMicRing[w & kMicRingMask] = sample;
	gMicWriteIdx.store(w + 1u, std::memory_order_release);
}

aaudio_data_callback_result_t
onMicData(AAudioStream *, void *, void *data, int32_t frames)
{
	if(!data || frames <= 0)
		return AAUDIO_CALLBACK_RESULT_CONTINUE;
	const int16_t *in = static_cast<const int16_t *>(data);
	const int32_t ch = std::max<int32_t>(1, gMicHwChannels);
	if(gMicHwRate == 16000){
		for(int32_t i = 0; i < frames; ++i)
			pushMicSample16k(in[i * ch]);
		return AAUDIO_CALLBACK_RESULT_CONTINUE;
	}
	const double step = static_cast<double>(gMicHwRate) / 16000.0;
	// 1-pole anti-aliasing low-pass filter (~6.5 kHz cutoff) before downsampling >16 kHz mics.
	const float lpfAlpha = (gMicHwRate > 16000)
		? std::clamp(static_cast<float>(16000.0 / (double(gMicHwRate) * 1.15)), 0.12f, 0.85f)
		: 1.0f;
	double phase = gMicResamplePhase;
	for(int32_t i = 0; i < frames; ++i){
		const float raw = static_cast<float>(in[i * ch]);
		gMicAntiAliasLpf += (raw - gMicAntiAliasLpf) * lpfAlpha;
		const int16_t cur = static_cast<int16_t>(std::clamp(gMicAntiAliasLpf, -32768.0f, 32767.0f));
		while(phase < 1.0){
			const double t = std::clamp(phase, 0.0, 1.0);
			const double s = static_cast<double>(gMicPrevSample) * (1.0 - t) + static_cast<double>(cur) * t;
			pushMicSample16k(static_cast<int16_t>(std::clamp(s, -32768.0, 32767.0)));
			phase += step;
		}
		phase -= 1.0;
		gMicPrevSample = cur;
	}
	gMicResamplePhase = phase;
	return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void closeMicLocked()
{
	gMicActive.store(false, std::memory_order_release);
	if(gMicStream){
		AAudioStream_requestStop(gMicStream);
		AAudioStream_close(gMicStream);
		gMicStream = nullptr;
	}
	gMicWriteIdx.store(0u, std::memory_order_release);
	gMicReadIdx.store(0u, std::memory_order_release);
	gMicResamplePhase = 0.0;
	gMicPrevSample = 0;
	gMicAntiAliasLpf = 0.0f;
}

bool tryOpenMicStream(int32_t requestedRate, bool voiceCommPreset)
{
	AAudioStreamBuilder *builder = nullptr;
	if(AAudio_createStreamBuilder(&builder) != AAUDIO_OK)
		return false;
	AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_INPUT);
	AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
	AAudioStreamBuilder_setChannelCount(builder, 1);
	if(requestedRate > 0)
		AAudioStreamBuilder_setSampleRate(builder, requestedRate);
	if(voiceCommPreset)
		AAudioStreamBuilder_setInputPreset(builder, AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
	AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
	AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
	AAudioStreamBuilder_setDataCallback(builder, onMicData, nullptr);
	const aaudio_result_t res = AAudioStreamBuilder_openStream(builder, &gMicStream);
	AAudioStreamBuilder_delete(builder);
	if(res != AAUDIO_OK || !gMicStream){
		closeMicLocked();
		return false;
	}
	gMicHwRate = AAudioStream_getSampleRate(gMicStream);
	gMicHwChannels = AAudioStream_getChannelCount(gMicStream);
	if(gMicHwRate < 8000 || gMicHwRate > 192000){
		closeMicLocked();
		return false;
	}
	gMicWriteIdx.store(0u, std::memory_order_release);
	gMicReadIdx.store(0u, std::memory_order_release);
	gMicResamplePhase = 0.0;
	gMicPrevSample = 0;
	if(AAudioStream_requestStart(gMicStream) != AAUDIO_OK){
		closeMicLocked();
		return false;
	}
	gMicActive.store(true, std::memory_order_release);
	return true;
}

} // namespace

bool StartMicCapture()
{
	std::lock_guard<std::mutex> lk(gMicMutex);
	if(gMicActive.load(std::memory_order_acquire))
		return true;
	if(!platform::ensureRecordAudioPermission())
		return false;
	closeMicLocked();
	if(tryOpenMicStream(16000, true))
		return true;
	if(tryOpenMicStream(0, true))
		return true;
	return tryOpenMicStream(0, false);
}

void StopMicCapture()
{
	std::lock_guard<std::mutex> lk(gMicMutex);
	closeMicLocked();
}

bool IsMicCaptureActive()
{
	return gMicActive.load(std::memory_order_acquire);
}

bool PopMicFrame16k(int16_t outSamples[320])
{
	if(!outSamples || !gMicActive.load(std::memory_order_acquire))
		return false;
	const uint32_t r = gMicReadIdx.load(std::memory_order_relaxed);
	const uint32_t w = gMicWriteIdx.load(std::memory_order_acquire);
	if((w - r) < 320u)
		return false;
	for(uint32_t i = 0; i < 320u; ++i)
		outSamples[i] = gMicRing[(r + i) & kMicRingMask];
	gMicReadIdx.store(r + 320u, std::memory_order_release);
	return true;
}

} // namespace NativeAudioOutput
#endif
