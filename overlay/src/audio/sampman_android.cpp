#include "common.h"

#ifdef AUDIO_ANDROID

#include "sampman.h"
#include "AudioManager.h"
#include "MusicManager.h"
#include "QuestMusic.h"
#include "QuestAudio.h"
#include <atomic>
#include "QuestAudioDsp.h"
#include "QuestHrtf.h"
#ifdef __ANDROID__
#include "NativeStreamMixer.h"
#endif
#include "QuestRadioStream.h"
#include "QuestFlacDuration.h"
#include "ModelSets.h"
#include "platform_android.h"

#include "NativeAudioOutput.h"
#include <fcntl.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

cSampleManager SampleManager;
bool _bSampmanInitialised = false;
uint32 BankStartOffset[MAX_SFX_BANKS];
uint32 nNumMP3s = 0;
static tSample *gAndroidSampleTable = nullptr;

#ifndef CHANNEL2D
#define CHANNEL2D MAXCHANNELS
#endif

namespace {

struct AndroidChannel {
	uint32 sample = 0;
	uint32 frameCount = 0;
	uint32 loopStart = 0;
	uint32 loopEnd = 0;
	uint32 loopCount = 1;
	uint32 baseFrequency = DIGITALRATE;
	uint32 frequency = DIGITALRATE;
	uint32 rawVolume = MAX_VOLUME;
	uint32 volume = MAX_VOLUME;
	uint32 pan = 63;
	float x = 0.0f, y = 0.0f, z = 0.0f;
	float minDistance = 25.0f;
	float maxDistance = 100.0f;
	float distanceGain = 1.0f;
	float occlusion = 0.0f;
	QuestHrtf::Filter filter;
	QuestHrtf::FilterCacheKey hrtfKey;
	bool hrtfKeyValid = false;
	bool spatial = true;
	bool reverb = false;
	bool isCutsceneDucked = false;
	bool sourceEnded = false;
	uint32 tailFrames = 0;
	uint32 stopFadeFrames = 0;
	double cursor = 0.0;
	uint32 revision = 0;
	bool valid = false;
	bool playing = false;
};

static AndroidChannel gChannels[MAXCHANNELS + MAX2DCHANNELS];
// Persistent audio-thread-only mix snapshot (avoids 57 KB stack allocation on
// every RT callback burst).
static AndroidChannel gMixSnapshot[MAXCHANNELS + MAX2DCHANNELS];
// Only the AAudio/SDL callback touches convolution, LPF, reverb, and sub-bass state.
static QuestHrtf::History gHrtfHistory[MAXCHANNELS + MAX2DCHANNELS];
static QuestAudioDsp::OnePoleLowPass gOcclusionLpf[MAXCHANNELS + MAX2DCHANNELS];
static QuestAudioDsp::StereoFdnReverb gRoomReverb;
static QuestAudioDsp::SubBassHapticDetector gSubBassHaptic;
static std::atomic<float> gReverbProbe[5] = { 50.0f, 50.0f, 50.0f, 50.0f, 50.0f };
static std::atomic<uint32_t> gReverbProbeVersion{0};
static uint32_t gReverbAppliedVersion = 0;
static std::atomic<float> gPendingSubBassHaptic{0.0f};
static std::atomic<bool> gMonoMode{false};
static std::atomic<bool> gDialogueActive{false};
static float gSfxDialogueDuckGain = 1.0f;
static std::atomic<bool> gCabinOccluded{false};
static std::atomic<bool> gDashboardRadio3D{false};
static std::atomic<float> gDashboardRadioLeft{1.0f};
static std::atomic<float> gDashboardRadioRight{1.0f};
static std::mutex gMixerMutex;
static bool gOutputOpen = false;
static uint8 *gRawSamples = nullptr;
static size_t gRawSize = 0;
static int gRawFd = -1;
static int32 gOutputRate = 48000;
static bool gBankLoaded[MAX_SFX_BANKS] = {};
static uint8 gStreamVolume[MAX_STREAMS] = { MAX_VOLUME, MAX_VOLUME };
static uint8 gStreamPan[MAX_STREAMS] = { 63, 63 };
static uint8 gStreamEffect[MAX_STREAMS] = {};
static bool gStreamLoop[MAX_STREAMS] = {};
static uint32 gTrackLengths[TOTAL_STREAMED_SOUNDS] = {};
static bool gCustomMusic = false;

static int
clampSample(int value)
{
	return value < -32768 ? -32768 : value > 32767 ? 32767 : value;
}

static void
updateDistanceGainOnly(AndroidChannel &channel)
{
	channel.distanceGain = 0.0f;
	if(!std::isfinite(channel.x) || !std::isfinite(channel.y) ||
	   !std::isfinite(channel.z) || !std::isfinite(channel.minDistance) ||
	   !std::isfinite(channel.maxDistance) || channel.maxDistance <= 0.0f)
		return;
	const double distance = std::sqrt(double(channel.x) * channel.x +
		double(channel.y) * channel.y + double(channel.z) * channel.z);
	const double maximum = channel.maxDistance;
	const double minimum = std::max(0.0, std::min(maximum, double(channel.minDistance)));
	if(distance < maximum){
		const double gain = distance <= minimum ? 1.0 :
			(maximum - distance) / (maximum - minimum);
		channel.distanceGain = float(gain * gain);
	}
}

static void
updatePanAndDistanceLocked(AndroidChannel &channel)
{
	// EXTERNAL_3D_SOUND supplies emitting volume, not distance-scaled volume.
	// Keep that gain separate so movement/range changes never compound a fade.
	updateDistanceGainOnly(channel);
	channel.pan = 63;
	if(!std::isfinite(channel.x) || !std::isfinite(channel.y) || !std::isfinite(channel.z))
		return;
	const double distance = std::sqrt(double(channel.x) * channel.x +
		double(channel.y) * channel.y + double(channel.z) * channel.z);
	// Pan by direction, independently of the attenuation radius. Frontend
	// stereo pairs use positions at +/-1000 with a 100000-unit radius: dividing
	// by that radius collapses both halves to the centre and blends their phase.
	// Synthetic frontend positions encode pan directly. World listener X is
	// LEFT-positive, as in TranslateEntity; HRTFs handle its handedness below.
	const float normal = distance > 0.01 ?
		float(std::max(-1.0, std::min(1.0, channel.x / distance))) : 0.0f;
	channel.pan = uint32(std::max(0.0f, std::min(127.0f, 63.0f + normal * 64.0f)));
}

static inline uint32
wrapSampleIndex(int64 idx, uint32 loopStart, uint32 loopEnd, uint32 loopCount)
{
	if(idx < 0)
		return 0;
	const uint32 u = uint32(idx);
	if(u < loopEnd)
		return u;
	if(loopCount != 1 && loopStart < loopEnd)
		return loopStart + ((u - loopEnd) % (loopEnd - loopStart));
	return loopEnd > 0 ? loopEnd - 1 : 0;
}

static void
mixBlock(int32_t *mix, int32_t numFrames)
{
	// Never hold the control mutex while mixing a complete AAudio burst.
	// Copy into a persistent audio-thread-only snapshot (no 57 KB stack frame).
	{
		std::lock_guard<std::mutex> lock(gMixerMutex);
		memcpy(gMixSnapshot, gChannels, sizeof(gMixSnapshot));
	}

	// Refresh FDN room reverb parameters if the 5-ray acoustic probe updated.
	const uint32_t probeVer = gReverbProbeVersion.load(std::memory_order_acquire);
	if(probeVer != gReverbAppliedVersion){
		gReverbAppliedVersion = probeVer;
		float probe[5];
		for(int i = 0; i < 5; ++i)
			probe[i] = gReverbProbe[i].load(std::memory_order_relaxed);
		gRoomReverb.ConfigureFromProbe(probe);
	}

	const bool monoMode = gMonoMode.load(std::memory_order_relaxed);
	const bool dialogueNow = gDialogueActive.load(std::memory_order_relaxed);
	const float targetDuck = dialogueNow ? 0.53f : 1.0f;
	gSfxDialogueDuckGain += (targetDuck - gSfxDialogueDuckGain) * (dialogueNow ? 0.12f : 0.04f);
	const float sfxDuck = gSfxDialogueDuckGain;

	// Reverb stereo send buffer (audio-thread-only static to stay off the RT stack).
	static float gReverbSendL[1024];
	static float gReverbSendR[1024];
	const bool reverbActive = gRoomReverb.IsActive();
	if(reverbActive){
		std::fill_n(gReverbSendL, numFrames, 0.0f);
		std::fill_n(gReverbSendR, numFrames, 0.0f);
	}

	for(size_t channelIndex = 0; channelIndex < ARRAY_SIZE(gMixSnapshot); ++channelIndex){
		AndroidChannel &channel = gMixSnapshot[channelIndex];
		if(!channel.playing || !channel.valid || channel.frameCount == 0)
			continue;
		QuestHrtf::History &history = gHrtfHistory[channelIndex];
		QuestAudioDsp::OnePoleLowPass &lpf = gOcclusionLpf[channelIndex];
		if(history.revision != channel.revision){
			history.Reset(channel.revision, channel.filter);
			lpf.Reset();
		}
		// Keep wall/cabin occlusion (LPF + broadband gain) separate from pure-LPF
		// distance air absorption so far sources roll off treble without double-attenuating.
		float wallOcclusion = channel.spatial ? channel.occlusion : 0.0f;
		float airAlpha = 1.0f;
		if(channel.spatial){
			const float distSq = channel.x * channel.x + channel.y * channel.y + channel.z * channel.z;
			if(gCabinOccluded.load(std::memory_order_relaxed) && distSq > 1.8f * 1.8f)
				wallOcclusion = std::max(wallOcclusion, 0.55f);
			if(distSq > 35.0f * 35.0f)
				airAlpha = QuestAudioDsp::ComputeAirAbsorptionAlpha(std::sqrt(distSq), float(gOutputRate));
		}
		const QuestAudioDsp::OcclusionParams occ =
			QuestAudioDsp::ComputeOcclusionParams(wallOcclusion, float(gOutputRate));
		const float finalLpfAlpha = std::min(occ.alpha, airAlpha);

		const int16_t *samples = reinterpret_cast<const int16_t *>(
			gRawSamples + gAndroidSampleTable[channel.sample].nOffset);

		const float duckMul = channel.spatial ? sfxDuck : 1.0f;
		const float volume = float(channel.volume) / float(MAX_VOLUME) * channel.distanceGain * duckMul;
		const float leftPan = channel.pan <= 63 ? 1.0f :
			float(127 - channel.pan) / 64.0f;
		const float rightPan = channel.pan >= 63 ? 1.0f :
			float(channel.pan) / 63.0f;
		const double step = std::max(1u, channel.frequency) /
			double(std::max(1, gOutputRate));
		uint32 loopEnd = channel.loopEnd == 0 ||
			channel.loopEnd > channel.frameCount ?
			channel.frameCount : channel.loopEnd;
		uint32 loopStart = std::min(channel.loopStart, loopEnd);
		const bool sendReverb = reverbActive && channel.reverb && channel.spatial;

		for(int32 frame = 0; frame < numFrames; ++frame){
			uint32 index = uint32(channel.cursor);
			if(!channel.sourceEnded && index >= loopEnd){
				if(channel.loopCount == 1){
					channel.sourceEnded = true;
					channel.tailFrames = channel.filter.active ? QuestHrtf::Taps : 0;
					if(channel.tailFrames == 0){
						channel.playing = false;
						break;
					}
				}
				else{
					if(channel.loopCount > 1)
						channel.loopCount--;
					channel.cursor = double(loopStart) +
						(channel.cursor - double(loopEnd));
					index = uint32(channel.cursor);
					if(index >= channel.frameCount)
						index = loopStart;
				}
			}

			// 4-point Catmull-Rom / Hermite cubic resampling cleans up high-frequency
			// imaging artifacts in 6-22 kHz GTA III SFX before KEMAR pinna filtering.
			float sample = 0.0f;
			if(!channel.sourceEnded){
				const uint32 idxM1 = (index > 0) ? (index - 1) :
					(channel.loopCount != 1 && loopStart < loopEnd ? loopEnd - 1 : 0);
				const uint32 idx1 = wrapSampleIndex(int64(index) + 1, loopStart, loopEnd, channel.loopCount);
				const uint32 idx2 = wrapSampleIndex(int64(index) + 2, loopStart, loopEnd, channel.loopCount);
				const float frac = float(channel.cursor - double(index));
				sample = QuestAudioDsp::HermiteInterpolate(
					float(samples[idxM1]), float(samples[index]),
					float(samples[idx1]), float(samples[idx2]), frac);
			}
			// Always update the 1-pole LPF state (even when alpha == 1.0) to eliminate
			// threshold clicks at 1.8 m cabin / 35 m air absorption boundaries.
			sample = lpf.Process(sample, finalLpfAlpha) * occ.gain;

			// 3 ms de-zippering fade-out on StopChannel prevents abrupt mute clicks.
			float stopFade = 1.0f;
			if(channel.stopFadeFrames > 0){
				stopFade = float(channel.stopFadeFrames) / 144.0f;
				if(--channel.stopFadeFrames == 0){
					channel.playing = false;
					break;
				}
			}

			float leftSample = sample * leftPan, rightSample = sample * rightPan;
			if(channel.filter.active)
				history.Process(sample, channel.filter, leftSample, rightSample);
			if(monoMode){
				const float m = 0.5f * (leftSample + rightSample);
				leftSample = m;
				rightSample = m;
			}
			const float finalVol = volume * stopFade;
			const float lOut = leftSample * finalVol;
			const float rOut = rightSample * finalVol;
			mix[frame * 2] += int32_t(lOut);
			mix[frame * 2 + 1] += int32_t(rOut);
			if(sendReverb){
				gReverbSendL[frame] += lOut;
				gReverbSendR[frame] += rOut;
			}
			if(!channel.sourceEnded)
				channel.cursor += step;
			else if(--channel.tailFrames == 0){
				channel.playing = false;
				break;
			}
		}
	}

	if(reverbActive){
		for(int32 frame = 0; frame < numFrames; ++frame){
			float wetL = 0.0f, wetR = 0.0f;
			gRoomReverb.Process(gReverbSendL[frame], gReverbSendR[frame], wetL, wetR);
			if(monoMode){
				const float m = 0.5f * (wetL + wetR);
				wetL = m;
				wetR = m;
			}
			mix[frame * 2] += int32_t(wetL);
			mix[frame * 2 + 1] += int32_t(wetR);
		}
	}

#ifdef __ANDROID__
	// Mix native C++ decoded streams (radio, mission dialogue, cutscenes, LovePad)
	// directly into the AAudio 32-bit stereo bus so they share smooth dialogue
	// ducking, real-time 16-band spectrum capture, soft-knee limiting, and
	// sub-bass audio-haptics with SFX.
	NativeStreamMixer::Global().MixIntoBus(mix, numFrames, monoMode);
#endif

	// Commit only playback progress.  A revision change means the game thread
	// reinitialised, restarted, stopped, or changed loop semantics while this
	// snapshot was being mixed, so its newer state must win.
	{
		std::lock_guard<std::mutex> lock(gMixerMutex);
		for(size_t i = 0; i < ARRAY_SIZE(gChannels); ++i){
			AndroidChannel &live = gChannels[i];
			const AndroidChannel &mixed = gMixSnapshot[i];
			if(live.revision != mixed.revision || !live.valid)
				continue;
			live.cursor = mixed.cursor;
			live.loopCount = mixed.loopCount;
			live.playing = mixed.playing;
			live.sourceEnded = mixed.sourceEnded;
			live.tailFrames = mixed.tailFrames;
			live.stopFadeFrames = mixed.stopFadeFrames;
		}
	}
}

static int32_t
audioCallback(void *, void *audioData, int32_t numFrames)
{
	int16_t *output = static_cast<int16_t *>(audioData);
	constexpr int32_t BlockFrames = 1024;
	int32_t mix[BlockFrames * 2];
	float peakBass = 0.0f;
	while(numFrames > 0){
		const int32_t frames = std::min(numFrames, BlockFrames);
		std::fill_n(mix, frames * 2, 0);
		mixBlock(mix, frames);
		// Opposite-polarity voices can cancel even after a partial sum overloads.
		// Apply soft-knee limiting above -2.5 dBFS and feed <120 Hz audio-haptic detector.
		for(int32_t f = 0; f < frames; ++f){
			const int16_t l = QuestAudioDsp::SoftClipSample(mix[f * 2]);
			const int16_t r = QuestAudioDsp::SoftClipSample(mix[f * 2 + 1]);
			*output++ = l;
			*output++ = r;
			const float monoNorm = (float(l) + float(r)) * (0.5f / 32768.0f);
			const float bass = gSubBassHaptic.ProcessSample(monoNorm);
			if(bass > peakBass)
				peakBass = bass;
		}
		numFrames -= frames;
	}
	if(peakBass > 0.0f){
		float prev = gPendingSubBassHaptic.load(std::memory_order_relaxed);
		while(peakBass > prev && !gPendingSubBassHaptic.compare_exchange_weak(prev, peakBass, std::memory_order_relaxed)){}
	}
	return 0;
}

static bool
openOutput()
{
    gOutputRate = 48000;
    gOutputOpen = NativeAudioOutput::Open(audioCallback, nullptr);
    return gOutputOpen;
}
static void
closeOutput()
{
    if(gOutputOpen) NativeAudioOutput::Close();
    gOutputOpen = false;
}

static bool
hasAdfExtension(const char *path)
{
	const size_t length = strlen(path);
	return length >= 4 && strcasecmp(path + length - 4, ".adf") == 0;
}

static uint32
estimateMp3Length(const char *path)
{
	FILE *file = fopen(path, "rb");
	if(file == nullptr)
		return 0;
	struct stat st{};
	fstat(fileno(file), &st);
	uint8 data[65536];
	const size_t count = fread(data, 1, sizeof(data), file);
	fclose(file);
	const bool encrypted = hasAdfExtension(path);
	if(encrypted)
		for(size_t i = 0; i < count; ++i)
			data[i] ^= 0x22;

	static const int mpeg1Bitrates[16] =
		{ 0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0 };
	static const int mpeg2Bitrates[16] =
		{ 0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0 };
	for(size_t i = 0; i + 4 <= count; ++i){
		const uint32 h = uint32(data[i]) << 24 | uint32(data[i+1]) << 16 |
			uint32(data[i+2]) << 8 | data[i+3];
		if((h & 0xFFE00000u) != 0xFFE00000u)
			continue;
		const int version = (h >> 19) & 3;
		const int layer = (h >> 17) & 3;
		const int bitrateIndex = (h >> 12) & 15;
		if(version == 1 || layer != 1 || bitrateIndex == 0 || bitrateIndex == 15)
			continue;
		const int kbps = version == 3 ?
			mpeg1Bitrates[bitrateIndex] : mpeg2Bitrates[bitrateIndex];
		if(kbps > 0 && st.st_size > 0)
			return uint32((uint64(st.st_size) * 8u) / uint64(kbps));
	}
	return 0;
}

static bool
resolveStreamPath(char *path, size_t capacity, unsigned int file)
{
    if(ModelSets::GetOriginalXboxAudioPath(StreamedNameTable[file], path, capacity)) return true;
    return QuestResolveRadioStream(path, capacity, StreamedNameTable[file],
        file < STREAMED_SOUND_RADIO_MP3_PLAYER,
        platform::resolveGamePathCaseInsensitive);
}

static void
applyStreamVolume(uint8 stream)
{
	if(stream >= MAX_STREAMS)
		return;
	// SetStreamedVolumeAndPan stores an already game-scaled gain below; this
	// helper only turns its 0..127 level and pan into MediaPlayer L/R gains.
	const float gain = float(gStreamVolume[stream]) / float(MAX_VOLUME);
	float left = gain * (gStreamPan[stream] <= 63 ? 1.0f :
		float(127 - gStreamPan[stream]) / 64.0f);
	float right = gain * (gStreamPan[stream] >= 63 ? 1.0f :
		float(gStreamPan[stream]) / 63.0f);
	if(stream == 0 && gDashboardRadio3D.load(std::memory_order_relaxed)){
		left = std::min(1.0f, std::max(0.0f, left * gDashboardRadioLeft.load(std::memory_order_relaxed)));
		right = std::min(1.0f, std::max(0.0f, right * gDashboardRadioRight.load(std::memory_order_relaxed)));
	}
	// On Android MediaPlayer fallback, apply ~7 dB ducking to car radio (stream 0)
	// while mission dialogue (stream 1) is actively playing. Native C++ streams
	// already apply smooth per-block ducking inside NativeStreamMixer::MixIntoBus.
#ifdef __ANDROID__
	if(stream == 0 && gDialogueActive.load(std::memory_order_relaxed) &&
	   !NativeStreamMixer::Global().IsActive(0)){
		left *= 0.45f;
		right *= 0.45f;
	}
#endif
	platform::audioSetStreamVolume(stream, left, right);
}

} // namespace

