#include "common.h"

#ifdef AUDIO_ANDROID

#include "sampman.h"
#include "AudioManager.h"
#include "MusicManager.h"
#include "QuestMusic.h"
#include "QuestAudio.h"
#include "QuestAudioDsp.h"
#include "QuestAudioRt.h"
#include "QuestHrtf.h"
#include "NativeStreamMixer.h"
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
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>

cSampleManager SampleManager;
bool _bSampmanInitialised = false;
uint32 BankStartOffset[MAX_SFX_BANKS];
uint32 nNumMP3s = 0;
static tSample *gAndroidSampleTable = nullptr;

#ifndef CHANNEL2D
#define CHANNEL2D MAXCHANNELS
#endif

namespace {

static constexpr size_t kTotalChannels = MAXCHANNELS + MAX2DCHANNELS;

// Wait-free 3-slot triple buffer for transferring compact minimum-phase HRIR
// kernels from the game thread to the RT audio thread with zero locks and zero
// torn reads, skipping the dead causal ear[2][144] diagnostic array.
struct HrtfTripleBuf {
	QuestHrtf::Filter slots[3];
	uint32_t writeIdx = 0;              // game-thread only
	uint32_t readIdx = 1;               // RT-thread only
	std::atomic<uint32_t> sharedIdx{2}; // bit 2 (0x4) = fresh data available

	void Reset()
	{
		for(int i = 0; i < 3; ++i){
			slots[i].active = false;
			slots[i].version = 0;
			slots[i].delay[0] = slots[i].delay[1] = 0.0f;
		}
		writeIdx = 0;
		readIdx = 1;
		sharedIdx.store(2u, std::memory_order_release);
	}

	void Publish(const QuestHrtf::Filter &src)
	{
		QuestHrtf::Filter &dst = slots[writeIdx];
		std::memcpy(dst.minEar, src.minEar, sizeof(dst.minEar));
		dst.delay[0] = src.delay[0];
		dst.delay[1] = src.delay[1];
		dst.version = src.version & 0x7FFFFFFFu; // bit 31 reserved for RT-built live filters
		dst.active = src.active;
		const uint32_t prev = sharedIdx.exchange(writeIdx | 4u, std::memory_order_acq_rel);
		writeIdx = prev & 3u;
	}

	const QuestHrtf::Filter &AcquireForRt()
	{
		const uint32_t cur = sharedIdx.load(std::memory_order_acquire);
		if(cur & 4u){
			const uint32_t prev = sharedIdx.exchange(readIdx, std::memory_order_acq_rel);
			readIdx = prev & 3u;
		}
		return slots[readIdx];
	}
};

enum class CmdType : uint8_t {
	Init = 0,
	Start,
	Stop,
	Volume,
	Pan,
	Frequency,
	LoopPoints,
	LoopCount,
	Reverb,
	Set2D,
	SetPos,
	SetDist,
	SetOcclusion,
	SetCone,
	SetBaseHeadQuat
};

struct VoiceCmd {
	CmdType type = CmdType::Stop;
	uint8_t channel = 0;
	uint8_t flag = 0;
	uint8_t pad = 0;
	uint32_t u0 = 0;
	uint32_t u1 = 0;
	uint32_t u2 = 0;
	float f0 = 0.0f;
	float f1 = 0.0f;
	float f2 = 0.0f;
	float f3 = 0.0f;
	float f4 = 0.0f;
	float f5 = 0.0f;
};

// Game-thread shadow of channel control state (guarded only by gControlMutex;
// the RT audio callback NEVER touches gShadow or locks gControlMutex).
struct GameChannelShadow {
	uint32 frameCount = 0;
	uint32 rawVolume = MAX_VOLUME;
	uint32 volume = MAX_VOLUME;
	uint32 pan = 63;
	float x = 0.0f, y = 0.0f, z = 0.0f;
	float minDistance = 25.0f;
	float maxDistance = 100.0f;
	float distanceGain = 1.0f;
	QuestHrtf::FilterCacheKey hrtfKey;
	uint32_t filterVersion = 0;
	uint32_t revision = 0;
	bool hrtfKeyValid = false;
	bool spatial = true;
	bool isCutsceneDucked = false;
	bool valid = false;
	bool playing = false;
	bool stopping = false;
};

// RT-audio-thread-owned channel playback & DSP state (never accessed by game thread
// while audio output is running).
struct RtChannel {
	uint32 sample = 0;
	uint32 frameCount = 0;
	uint32 loopStart = 0;
	uint32 loopEnd = 0;
	uint32 loopCount = 1;
	uint32 frequency = DIGITALRATE;
	uint32 volume = MAX_VOLUME;
	uint32 pan = 63;
	float x = 0.0f, y = 0.0f, z = 0.0f;
	float distanceGain = 1.0f;
	float occlusion = 0.0f;
	float coneDir[3] = { 0.0f, 1.0f, 0.0f };
	float coneInnerDeg = 360.0f;
	float coneOuterDeg = 0.0f;
	float coneOuterGain = 1.0f;
	float smoothGain = 1.0f;
	float smoothLpfAlpha = 1.0f;
	bool smoothInitialized = false;
	bool spatial = true;
	bool reverb = false;
	bool sourceEnded = false;
	uint32 tailFrames = 0;
	uint32 stopFadeFrames = 0;
	double cursor = 0.0;
	uint32_t revision = 0;
	bool valid = false;
	bool playing = false;
	// Live RT head-turn rotated filter (used when OpenXR head moved > ~2 deg since game tick).
	QuestHrtf::Filter rtLiveFilter;
	QuestHrtf::FilterCacheKey rtLiveKey;
	bool rtLiveValid = false;
};

struct SpatialRadioSnapshot {
	bool active = false;
	bool hasDashRight = false;
	bool baseQuatValid = false;
	float pos[3] = { 0.0f, 0.7f, -0.25f };
	float dashRight[3] = { -1.0f, 0.0f, 0.0f }; // Listener-local dashboard right axis
	float baseQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f }; // Head quat when pos was computed
	float occlusion = 0.0f;
	float distGain = 1.0f;
};

static GameChannelShadow gShadow[kTotalChannels];
static RtChannel gRtChannels[kTotalChannels];
static HrtfTripleBuf gHrtfTriple[kTotalChannels];
static std::atomic<uint32_t> gRtFinishedRevision[kTotalChannels];
static QuestAudioRt::SpscRing<VoiceCmd, 2048> gCmdRing;
static QuestAudioRt::AtomicPoseRing gRtHeadPose;
static std::mutex gControlMutex; // Game/control threads only — NEVER locked on RT audio thread!

// Audio-thread-only DSP states.
static QuestHrtf::History gHrtfHistory[kTotalChannels];
static QuestAudioDsp::OnePoleLowPass gOcclusionLpf[kTotalChannels];
static QuestAudioDsp::StereoFdnReverb gRoomReverb;
static QuestAudioDsp::SubBassHapticDetector gSubBassHaptic;
static float gRtBaseHeadQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
static bool gRtBaseHeadValid = false;
static bool gRtHeadTurnActive = false;
static QuestAudioRt::AtomicPoseRing::Snapshot gRtLastLivePose{};
static bool gRtHasLivePose = false;
static SpatialRadioSnapshot gRtLastRadioSnap{};
static bool gRtHasRadioSnap = false;
static bool gRtRadioExterior = false;
static float gSfxDialogueDuckGain = 1.0f;

