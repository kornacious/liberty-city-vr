#pragma once
#ifndef LIBERTYVR_NET_VOICE_SPATIALIZER_H
#define LIBERTYVR_NET_VOICE_SPATIALIZER_H

#include "NetQuantize.h"
#include "NetVoiceChat.h"
#include "QuestHrtf.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lcvr::net {

inline float ComputeVoiceProximityGain(float distanceMeters)
{
	if(!std::isfinite(distanceMeters) || distanceMeters >= kVoiceProximityMaxMeters)
		return 0.0f;
	if(distanceMeters <= kVoiceProximityFullGainMeters)
		return 1.0f;
	// Smooth inverse-distance attenuation tapering cleanly to 0 at kVoiceProximityMaxMeters.
	const float invDist = kVoiceProximityFullGainMeters / distanceMeters;
	const float edgeT = (distanceMeters - kVoiceProximityFullGainMeters) /
	                    (kVoiceProximityMaxMeters - kVoiceProximityFullGainMeters);
	const float taper = 0.5f * (1.0f + std::cos(edgeT * 3.14159265f));
	return std::clamp(invDist * 0.5f + taper * 0.5f, 0.0f, 1.0f) * taper;
}

// Client-side per-speaker 3D binaural HRTF / Team-Radio voice stream mixer (16 kHz -> 48 kHz).
class SpeakerSpatialStream {
public:
	static constexpr size_t kFrame48kSamples = kVoiceFrameSamples * 3u; // 960 samples = 20 ms @ 48 kHz

	void Reset()
	{
		jitter_.Reset();
		hrtfInit_ = false;
		lastCacheKey_ = QuestHrtf::FilterCacheKey{};
		lastMonoSample_ = 0.0f;
		radioHpPrevIn_ = 0.0f;
		radioHpPrevOut_ = 0.0f;
		radioLpState_ = 0.0f;
	}

	bool PushPacket(const VoiceWirePacket &pkt)
	{
		lastMode_ = pkt.mode;
		return jitter_.PushEncoded(pkt.seq, pkt.codec, pkt.encoded.data(), pkt.encoded.size());
	}

	bool PushDecodedPacket(uint16_t seq, VoiceChannelMode mode, const int16_t pcm[kVoiceFrameSamples])
	{
		lastMode_ = mode;
		return jitter_.PushDecodedPcm(seq, pcm);
	}

	VoiceJitterBuffer &Jitter() { return jitter_; }
	const VoiceJitterBuffer &Jitter() const { return jitter_; }

	// Pulls one 20 ms decoded frame (upsampled 3x to 960 stereo frames @ 48 kHz) and
	// additively mixes it into interleavedStereoOut (length >= 2 * kFrame48kSamples).
	// Returns true when non-silent audio was mixed.
	bool Mix20ms48kStereo(const Vec3 &listenerHeadPos,
	                      const Vec3 &listenerRight,
	                      const Vec3 &listenerForward,
	                      const Vec3 &listenerUp,
	                      const Vec3 &speakerHeadPos,
	                      VoiceChannelMode mode,
	                      float *interleavedStereoOut,
	                      float gainMultiplier = 1.0f)
	{
		if(interleavedStereoOut == nullptr || mode == VoiceChannelMode::Off)
			return false;
		const float effUserGain = std::clamp(gainMultiplier, 0.0f, 2.25f);

		float mono16k[kVoiceFrameSamples]{};
		const bool hasVoice = jitter_.PopFloatFrame(mono16k);
		if((!hasVoice && std::fabs(lastMonoSample_) < 1e-5f) || effUserGain <= 1e-4f){
			lastMonoSample_ = 0.0f;
			return false;
		}

		if(mode == VoiceChannelMode::TeamRadio){
			// Crisp 350 Hz - 3.4 kHz 1-pole bandpass walkie-talkie mix (both ears equal).
			constexpr float kHpAlpha = 0.955f;
			constexpr float kLpAlpha = 0.36f;
			const float radioGain = 0.65f * effUserGain;
			float prev = lastMonoSample_;
			for(size_t i = 0; i < kVoiceFrameSamples; ++i){
				const float cur = mono16k[i];
				for(int sub = 0; sub < 3; ++sub){
					const float t = static_cast<float>(sub + 1) * (1.0f / 3.0f);
					const float s = prev + (cur - prev) * t;
					const float hp = kHpAlpha * (radioHpPrevOut_ + s - radioHpPrevIn_);
					radioHpPrevIn_ = s;
					radioHpPrevOut_ = hp;
					radioLpState_ += kLpAlpha * (hp - radioLpState_);
					const float out = radioLpState_ * radioGain;
					const size_t idx = (i * 3u + static_cast<size_t>(sub)) * 2u;
					interleavedStereoOut[idx]     += out;
					interleavedStereoOut[idx + 1] += out;
				}
				prev = cur;
			}
			lastMonoSample_ = prev;
			return hasVoice;
		}

		// Proximity3D mode: transform speaker into listener head frame (+left, +forward, +up).
		const float dx = speakerHeadPos.x - listenerHeadPos.x;
		const float dy = speakerHeadPos.y - listenerHeadPos.y;
		const float dz = speakerHeadPos.z - listenerHeadPos.z;
		const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
		const float gain = ComputeVoiceProximityGain(dist) * effUserGain;
		if(gain <= 1e-4f){
			lastMonoSample_ = mono16k[kVoiceFrameSamples - 1u];
			return false;
		}

		const float rightProj   = dx * listenerRight.x   + dy * listenerRight.y   + dz * listenerRight.z;
		const float leftProj    = -rightProj; // QuestHrtf convention: listener X points LEFT
		const float forwardProj = dx * listenerForward.x + dy * listenerForward.y + dz * listenerForward.z;
		const float upProj      = dx * listenerUp.x      + dy * listenerUp.y      + dz * listenerUp.z;

		const auto key = QuestHrtf::MakeFilterCacheKey(leftProj, forwardProj, upProj, true);
		if(!hrtfInit_ || key != lastCacheKey_){
			QuestHrtf::Build(filter_, leftProj, forwardProj, upProj, true, /*reconstructCausalEar=*/false);
			if(!hrtfInit_){
				history_.Reset(filter_.version, filter_);
				hrtfInit_ = true;
			}
			lastCacheKey_ = key;
		}

		float prev = lastMonoSample_;
		for(size_t i = 0; i < kVoiceFrameSamples; ++i){
			const float cur = mono16k[i];
			for(int sub = 0; sub < 3; ++sub){
				const float t = static_cast<float>(sub + 1) * (1.0f / 3.0f);
				const float s = (prev + (cur - prev) * t) * gain;
				float l = 0.0f, r = 0.0f;
				if(filter_.active){
					history_.Process(s, filter_, l, r);
				}else{
					l = s;
					r = s;
				}
				const size_t idx = (i * 3u + static_cast<size_t>(sub)) * 2u;
				interleavedStereoOut[idx]     += l;
				interleavedStereoOut[idx + 1] += r;
			}
			prev = cur;
		}
		lastMonoSample_ = prev;
		return hasVoice;
	}

private:
	VoiceJitterBuffer jitter_;
	VoiceChannelMode lastMode_ = VoiceChannelMode::Proximity3D;
	QuestHrtf::Filter filter_{};
	QuestHrtf::FilterCacheKey lastCacheKey_{};
	QuestHrtf::History history_{};
	bool hrtfInit_ = false;
	float lastMonoSample_ = 0.0f;
	float radioHpPrevIn_ = 0.0f;
	float radioHpPrevOut_ = 0.0f;
	float radioLpState_ = 0.0f;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_VOICE_SPATIALIZER_H