void
QuestAudio::SetChannel2D(unsigned int channel, bool is2D)
{
	if(channel >= MAXCHANNELS) return;
	float x = 0.0f, y = 0.0f, z = 0.0f;
	uint32_t prevVersion = 0;
	QuestHrtf::FilterCacheKey nextKey;
	bool needsBuild = true;
	{
		std::lock_guard<std::mutex> lock(gMixerMutex);
		AndroidChannel &out = gChannels[channel];
		out.spatial = !is2D;
		if(is2D)
			out.occlusion = 0.0f;
		x = out.x;
		y = out.y;
		z = out.z;
		prevVersion = out.filter.version;
		updatePanAndDistanceLocked(out);
		nextKey = QuestHrtf::MakeFilterCacheKey(x, y, z, !is2D);
		if(out.hrtfKeyValid && out.hrtfKey == nextKey)
			needsBuild = false;
	}
	if(!needsBuild)
		return;
	// Build HRIR filter outside gMixerMutex to avoid stalling the RT audio thread.
	QuestHrtf::Filter built;
	built.version = prevVersion;
	QuestHrtf::Build(built, x, y, z, !is2D, false);
	{
		std::lock_guard<std::mutex> lock(gMixerMutex);
		if(gChannels[channel].spatial == !is2D){
			gChannels[channel].filter = built;
			gChannels[channel].hrtfKey = nextKey;
			gChannels[channel].hrtfKeyValid = true;
		}
	}
}