// Game-thread latched base head orientation (committed after ProcessActiveQueues).
static float gGamePendingBaseQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
static bool gGamePendingBaseValid = false;
static float gGameListenerBaseQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
static bool gGameListenerBaseValid = false;
// 3-sample rolling median history per reverb ray direction to reject single-frame
// streetlamp/tree/sign spikes without lagging real tunnels or interiors.
static float gReverbProbeHistory[5][3] = {
	{ 50.0f, 50.0f, 50.0f }, { 50.0f, 50.0f, 50.0f }, { 50.0f, 50.0f, 50.0f },
	{ 50.0f, 50.0f, 50.0f }, { 50.0f, 50.0f, 50.0f }
};
static int gReverbProbeHistIdx = 0;

// Audio-thread-only 2-channel KEMAR HRTF spatial car radio state.
static QuestHrtf::History gRadioHrtfL;
static QuestHrtf::History gRadioHrtfR;
static QuestHrtf::Filter gRadioFilterL;
static QuestHrtf::Filter gRadioFilterR;
static QuestHrtf::FilterCacheKey gRadioKeyL;
static QuestHrtf::FilterCacheKey gRadioKeyR;
static bool gRadioKeyValid = false;
static QuestAudioDsp::OnePoleLowPass gRadioOccLpfL;
static QuestAudioDsp::OnePoleLowPass gRadioOccLpfR;
static float gRadioSmoothOcc = 0.0f;
static float gRadioSmoothDistGain = 1.0f;
static bool gRadioHrtfInit = false;

// Wait-free seqlock for spatial car radio pose.
static std::atomic<uint32_t> gSpatialRadioSeq{0};
static SpatialRadioSnapshot gSpatialRadioData{};
static std::atomic<bool> gSpatialRadioActiveFlag{false};

static std::atomic<float> gReverbProbe[5] = { 50.0f, 50.0f, 50.0f, 50.0f, 50.0f };
static std::atomic<uint32_t> gReverbProbeVersion{0};
static uint32_t gReverbAppliedVersion = 0;

static std::atomic<float> gPendingSubBassHaptic{0.0f};
static std::atomic<float> gPendingSubBassL{0.0f};
static std::atomic<float> gPendingSubBassR{0.0f};
static std::atomic<float> gPendingSubBassFreqHz{85.0f};
static std::atomic<QuestAudio::VoiceMixCallback> gVoiceMixCallback{nullptr};

static std::atomic<bool> gMonoMode{false};
static std::atomic<bool> gDialogueActive{false};
static std::atomic<float> gCabinOcclusionAmount{0.0f};
static std::atomic<bool> gDashboardRadio3D{true}; // Default ON in VR
static std::atomic<float> gDashboardRadioLeft{1.0f};
static std::atomic<float> gDashboardRadioRight{1.0f};

static std::atomic<bool> gOutputOpen{false};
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

static float
computeDistanceGain(float x, float y, float z, float minDistance, float maxDistance)
{
	if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
	   !std::isfinite(minDistance) || !std::isfinite(maxDistance) || maxDistance <= 0.0f)
		return 0.0f;
	const double distance = std::sqrt(double(x) * x + double(y) * y + double(z) * z);
	const double maximum = maxDistance;
	const double minimum = std::max(0.0, std::min(maximum, double(minDistance)));
	if(distance < maximum){
		const double gain = distance <= minimum ? 1.0 :
			(maximum - distance) / (maximum - minimum);
		return float(gain * gain);
	}
	return 0.0f;
}

