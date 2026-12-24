#define LCVR_PROFILE_API_IMPLEMENTATION
#include "platform_android.h"
#include "core/AssetVariants.h"
#include "audio/NativeStreamMixer.h"

#include <android/native_activity.h>
#include <android/asset_manager.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaDataSource.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <dirent.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform {

static char gStorageRoot[512] = "";
static char gGameDataRoot[512] = "";
static JavaVM *gJavaVm = nullptr;
static AAssetManager *gAssets = nullptr;
static jobject gActivityRef = nullptr;
static jobject gWifiMulticastLock = nullptr;
static jobject gWifiLowLatencyLock = nullptr;
static std::mutex gNetPlatformMutex;
static bool gMicPermissionRequested = false;
static jclass gMediaPlayerClass = nullptr;

struct MediaPlayerMethods {
	jmethodID ctor = nullptr;
	jmethodID setAudioStreamType = nullptr;
	jmethodID setDataSource = nullptr;
	jmethodID prepare = nullptr;
	jmethodID start = nullptr;
	jmethodID pause = nullptr;
	jmethodID stop = nullptr;
	jmethodID release = nullptr;
	jmethodID setLooping = nullptr;
	jmethodID setVolume = nullptr;
	jmethodID seekTo = nullptr;
	jmethodID getCurrentPosition = nullptr;
	jmethodID getDuration = nullptr;
	jmethodID isPlaying = nullptr;
};
static MediaPlayerMethods gMediaMethods;

struct MediaStreamState {
	std::mutex mutex;
	std::atomic<uint32_t> generation{0};
	jobject player = nullptr;
	bool requestedPlaying = false;
	bool preparing = false;
	bool nativeActive = false;
	bool loop = false;
	float left = 1.0f;
	float right = 1.0f;
	int positionMs = 0;
	int durationMs = 0;
	std::string cachePath;
};
static constexpr int kMediaStreamCount = 4;
static MediaStreamState gMediaStreams[kMediaStreamCount];