void
QuestAudio::SetChannelOcclusion(unsigned int channel, float occlusion)
{
	if(channel >= MAXCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].occlusion =
		std::isfinite(occlusion) ? std::max(0.0f, std::min(1.0f, occlusion)) : 0.0f;
}

void
QuestAudio::SetCabinOcclusion(bool closedCabin)
{
	gCabinOccluded.store(closedCabin, std::memory_order_relaxed);
}

void
QuestAudio::SetRoomReverbProbe(const float distances[5])
{
	if(!distances) return;
	for(int i = 0; i < 5; ++i)
		gReverbProbe[i].store(distances[i], std::memory_order_relaxed);
	gReverbProbeVersion.fetch_add(1, std::memory_order_release);
}

float
QuestAudio::ConsumeSubBassHapticLevel()
{
	return gPendingSubBassHaptic.exchange(0.0f, std::memory_order_relaxed);
}

void
QuestAudio::SetDashboardRadio3DEnabled(bool enabled)
{
	const bool prev = gDashboardRadio3D.exchange(enabled, std::memory_order_relaxed);
	if(prev != enabled){
		if(!enabled){
			gDashboardRadioLeft.store(1.0f, std::memory_order_relaxed);
			gDashboardRadioRight.store(1.0f, std::memory_order_relaxed);
		}
		applyStreamVolume(0);
	}
}