static uint32
computePanFromPos(float x, float y, float z)
{
	if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
		return 63;
	const double distance = std::sqrt(double(x) * x + double(y) * y + double(z) * z);
	const float normal = distance > 0.01 ?
		float(std::max(-1.0, std::min(1.0, x / distance))) : 0.0f;
	return uint32(std::max(0.0f, std::min(127.0f, 63.0f + normal * 64.0f)));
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
applyCmdToRt(const VoiceCmd &cmd)
{
	if(cmd.type == CmdType::SetBaseHeadQuat){
		gRtBaseHeadQuat[0] = cmd.f0;
		gRtBaseHeadQuat[1] = cmd.f1;
		gRtBaseHeadQuat[2] = cmd.f2;
		gRtBaseHeadQuat[3] = cmd.f3;
		gRtBaseHeadValid = (cmd.flag != 0);
		if(!gRtBaseHeadValid)
			gRtHeadTurnActive = false;
		for(size_t i = 0; i < kTotalChannels; ++i)
			gRtChannels[i].rtLiveValid = false;
		return;
	}
	if(cmd.channel >= kTotalChannels)
		return;
	RtChannel &ch = gRtChannels[cmd.channel];
	switch(cmd.type){
	case CmdType::Init:
		ch = RtChannel{};
		ch.revision = cmd.u0;
		ch.sample = cmd.u1;
		ch.frameCount = cmd.u2;
		ch.loopEnd = cmd.u2;
		ch.frequency = std::max(1u, uint32(cmd.f0));
		ch.spatial = (cmd.flag != 0);
		ch.valid = true;
		ch.playing = false;
		gRtFinishedRevision[cmd.channel].store(ch.revision, std::memory_order_release);
		break;
	case CmdType::Start:
		if(ch.valid){
			ch.revision = cmd.u0;
			ch.cursor = 0.0;
			ch.sourceEnded = false;
			ch.tailFrames = 0;
			ch.stopFadeFrames = 0;
			ch.smoothInitialized = false;
			ch.rtLiveValid = false;
			ch.playing = true;
		}
		break;
	case CmdType::Stop:
		if(cmd.flag != 0 && ch.playing && ch.stopFadeFrames == 0){
			// 3 ms (144 samples @ 48 kHz) de-zippering fade-out.
			ch.stopFadeFrames = 144;
		}else{
			ch.playing = false;
			ch.stopFadeFrames = 0;
			ch.revision = cmd.u0;
			gRtFinishedRevision[cmd.channel].store(ch.revision, std::memory_order_release);
		}
		break;
	case CmdType::Volume:
		ch.volume = cmd.u0;
		break;
	case CmdType::Pan:
		ch.pan = cmd.u0;
		break;
	case CmdType::Frequency:
		ch.frequency = std::max(1u, cmd.u0);
		break;
	case CmdType::LoopPoints:
		ch.loopStart = cmd.u0;
		ch.loopEnd = cmd.u1;
		break;
	case CmdType::LoopCount:
		ch.loopCount = cmd.u0;
		break;
	case CmdType::Reverb:
		ch.reverb = (cmd.flag != 0);
		break;
	case CmdType::Set2D:
		ch.spatial = (cmd.flag != 0);
		if(!ch.spatial){
			ch.occlusion = 0.0f;
			ch.coneOuterDeg = 0.0f;
		}
		ch.pan = cmd.u0;
		ch.distanceGain = cmd.f0;
		ch.rtLiveValid = false;
		break;
	case CmdType::SetPos:
		ch.x = cmd.f0;
		ch.y = cmd.f1;
		ch.z = cmd.f2;
		ch.distanceGain = cmd.f3;
		ch.pan = cmd.u0;
		ch.rtLiveValid = false;
		break;
	case CmdType::SetDist:
		ch.distanceGain = cmd.f0;
		break;
	case CmdType::SetOcclusion:
		ch.occlusion = cmd.f0;
		break;
	case CmdType::SetCone:
		ch.coneDir[0] = cmd.f0;
		ch.coneDir[1] = cmd.f1;
		ch.coneDir[2] = cmd.f2;
		ch.coneInnerDeg = cmd.f3;
		ch.coneOuterDeg = cmd.f4;
		ch.coneOuterGain = cmd.f5;
		break;
	default:
		break;
	}
}

static void
pushVoiceCmd(const VoiceCmd &cmd)
{
	if(!gOutputOpen.load(std::memory_order_acquire)){
		VoiceCmd pending;
		while(gCmdRing.Pop(pending))
			applyCmdToRt(pending);
		applyCmdToRt(cmd);
		return;
	}
	for(int attempt = 0; attempt < 32; ++attempt){
		if(gCmdRing.Push(cmd))
			return;
		std::this_thread::yield();
	}
}

static bool
readSpatialRadioRt(SpatialRadioSnapshot &out)
{
	for(int attempt = 0; attempt < 4; ++attempt){
		const uint32_t s0 = gSpatialRadioSeq.load(std::memory_order_acquire);
		if((s0 & 1u) != 0u)
			continue;
		const SpatialRadioSnapshot tmp = gSpatialRadioData;
		std::atomic_thread_fence(std::memory_order_acquire);
		const uint32_t s1 = gSpatialRadioSeq.load(std::memory_order_acquire);
		if(s0 == s1){
			out = tmp;
			return true;
		}
	}
	return false;
}

static void
mixBlock(int32_t *mix, int32_t numFrames)
{
	// 1. Drain all pending game-thread voice commands (100% lock-free SPSC).
	VoiceCmd cmd;
	while(gCmdRing.Pop(cmd))
		applyCmdToRt(cmd);

	// 2. Refresh FDN room reverb smoothly if the 5-ray acoustic probe updated.
	const uint32_t probeVer = gReverbProbeVersion.load(std::memory_order_acquire);
	if(probeVer != gReverbAppliedVersion){
		gReverbAppliedVersion = probeVer;
		float probe[5];
		for(int i = 0; i < 5; ++i)
			probe[i] = gReverbProbe[i].load(std::memory_order_relaxed);
		gRoomReverb.ConfigureFromProbeSmooth(probe);
	}

	// 3. Read latest OpenXR head orientation from wait-free pose ring (~2-4 ms latency).
	//    Cache the last valid snapshot on seqlock contention so voices never snap back
	//    to stale base filters for a single burst, and apply hysteresis (~2.3 deg engage /
	//    ~1.0 deg disengage) to prevent threshold chatter.
	QuestAudioRt::AtomicPoseRing::Snapshot livePose{};
	if(gRtHeadPose.Read(livePose)){
		gRtLastLivePose = livePose;
		gRtHasLivePose = true;
	}else if(gRtHasLivePose){
		livePose = gRtLastLivePose;
	}
	bool headTurnDeltaActive = false;
	if(gRtBaseHeadValid && gRtHasLivePose){
		const float dot = std::fabs(
			gRtBaseHeadQuat[0] * livePose.quat[0] +
			gRtBaseHeadQuat[1] * livePose.quat[1] +
			gRtBaseHeadQuat[2] * livePose.quat[2] +
			gRtBaseHeadQuat[3] * livePose.quat[3]);
		if(gRtHeadTurnActive){
			if(dot > 0.99996f)
				gRtHeadTurnActive = false;
		}else{
			if(dot < 0.99980f)
				gRtHeadTurnActive = true;
		}
		headTurnDeltaActive = gRtHeadTurnActive;
	}else{
		gRtHeadTurnActive = false;
	}
	int rtHrtfBuildsThisBurst = 0;

	const bool monoMode = gMonoMode.load(std::memory_order_relaxed);
	const bool dialogueNow = gDialogueActive.load(std::memory_order_relaxed);
	const float cabinOcc = gCabinOcclusionAmount.load(std::memory_order_relaxed);

	// 4. Sample-rate- and block-size-invariant per-sample SFX dialogue ducking curve.
	static float gSfxDuckCurve[1024];
	const float targetDuck = dialogueNow ? 0.53f : 1.0f;
	const float duckStep = dialogueNow
		? QuestAudioRt::PerSampleAlpha(0.035f, float(gOutputRate))
		: QuestAudioRt::PerSampleAlpha(0.105f, float(gOutputRate));
	float curDuck = gSfxDialogueDuckGain;
	for(int32 f = 0; f < numFrames; ++f){
		curDuck += (targetDuck - curDuck) * duckStep;
		gSfxDuckCurve[f] = curDuck;
	}
	gSfxDialogueDuckGain = curDuck;

	const float gainGlideAlpha = QuestAudioRt::PerSampleAlpha(0.016f, float(gOutputRate));
	const float lpfGlideAlpha  = QuestAudioRt::PerSampleAlpha(0.045f, float(gOutputRate));

	// Reverb stereo send buffer (audio-thread-only static to stay off the RT stack).
	static float gReverbSendL[1024];
	static float gReverbSendR[1024];
	const bool reverbActive = gRoomReverb.IsActive();
	if(reverbActive){
		std::fill_n(gReverbSendL, numFrames, 0.0f);
		std::fill_n(gReverbSendR, numFrames, 0.0f);
	}

	// 5. Mix all active SFX voices (zero mutexes, zero heap allocations).
	for(size_t channelIndex = 0; channelIndex < kTotalChannels; ++channelIndex){
		RtChannel &channel = gRtChannels[channelIndex];
		if(!channel.playing || !channel.valid || channel.frameCount == 0)
			continue;

		const QuestHrtf::Filter &baseFilter = gHrtfTriple[channelIndex].AcquireForRt();
		const QuestHrtf::Filter *activeFilter = &baseFilter;

		float effPos[3] = { channel.x, channel.y, channel.z };
		if(channel.spatial && headTurnDeltaActive){
			QuestAudioRt::RotateListenerVectorByHeadDelta(effPos, gRtBaseHeadQuat, livePose.quat, effPos);
			const QuestHrtf::FilterCacheKey rtKey =
				QuestHrtf::MakeFilterCacheKey(effPos[0], effPos[1], effPos[2], true);
			if(!channel.rtLiveValid || channel.rtLiveKey != rtKey){
				if(rtHrtfBuildsThisBurst < 16){
					QuestHrtf::Build(channel.rtLiveFilter, effPos[0], effPos[1], effPos[2], true, false);
					channel.rtLiveFilter.version |= 0x80000000u;
					channel.rtLiveKey = rtKey;
					channel.rtLiveValid = true;
					++rtHrtfBuildsThisBurst;
				}
			}
			if(channel.rtLiveValid)
				activeFilter = &channel.rtLiveFilter;
		}

		QuestHrtf::History &history = gHrtfHistory[channelIndex];
		QuestAudioDsp::OnePoleLowPass &lpf = gOcclusionLpf[channelIndex];
		if(history.revision != channel.revision){
			history.Reset(channel.revision, *activeFilter);
			lpf.Reset();
		}

		// Compute effective occlusion (wall LOS + continuous cabin + directional cone LPF)
		// and pure-LPF distance air absorption.
		float wallOcclusion = channel.spatial ? channel.occlusion : 0.0f;
		float airAlpha = 1.0f;
		float coneGain = 1.0f;
		if(channel.spatial){
			const float distSq = effPos[0] * effPos[0] + effPos[1] * effPos[1] + effPos[2] * effPos[2];
			if(cabinOcc > 0.001f && distSq > 1.8f * 1.8f)
				wallOcclusion = std::max(wallOcclusion, cabinOcc);
			if(channel.coneOuterDeg > 0.0f){
				float coneLpfBias = 0.0f;
				const float listenerOrigin[3] = { 0.0f, 0.0f, 0.0f };
				// Rotate cone direction alongside position if head turned.
				float coneDir[3] = { channel.coneDir[0], channel.coneDir[1], channel.coneDir[2] };
				if(headTurnDeltaActive)
					QuestAudioRt::RotateListenerVectorByHeadDelta(coneDir, gRtBaseHeadQuat, livePose.quat, coneDir);
				coneGain = QuestAudioDsp::ComputeDirectionalConeGain(
					effPos, coneDir, listenerOrigin,
					channel.coneInnerDeg, channel.coneOuterDeg, channel.coneOuterGain, &coneLpfBias);
				wallOcclusion = std::min(1.0f, wallOcclusion + coneLpfBias);
			}
			if(distSq > 35.0f * 35.0f)
				airAlpha = QuestAudioDsp::ComputeAirAbsorptionAlpha(std::sqrt(distSq), float(gOutputRate));
		}
		const QuestAudioDsp::OcclusionParams occ =
			QuestAudioDsp::ComputeOcclusionParams(wallOcclusion, float(gOutputRate));
		const float targetLpfAlpha = std::min(occ.alpha, airAlpha);
		const float targetBaseGain = (float(channel.volume) / float(MAX_VOLUME)) *
			channel.distanceGain * coneGain * occ.gain;

		if(!channel.smoothInitialized){
			channel.smoothGain = targetBaseGain;
			channel.smoothLpfAlpha = targetLpfAlpha;
			channel.smoothInitialized = true;
		}

		const int16_t *samples = reinterpret_cast<const int16_t *>(
			gRawSamples + gAndroidSampleTable[channel.sample].nOffset);

		const float leftPan = channel.pan <= 63 ? 1.0f :
			float(127 - channel.pan) / 64.0f;
		const float rightPan = channel.pan >= 63 ? 1.0f :
			float(channel.pan) / 63.0f;
		const double step = std::max(1u, channel.frequency) /
			double(std::max(1, gOutputRate));
		const uint32 loopEnd = channel.loopEnd == 0 ||
			channel.loopEnd > channel.frameCount ?
			channel.frameCount : channel.loopEnd;
		const uint32 loopStart = std::min(channel.loopStart, loopEnd);
		const bool sendReverb = reverbActive && channel.reverb && channel.spatial;
		const bool hrtfActive = activeFilter->active;
		const bool isSpatial = channel.spatial;

		float curGain = channel.smoothGain;
		float curLpfAlpha = channel.smoothLpfAlpha;

		for(int32 frame = 0; frame < numFrames; ++frame){
			uint32 index = uint32(channel.cursor);
			if(!channel.sourceEnded && index >= loopEnd){
				if(channel.loopCount == 1){
					channel.sourceEnded = true;
					channel.tailFrames = hrtfActive ? QuestHrtf::Taps : 0;
					if(channel.tailFrames == 0){
						channel.playing = false;
						gRtFinishedRevision[channelIndex].store(channel.revision, std::memory_order_release);
						break;
					}
				}else{
					if(channel.loopCount > 1)
						channel.loopCount--;
					channel.cursor = double(loopStart) +
						(channel.cursor - double(loopEnd));
					index = uint32(channel.cursor);
					if(index >= channel.frameCount)
						index = loopStart;
				}
			}

			// Per-sample de-zippering of occlusion LPF and combined volume/cone/occlusion gain.
			curGain += (targetBaseGain - curGain) * gainGlideAlpha;
			curLpfAlpha += (targetLpfAlpha - curLpfAlpha) * lpfGlideAlpha;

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
			// Always update 1-pole LPF state to prevent threshold clicks.
			sample = lpf.Process(sample, curLpfAlpha);

			// 3 ms de-zippering fade-out on StopChannel prevents abrupt mute clicks.
			float stopFade = 1.0f;
			if(channel.stopFadeFrames > 0){
				stopFade = float(channel.stopFadeFrames) / 144.0f;
				if(--channel.stopFadeFrames == 0){
					channel.playing = false;
					gRtFinishedRevision[channelIndex].store(channel.revision, std::memory_order_release);
					break;
				}
			}

			float leftSample = sample * leftPan, rightSample = sample * rightPan;
			if(hrtfActive)
				history.Process(sample, *activeFilter, leftSample, rightSample);
			if(monoMode){
				const float m = 0.5f * (leftSample + rightSample);
				leftSample = m;
				rightSample = m;
			}
			const float finalVol = curGain * (isSpatial ? gSfxDuckCurve[frame] : 1.0f) * stopFade;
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
				gRtFinishedRevision[channelIndex].store(channel.revision, std::memory_order_release);
				break;
			}
		}
		channel.smoothGain = curGain;
		channel.smoothLpfAlpha = curLpfAlpha;
	}

	// 6. Mix unified native streams (both Android and Desktop!) — routing Slot 0
	//    (car radio) through 2-channel KEMAR HRTF when 3D Spatial Radio is active.
	//    Reuse the last valid snapshot on seqlock contention so radio never drops to
	//    raw un-spatialized 2D audio for a burst.
	SpatialRadioSnapshot radioSnap{};
	if(readSpatialRadioRt(radioSnap)){
		gRtLastRadioSnap = radioSnap;
		gRtHasRadioSnap = true;
	}else if(gRtHasRadioSnap){
		radioSnap = gRtLastRadioSnap;
	}
	const bool spatialRadioWanted = gDashboardRadio3D.load(std::memory_order_relaxed) &&
		gRtHasRadioSnap && radioSnap.active;
	static float gRadioL[1024];
	static float gRadioR[1024];
	int32_t radioFrames = 0;
	if(spatialRadioWanted){
		NativeStreamMixer::Global().MixIntoBus(mix, numFrames, monoMode, gRadioL, gRadioR, &radioFrames);
	}else{
		NativeStreamMixer::Global().MixIntoBus(mix, numFrames, monoMode);
	}

	if(spatialRadioWanted && radioFrames > 0){
		float rPos[3] = { radioSnap.pos[0], radioSnap.pos[1], radioSnap.pos[2] };
		const float *radioBaseQuat = radioSnap.baseQuatValid ? radioSnap.baseQuat : gRtBaseHeadQuat;
		const bool radioRotate = gRtHasLivePose && (radioSnap.baseQuatValid || gRtBaseHeadValid);
		if(radioRotate){
			const float rDot = std::fabs(
				radioBaseQuat[0] * livePose.quat[0] +
				radioBaseQuat[1] * livePose.quat[1] +
				radioBaseQuat[2] * livePose.quat[2] +
				radioBaseQuat[3] * livePose.quat[3]);
			if(rDot < 0.99990f)
				QuestAudioRt::RotateListenerVectorByHeadDelta(rPos, radioBaseQuat, livePose.quat, rPos);
		}
		const float rDist = std::sqrt(rPos[0]*rPos[0] + rPos[1]*rPos[1] + rPos[2]*rPos[2]);
		if(gRtRadioExterior){
			if(radioSnap.occlusion <= 0.10f && rDist <= 2.0f)
				gRtRadioExterior = false;
		}else{
			if(radioSnap.occlusion >= 0.20f || rDist >= 2.6f)
				gRtRadioExterior = true;
		}
		const bool exteriorMode = gRtRadioExterior;

		// In-cabin: dual stereo dashboard speakers locked to the vehicle dashboard axis;
		// Exterior: single car emitter with cabin/door muffling + distance attenuation.
		float posL[3] = { rPos[0], rPos[1], rPos[2] };
		float posR[3] = { rPos[0], rPos[1], rPos[2] };
		if(!exteriorMode){
			float dashRight[3] = {
				radioSnap.hasDashRight ? radioSnap.dashRight[0] : -1.0f,
				radioSnap.hasDashRight ? radioSnap.dashRight[1] : 0.0f,
				radioSnap.hasDashRight ? radioSnap.dashRight[2] : 0.0f
			};
			if(radioRotate)
				QuestAudioRt::RotateListenerVectorByHeadDelta(dashRight, radioBaseQuat, livePose.quat, dashRight);
			// dashRight points toward passenger-right; left speaker is -dashRight * 0.42m.
			posL[0] -= dashRight[0] * 0.42f; posL[1] -= dashRight[1] * 0.42f; posL[2] -= dashRight[2] * 0.42f;
			posR[0] += dashRight[0] * 0.42f; posR[1] += dashRight[1] * 0.42f; posR[2] += dashRight[2] * 0.42f;
		}

		const QuestHrtf::FilterCacheKey kL = QuestHrtf::MakeFilterCacheKey(posL[0], posL[1], posL[2], true);
		const QuestHrtf::FilterCacheKey kR = exteriorMode ? kL :
			QuestHrtf::MakeFilterCacheKey(posR[0], posR[1], posR[2], true);
		if(!gRadioKeyValid || kL != gRadioKeyL){
			QuestHrtf::Build(gRadioFilterL, posL[0], posL[1], posL[2], true, false);
			gRadioKeyL = kL;
		}
		if(!exteriorMode && (!gRadioKeyValid || kR != gRadioKeyR)){
			QuestHrtf::Build(gRadioFilterR, posR[0], posR[1], posR[2], true, false);
			gRadioKeyR = kR;
		}
		if(!gRadioHrtfInit){
			gRadioHrtfL.Reset(1, gRadioFilterL);
			gRadioHrtfR.Reset(1, exteriorMode ? gRadioFilterL : gRadioFilterR);
			gRadioOccLpfL.Reset();
			gRadioOccLpfR.Reset();
			gRadioSmoothOcc = radioSnap.occlusion;
			gRadioSmoothDistGain = radioSnap.distGain;
			gRadioHrtfInit = true;
		}
		gRadioKeyValid = true;

		const float targetOcc = std::clamp(radioSnap.occlusion, 0.0f, 1.0f);
		const float targetDistGain = std::clamp(radioSnap.distGain, 0.0f, 1.25f);
		for(int32 f = 0; f < radioFrames; ++f){
			gRadioSmoothOcc += (targetOcc - gRadioSmoothOcc) * lpfGlideAlpha;
			gRadioSmoothDistGain += (targetDistGain - gRadioSmoothDistGain) * gainGlideAlpha;
			const QuestAudioDsp::OcclusionParams rOcc =
				QuestAudioDsp::ComputeOcclusionParams(gRadioSmoothOcc, float(gOutputRate));

			float outL = 0.0f, outR = 0.0f;
			if(exteriorMode){
				const float monoSrc = gRadioOccLpfL.Process(0.5f * (gRadioL[f] + gRadioR[f]), rOcc.alpha) *
					rOcc.gain * gRadioSmoothDistGain;
				if(gRadioFilterL.active){
					gRadioHrtfL.Process(monoSrc, gRadioFilterL, outL, outR);
				}else{
					outL = outR = monoSrc;
				}
				if(reverbActive){
					gReverbSendL[f] += outL * 0.45f;
					gReverbSendR[f] += outR * 0.45f;
				}
			}else{
				const float srcL = gRadioOccLpfL.Process(gRadioL[f], rOcc.alpha) * rOcc.gain * gRadioSmoothDistGain;
				const float srcR = gRadioOccLpfR.Process(gRadioR[f], rOcc.alpha) * rOcc.gain * gRadioSmoothDistGain;
				float bLL = srcL, bLR = 0.0f, bRL = 0.0f, bRR = srcR;
				if(gRadioFilterL.active)
					gRadioHrtfL.Process(srcL, gRadioFilterL, bLL, bLR);
				if(gRadioFilterR.active)
					gRadioHrtfR.Process(srcR, gRadioFilterR, bRL, bRR);
				// 78% binaural KEMAR dashboard speakers + 22% subtle cabin stereo fill
				// keeps bass full while locking vocals/treble cleanly to the dash.
				outL = (bLL + bRL) * 0.78f + srcL * 0.22f;
				outR = (bLR + bRR) * 0.78f + srcR * 0.22f;
			}
			if(monoMode){
				const float m = 0.5f * (outL + outR);
				outL = m;
				outR = m;
			}
			mix[f * 2] += int32_t(outL);
			mix[f * 2 + 1] += int32_t(outR);
		}
	}

	// 7. Process stereo 4-line FDN room reverb bus.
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

	// 8. Mix multiplayer 3D HRTF / Team-Radio voice chat streams into master bus.
	if(auto vcb = gVoiceMixCallback.load(std::memory_order_acquire))
		vcb(mix, numFrames);
}