// Native C++ Android stream decoder worker:
// - Decodes PCM and IMA-ADPCM WAV streams directly in C++ (zero temp files).
// - Decodes .adf (transparent XOR-0x22 in RAM), .mp3, .m4a/AAC, .ogg, .opus,
//   .flac via NDK AMediaExtractor + AMediaCodec into NativeStreamMixer's
//   lock-free SPSC ring buffers mixed directly inside the AAudio callback.
// Returns false only if opening/configuring native decode failed so the caller
// can fall back seamlessly to Java MediaPlayer.
static bool
runNativeAndroidStream(int stream, uint32_t generation, const std::string &source)
{
	MediaStreamState &workerState = gMediaStreams[stream];
	NativeStreamMixer::StreamSlot &slot = NativeStreamMixer::Global().Slot(stream);

	auto isCancelled = [&workerState, generation]() -> bool {
		return workerState.generation.load(std::memory_order_acquire) != generation;
	};

	auto pushWithGenCheck = [&](const std::vector<float> &stereo48k) -> bool {
		if(stereo48k.empty()) return true;
		const int frames = int(stereo48k.size() / 2u);
		const float *data = stereo48k.data();
		for(int i = 0; i < frames; ){
			if(isCancelled()) return false;
			const uint64_t w = slot.write.load(std::memory_order_relaxed);
			const uint64_t r = slot.read.load(std::memory_order_acquire);
			const uint64_t freeSpace = NativeStreamMixer::kRingCapacity - (w - r);
			if(freeSpace == 0){
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
				continue;
			}
			const uint32_t take = uint32_t(std::min<uint64_t>(uint64_t(frames - i), freeSpace));
			for(uint32_t n = 0; n < take; ++n){
				const uint64_t idx = ((w + n) % NativeStreamMixer::kRingCapacity) * 2u;
				slot.samples[idx] = data[size_t(i + int(n)) * 2u];
				slot.samples[idx + 1u] = data[size_t(i + int(n)) * 2u + 1u];
			}
			slot.write.store(w + take, std::memory_order_release);
			i += int(take);
		}
		return true;
	};

	// Path A: Pure C++ PCM / IMA-ADPCM WAV streaming.
	if(NativeStreamMixer::HasExtensionNoCase(source.c_str(), ".wav")){
		NativeStreamMixer::WavDecoder wav;
		if(wav.OpenFile(source.c_str())){
			int startMs = 0;
			bool shouldLoop = false;
			bool startPaused = false;
			{
				std::lock_guard<std::mutex> lock(workerState.mutex);
				if(isCancelled()) return true;
				startMs = workerState.positionMs;
				shouldLoop = workerState.loop;
				startPaused = !workerState.requestedPlaying;
				workerState.durationMs = wav.DurationMs();
				workerState.nativeActive = true;
				workerState.preparing = false;
				slot.left.store(workerState.left, std::memory_order_relaxed);
				slot.right.store(workerState.right, std::memory_order_relaxed);
				slot.Prepare(startMs, wav.DurationMs(), shouldLoop, startPaused);
			}
			if(startMs > 0) wav.SeekMs(startMs);
			std::vector<float> pcm;
			while(!isCancelled()){
				if(!wav.ReadNextChunk(pcm, 2048)){
					if(slot.loop.load(std::memory_order_relaxed) && wav.SeekMs(0))
						continue;
					break;
				}
				if(!pushWithGenCheck(pcm))
					break;
			}
			if(!isCancelled())
				slot.eof.store(true, std::memory_order_release);
			return true;
		}
	}

	// Path B: Android NDK AMediaExtractor + AMediaCodec + in-memory AMediaDataSource.
	NativeStreamMixer::AdfFileSource fileSource;
	if(!fileSource.Open(source.c_str()))
		return false;

	AMediaDataSource *dataSource = AMediaDataSource_new();
	if(!dataSource) return false;
	AMediaDataSource_setUserdata(dataSource, &fileSource);
	AMediaDataSource_setReadAt(dataSource, [](void *ud, off64_t offset, void *buf, size_t size) -> ssize_t {
		return ssize_t(static_cast<NativeStreamMixer::AdfFileSource *>(ud)->ReadAt(int64_t(offset), buf, size));
	});
	AMediaDataSource_setGetSize(dataSource, [](void *ud) -> ssize_t {
		return ssize_t(static_cast<NativeStreamMixer::AdfFileSource *>(ud)->Size());
	});
	AMediaDataSource_setClose(dataSource, [](void *) {});

	AMediaExtractor *extractor = AMediaExtractor_new();
	if(!extractor || AMediaExtractor_setDataSourceCustom(extractor, dataSource) != AMEDIA_OK){
		if(extractor) AMediaExtractor_delete(extractor);
		AMediaDataSource_delete(dataSource);
		return false;
	}

	int audioTrack = -1;
	AMediaFormat *trackFmt = nullptr;
	std::string mimeStr;
	int32_t srcRate = int32_t(NativeStreamMixer::kOutputRate);
	int32_t srcChannels = 2;
	int64_t durationUs = 0;

	const size_t trackCount = AMediaExtractor_getTrackCount(extractor);
	for(size_t i = 0; i < trackCount; ++i){
		AMediaFormat *fmt = AMediaExtractor_getTrackFormat(extractor, i);
		if(!fmt) continue;
		const char *mime = nullptr;
		if(AMediaFormat_getString(fmt, AMEDIAFORMAT_KEY_MIME, &mime) && mime &&
		   std::strncmp(mime, "audio/", 6) == 0){
			audioTrack = int(i);
			trackFmt = fmt;
			mimeStr = mime;
			AMediaFormat_getInt32(fmt, AMEDIAFORMAT_KEY_SAMPLE_RATE, &srcRate);
			AMediaFormat_getInt32(fmt, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &srcChannels);
			AMediaFormat_getInt64(fmt, AMEDIAFORMAT_KEY_DURATION, &durationUs);
			break;
		}
		AMediaFormat_delete(fmt);
	}

	if(audioTrack < 0 || !trackFmt){
		AMediaExtractor_delete(extractor);
		AMediaDataSource_delete(dataSource);
		return false;
	}

	AMediaExtractor_selectTrack(extractor, size_t(audioTrack));
	AMediaCodec *codec = AMediaCodec_createDecoderByType(mimeStr.c_str());
	if(!codec || AMediaCodec_configure(codec, trackFmt, nullptr, nullptr, 0) != AMEDIA_OK ||
	   AMediaCodec_start(codec) != AMEDIA_OK){
		if(codec) AMediaCodec_delete(codec);
		AMediaFormat_delete(trackFmt);
		AMediaExtractor_delete(extractor);
		AMediaDataSource_delete(dataSource);
		return false;
	}

	const int durationMs = durationUs > 0
		? int(std::min<int64_t>(INT32_MAX, durationUs / 1000LL))
		: 0;
	int startMs = 0;
	bool shouldLoop = false;
	bool startPaused = false;
	{
		std::lock_guard<std::mutex> lock(workerState.mutex);
		if(isCancelled()){
			AMediaCodec_stop(codec);
			AMediaCodec_delete(codec);
			AMediaFormat_delete(trackFmt);
			AMediaExtractor_delete(extractor);
			AMediaDataSource_delete(dataSource);
			return true;
		}
		startMs = workerState.positionMs;
		if(durationMs > 0) startMs = std::min(startMs, durationMs);
		shouldLoop = workerState.loop;
		startPaused = !workerState.requestedPlaying;
		workerState.durationMs = durationMs;
		workerState.nativeActive = true;
		workerState.preparing = false;
		slot.left.store(workerState.left, std::memory_order_relaxed);
		slot.right.store(workerState.right, std::memory_order_relaxed);
		slot.Prepare(startMs, durationMs, shouldLoop, startPaused);
	}

	NativeStreamMixer::StereoResampler resampler;
	resampler.Configure(uint32_t(std::max(8000, srcRate)), uint32_t(srcChannels == 1 ? 1 : 2));
	std::vector<float> pcmOut;

	if(startMs > 0)
		AMediaExtractor_seekTo(extractor, int64_t(startMs) * 1000LL, AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC);

	int64_t skipTargetUs = int64_t(startMs) * 1000LL;
	while(!isCancelled()){
		bool inputEof = false;
		bool outputEof = false;
		bool producedAny = false;

		while(!isCancelled() && !outputEof){
			if(!inputEof){
				const ssize_t inIdx = AMediaCodec_dequeueInputBuffer(codec, 4000);
				if(inIdx >= 0){
					size_t bufCap = 0;
					uint8_t *inBuf = AMediaCodec_getInputBuffer(codec, size_t(inIdx), &bufCap);
					const ssize_t sampleSize = inBuf ? AMediaExtractor_readSampleData(extractor, inBuf, bufCap) : -1;
					if(sampleSize < 0){
						AMediaCodec_queueInputBuffer(codec, size_t(inIdx), 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
						inputEof = true;
					}else{
						const int64_t ptsUs = AMediaExtractor_getSampleTime(extractor);
						AMediaCodec_queueInputBuffer(codec, size_t(inIdx), 0, size_t(sampleSize),
							ptsUs > 0 ? uint64_t(ptsUs) : 0u, 0);
						AMediaExtractor_advance(extractor);
					}
				}
			}

			AMediaCodecBufferInfo info{};
			const ssize_t outIdx = AMediaCodec_dequeueOutputBuffer(codec, &info, 4000);
			if(outIdx >= 0){
				size_t outCap = 0;
				uint8_t *outBuf = AMediaCodec_getOutputBuffer(codec, size_t(outIdx), &outCap);
				if(outBuf && info.size > 0 && size_t(info.offset + info.size) <= outCap){
					const int16_t *pcm16 = reinterpret_cast<const int16_t *>(outBuf + info.offset);
					const size_t totalSamples = size_t(info.size) / sizeof(int16_t);
					const size_t ch = size_t(srcChannels == 1 ? 1 : 2);
					const size_t srcFrames = totalSamples / ch;
					if(srcFrames > 0){
						pcmOut.clear();
						resampler.Process(pcm16, srcFrames, pcmOut);
						size_t skipFloatValues = 0;
						if(skipTargetUs > 0 && info.presentationTimeUs >= 0){
							if(info.presentationTimeUs < skipTargetUs){
								const int64_t diffUs = skipTargetUs - info.presentationTimeUs;
								const size_t skipFrames = size_t((diffUs * int64_t(NativeStreamMixer::kOutputRate)) / 1000000LL);
								const size_t availFrames = pcmOut.size() / 2u;
								if(skipFrames >= availFrames){
									pcmOut.clear();
								}else{
									skipFloatValues = skipFrames * 2u;
									skipTargetUs = 0;
								}
							}else{
								skipTargetUs = 0;
							}
						}
						if(pcmOut.size() > skipFloatValues){
							producedAny = true;
							if(skipFloatValues > 0)
								pcmOut.erase(pcmOut.begin(), pcmOut.begin() + ptrdiff_t(skipFloatValues));
							if(!pushWithGenCheck(pcmOut)){
								AMediaCodec_releaseOutputBuffer(codec, size_t(outIdx), false);
								break;
							}
						}
					}
				}
				AMediaCodec_releaseOutputBuffer(codec, size_t(outIdx), false);
				if((info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0)
					outputEof = true;
			}else if(outIdx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED){
				AMediaFormat *newFmt = AMediaCodec_getOutputFormat(codec);
				if(newFmt){
					int32_t nr = srcRate, nc = srcChannels;
					AMediaFormat_getInt32(newFmt, AMEDIAFORMAT_KEY_SAMPLE_RATE, &nr);
					AMediaFormat_getInt32(newFmt, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &nc);
					AMediaFormat_delete(newFmt);
					if(nr >= 8000 && (nc == 1 || nc == 2) && (nr != srcRate || nc != srcChannels)){
						srcRate = nr;
						srcChannels = nc;
						resampler.Configure(uint32_t(srcRate), uint32_t(srcChannels));
					}
				}
			}
		}

		if(!isCancelled() && producedAny && slot.loop.load(std::memory_order_relaxed)){
			AMediaExtractor_seekTo(extractor, 0, AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC);
			AMediaCodec_flush(codec);
			resampler.Reset();
			skipTargetUs = 0;
			continue;
		}
		break;
	}

	if(!isCancelled())
		slot.eof.store(true, std::memory_order_release);

	AMediaCodec_stop(codec);
	AMediaCodec_delete(codec);
	AMediaFormat_delete(trackFmt);
	AMediaExtractor_delete(extractor);
	AMediaDataSource_delete(dataSource);
	return true;
}

static JNIEnv *
getEnv(bool *attached)
{
	*attached = false;
	if(gJavaVm == nullptr)
		return nullptr;
	JNIEnv *env = nullptr;
	const jint status = gJavaVm->GetEnv((void **)&env, JNI_VERSION_1_6);
	if(status == JNI_OK)
		return env;
	if(status != JNI_EDETACHED ||
	   gJavaVm->AttachCurrentThread(&env, nullptr) != JNI_OK)
		return nullptr;
	*attached = true;
	return env;
}

static void
releaseEnv(bool attached)
{
	if(attached && gJavaVm != nullptr)
		gJavaVm->DetachCurrentThread();
}

static bool
checkJavaException(JNIEnv *env, const char *operation)
{
	if(!env->ExceptionCheck())
		return false;
	env->ExceptionDescribe();
	env->ExceptionClear();
	LOGE("Java audio exception in %s", operation);
	return true;
}

static void *
stdioPump(void *)
{
	static char line[1024];
	size_t used = 0;
	ssize_t got;
	char c;
	while((got = read(STDIN_FILENO, &c, 1)) == 1){
		if(c == '\n' || used == sizeof(line) - 1){
			line[used] = '\0';
			if(used > 0)
				__android_log_write(ANDROID_LOG_INFO, "LibertyVR-game", line);
			used = 0;
		}else if(c != '\r'){
			line[used++] = c;
		}
	}
	return nullptr;
}

static std::atomic<const char *> gCheckpoint{"start"};
static std::atomic<unsigned long> gCheckpointSeq{0};
static char gAndroidCrashLogPath[600] = "";
static constexpr int kCrashSignals[] = { SIGSEGV, SIGABRT, SIGILL, SIGFPE, SIGBUS };
static struct sigaction gPrevCrashActions[5] = {};
static std::atomic<bool> gHandlingCrash{false};

static int
crashSignalIndex(int sig)
{
	for(int i = 0; i < 5; ++i)
		if(kCrashSignals[i] == sig)
			return i;
	return -1;
}

static void
androidCrashHandler(int sig, siginfo_t *info, void *ucontext)
{
	// Restore the previous handler (typically Android's debuggerd) immediately
	// before doing anything else so Android libsigchain / PICO xr_default_handler
	// cannot re-enter androidCrashHandler in an infinite loop.
	const int idx = crashSignalIndex(sig);
	struct sigaction prev = {};
	if(idx >= 0){
		prev = gPrevCrashActions[idx];
		sigaction(sig, &prev, nullptr);
	}else{
		struct sigaction dfl = {};
		dfl.sa_handler = SIG_DFL;
		sigemptyset(&dfl.sa_mask);
		sigaction(sig, &dfl, nullptr);
	}

	if(gHandlingCrash.exchange(true, std::memory_order_acq_rel)){
		struct sigaction dfl = {};
		dfl.sa_handler = SIG_DFL;
		sigemptyset(&dfl.sa_mask);
		sigaction(sig, &dfl, nullptr);
		_exit(128 + (sig & 0x7f));
	}

	const char *cp = gCheckpoint.load(std::memory_order_relaxed);
	if(!cp) cp = "unknown";
	char buf[256];
	size_t used = 0;
	const auto appendStr = [&](const char *s){
		while(*s && used + 1 < sizeof(buf))
			buf[used++] = *s++;
	};
	appendStr("LibertyVR Android crash; signal=");
	int val = sig < 0 ? -sig : sig;
	char rev[16];
	int r = 0;
	do { rev[r++] = char('0' + (val % 10)); val /= 10; } while(val > 0 && r < 12);
	while(r > 0 && used + 1 < sizeof(buf)) buf[used++] = rev[--r];
	appendStr(" checkpoint=");
	appendStr(cp);
	if(used + 1 < sizeof(buf)) buf[used++] = '\n';
	buf[used] = '\0';

	if(gAndroidCrashLogPath[0] != '\0'){
		const int fd = open(gAndroidCrashLogPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if(fd >= 0){
			(void)write(fd, buf, used);
			close(fd);
		}
	}
	__android_log_write(ANDROID_LOG_FATAL, "LibertyVR", buf);

	// Chain to Android's original debuggerd handler with the untouched fault
	// siginfo/ucontext so tombstoned captures the real backtrace.
	if((prev.sa_flags & SA_SIGINFO) != 0 && prev.sa_sigaction != nullptr &&
	   prev.sa_sigaction != androidCrashHandler){
		prev.sa_sigaction(sig, info, ucontext);
	}else if(prev.sa_handler != nullptr &&
	         prev.sa_handler != SIG_DFL &&
	         prev.sa_handler != SIG_IGN){
		prev.sa_handler(sig);
	}

	// Never call raise(sig) back into libsigchain (which can spin infinitely on
	// Android 10 / PICO OS). Force default disposition and terminate cleanly.
	struct sigaction dfl = {};
	dfl.sa_handler = SIG_DFL;
	sigemptyset(&dfl.sa_mask);
	sigaction(sig, &dfl, nullptr);
	_exit(128 + (sig & 0x7f));
}

static void
installAndroidCrashHandler(void)
{
	static std::atomic<bool> installed{false};
	if(installed.exchange(true))
		return;
	struct sigaction action = {};
	action.sa_sigaction = androidCrashHandler;
	action.sa_flags = SA_SIGINFO | SA_RESETHAND;
	sigemptyset(&action.sa_mask);
	for(int i = 0; i < 5; ++i)
		sigaction(kCrashSignals[i], &action, &gPrevCrashActions[i]);
}

void
setCheckpoint(const char *label)
{
	gCheckpoint.store(label, std::memory_order_relaxed);
	gCheckpointSeq.fetch_add(1, std::memory_order_relaxed);
}

static void *
stallWatchdog(void *)
{
	unsigned long lastSeq = 0;
	int stalledFor = 0;
	for(;;){
		sleep(1);
		const unsigned long seq = gCheckpointSeq.load(std::memory_order_relaxed);
		if(seq != lastSeq){
			lastSeq = seq;
			stalledFor = 0;
			continue;
		}
		stalledFor++;
		if(stalledFor == 3 || stalledFor % 10 == 0)
			LOGE("stalled %ds at checkpoint '%s'", stalledFor,
			     gCheckpoint.load(std::memory_order_relaxed));
	}
	return nullptr;
}

void
startStallWatchdog(void)
{
	pthread_t thread;
	if(pthread_create(&thread, nullptr, stallWatchdog, nullptr) == 0)
		pthread_detach(thread);
}

void
redirectStdioToLog(void)
{
	setvbuf(stdout, nullptr, _IOLBF, 0);
	setvbuf(stderr, nullptr, _IONBF, 0);

	int fds[2];
	if(pipe(fds) != 0){
		LOGE("cannot create the stdio pipe");
		return;
	}
	// Read end becomes stdin for the pump thread, so it can use the plain
	// read() above without carrying the descriptor around.
	dup2(fds[0], STDIN_FILENO);
	dup2(fds[1], STDOUT_FILENO);
	dup2(fds[1], STDERR_FILENO);

	pthread_t thread;
	if(pthread_create(&thread, nullptr, stdioPump, nullptr) != 0){
		LOGE("cannot start the stdio pump");
		return;
	}
	pthread_detach(thread);
	LOGI("stdout/stderr now go to logcat as LibertyVR-game");
}

void
setStorageRoot(const char *path)
{
	if(path == nullptr || path[0] == '\0')
		return;
	snprintf(gStorageRoot, sizeof(gStorageRoot), "%s", path);
	snprintf(gAndroidCrashLogPath, sizeof(gAndroidCrashLogPath), "%s/crash.log", path);
	installAndroidCrashHandler();
	snprintf(gGameDataRoot, sizeof(gGameDataRoot), "%s/gamedata", path);
	mkdir(gGameDataRoot, 0770);
    // Bundled defaults are refreshed with the APK; personal placements are a
    // separate file under gamedata and are never overwritten by updates.
    if(gAssets) if(AAsset *asset=AAssetManager_open(gAssets,"radio_board_defaults.ini",AASSET_MODE_BUFFER)) {
        std::string path=std::string(gStorageRoot)+"/radio_board_defaults.ini";
        if(FILE *file=fopen((path+".tmp").c_str(),"wb")) {
            size_t size=(size_t)AAsset_getLength(asset);
            bool ok=fwrite(AAsset_getBuffer(asset),1,size,file)==size;
            if(fclose(file)!=0) ok=false;
            if(ok) rename((path+".tmp").c_str(),path.c_str());
        }
        AAsset_close(asset);
    }
	LOGI("storage root: %s", gStorageRoot);
	// A release's placement baseline refreshes independently of replaceable
	// templates and personal overrides. Only this APK-owned filename is touched.
	if(gAssets) if(AAsset *asset=AAssetManager_open(gAssets,"vehicle_placements.bundled.ini",AASSET_MODE_BUFFER)){
		std::string destination=std::string(gGameDataRoot)+"/vehicle_placements.bundled.ini";
		std::string temporary=destination+".apk-tmp";
		if(FILE *file=fopen(temporary.c_str(),"wb")){
			size_t size=(size_t)AAsset_getLength(asset);
			bool ok=fwrite(AAsset_getBuffer(asset),1,size,file)==size;
			if(fclose(file)!=0)ok=false;
			if(ok)rename(temporary.c_str(),destination.c_str());
		}
		AAsset_close(asset);
	}
	LOGI("game data root: %s", gGameDataRoot);
}

void
setNativeActivity(ANativeActivity *activity)
{
	if(activity == nullptr)
		return;
	gJavaVm = activity->vm;
	gAssets = activity->assetManager;
	bool attached = false;
	JNIEnv *env = getEnv(&attached);
	if(env == nullptr)
		return;
	if(activity->clazz != nullptr){
		std::lock_guard<std::mutex> lk(gNetPlatformMutex);
		if(gActivityRef != nullptr)
			env->DeleteGlobalRef(gActivityRef);
		gActivityRef = env->NewGlobalRef(activity->clazz);
	}
	jclass localClass = env->FindClass("android/media/MediaPlayer");
	if(localClass == nullptr || checkJavaException(env, "MediaPlayer class")){
		releaseEnv(attached);
		return;
	}
	gMediaPlayerClass = (jclass)env->NewGlobalRef(localClass);
	env->DeleteLocalRef(localClass);
	gMediaMethods.ctor = env->GetMethodID(gMediaPlayerClass, "<init>", "()V");
	gMediaMethods.setAudioStreamType = env->GetMethodID(gMediaPlayerClass,
		"setAudioStreamType", "(I)V");
	gMediaMethods.setDataSource = env->GetMethodID(gMediaPlayerClass,
		"setDataSource", "(Ljava/lang/String;)V");
	gMediaMethods.prepare = env->GetMethodID(gMediaPlayerClass, "prepare", "()V");
	gMediaMethods.start = env->GetMethodID(gMediaPlayerClass, "start", "()V");
	gMediaMethods.pause = env->GetMethodID(gMediaPlayerClass, "pause", "()V");
	gMediaMethods.stop = env->GetMethodID(gMediaPlayerClass, "stop", "()V");
	gMediaMethods.release = env->GetMethodID(gMediaPlayerClass, "release", "()V");
	gMediaMethods.setLooping = env->GetMethodID(gMediaPlayerClass, "setLooping", "(Z)V");
	gMediaMethods.setVolume = env->GetMethodID(gMediaPlayerClass, "setVolume", "(FF)V");
	gMediaMethods.seekTo = env->GetMethodID(gMediaPlayerClass, "seekTo", "(I)V");
	gMediaMethods.getCurrentPosition = env->GetMethodID(gMediaPlayerClass,
		"getCurrentPosition", "()I");
	gMediaMethods.getDuration = env->GetMethodID(gMediaPlayerClass,
		"getDuration", "()I");
	gMediaMethods.isPlaying = env->GetMethodID(gMediaPlayerClass, "isPlaying", "()Z");
	checkJavaException(env, "setNativeActivity");
	releaseEnv(attached);
}

static void
releasePlayer(JNIEnv *env, jobject player)
{
	if(player == nullptr)
		return;
	env->CallVoidMethod(player, gMediaMethods.stop);
	if(env->ExceptionCheck())
		env->ExceptionClear();
	env->CallVoidMethod(player, gMediaMethods.release);
	if(env->ExceptionCheck())
		env->ExceptionClear();
	env->DeleteGlobalRef(player);
}

static void
releasePlayerAsync(jobject player, std::string cachePath)
{
	if(player == nullptr && cachePath.empty())
		return;
	std::thread([player, cachePath]() {
		bool attached = false;
		if(player != nullptr){
			JNIEnv *env = getEnv(&attached);
			if(env != nullptr)
				releasePlayer(env, player);
			else
				LOGE("could not attach MediaPlayer release worker");
		}
		if(!cachePath.empty())
			unlink(cachePath.c_str());
		releaseEnv(attached);
	}).detach();
}

static bool
isAdf(const std::string &path)
{
	return path.size() >= 4 &&
		strcasecmp(path.c_str() + path.size() - 4, ".adf") == 0;
}

static bool
decryptAdf(const std::string &source, const std::string &destination)
{
	FILE *in = fopen(source.c_str(), "rb");
	if(in == nullptr)
		return false;
	FILE *out = fopen(destination.c_str(), "wb");
	if(out == nullptr){
		fclose(in);
		return false;
	}
	uint8_t buffer[256 * 1024];
	bool ok = true;
	for(;;){
		const size_t count = fread(buffer, 1, sizeof(buffer), in);
		if(count == 0)
			break;
		for(size_t i = 0; i < count; ++i)
			buffer[i] ^= 0x22;
		if(fwrite(buffer, 1, count, out) != count){
			ok = false;
			break;
		}
	}
	if(ferror(in))
		ok = false;
	fclose(out);
	fclose(in);
	if(!ok)
		unlink(destination.c_str());
	return ok;
}

enum class ImaWavConversion {
	NotImaAdpcm,
	Converted,
	Failed
};

static uint16_t
readLe16(const uint8_t *data)
{
	return uint16_t(data[0]) | uint16_t(data[1]) << 8;
}

static uint32_t
readLe32(const uint8_t *data)
{
	return uint32_t(data[0]) | uint32_t(data[1]) << 8 |
		uint32_t(data[2]) << 16 | uint32_t(data[3]) << 24;
}

static void
writeLe16(uint8_t *data, uint16_t value)
{
	data[0] = uint8_t(value);
	data[1] = uint8_t(value >> 8);
}

static void
writeLe32(uint8_t *data, uint32_t value)
{
	data[0] = uint8_t(value);
	data[1] = uint8_t(value >> 8);
	data[2] = uint8_t(value >> 16);
	data[3] = uint8_t(value >> 24);
}

static int16_t
decodeImaNibble(uint8_t nibble, int &predictor, int &stepIndex)
{
	static const int stepTable[89] = {
		7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28,
		31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
		118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
		337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876,
		963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
		2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
		5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
		12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
		27086, 29794, 32767
	};
	static const int indexTable[16] = {
		-1, -1, -1, -1, 2, 4, 6, 8,
		-1, -1, -1, -1, 2, 4, 6, 8
	};

	const int step = stepTable[stepIndex];
	int difference = step >> 3;
	if(nibble & 1) difference += step >> 2;
	if(nibble & 2) difference += step >> 1;
	if(nibble & 4) difference += step;
	predictor += nibble & 8 ? -difference : difference;
	predictor = std::max(-32768, std::min(32767, predictor));
	stepIndex += indexTable[nibble & 0x0F];
	stepIndex = std::max(0, std::min(88, stepIndex));
	return int16_t(predictor);
}

// Android's MediaPlayer WAV extractor does not accept the IMA ADPCM (0x0011)
// mission-dialogue files shipped by GTA III. Decode them off the game thread
// into a short-lived PCM WAV which MediaPlayer can consume normally.
static ImaWavConversion
convertImaAdpcmWav(const std::string &source, const std::string &destination)
{
	if(source.size() < 4 ||
	   strcasecmp(source.c_str() + source.size() - 4, ".wav") != 0)
		return ImaWavConversion::NotImaAdpcm;

	FILE *input = fopen(source.c_str(), "rb");
	if(input == nullptr)
		return ImaWavConversion::Failed;
	if(fseek(input, 0, SEEK_END) != 0){
		fclose(input);
		return ImaWavConversion::Failed;
	}
	const long inputSize = ftell(input);
	if(inputSize < 12 || fseek(input, 0, SEEK_SET) != 0){
		fclose(input);
		return ImaWavConversion::NotImaAdpcm;
	}
	std::vector<uint8_t> fileData(static_cast<size_t>(inputSize));
	const bool readOk =
		fread(fileData.data(), 1, fileData.size(), input) == fileData.size();
	fclose(input);
	if(!readOk)
		return ImaWavConversion::Failed;
	if(memcmp(fileData.data(), "RIFF", 4) != 0 ||
	   memcmp(fileData.data() + 8, "WAVE", 4) != 0)
		return ImaWavConversion::NotImaAdpcm;

	const uint8_t *format = nullptr;
	size_t formatSize = 0;
	const uint8_t *compressed = nullptr;
	size_t compressedSize = 0;
	uint32_t factSamples = 0;
	for(size_t offset = 12; offset + 8 <= fileData.size();){
		const uint8_t *chunk = fileData.data() + offset;
		const uint32_t chunkSize = readLe32(chunk + 4);
		const size_t dataOffset = offset + 8;
		if(dataOffset > fileData.size() ||
		   size_t(chunkSize) > fileData.size() - dataOffset)
			return ImaWavConversion::Failed;
		if(memcmp(chunk, "fmt ", 4) == 0){
			format = fileData.data() + dataOffset;
			formatSize = chunkSize;
		}else if(memcmp(chunk, "data", 4) == 0){
			compressed = fileData.data() + dataOffset;
			compressedSize = chunkSize;
		}else if(memcmp(chunk, "fact", 4) == 0 && chunkSize >= 4){
			factSamples = readLe32(fileData.data() + dataOffset);
		}
		const size_t paddedSize = size_t(chunkSize) + (chunkSize & 1u);
		if(paddedSize > fileData.size() - dataOffset)
			break;
		offset = dataOffset + paddedSize;
	}

	if(format == nullptr || formatSize < 16)
		return ImaWavConversion::NotImaAdpcm;
	if(readLe16(format) != 0x0011)
		return ImaWavConversion::NotImaAdpcm;
	if(formatSize < 20 || compressed == nullptr || compressedSize < 4)
		return ImaWavConversion::Failed;

	const uint16_t channels = readLe16(format + 2);
	const uint32_t sampleRate = readLe32(format + 4);
	const uint16_t blockAlign = readLe16(format + 12);
	const uint16_t bitsPerSample = readLe16(format + 14);
	const uint16_t samplesPerBlock = readLe16(format + 18);
	if((channels != 1 && channels != 2) || sampleRate == 0 ||
	   blockAlign < (channels * 4) || bitsPerSample != 4 || samplesPerBlock == 0)
		return ImaWavConversion::Failed;

	const size_t fullBlocks = compressedSize / blockAlign;
	const size_t trailingBytes = compressedSize % blockAlign;
	size_t estimatedSamples = fullBlocks * size_t(samplesPerBlock) * channels;
	if(trailingBytes >= (channels * 4u))
		estimatedSamples += (1 + (trailingBytes - channels * 4u) * 2 / channels) * channels;
	if(factSamples != 0)
		estimatedSamples = std::min(estimatedSamples, size_t(factSamples) * channels);
	std::vector<int16_t> pcm;
	pcm.reserve(estimatedSamples);

	size_t offset = 0;
	if(channels == 1){
		while(offset + 4 <= compressedSize &&
		      (factSamples == 0 || pcm.size() < factSamples)){
			const size_t bytesInBlock =
				std::min(size_t(blockAlign), compressedSize - offset);
			const uint8_t *block = compressed + offset;
			int predictor = int16_t(readLe16(block));
			int stepIndex = block[2];
			if(stepIndex > 88)
				return ImaWavConversion::Failed;
			pcm.push_back(int16_t(predictor));
			size_t samplesInBlock = 1;
			for(size_t i = 4; i < bytesInBlock &&
			    samplesInBlock < samplesPerBlock; ++i){
				pcm.push_back(decodeImaNibble(block[i] & 0x0F,
					predictor, stepIndex));
				++samplesInBlock;
				if(samplesInBlock >= samplesPerBlock ||
				   (factSamples != 0 && pcm.size() >= factSamples))
					break;
				pcm.push_back(decodeImaNibble(block[i] >> 4,
					predictor, stepIndex));
				++samplesInBlock;
				if(factSamples != 0 && pcm.size() >= factSamples)
					break;
			}
			offset += bytesInBlock;
		}
	}else{
		const size_t maxTotalSamples = factSamples != 0 ? size_t(factSamples) * 2 : SIZE_MAX;
		while(offset + 8 <= compressedSize && pcm.size() < maxTotalSamples){
			const size_t bytesInBlock =
				std::min(size_t(blockAlign), compressedSize - offset);
			const uint8_t *block = compressed + offset;
			int leftPred = int16_t(readLe16(block));
			int leftStep = block[2];
			int rightPred = int16_t(readLe16(block + 4));
			int rightStep = block[6];
			if(leftStep > 88 || rightStep > 88)
				return ImaWavConversion::Failed;
			pcm.push_back(int16_t(leftPred));
			pcm.push_back(int16_t(rightPred));
			size_t samplePairsInBlock = 1;
			size_t pos = 8;
			while(pos + 8 <= bytesInBlock && samplePairsInBlock < samplesPerBlock && pcm.size() < maxTotalSamples){
				int16_t leftBuf[8];
				for(size_t i = 0; i < 4; ++i){
					leftBuf[i * 2 + 0] = decodeImaNibble(block[pos + i] & 0x0F, leftPred, leftStep);
					leftBuf[i * 2 + 1] = decodeImaNibble(block[pos + i] >> 4, leftPred, leftStep);
				}
				int16_t rightBuf[8];
				for(size_t i = 0; i < 4; ++i){
					rightBuf[i * 2 + 0] = decodeImaNibble(block[pos + 4 + i] & 0x0F, rightPred, rightStep);
					rightBuf[i * 2 + 1] = decodeImaNibble(block[pos + 4 + i] >> 4, rightPred, rightStep);
				}
				for(size_t s = 0; s < 8 && samplePairsInBlock < samplesPerBlock && pcm.size() < maxTotalSamples; ++s){
					pcm.push_back(leftBuf[s]);
					pcm.push_back(rightBuf[s]);
					++samplePairsInBlock;
				}
				pos += 8;
			}
			offset += bytesInBlock;
		}
	}
	if(factSamples != 0 && pcm.size() > size_t(factSamples) * channels)
		pcm.resize(size_t(factSamples) * channels);
	if(pcm.empty() || pcm.size() > (UINT32_MAX - 36u) / 2u)
		return ImaWavConversion::Failed;

	const uint32_t pcmBytes = uint32_t(pcm.size() * sizeof(int16_t));
	uint8_t header[44] = {};
	memcpy(header, "RIFF", 4);
	writeLe32(header + 4, 36u + pcmBytes);
	memcpy(header + 8, "WAVEfmt ", 8);
	writeLe32(header + 16, 16);
	writeLe16(header + 20, 1);
	writeLe16(header + 22, channels);
	writeLe32(header + 24, sampleRate);
	writeLe32(header + 28, sampleRate * channels * sizeof(int16_t));
	writeLe16(header + 32, channels * sizeof(int16_t));
	writeLe16(header + 34, 16);
	memcpy(header + 36, "data", 4);
	writeLe32(header + 40, pcmBytes);

	FILE *output = fopen(destination.c_str(), "wb");
	if(output == nullptr)
		return ImaWavConversion::Failed;
	const bool writeOk =
		fwrite(header, 1, sizeof(header), output) == sizeof(header) &&
		fwrite(pcm.data(), sizeof(int16_t), pcm.size(), output) == pcm.size() &&
		fflush(output) == 0;
	fclose(output);
	if(!writeOk){
		unlink(destination.c_str());
		return ImaWavConversion::Failed;
	}
	return ImaWavConversion::Converted;
}

// Metadata only: MediaMetadataRetriever does not decode the song into RAM.
uint32_t
audioProbeDuration(const char *path)
{
    bool attached=false; JNIEnv *env=getEnv(&attached);
    if(!env) return 0;
    uint32_t duration=0;
    jclass cls=env->FindClass("android/media/MediaMetadataRetriever");
    if(cls && !checkJavaException(env,"music metadata class")) {
        jmethodID ctor=env->GetMethodID(cls,"<init>","()V");
        jmethodID source=env->GetMethodID(cls,"setDataSource","(Ljava/lang/String;)V");
        jmethodID extract=env->GetMethodID(cls,"extractMetadata","(I)Ljava/lang/String;");
        jmethodID release=env->GetMethodID(cls,"release","()V");
        jobject retriever=env->NewObject(cls,ctor);
        jstring value=env->NewStringUTF(path);
        if(retriever && value && !checkJavaException(env,"music metadata ctor")) {
            env->CallVoidMethod(retriever,source,value);
            if(!checkJavaException(env,"music metadata source")) {
                jstring text=(jstring)env->CallObjectMethod(retriever,extract,9);
                if(!checkJavaException(env,"music metadata duration") && text) {
                    const char *chars=env->GetStringUTFChars(text,nullptr);
                    if(chars) { long long ms=strtoll(chars,nullptr,10); if(ms>0 && ms<2147483647LL) duration=(uint32_t)ms; env->ReleaseStringUTFChars(text,chars); }
                    env->DeleteLocalRef(text);
                }
            }
            env->CallVoidMethod(retriever,release);
            checkJavaException(env,"music metadata release");
        }
        if(value) env->DeleteLocalRef(value);
        if(retriever) env->DeleteLocalRef(retriever);
        env->DeleteLocalRef(cls);
    }
    checkJavaException(env,"music metadata");
    releaseEnv(attached); return duration;
}

std::string
audioProbeTitle(const char *path)
{
    bool attached=false; JNIEnv *env=getEnv(&attached); if(!env) return {};
    std::string result;
    jclass cls=env->FindClass("android/media/MediaMetadataRetriever");
    if(cls && !checkJavaException(env,"music title class")) {
        jmethodID ctor=env->GetMethodID(cls,"<init>","()V");
        jmethodID source=env->GetMethodID(cls,"setDataSource","(Ljava/lang/String;)V");
        jmethodID extract=env->GetMethodID(cls,"extractMetadata","(I)Ljava/lang/String;");
        jmethodID release=env->GetMethodID(cls,"release","()V");
        jobject metadata=env->NewObject(cls,ctor); jstring file=env->NewStringUTF(path);
        if(metadata && file && !checkJavaException(env,"music title ctor")) {
            env->CallVoidMethod(metadata,source,file);
            if(!checkJavaException(env,"music title source")) {
                for(int key:{2,1,7}) {
                    std::string part;
                    jstring value=(jstring)env->CallObjectMethod(metadata,extract,key);
                    if(!checkJavaException(env,"music title field") && value) {
                        const char *chars=env->GetStringUTFChars(value,nullptr);
                        if(chars) { part=chars; env->ReleaseStringUTFChars(value,chars); }
                        env->DeleteLocalRef(value);
                    }
                    for(char &c:part) if((unsigned char)c<32) c=' ';
                    auto first=part.find_first_not_of(" \t\r\n"), last=part.find_last_not_of(" \t\r\n");
                    part=first==std::string::npos?"":part.substr(first,last-first+1);
                    if(key==7 && part.empty() && !result.empty()) { const char *name=strrchr(path,'/'); part=name?name+1:path; }
                    if(!part.empty()) { if(!result.empty()) result+=" - "; result+=part.substr(0,960); }
                }
            }
            env->CallVoidMethod(metadata,release); checkJavaException(env,"music title release");
        }
        if(file) env->DeleteLocalRef(file); if(metadata) env->DeleteLocalRef(metadata); env->DeleteLocalRef(cls);
    }
    checkJavaException(env,"music title"); releaseEnv(attached); return result;
}

bool
audioLoadStream(int stream, const char *absolutePath, int positionMs,
	bool loop, bool autoStart)
{
	if(stream < 0 || stream >= kMediaStreamCount || absolutePath == nullptr)
		return false;
	struct stat st{};
	if(stat(absolutePath, &st) != 0 || !S_ISREG(st.st_mode))
		return false;

	MediaStreamState &state = gMediaStreams[stream];
	const uint32_t generation = state.generation.fetch_add(1) + 1;
	NativeStreamMixer::Global().Slot(stream).Deactivate();
	jobject retiredPlayer = nullptr;
	std::string retiredCachePath;
	{
		std::lock_guard<std::mutex> lock(state.mutex);
		retiredPlayer = state.player;
		state.player = nullptr;
		retiredCachePath.swap(state.cachePath);
		state.requestedPlaying = autoStart;
		state.preparing = true;
		state.nativeActive = false;
		state.loop = loop;
		state.positionMs = positionMs < 0 ? 0 : positionMs;
		state.durationMs = 0;
	}
	releasePlayerAsync(retiredPlayer, retiredCachePath);

	const std::string source = absolutePath;
	std::thread([stream, generation, source]() {
		if(runNativeAndroidStream(stream, generation, source))
			return;

		if(gMediaPlayerClass == nullptr){
			MediaStreamState &workerState = gMediaStreams[stream];
			std::lock_guard<std::mutex> lock(workerState.mutex);
			if(generation == workerState.generation.load())
				workerState.preparing = false;
			return;
		}
		MediaStreamState &workerState = gMediaStreams[stream];
		const auto markPreparationFailed = [&workerState, generation]() {
			std::lock_guard<std::mutex> lock(workerState.mutex);
			if(generation == workerState.generation.load())
				workerState.preparing = false;
		};
		std::string decoderPath = source;
		std::string temporary;
		if(isAdf(source)){
			char path[640];
			snprintf(path, sizeof(path), "%s/.libertyvr-radio-%d-%u.mp3",
				gStorageRoot, stream, generation);
			temporary = path;
			if(!decryptAdf(source, temporary)){
				LOGE("could not decrypt radio stream %s", source.c_str());
				markPreparationFailed();
				return;
			}
			decoderPath = temporary;
		}else{
			char path[640];
			snprintf(path, sizeof(path), "%s/.libertyvr-stream-%d-%u.wav",
				gStorageRoot, stream, generation);
			const ImaWavConversion conversion =
				convertImaAdpcmWav(source, path);
			if(conversion == ImaWavConversion::Failed){
				LOGE("could not decode IMA ADPCM stream %s", source.c_str());
				markPreparationFailed();
				return;
			}
			if(conversion == ImaWavConversion::Converted){
				temporary = path;
				decoderPath = temporary;
				LOGI("decoded IMA ADPCM stream %s to PCM", source.c_str());
			}
		}

		bool workerAttached = false;
		JNIEnv *workerEnv = getEnv(&workerAttached);
		if(workerEnv == nullptr){
			if(!temporary.empty()) unlink(temporary.c_str());
			markPreparationFailed();
			return;
		}

		jobject local = workerEnv->NewObject(gMediaPlayerClass, gMediaMethods.ctor);
		jobject player = local ? workerEnv->NewGlobalRef(local) : nullptr;
		if(local) workerEnv->DeleteLocalRef(local);
		bool ok = player != nullptr && !checkJavaException(workerEnv, "MediaPlayer ctor");
		if(ok){
			workerEnv->CallVoidMethod(player, gMediaMethods.setAudioStreamType, 3);
			jstring path = workerEnv->NewStringUTF(decoderPath.c_str());
			workerEnv->CallVoidMethod(player, gMediaMethods.setDataSource, path);
			workerEnv->DeleteLocalRef(path);
			workerEnv->CallVoidMethod(player, gMediaMethods.prepare);
			ok = !checkJavaException(workerEnv, "MediaPlayer prepare");
		}

		if(!ok){
			releasePlayer(workerEnv, player);
			if(!temporary.empty()) unlink(temporary.c_str());
			markPreparationFailed();
			releaseEnv(workerAttached);
			return;
		}

		bool stale = false;
		{
			std::lock_guard<std::mutex> lock(workerState.mutex);
			stale = generation != workerState.generation.load();
			if(!stale){
				workerEnv->CallVoidMethod(player, gMediaMethods.setLooping,
					(jboolean)workerState.loop);
				workerEnv->CallVoidMethod(player, gMediaMethods.setVolume,
					(jfloat)workerState.left, (jfloat)workerState.right);
				if(workerState.positionMs > 0)
					workerEnv->CallVoidMethod(player, gMediaMethods.seekTo,
						(jint)workerState.positionMs);
				workerState.durationMs = workerEnv->CallIntMethod(player,
					gMediaMethods.getDuration);
				workerState.player = player;
				workerState.cachePath = temporary;
				workerState.preparing = false;
				if(workerState.requestedPlaying)
					workerEnv->CallVoidMethod(player, gMediaMethods.start);
				checkJavaException(workerEnv, "MediaPlayer start");
			}
		}
		if(stale){
			releasePlayer(workerEnv, player);
			if(!temporary.empty())
				unlink(temporary.c_str());
		}
		releaseEnv(workerAttached);
	}).detach();
	return true;
}

void audioPlayStream(int stream)
{
	if(stream < 0 || stream >= kMediaStreamCount) return;
	if(NativeStreamMixer::Global().IsActive(stream)){
		NativeStreamMixer::Global().SetPaused(stream, false);
		return;
	}
	MediaStreamState &state = gMediaStreams[stream];
	bool attached = false; JNIEnv *env = getEnv(&attached);
	if(env){
		std::lock_guard<std::mutex> lock(state.mutex);
		state.requestedPlaying = true;
		if(state.nativeActive) NativeStreamMixer::Global().SetPaused(stream, false);
		else if(state.player) env->CallVoidMethod(state.player, gMediaMethods.start);
		checkJavaException(env, "audioPlay");
	}
	releaseEnv(attached);
}

void audioPauseStream(int stream, bool pause)
{
	if(stream < 0 || stream >= kMediaStreamCount) return;
	if(NativeStreamMixer::Global().IsActive(stream)){
		NativeStreamMixer::Global().SetPaused(stream, pause);
		return;
	}
	MediaStreamState &state = gMediaStreams[stream];
	bool attached = false; JNIEnv *env = getEnv(&attached);
	if(env){
		std::lock_guard<std::mutex> lock(state.mutex);
		state.requestedPlaying = !pause;
		if(state.nativeActive) NativeStreamMixer::Global().SetPaused(stream, pause);
		else if(state.player) env->CallVoidMethod(state.player,
			pause ? gMediaMethods.pause : gMediaMethods.start);
		checkJavaException(env, "audioPause");
	}
	releaseEnv(attached);
}

void audioStopStream(int stream)
{
	if(stream < 0 || stream >= kMediaStreamCount) return;
	MediaStreamState &state = gMediaStreams[stream];
	state.generation.fetch_add(1);
	NativeStreamMixer::Global().Slot(stream).Deactivate();
	jobject retiredPlayer = nullptr;
	std::string retiredCachePath;
	{
		std::lock_guard<std::mutex> lock(state.mutex);
		state.requestedPlaying = false;
		state.preparing = false;
		state.nativeActive = false;
		retiredPlayer = state.player;
		state.player = nullptr;
		retiredCachePath.swap(state.cachePath);
	}
	releasePlayerAsync(retiredPlayer, retiredCachePath);
}

void audioSetStreamVolume(int stream, float left, float right)
{
	if(stream < 0 || stream >= kMediaStreamCount) return;
	const float nl = std::max(0.0f, std::min(1.25f, left));
	const float nr = std::max(0.0f, std::min(1.25f, right));
	const float cl = std::min(1.0f, nl);
	const float cr = std::min(1.0f, nr);
	if(NativeStreamMixer::Global().IsActive(stream)){
		NativeStreamMixer::Global().SetVolume(stream, nl, nr);
		return;
	}
	MediaStreamState &state = gMediaStreams[stream];
	{
		std::lock_guard<std::mutex> lock(state.mutex);
		state.left = cl;
		state.right = cr;
		if(state.nativeActive){
			NativeStreamMixer::Global().SetVolume(stream, nl, nr);
			return;
		}
		if(!state.player) return;
	}
	bool attached = false; JNIEnv *env = getEnv(&attached);
	if(env){
		std::lock_guard<std::mutex> lock(state.mutex);
		if(state.player) env->CallVoidMethod(state.player, gMediaMethods.setVolume,
			(jfloat)state.left, (jfloat)state.right);
		checkJavaException(env, "audioSetVolume");
	}
	releaseEnv(attached);
}

void audioSetStreamLoop(int stream, bool loop)
{
	if(stream < 0 || stream >= kMediaStreamCount) return;
	if(NativeStreamMixer::Global().IsActive(stream)){
		NativeStreamMixer::Global().SetLoop(stream, loop);
		return;
	}
	MediaStreamState &state = gMediaStreams[stream];
	bool attached = false; JNIEnv *env = getEnv(&attached);
	if(env){
		std::lock_guard<std::mutex> lock(state.mutex);
		state.loop = loop;
		if(state.nativeActive) NativeStreamMixer::Global().SetLoop(stream, loop);
		else if(state.player) env->CallVoidMethod(state.player,
			gMediaMethods.setLooping, (jboolean)loop);
		checkJavaException(env, "audioSetLoop");
	}
	releaseEnv(attached);
}

int audioGetStreamPosition(int stream)
{
	if(stream < 0 || stream >= kMediaStreamCount) return 0;
	if(NativeStreamMixer::Global().IsActive(stream))
		return NativeStreamMixer::Global().PositionMs(stream);
	MediaStreamState &state = gMediaStreams[stream];
	bool attached = false; JNIEnv *env = getEnv(&attached); jint value = 0;
	if(env){
		std::lock_guard<std::mutex> lock(state.mutex);
		if(state.nativeActive)
			value = NativeStreamMixer::Global().PositionMs(stream);
		else if(state.player)
			value = env->CallIntMethod(state.player, gMediaMethods.getCurrentPosition);
		else
			value = state.positionMs;
		checkJavaException(env, "audioGetPosition");
	}
	releaseEnv(attached); return value;
}

int audioGetStreamDuration(int stream)
{
	if(stream < 0 || stream >= kMediaStreamCount) return 0;
	if(NativeStreamMixer::Global().IsActive(stream))
		return NativeStreamMixer::Global().DurationMs(stream);
	std::lock_guard<std::mutex> lock(gMediaStreams[stream].mutex);
	return gMediaStreams[stream].durationMs;
}

bool audioIsStreamPlaying(int stream)
{
	if(stream < 0 || stream >= kMediaStreamCount) return false;
	if(NativeStreamMixer::Global().IsActive(stream))
		return NativeStreamMixer::Global().IsPlaying(stream);
	MediaStreamState &state = gMediaStreams[stream];
	bool attached = false; JNIEnv *env = getEnv(&attached); jboolean value = JNI_FALSE;
	if(env){
		std::lock_guard<std::mutex> lock(state.mutex);
		if(state.preparing)
			value = state.requestedPlaying;
		else if(state.nativeActive)
			value = NativeStreamMixer::Global().IsPlaying(stream) ? JNI_TRUE : JNI_FALSE;
		else if(state.player)
			value = env->CallBooleanMethod(state.player, gMediaMethods.isPlaying);
		checkJavaException(env, "audioIsPlaying");
	}
	releaseEnv(attached); return value == JNI_TRUE;
}

bool audioGetStreamSpectrum(int stream, float outBands[16])
{
	return NativeStreamMixer::Global().GetSpectrum(stream, outBands);
}

void setLanMulticastLock(bool acquire)
{
	std::lock_guard<std::mutex> lk(gNetPlatformMutex);
	if(gJavaVm == nullptr || gActivityRef == nullptr)
		return;
	bool attached = false;
	JNIEnv *env = getEnv(&attached);
	if(env == nullptr)
		return;

	if(acquire){
		if(gWifiMulticastLock == nullptr || gWifiLowLatencyLock == nullptr){
			jclass ctxCls = env->GetObjectClass(gActivityRef);
			jmethodID getAppCtx = ctxCls ? env->GetMethodID(ctxCls, "getApplicationContext", "()Landroid/content/Context;") : nullptr;
			jobject appCtx = getAppCtx ? env->CallObjectMethod(gActivityRef, getAppCtx) : nullptr;
			if(env->ExceptionCheck()) env->ExceptionClear();
			jobject targetCtx = appCtx ? appCtx : gActivityRef;
			jclass tCls = env->GetObjectClass(targetCtx);
			jmethodID getSysSvc = tCls ? env->GetMethodID(tCls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;") : nullptr;
			jstring wifiStr = env->NewStringUTF("wifi");
			jobject wifiMgr = (getSysSvc && wifiStr) ? env->CallObjectMethod(targetCtx, getSysSvc, wifiStr) : nullptr;
			if(env->ExceptionCheck()) env->ExceptionClear();
			if(wifiMgr != nullptr){
				jclass wmCls = env->GetObjectClass(wifiMgr);
				if(gWifiMulticastLock == nullptr){
					jmethodID createLock = wmCls ? env->GetMethodID(wmCls, "createMulticastLock", "(Ljava/lang/String;)Landroid/net/wifi/WifiManager$MulticastLock;") : nullptr;
					jstring tagStr = env->NewStringUTF("lcvr_lan");
					jobject localLock = (createLock && tagStr) ? env->CallObjectMethod(wifiMgr, createLock, tagStr) : nullptr;
					if(env->ExceptionCheck()) env->ExceptionClear();
					if(localLock != nullptr){
						jclass lockCls = env->GetObjectClass(localLock);
						jmethodID setRefCnt = lockCls ? env->GetMethodID(lockCls, "setReferenceCounted", "(Z)V") : nullptr;
						if(setRefCnt)
							env->CallVoidMethod(localLock, setRefCnt, JNI_FALSE);
						if(env->ExceptionCheck()) env->ExceptionClear();
						gWifiMulticastLock = env->NewGlobalRef(localLock);
						if(lockCls) env->DeleteLocalRef(lockCls);
						env->DeleteLocalRef(localLock);
					}
					if(tagStr) env->DeleteLocalRef(tagStr);
				}
				if(gWifiLowLatencyLock == nullptr){
					// Keep Wi-Fi radio awake (WIFI_MODE_FULL_LOW_LATENCY = 4 on API 29+, fallback HIGH_PERF = 3)
					// so an idle host headset sitting on a table answers LAN discovery & ENet packets promptly.
					jmethodID createWifiLock = wmCls ? env->GetMethodID(wmCls, "createWifiLock", "(ILjava/lang/String;)Landroid/net/wifi/WifiManager$WifiLock;") : nullptr;
					jstring wTag = env->NewStringUTF("lcvr_lan_wifi");
					jobject wLock = (createWifiLock && wTag) ? env->CallObjectMethod(wifiMgr, createWifiLock, (jint)4, wTag) : nullptr;
					if(env->ExceptionCheck()){ env->ExceptionClear(); wLock = nullptr; }
					if(wLock == nullptr && createWifiLock && wTag){
						wLock = env->CallObjectMethod(wifiMgr, createWifiLock, (jint)3, wTag);
						if(env->ExceptionCheck()){ env->ExceptionClear(); wLock = nullptr; }
					}
					if(wLock != nullptr){
						jclass wCls = env->GetObjectClass(wLock);
						jmethodID setRefCnt = wCls ? env->GetMethodID(wCls, "setReferenceCounted", "(Z)V") : nullptr;
						if(setRefCnt)
							env->CallVoidMethod(wLock, setRefCnt, JNI_FALSE);
						if(env->ExceptionCheck()) env->ExceptionClear();
						gWifiLowLatencyLock = env->NewGlobalRef(wLock);
						if(wCls) env->DeleteLocalRef(wCls);
						env->DeleteLocalRef(wLock);
					}
					if(wTag) env->DeleteLocalRef(wTag);
				}
				if(wmCls) env->DeleteLocalRef(wmCls);
				env->DeleteLocalRef(wifiMgr);
			}
			if(wifiStr) env->DeleteLocalRef(wifiStr);
			if(tCls) env->DeleteLocalRef(tCls);
			if(appCtx) env->DeleteLocalRef(appCtx);
			if(ctxCls) env->DeleteLocalRef(ctxCls);
		}
		auto acquireLockObj = [&](jobject obj) {
			if(obj == nullptr) return;
			jclass lockCls = env->GetObjectClass(obj);
			jmethodID isHeld = lockCls ? env->GetMethodID(lockCls, "isHeld", "()Z") : nullptr;
			jmethodID acq = lockCls ? env->GetMethodID(lockCls, "acquire", "()V") : nullptr;
			const bool held = isHeld ? (env->CallBooleanMethod(obj, isHeld) == JNI_TRUE) : false;
			if(env->ExceptionCheck()) env->ExceptionClear();
			if(!held && acq){
				env->CallVoidMethod(obj, acq);
				if(env->ExceptionCheck()) env->ExceptionClear();
			}
			if(lockCls) env->DeleteLocalRef(lockCls);
		};
		acquireLockObj(gWifiMulticastLock);
		acquireLockObj(gWifiLowLatencyLock);
	}else{
		auto releaseLockObj = [&](jobject obj) {
			if(obj == nullptr) return;
			jclass lockCls = env->GetObjectClass(obj);
			jmethodID isHeld = lockCls ? env->GetMethodID(lockCls, "isHeld", "()Z") : nullptr;
			jmethodID rel = lockCls ? env->GetMethodID(lockCls, "release", "()V") : nullptr;
			const bool held = isHeld ? (env->CallBooleanMethod(obj, isHeld) == JNI_TRUE) : false;
			if(env->ExceptionCheck()) env->ExceptionClear();
			if(held && rel){
				env->CallVoidMethod(obj, rel);
				if(env->ExceptionCheck()) env->ExceptionClear();
			}
			if(lockCls) env->DeleteLocalRef(lockCls);
		};
		releaseLockObj(gWifiMulticastLock);
		releaseLockObj(gWifiLowLatencyLock);
	}
	releaseEnv(attached);
}

bool ensureRecordAudioPermission()
{
	std::lock_guard<std::mutex> lk(gNetPlatformMutex);
	if(gJavaVm == nullptr || gActivityRef == nullptr)
		return false;
	bool attached = false;
	JNIEnv *env = getEnv(&attached);
	if(env == nullptr)
		return false;

	bool granted = false;
	jclass actCls = env->GetObjectClass(gActivityRef);
	jmethodID checkPerm = actCls ? env->GetMethodID(actCls, "checkSelfPermission", "(Ljava/lang/String;)I") : nullptr;
	jstring permStr = env->NewStringUTF("android.permission.RECORD_AUDIO");
	if(checkPerm && permStr){
		const jint res = env->CallIntMethod(gActivityRef, checkPerm, permStr);
		if(env->ExceptionCheck()) env->ExceptionClear();
		else granted = (res == 0);
	}
	if(!granted && !gMicPermissionRequested && actCls && permStr){
		gMicPermissionRequested = true;
		jmethodID reqPerms = env->GetMethodID(actCls, "requestPermissions", "([Ljava/lang/String;I)V");
		jclass strCls = env->FindClass("java/lang/String");
		if(reqPerms && strCls){
			jobjectArray arr = env->NewObjectArray(1, strCls, permStr);
			if(arr){
				env->CallVoidMethod(gActivityRef, reqPerms, arr, (jint)7001);
				if(env->ExceptionCheck()) env->ExceptionClear();
				env->DeleteLocalRef(arr);
			}
		}
		if(strCls) env->DeleteLocalRef(strCls);
	}
	if(permStr) env->DeleteLocalRef(permStr);
	if(actCls) env->DeleteLocalRef(actCls);
	releaseEnv(attached);
	return granted;
}

const char *storageRoot(void) { return gStorageRoot; }
const char *gameDataRoot(void) { return gGameDataRoot; }

char *
resolveGamePath(char *buffer, size_t bufferSize, const char *relative)
{
	while(*relative == '\\' || *relative == '/')
		relative++;
	const std::string selected=assetvariants::Resolve(gGameDataRoot,relative);
	snprintf(buffer, bufferSize, "%s", selected.c_str());
	for(char *p = buffer; *p; p++)
		if(*p == '\\')
			*p = '/';
	return buffer;
}

// Walks the requested path one component at a time, matching each against the
// real directory entries without regard to case. Only the components that do
// not already exist verbatim cost a directory scan.
bool
resolveGamePathCaseInsensitive(char *buffer, size_t bufferSize, const char *relative)
{
	char normalised[512];
	resolveGamePath(normalised, sizeof(normalised), relative);

	struct stat st;
	if(stat(normalised, &st) == 0){
		snprintf(buffer, bufferSize, "%s", normalised);
		return true;
	}

	std::string resolved = gGameDataRoot;
	const char *cursor = normalised + strlen(gGameDataRoot);
	while(*cursor == '/')
		cursor++;

	std::string remainder = cursor;
	size_t start = 0;
	while(start <= remainder.size()){
		size_t slash = remainder.find('/', start);
		std::string component = remainder.substr(
			start, slash == std::string::npos ? std::string::npos : slash - start);
		if(component.empty() && slash == std::string::npos)
			break;

		std::string candidate = resolved + "/" + component;
		if(stat(candidate.c_str(), &st) != 0){
			DIR *dir = opendir(resolved.c_str());
			if(dir == nullptr)
				return false;
			bool found = false;
			struct dirent *entry;
			while((entry = readdir(dir)) != nullptr){
				if(strcasecmp(entry->d_name, component.c_str()) == 0){
					candidate = resolved + "/" + entry->d_name;
					found = true;
					break;
				}
			}
			closedir(dir);
			if(!found)
				return false;
		}
		resolved = candidate;

		if(slash == std::string::npos)
			break;
		start = slash + 1;
	}

	snprintf(buffer, bufferSize, "%s", resolved.c_str());
	return true;
}

} // namespace platform

// Shared portable INI implementation; keep Android bridge above platform-specific.
#include "ProfileApi.inc"