bool
QuestAudio::IsDashboardRadio3DEnabled()
{
	return gDashboardRadio3D.load(std::memory_order_relaxed);
}

void
QuestAudio::SetDashboardRadioBalance(float leftGain, float rightGain)
{
	const float clampedL = std::isfinite(leftGain) ? std::min(1.25f, std::max(0.0f, leftGain)) : 1.0f;
	const float clampedR = std::isfinite(rightGain) ? std::min(1.25f, std::max(0.0f, rightGain)) : 1.0f;
	const float prevL = gDashboardRadioLeft.load(std::memory_order_relaxed);
	const float prevR = gDashboardRadioRight.load(std::memory_order_relaxed);
	if(std::fabs(clampedL - prevL) > 0.01f || std::fabs(clampedR - prevR) > 0.01f){
		gDashboardRadioLeft.store(clampedL, std::memory_order_relaxed);
		gDashboardRadioRight.store(clampedR, std::memory_order_relaxed);
		if(gDashboardRadio3D.load(std::memory_order_relaxed))
			applyStreamVolume(0);
	}
}

cSampleManager::cSampleManager(void)
{
	memset(m_aSamples, 0, sizeof(m_aSamples));
	memset(m_aAudioProviders, 0, sizeof(m_aAudioProviders));
	m_nEffectsVolume = MAX_VOLUME;
	m_nMusicVolume = MAX_VOLUME;
	m_nEffectsFadeVolume = MAX_VOLUME;
	m_nMusicFadeVolume = MAX_VOLUME;
	m_nMonoMode = 0;
	m_bInitialised = false;
	gAndroidSampleTable = m_aSamples;
}