static int32_t
audioCallback(void *, void *audioData, int32_t numFrames)
{
	int16_t *output = static_cast<int16_t *>(audioData);
	constexpr int32_t BlockFrames = 1024;
	int32_t mix[BlockFrames * 2];
	float peakBassL = 0.0f;
	float peakBassR = 0.0f;
	float peakBassFreq = 85.0f;
	float peakMax = 0.0f;
	while(numFrames > 0){
		const int32_t frames = std::min(numFrames, BlockFrames);
		std::fill_n(mix, frames * 2, 0);
		mixBlock(mix, frames);
		// Single soft-knee master limiter above -2.5 dBFS across ALL SFX + streams +
		// reverb, feeding stereo <120 Hz L/R-localized frequency-modulated haptics.
		for(int32_t f = 0; f < frames; ++f){
			const int16_t l = QuestAudioDsp::SoftClipSample(mix[f * 2]);
			const int16_t r = QuestAudioDsp::SoftClipSample(mix[f * 2 + 1]);
			*output++ = l;
			*output++ = r;
			const auto sub = gSubBassHaptic.ProcessStereo(
				float(l) * (1.0f / 32768.0f),
				float(r) * (1.0f / 32768.0f));
			if(sub.left > peakBassL) peakBassL = sub.left;
			if(sub.right > peakBassR) peakBassR = sub.right;
			const float m = std::max(sub.left, sub.right);
			if(m >= peakMax && m > 0.0f){
				peakMax = m;
				peakBassFreq = sub.freqHz;
			}
		}
		numFrames -= frames;
	}
	if(peakBassL > 0.0f){
		float prev = gPendingSubBassL.load(std::memory_order_relaxed);
		while(peakBassL > prev && !gPendingSubBassL.compare_exchange_weak(prev, peakBassL, std::memory_order_relaxed)){}
	}
	if(peakBassR > 0.0f){
		float prev = gPendingSubBassR.load(std::memory_order_relaxed);
		while(peakBassR > prev && !gPendingSubBassR.compare_exchange_weak(prev, peakBassR, std::memory_order_relaxed)){}
	}
	if(peakMax > 0.0f){
		gPendingSubBassFreqHz.store(peakBassFreq, std::memory_order_relaxed);
		float prev = gPendingSubBassHaptic.load(std::memory_order_relaxed);
		while(peakMax > prev && !gPendingSubBassHaptic.compare_exchange_weak(prev, peakMax, std::memory_order_relaxed)){}
	}
	return 0;
}