cSampleManager::~cSampleManager(void) { Terminate(); }

void cSampleManager::SetSpeakerConfig(int32) {}
uint32 cSampleManager::GetMaximumSupportedChannels(void) { return MAXCHANNELS; }
uint32 cSampleManager::GetNum3DProvidersAvailable(void) { return 1; }
void cSampleManager::SetNum3DProvidersAvailable(uint32) {}
char *cSampleManager::Get3DProviderName(uint8)
{
	static char name[] = "Native spatial mixer";
	return name;
}
void cSampleManager::Set3DProviderName(uint8, char *) {}
int8 cSampleManager::GetCurrent3DProviderIndex(void) { return 0; }
int8 cSampleManager::SetCurrent3DProvider(uint8) { return 0; }
bool8 cSampleManager::IsMP3RadioChannelAvailable(void) { return QuestMusic::Available(); }
void cSampleManager::ReleaseDigitalHandle(void) {}
void cSampleManager::ReacquireDigitalHandle(void) {}

bool8
cSampleManager::Initialise(void)
{
	if(_bSampmanInitialised)
		return true;
	m_nEffectsVolume = m_nMusicVolume = MAX_VOLUME;
	m_nEffectsFadeVolume = m_nMusicFadeVolume = MAX_VOLUME;
	m_nMonoMode = 0;
	for(int i = 0; i < TOTAL_AUDIO_SAMPLES; ++i){
		m_aSamples[i].nFrequency = MAX_FREQ;
		m_aSamples[i].nLoopEnd = -1;
	}
	if(!InitialiseSampleBanks()){
		LOGE("Native audio: sfx.RAW/SDT could not be opened");
		return false;
	}

	for(int i = 0; i < TOTAL_STREAMED_SOUNDS; ++i){
		char path[768];
		if(resolveStreamPath(path, sizeof(path), i)){
            const char *extension = strrchr(path, '.');
            gTrackLengths[i] = extension && strcasecmp(extension, ".flac") == 0 ? QuestFlacDuration(path) :
                extension && strcasecmp(extension, ".m4a") == 0 ?
                platform::audioProbeDuration(path) : estimateMp3Length(path);
        }
		if(gTrackLengths[i] == 0)
			gTrackLengths[i] = i <= STREAMED_SOUND_RADIO_POLICE ?
				60u * 60u * 1000u : 10u * 60u * 1000u;
	}
	if(!openOutput())
		return false;
	gBankLoaded[SFX_BANK_0] = true;
	gBankLoaded[SFX_BANK_PED_COMMENTS] = true;
	m_bInitialised = true;
	_bSampmanInitialised = true;
	QuestMusic::Initialise();
	LOGI("Native spatial audio backend initialised");
	return true;
}

void
cSampleManager::Terminate(void)
{
	QuestMusic::Terminate();
	gCustomMusic = false;
	if(!_bSampmanInitialised && gRawSamples == nullptr)
		return;
	for(int i = 0; i < MAX_STREAMS; ++i)
		platform::audioStopStream(i);
	closeOutput();
	if(gRawSamples != nullptr){
#ifdef _WIN32
        free(gRawSamples);
#else
		munmap(gRawSamples, gRawSize);
#endif
		gRawSamples = nullptr;
		gRawSize = 0;
	}
	if(gRawFd >= 0){
		close(gRawFd);
		gRawFd = -1;
	}
	m_bInitialised = false;
	_bSampmanInitialised = false;
}

bool8 cSampleManager::CheckForAnAudioFileOnCD(void) { return gRawSamples != nullptr; }
char cSampleManager::GetCDAudioDriveLetter(void) { return '\0'; }
void cSampleManager::UpdateEffectsVolume(void)
{
	std::lock_guard<std::mutex> lock(gMixerMutex);
	for(size_t i = 0; i < ARRAY_SIZE(gChannels); ++i){
		AndroidChannel &ch = gChannels[i];
		if(!ch.valid) continue;
		uint32 vol = ch.rawVolume;
		if(ch.isCutsceneDucked)
			vol >>= 2;
		vol = m_nEffectsFadeVolume * vol * m_nEffectsVolume >> 14;
		ch.volume = std::min<uint32>(vol, MAX_VOLUME);
	}
}
void cSampleManager::SetEffectsMasterVolume(uint8 volume)
{
	m_nEffectsVolume = volume;
	UpdateEffectsVolume();
}
void cSampleManager::SetMusicMasterVolume(uint8 volume) { m_nMusicVolume = volume; }
void cSampleManager::SetEffectsFadeVolume(uint8 volume)
{
	m_nEffectsFadeVolume = volume;
	UpdateEffectsVolume();
}
void cSampleManager::SetMusicFadeVolume(uint8 volume) { m_nMusicFadeVolume = volume; }
void cSampleManager::SetMonoMode(bool8 mode)
{
	m_nMonoMode = mode;
	gMonoMode.store(mode != 0, std::memory_order_relaxed);
}

bool8
cSampleManager::LoadSampleBank(uint8 bank)
{
	if(bank >= MAX_SFX_BANKS || gRawSamples == nullptr)
		return false;
	gBankLoaded[bank] = true;
	return true;
}

void cSampleManager::UnloadSampleBank(uint8 bank)
{
	if(bank < MAX_SFX_BANKS) gBankLoaded[bank] = false;
}
int8 cSampleManager::IsSampleBankLoaded(uint8 bank)
{
	return bank < MAX_SFX_BANKS && gBankLoaded[bank];
}
uint8 cSampleManager::IsPedCommentLoaded(uint32 comment)
{
	return comment < TOTAL_AUDIO_SAMPLES && gRawSamples != nullptr;
}
int32 cSampleManager::_GetPedCommentSlot(uint32) { return 0; }
bool8 cSampleManager::LoadPedComment(uint32 comment)
{
	return IsPedCommentLoaded(comment);
}
int32 cSampleManager::GetBankContainingSound(uint32 offset)
{
	if(offset >= BankStartOffset[SFX_BANK_PED_COMMENTS]) return SFX_BANK_PED_COMMENTS;
	if(offset >= BankStartOffset[SFX_BANK_0]) return SFX_BANK_0;
	return INVALID_SFX_BANK;
}
uint32 cSampleManager::GetSampleBaseFrequency(uint32 sample)
{
	return sample < TOTAL_AUDIO_SAMPLES ? m_aSamples[sample].nFrequency : 0;
}
uint32 cSampleManager::GetSampleLoopStartOffset(uint32 sample)
{
	return sample < TOTAL_AUDIO_SAMPLES ? m_aSamples[sample].nLoopStart : 0;
}
int32 cSampleManager::GetSampleLoopEndOffset(uint32 sample)
{
	return sample < TOTAL_AUDIO_SAMPLES ? m_aSamples[sample].nLoopEnd : -1;
}
uint32 cSampleManager::GetSampleLength(uint32 sample)
{
	return sample < TOTAL_AUDIO_SAMPLES ? m_aSamples[sample].nSize / 2 : 0;
}
bool8 cSampleManager::UpdateReverb(void) { return true; }
void cSampleManager::SetChannelReverbFlag(uint32 channel, uint8 reverb)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].reverb = reverb != 0;
}

bool8
cSampleManager::InitialiseChannel(uint32 channel, uint32 sfx, uint8 bank)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS ||
	   sfx >= TOTAL_AUDIO_SAMPLES || !IsSampleBankLoaded(bank))
		return false;
	const tSample &sample = m_aSamples[sfx];
	if(sample.nOffset < 0 || sample.nSize < 2 ||
	   uint64(sample.nOffset) + sample.nSize > gRawSize)
		return false;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	AndroidChannel &out = gChannels[channel];
	const uint32 revision = out.revision + 1;
	out = AndroidChannel{};
	out.revision = revision;
	out.sample = sfx;
	out.frameCount = sample.nSize / 2;
	out.loopEnd = out.frameCount;
	out.baseFrequency = sample.nFrequency > 0 ? sample.nFrequency : DIGITALRATE;
	out.frequency = out.baseFrequency;
	out.valid = true;
	out.spatial = channel < MAXCHANNELS;
	return true;
}