static bool
openOutput()
{
	gOutputRate = 48000;
	for(size_t i = 0; i < kTotalChannels; ++i){
		gRtFinishedRevision[i].store(0, std::memory_order_relaxed);
		gHrtfTriple[i].Reset();
	}
	const bool ok = NativeAudioOutput::Open(audioCallback, nullptr);
	gOutputOpen.store(ok, std::memory_order_release);
	return ok;
}
static void
closeOutput()
{
	if(gOutputOpen.exchange(false, std::memory_order_acq_rel))
		NativeAudioOutput::Close();
	gCmdRing.Clear();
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
	const float gain = float(gStreamVolume[stream]) / float(MAX_VOLUME);
	float left = gain * (gStreamPan[stream] <= 63 ? 1.0f :
		float(127 - gStreamPan[stream]) / 64.0f);
	float right = gain * (gStreamPan[stream] >= 63 ? 1.0f :
		float(gStreamPan[stream]) / 63.0f);

	// When NativeStreamMixer drives Slot 0 with true 2-channel KEMAR HRTF spatial
	// radio active, keep un-panned raw gains here so HRTF handles binaural cues
	// without double-panning. Apply balance pan only as fallback (e.g. Java MediaPlayer
	// or when spatial pose isn't supplied).
	const bool nativeHrtfRadio = (stream == 0) &&
		gDashboardRadio3D.load(std::memory_order_relaxed) &&
		gSpatialRadioActiveFlag.load(std::memory_order_relaxed) &&
		NativeStreamMixer::Global().IsActive(0);
	if(stream == 0 && gDashboardRadio3D.load(std::memory_order_relaxed) && !nativeHrtfRadio){
		left = std::min(1.25f, std::max(0.0f, left * gDashboardRadioLeft.load(std::memory_order_relaxed)));
		right = std::min(1.25f, std::max(0.0f, right * gDashboardRadioRight.load(std::memory_order_relaxed)));
	}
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
	uint32_t nextVersion = 0;
	QuestHrtf::FilterCacheKey nextKey;
	bool needsBuild = true;
	{
		std::lock_guard<std::mutex> lock(gControlMutex);
		GameChannelShadow &out = gShadow[channel];
		out.spatial = !is2D;
		x = out.x;
		y = out.y;
		z = out.z;
		out.distanceGain = computeDistanceGain(x, y, z, out.minDistance, out.maxDistance);
		out.pan = computePanFromPos(x, y, z);

		VoiceCmd cmd{};
		cmd.type = CmdType::Set2D;
		cmd.channel = uint8_t(channel);
		cmd.flag = out.spatial ? 1u : 0u;
		cmd.u0 = out.pan;
		cmd.f0 = out.distanceGain;
		pushVoiceCmd(cmd);

		nextKey = QuestHrtf::MakeFilterCacheKey(x, y, z, !is2D);
		if(out.hrtfKeyValid && out.hrtfKey == nextKey){
			needsBuild = false;
		}else{
			nextVersion = out.filterVersion;
		}
	}
	if(!needsBuild)
		return;
	QuestHrtf::Filter built;
	built.version = nextVersion;
	QuestHrtf::Build(built, x, y, z, !is2D, false);
	{
		std::lock_guard<std::mutex> lock(gControlMutex);
		if(gShadow[channel].spatial == !is2D){
			gShadow[channel].filterVersion = built.version;
			gShadow[channel].hrtfKey = nextKey;
			gShadow[channel].hrtfKeyValid = true;
			gHrtfTriple[channel].Publish(built);
		}
	}
}