void
cSampleManager::SetChannelEmittingVolume(uint32 channel, uint32 volume)
{
	if(channel >= MAXCHANNELS) return;
	const uint32 raw = std::min<uint32>(volume, MAX_VOLUME);
	const bool cutscene = MusicManager.GetMusicMode() == MUSICMODE_CUTSCENE;
	uint32 scaled = cutscene ? (raw >> 2) : raw;
	scaled = m_nEffectsFadeVolume * scaled * m_nEffectsVolume >> 14;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].rawVolume = raw;
	gChannels[channel].isCutsceneDucked = cutscene;
	gChannels[channel].volume = std::min<uint32>(scaled, MAX_VOLUME);
}

void
cSampleManager::SetChannel3DPosition(uint32 channel, float x, float y, float z)
{
	if(channel >= MAXCHANNELS) return;
	bool spatial = true;
	uint32_t prevVersion = 0;
	QuestHrtf::FilterCacheKey nextKey;
	bool needsBuild = true;
	{
		std::lock_guard<std::mutex> lock(gMixerMutex);
		AndroidChannel &out = gChannels[channel];
		out.x = x;
		out.y = y;
		out.z = z;
		spatial = out.spatial;
		prevVersion = out.filter.version;
		updatePanAndDistanceLocked(out);
		nextKey = QuestHrtf::MakeFilterCacheKey(x, y, z, spatial);
		if(out.hrtfKeyValid && out.hrtfKey == nextKey)
			needsBuild = false;
	}
	if(!needsBuild)
		return;
	// Run minimum-phase HRIR interpolation completely outside gMixerMutex so the
	// real-time AAudio/SDL mixer never waits on game-thread filter builds.
	QuestHrtf::Filter built;
	built.version = prevVersion;
	QuestHrtf::Build(built, x, y, z, spatial, false);
	{
		std::lock_guard<std::mutex> lock(gMixerMutex);
		if(gChannels[channel].spatial == spatial){
			gChannels[channel].filter = built;
			gChannels[channel].hrtfKey = nextKey;
			gChannels[channel].hrtfKeyValid = true;
		}
	}
}
void cSampleManager::SetChannel3DDistances(uint32 channel, float maxDist, float minDist)
{
	if(channel >= MAXCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	AndroidChannel &out = gChannels[channel];
	// The game resubmits the same ranges alongside moving-source positions.
	if(out.maxDistance == maxDist && out.minDistance == minDist) return;
	out.maxDistance = maxDist;
	out.minDistance = minDist;
	// Distance range changes never alter bearing: recompute distanceGain only.
	updateDistanceGainOnly(out);
}
void cSampleManager::SetChannelVolume(uint32 channel, uint32 volume)
{
	if(channel != CHANNEL2D) return;
	const uint32 raw = std::min<uint32>(volume, MAX_VOLUME);
	const uint32 scaled = m_nEffectsFadeVolume * raw * m_nEffectsVolume >> 14;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].rawVolume = raw;
	gChannels[channel].isCutsceneDucked = false;
	gChannels[channel].volume = std::min<uint32>(scaled, MAX_VOLUME);
}
void cSampleManager::SetChannelPan(uint32 channel, uint32 pan)
{
	if(channel != CHANNEL2D) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].pan = std::min<uint32>(pan, MAX_VOLUME);
}
void cSampleManager::SetChannelFrequency(uint32 channel, uint32 frequency)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].frequency = std::max(1u, frequency);
}
void cSampleManager::SetChannelLoopPoints(uint32 channel, uint32 start, int32 end)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].loopStart = start / 2;
	gChannels[channel].loopEnd = end < 0 ? gChannels[channel].frameCount :
		std::min<uint32>(uint32(end) / 2, gChannels[channel].frameCount);
	gChannels[channel].revision++;
}
void cSampleManager::SetChannelLoopCount(uint32 channel, uint32 count)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	gChannels[channel].loopCount = count;
	gChannels[channel].revision++;
}
bool8 cSampleManager::GetChannelUsedFlag(uint32 channel)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS) return false;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	return gChannels[channel].playing;
}
void cSampleManager::StartChannel(uint32 channel)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	if(gChannels[channel].valid){
		gChannels[channel].cursor = 0.0;
		gChannels[channel].sourceEnded = false;
		gChannels[channel].tailFrames = 0;
		gChannels[channel].stopFadeFrames = 0;
		gChannels[channel].playing = true;
		gChannels[channel].revision++;
	}
}
void cSampleManager::StopChannel(uint32 channel)
{
	if(channel >= MAXCHANNELS + MAX2DCHANNELS) return;
	std::lock_guard<std::mutex> lock(gMixerMutex);
	AndroidChannel &ch = gChannels[channel];
	if(ch.playing && ch.stopFadeFrames == 0){
		// Trigger a 3 ms (144 samples @ 48 kHz) de-zippering fade-out instead of
		// an abrupt zeroing click. InitialiseChannel / StartChannel still override immediately.
		ch.stopFadeFrames = 144;
	}else{
		ch.playing = false;
		ch.stopFadeFrames = 0;
		ch.revision++;
	}
}