void
QuestAudio::SetChannelOcclusion(unsigned int channel, float occlusion)
{
	if(channel >= MAXCHANNELS) return;
	VoiceCmd cmd{};
	cmd.type = CmdType::SetOcclusion;
	cmd.channel = uint8_t(channel);
	cmd.f0 = std::isfinite(occlusion) ? std::max(0.0f, std::min(1.0f, occlusion)) : 0.0f;
	std::lock_guard<std::mutex> lock(gControlMutex);
	pushVoiceCmd(cmd);
}

void
QuestAudio::SetCabinOcclusion(bool closedCabin)
{
	gCabinOcclusionAmount.store(closedCabin ? 0.58f : 0.0f, std::memory_order_relaxed);
}

void
QuestAudio::SetCabinOcclusionAmount(float occlusionAmount)
{
	const float clamped = std::isfinite(occlusionAmount)
		? std::max(0.0f, std::min(0.62f, occlusionAmount)) : 0.0f;
	gCabinOcclusionAmount.store(clamped, std::memory_order_relaxed);
}

void
QuestAudio::SetChannelCone(unsigned int channel, const float localDir[3],
                           float innerDeg, float outerDeg, float outerGain)
{
	if(channel >= MAXCHANNELS) return;
	VoiceCmd cmd{};
	cmd.type = CmdType::SetCone;
	cmd.channel = uint8_t(channel);
	if(localDir && outerDeg > 0.0f){
		cmd.f0 = std::isfinite(localDir[0]) ? localDir[0] : 0.0f;
		cmd.f1 = std::isfinite(localDir[1]) ? localDir[1] : 1.0f;
		cmd.f2 = std::isfinite(localDir[2]) ? localDir[2] : 0.0f;
		cmd.f3 = std::isfinite(innerDeg) ? std::clamp(innerDeg, 0.0f, 360.0f) : 90.0f;
		cmd.f4 = std::isfinite(outerDeg) ? std::clamp(outerDeg, cmd.f3, 360.0f) : 0.0f;
		cmd.f5 = std::isfinite(outerGain) ? std::clamp(outerGain, 0.10f, 1.0f) : 1.0f;
	}else{
		cmd.f4 = 0.0f;
		cmd.f5 = 1.0f;
	}
	std::lock_guard<std::mutex> lock(gControlMutex);
	pushVoiceCmd(cmd);
}

void
QuestAudio::PublishRtHeadOrientation(const float playQuat[4], long long timeNs)
{
	gRtHeadPose.Publish(playQuat, int64_t(timeNs));
}

void
QuestAudio::LatchListenerBaseOrientation(bool firstPerson)
{
	if(!firstPerson){
		std::lock_guard<std::mutex> lock(gControlMutex);
		gGamePendingBaseValid = false;
		gGameListenerBaseValid = false;
		VoiceCmd cmd{};
		cmd.type = CmdType::SetBaseHeadQuat;
		cmd.flag = 0u;
		cmd.f3 = 1.0f;
		pushVoiceCmd(cmd);
		return;
	}
	QuestAudioRt::AtomicPoseRing::Snapshot snap;
	if(!gRtHeadPose.Read(snap))
		return;
	std::lock_guard<std::mutex> lock(gControlMutex);
	gGamePendingBaseQuat[0] = snap.quat[0];
	gGamePendingBaseQuat[1] = snap.quat[1];
	gGamePendingBaseQuat[2] = snap.quat[2];
	gGamePendingBaseQuat[3] = snap.quat[3];
	gGamePendingBaseValid = true;
	gGameListenerBaseQuat[0] = snap.quat[0];
	gGameListenerBaseQuat[1] = snap.quat[1];
	gGameListenerBaseQuat[2] = snap.quat[2];
	gGameListenerBaseQuat[3] = snap.quat[3];
	gGameListenerBaseValid = true;
}

void
QuestAudio::CommitListenerBaseOrientation()
{
	std::lock_guard<std::mutex> lock(gControlMutex);
	if(!gGamePendingBaseValid)
		return;
	VoiceCmd cmd{};
	cmd.type = CmdType::SetBaseHeadQuat;
	cmd.flag = 1u;
	cmd.f0 = gGamePendingBaseQuat[0];
	cmd.f1 = gGamePendingBaseQuat[1];
	cmd.f2 = gGamePendingBaseQuat[2];
	cmd.f3 = gGamePendingBaseQuat[3];
	pushVoiceCmd(cmd);
	gGamePendingBaseValid = false;
}

void
QuestAudio::MarkListenerBaseOrientation()
{
	LatchListenerBaseOrientation(true);
	CommitListenerBaseOrientation();
}