void cSampleManager::PreloadStreamedFile(uint8 file, uint8 stream)
{
	if(file >= TOTAL_STREAMED_SOUNDS || stream >= MAX_STREAMS) return;
	if(stream == 0) { QuestMusic::Stop(); gCustomMusic = false; }
	char path[768];
	if(resolveStreamPath(path, sizeof(path), file))
		platform::audioLoadStream(stream, path, 0, gStreamLoop[stream], false);
}
void cSampleManager::PauseStream(bool8 pause, uint8 stream)
{
	if(stream == 0 && gCustomMusic) QuestMusic::Pause(pause != 0);
	else if(stream < MAX_STREAMS) platform::audioPauseStream(stream, pause != 0);
}
void cSampleManager::StartPreloadedStreamedFile(uint8 stream)
{
	if(stream < MAX_STREAMS) platform::audioPlayStream(stream);
}
bool8 cSampleManager::StartStreamedFile(uint8 file, uint32 position, uint8 stream)
{
	if(stream >= MAX_STREAMS) return false;
	if(file >= TOTAL_STREAMED_SOUNDS) return false;
    if(stream == 0 && file == STREAMED_SOUND_RADIO_MP3_PLAYER) {
        gCustomMusic = QuestMusic::Start(position);
        if(gCustomMusic) applyStreamVolume(stream);
        return gCustomMusic;
    }
    if(stream == 0) { QuestMusic::Stop(); gCustomMusic = false; }
	char path[768];
	if(!resolveStreamPath(path, sizeof(path), file)){
		LOGE("stream not found: %s", StreamedNameTable[file]);
		return false;
	}
	const bool ok = platform::audioLoadStream(stream, path, position,
		gStreamLoop[stream], true);
	if(ok) applyStreamVolume(stream);
	return ok;
}
void cSampleManager::StopStreamedFile(uint8 stream)
{
	if(stream == 0) { QuestMusic::Stop(); gCustomMusic = false; }
	if(stream < MAX_STREAMS) platform::audioStopStream(stream);
}
int32 cSampleManager::GetStreamedFilePosition(uint8 stream)
{
	if(stream == 0 && gCustomMusic) return QuestMusic::Position();
	return stream < MAX_STREAMS ? platform::audioGetStreamPosition(stream) : 0;
}
void cSampleManager::SetStreamedVolumeAndPan(uint8 volume, uint8 pan,
	bool8 effect, uint8 stream)
{
	if(stream >= MAX_STREAMS) return;
	volume = std::min<uint8>(volume, MAX_VOLUME);
	pan = std::min<uint8>(pan, MAX_VOLUME);
	gStreamPan[stream] = pan;
	gStreamEffect[stream] = effect;
	uint32 effective;
	if(effect){
		// Match the PC backends: mission dialogue lives on streams 1/2 and
		// must not inherit the global effects fade used while a scripted
		// cutscene starts.  Applying that ramp made the first lines nearly
		// silent and only reached normal volume partway through the scene.
		if(stream == 1 || stream == 2)
			effective = 128u * uint32(volume) * m_nEffectsVolume >> 14;
		else
			effective = m_nEffectsFadeVolume * uint32(volume) *
				m_nEffectsVolume >> 14;
	}else
		effective = m_nMusicFadeVolume * uint32(volume) * m_nMusicVolume >> 14;
	gStreamVolume[stream] = std::min<uint32>(effective, MAX_VOLUME);
	applyStreamVolume(stream);
}
int32 cSampleManager::GetStreamedFileLength(uint8 stream)
{
	return stream == STREAMED_SOUND_RADIO_MP3_PLAYER ? QuestMusic::Length() :
		stream < TOTAL_STREAMED_SOUNDS ? gTrackLengths[stream] : 0;
}
bool8 cSampleManager::IsStreamPlaying(uint8 stream)
{
	if(stream == 0 && gCustomMusic) return QuestMusic::Playing();
	return stream < MAX_STREAMS && platform::audioIsStreamPlaying(stream);
}
void cSampleManager::Service(void)
{
	QuestMusic::Service();
	nNumMP3s = QuestMusic::Available() ? 1 : 0;
	// Track mission dialogue (stream 1) activity for smart radio & background SFX ducking.
	const bool dialogueNow = platform::audioIsStreamPlaying(1);
	const bool prevDialogue = gDialogueActive.exchange(dialogueNow, std::memory_order_relaxed);
#ifdef __ANDROID__
	if(prevDialogue != dialogueNow)
		applyStreamVolume(0);
#else
	(void)prevDialogue;
#endif
}

bool8
cSampleManager::InitialiseSampleBanks(void)
{
	char descPath[768];
	char rawPath[768];
	const bool xbox = ModelSets::IsOriginalXboxAudioActive();
	if(xbox ? (!ModelSets::GetOriginalXboxAudioPath("audio/sfx.SDT", descPath, sizeof(descPath)) ||
	           !ModelSets::GetOriginalXboxAudioPath("audio/sfx.RAW", rawPath, sizeof(rawPath))) :
	   (!platform::resolveGamePathCaseInsensitive(descPath, sizeof(descPath), "audio/sfx.SDT") ||
	    !platform::resolveGamePathCaseInsensitive(rawPath, sizeof(rawPath), "audio/sfx.RAW")))
		return false;
	FILE *desc = fopen(descPath, "rb");
	if(desc == nullptr) return false;
	const size_t read = fread(m_aSamples, sizeof(tSample), TOTAL_AUDIO_SAMPLES, desc);
	fclose(desc);
	if(read != TOTAL_AUDIO_SAMPLES) return false;

#ifdef _WIN32
    gRawFd = _open(rawPath, _O_RDONLY | _O_BINARY);
#else
	gRawFd = open(rawPath, O_RDONLY);
#endif
	if(gRawFd < 0) return false;
	struct stat st{};
	if(fstat(gRawFd, &st) != 0 || st.st_size <= 0){
		close(gRawFd); gRawFd = -1; return false;
	}
	gRawSize = size_t(st.st_size);
#ifdef _WIN32
    void *mapping = malloc(gRawSize);
    if(!mapping || _read(gRawFd,mapping,unsigned(gRawSize)) != int(gRawSize)) {
        free(mapping);
#else
    void *mapping = mmap(nullptr, gRawSize, PROT_READ, MAP_SHARED, gRawFd, 0);
    if(mapping == MAP_FAILED){
#endif
		close(gRawFd); gRawFd = -1; gRawSize = 0; return false;
	}
	gRawSamples = static_cast<uint8 *>(mapping);
	return true;
}

#endif // AUDIO_ANDROID