static inline float
median3(float a, float b, float c)
{
	if(a > b) std::swap(a, b);
	if(b > c) std::swap(b, c);
	if(a > b) std::swap(a, b);
	return b;
}

void
QuestAudio::SetRoomReverbProbe(const float distances[5])
{
	if(!distances) return;
	const int slot = gReverbProbeHistIdx % 3;
	gReverbProbeHistIdx = (gReverbProbeHistIdx + 1) % 3;
	for(int i = 0; i < 5; ++i){
		gReverbProbeHistory[i][slot] = distances[i];
		const float med = median3(
			gReverbProbeHistory[i][0],
			gReverbProbeHistory[i][1],
			gReverbProbeHistory[i][2]);
		gReverbProbe[i].store(med, std::memory_order_relaxed);
	}
	gReverbProbeVersion.fetch_add(1, std::memory_order_release);
}

void
QuestAudio::SetVoiceMixCallback(VoiceMixCallback callback)
{
	gVoiceMixCallback.store(callback, std::memory_order_release);
}

float
QuestAudio::ConsumeSubBassHapticLevel()
{
	return gPendingSubBassHaptic.exchange(0.0f, std::memory_order_relaxed);
}

void
QuestAudio::ConsumeSubBassHapticStereo(float *outLeft, float *outRight, float *outFreqHz)
{
	const float l = gPendingSubBassL.exchange(0.0f, std::memory_order_relaxed);
	const float r = gPendingSubBassR.exchange(0.0f, std::memory_order_relaxed);
	const float freq = gPendingSubBassFreqHz.load(std::memory_order_relaxed);
	gPendingSubBassHaptic.store(0.0f, std::memory_order_relaxed);
	if(outLeft) *outLeft = l;
	if(outRight) *outRight = r;
	if(outFreqHz) *outFreqHz = freq;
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

void
QuestAudio::SetSpatialRadioPose(bool active, const float localPos[3], float occlusion, float distanceGain,
                                const float localDashRight[3])
{
	SpatialRadioSnapshot snap{};
	snap.active = active && (localPos != nullptr) &&
		std::isfinite(localPos[0]) && std::isfinite(localPos[1]) && std::isfinite(localPos[2]);
	if(snap.active){
		snap.pos[0] = localPos[0];
		snap.pos[1] = localPos[1];
		snap.pos[2] = localPos[2];
		if(localDashRight != nullptr &&
		   std::isfinite(localDashRight[0]) && std::isfinite(localDashRight[1]) && std::isfinite(localDashRight[2])){
			const float len = std::sqrt(
				localDashRight[0]*localDashRight[0] +
				localDashRight[1]*localDashRight[1] +
				localDashRight[2]*localDashRight[2]);
			if(len > 1e-4f){
				snap.dashRight[0] = localDashRight[0] / len;
				snap.dashRight[1] = localDashRight[1] / len;
				snap.dashRight[2] = localDashRight[2] / len;
				snap.hasDashRight = true;
			}
		}
		{
			std::lock_guard<std::mutex> lock(gControlMutex);
			if(gGameListenerBaseValid){
				snap.baseQuat[0] = gGameListenerBaseQuat[0];
				snap.baseQuat[1] = gGameListenerBaseQuat[1];
				snap.baseQuat[2] = gGameListenerBaseQuat[2];
				snap.baseQuat[3] = gGameListenerBaseQuat[3];
				snap.baseQuatValid = true;
			}
		}
		snap.occlusion = std::isfinite(occlusion) ? std::clamp(occlusion, 0.0f, 1.0f) : 0.0f;
		snap.distGain = std::isfinite(distanceGain) ? std::clamp(distanceGain, 0.0f, 1.25f) : 1.0f;
	}
	const uint32_t seq = gSpatialRadioSeq.load(std::memory_order_relaxed);
	gSpatialRadioSeq.store(seq + 1u, std::memory_order_release);
	std::atomic_thread_fence(std::memory_order_acq_rel);
	gSpatialRadioData = snap;
	std::atomic_thread_fence(std::memory_order_release);
	gSpatialRadioSeq.store(seq + 2u, std::memory_order_release);

	const bool prevActive = gSpatialRadioActiveFlag.exchange(snap.active, std::memory_order_relaxed);
	if(prevActive != snap.active)
		applyStreamVolume(0);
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
	LOGI("Native spatial audio backend initialised (lock-free RT mixer)");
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
	std::lock_guard<std::mutex> lock(gControlMutex);
	for(size_t i = 0; i < kTotalChannels; ++i){
		GameChannelShadow &ch = gShadow[i];
		if(!ch.valid) continue;
		uint32 vol = ch.rawVolume;
		if(ch.isCutsceneDucked)
			vol >>= 2;
		vol = m_nEffectsFadeVolume * vol * m_nEffectsVolume >> 14;
		const uint32 clamped = std::min<uint32>(vol, MAX_VOLUME);
		if(clamped != ch.volume){
			ch.volume = clamped;
			VoiceCmd cmd{};
			cmd.type = CmdType::Volume;
			cmd.channel = uint8_t(i);
			cmd.u0 = clamped;
			pushVoiceCmd(cmd);
		}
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
	if(channel >= kTotalChannels) return;
	VoiceCmd cmd{};
	cmd.type = CmdType::Reverb;
	cmd.channel = uint8_t(channel);
	cmd.flag = reverb != 0 ? 1u : 0u;
	std::lock_guard<std::mutex> lock(gControlMutex);
	pushVoiceCmd(cmd);
}

bool8
cSampleManager::InitialiseChannel(uint32 channel, uint32 sfx, uint8 bank)
{
	if(channel >= kTotalChannels ||
	   sfx >= TOTAL_AUDIO_SAMPLES || !IsSampleBankLoaded(bank))
		return false;
	const tSample &sample = m_aSamples[sfx];
	if(sample.nOffset < 0 || sample.nSize < 2 ||
	   uint64(sample.nOffset) + sample.nSize > gRawSize)
		return false;
	std::lock_guard<std::mutex> lock(gControlMutex);
	GameChannelShadow &out = gShadow[channel];
	const uint32_t revision = out.revision + 1u;
	const uint32_t filtVer = out.filterVersion + 1u;
	out = GameChannelShadow{};
	out.revision = revision;
	out.filterVersion = filtVer;
	out.frameCount = sample.nSize / 2;
	out.valid = true;
	out.spatial = channel < MAXCHANNELS;
	out.playing = false;

	// Publish an inactive filter so a recycled slot never inherits the old voice's HRIR.
	QuestHrtf::Filter inactive{};
	inactive.version = filtVer;
	inactive.active = false;
	gHrtfTriple[channel].Publish(inactive);

	VoiceCmd cmd{};
	cmd.type = CmdType::Init;
	cmd.channel = uint8_t(channel);
	cmd.flag = out.spatial ? 1u : 0u;
	cmd.u0 = revision;
	cmd.u1 = sfx;
	cmd.u2 = out.frameCount;
	cmd.f0 = float(sample.nFrequency > 0 ? sample.nFrequency : DIGITALRATE);
	pushVoiceCmd(cmd);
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
	const uint32 clamped = std::min<uint32>(scaled, MAX_VOLUME);
	std::lock_guard<std::mutex> lock(gControlMutex);
	gShadow[channel].rawVolume = raw;
	gShadow[channel].isCutsceneDucked = cutscene;
	gShadow[channel].volume = clamped;
	VoiceCmd cmd{};
	cmd.type = CmdType::Volume;
	cmd.channel = uint8_t(channel);
	cmd.u0 = clamped;
	pushVoiceCmd(cmd);
}

void
cSampleManager::SetChannel3DPosition(uint32 channel, float x, float y, float z)
{
	if(channel >= MAXCHANNELS) return;
	bool spatial = true;
	uint32_t prevVersion = 0;
	QuestHrtf::FilterCacheKey nextKey;
	bool needsBuild = true;
	VoiceCmd posCmd{};
	{
		std::lock_guard<std::mutex> lock(gControlMutex);
		GameChannelShadow &out = gShadow[channel];
		out.x = x;
		out.y = y;
		out.z = z;
		spatial = out.spatial;
		out.distanceGain = computeDistanceGain(x, y, z, out.minDistance, out.maxDistance);
		out.pan = computePanFromPos(x, y, z);

		posCmd.type = CmdType::SetPos;
		posCmd.channel = uint8_t(channel);
		posCmd.u0 = out.pan;
		posCmd.f0 = x;
		posCmd.f1 = y;
		posCmd.f2 = z;
		posCmd.f3 = out.distanceGain;

		nextKey = QuestHrtf::MakeFilterCacheKey(x, y, z, spatial);
		if(out.hrtfKeyValid && out.hrtfKey == nextKey){
			needsBuild = false;
			pushVoiceCmd(posCmd);
		}else{
			prevVersion = out.filterVersion;
		}
	}
	if(!needsBuild)
		return;
	// Build and publish the new base HRTF filter BEFORE enqueuing SetPos so the
	// RT audio thread never observes new channel coordinates paired with a stale
	// previous-frame base filter.
	QuestHrtf::Filter built;
	built.version = prevVersion;
	QuestHrtf::Build(built, x, y, z, spatial, false);
	{
		std::lock_guard<std::mutex> lock(gControlMutex);
		if(gShadow[channel].spatial == spatial){
			gShadow[channel].filterVersion = built.version;
			gShadow[channel].hrtfKey = nextKey;
			gShadow[channel].hrtfKeyValid = true;
			gHrtfTriple[channel].Publish(built);
		}
		pushVoiceCmd(posCmd);
	}
}

void cSampleManager::SetChannel3DDistances(uint32 channel, float maxDist, float minDist)
{
	if(channel >= MAXCHANNELS) return;
	std::lock_guard<std::mutex> lock(gControlMutex);
	GameChannelShadow &out = gShadow[channel];
	if(out.maxDistance == maxDist && out.minDistance == minDist) return;
	out.maxDistance = maxDist;
	out.minDistance = minDist;
	out.distanceGain = computeDistanceGain(out.x, out.y, out.z, out.minDistance, out.maxDistance);
	VoiceCmd cmd{};
	cmd.type = CmdType::SetDist;
	cmd.channel = uint8_t(channel);
	cmd.f0 = out.distanceGain;
	pushVoiceCmd(cmd);
}

void cSampleManager::SetChannelVolume(uint32 channel, uint32 volume)
{
	if(channel != CHANNEL2D) return;
	const uint32 raw = std::min<uint32>(volume, MAX_VOLUME);
	const uint32 scaled = m_nEffectsFadeVolume * raw * m_nEffectsVolume >> 14;
	const uint32 clamped = std::min<uint32>(scaled, MAX_VOLUME);
	std::lock_guard<std::mutex> lock(gControlMutex);
	gShadow[channel].rawVolume = raw;
	gShadow[channel].isCutsceneDucked = false;
	gShadow[channel].volume = clamped;
	VoiceCmd cmd{};
	cmd.type = CmdType::Volume;
	cmd.channel = uint8_t(channel);
	cmd.u0 = clamped;
	pushVoiceCmd(cmd);
}

void cSampleManager::SetChannelPan(uint32 channel, uint32 pan)
{
	if(channel != CHANNEL2D) return;
	const uint32 clamped = std::min<uint32>(pan, MAX_VOLUME);
	std::lock_guard<std::mutex> lock(gControlMutex);
	gShadow[channel].pan = clamped;
	VoiceCmd cmd{};
	cmd.type = CmdType::Pan;
	cmd.channel = uint8_t(channel);
	cmd.u0 = clamped;
	pushVoiceCmd(cmd);
}

void cSampleManager::SetChannelFrequency(uint32 channel, uint32 frequency)
{
	if(channel >= kTotalChannels) return;
	VoiceCmd cmd{};
	cmd.type = CmdType::Frequency;
	cmd.channel = uint8_t(channel);
	cmd.u0 = std::max(1u, frequency);
	std::lock_guard<std::mutex> lock(gControlMutex);
	pushVoiceCmd(cmd);
}

void cSampleManager::SetChannelLoopPoints(uint32 channel, uint32 start, int32 end)
{
	if(channel >= kTotalChannels) return;
	std::lock_guard<std::mutex> lock(gControlMutex);
	const uint32 frameCount = gShadow[channel].frameCount;
	VoiceCmd cmd{};
	cmd.type = CmdType::LoopPoints;
	cmd.channel = uint8_t(channel);
	cmd.u0 = start / 2;
	cmd.u1 = end < 0 ? frameCount : std::min<uint32>(uint32(end) / 2, frameCount);
	pushVoiceCmd(cmd);
}

void cSampleManager::SetChannelLoopCount(uint32 channel, uint32 count)
{
	if(channel >= kTotalChannels) return;
	VoiceCmd cmd{};
	cmd.type = CmdType::LoopCount;
	cmd.channel = uint8_t(channel);
	cmd.u0 = count;
	std::lock_guard<std::mutex> lock(gControlMutex);
	pushVoiceCmd(cmd);
}

bool8 cSampleManager::GetChannelUsedFlag(uint32 channel)
{
	if(channel >= kTotalChannels) return false;
	std::lock_guard<std::mutex> lock(gControlMutex);
	GameChannelShadow &ch = gShadow[channel];
	if(!ch.playing)
		return false;
	if(gRtFinishedRevision[channel].load(std::memory_order_acquire) == ch.revision){
		ch.playing = false;
		ch.stopping = false;
		return false;
	}
	return true;
}

void cSampleManager::StartChannel(uint32 channel)
{
	if(channel >= kTotalChannels) return;
	std::lock_guard<std::mutex> lock(gControlMutex);
	GameChannelShadow &ch = gShadow[channel];
	if(ch.valid){
		ch.revision++;
		ch.playing = true;
		ch.stopping = false;
		VoiceCmd cmd{};
		cmd.type = CmdType::Start;
		cmd.channel = uint8_t(channel);
		cmd.u0 = ch.revision;
		pushVoiceCmd(cmd);
	}
}

void cSampleManager::StopChannel(uint32 channel)
{
	if(channel >= kTotalChannels) return;
	std::lock_guard<std::mutex> lock(gControlMutex);
	GameChannelShadow &ch = gShadow[channel];
	if(ch.playing && !ch.stopping){
		ch.stopping = true;
		VoiceCmd cmd{};
		cmd.type = CmdType::Stop;
		cmd.channel = uint8_t(channel);
		cmd.flag = 1u; // 3 ms fade-out
		cmd.u0 = ch.revision;
		pushVoiceCmd(cmd);
	}else{
		ch.playing = false;
		ch.stopping = false;
		ch.revision++;
		VoiceCmd cmd{};
		cmd.type = CmdType::Stop;
		cmd.channel = uint8_t(channel);
		cmd.flag = 0u;
		cmd.u0 = ch.revision;
		pushVoiceCmd(cmd);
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
	if(!mapping || _read(gRawFd, mapping, unsigned(gRawSize)) != int(gRawSize)) {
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
