#pragma once
#ifndef LIBERTYVR_NET_VOICE_CHAT_H
#define LIBERTYVR_NET_VOICE_CHAT_H

#include "NetProtocol.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lcvr::net {

enum class VoiceChannelMode : uint8_t {
	Off = 0,         // Privacy-safe default: microphone muted, zero voice egress (still receives others!)
	Proximity3D = 1, // Spatialized via QuestHrtf within 38 m
	TeamRadio = 2    // Team/co-op-wide walkie-talkie bandpass channel
};

enum class VoiceInputMode : uint8_t {
	OpenMicVad = 0, // Automatic Voice Activity Detection
	PushToTalk = 1  // Transmit only while PTT key / VR button is held
};

inline const char *VoiceInputModeName(VoiceInputMode mode)
{
	switch(mode){
	case VoiceInputMode::OpenMicVad: return "OPEN MIC (VAD)";
	case VoiceInputMode::PushToTalk: return "PUSH-TO-TALK";
	}
	return "OPEN MIC (VAD)";
}

enum class VoiceCodecId : uint8_t {
	ImaAdpcm16k = 0, // Built-in zero-dependency 20 ms stateless-per-frame IMA ADPCM (164 B/frame)
	Opus16k = 1      // Reserved tag for optional external libopus builds
};

constexpr int kVoiceSampleRateHz = 16000;
constexpr size_t kVoiceFrameSamples = 320; // 20 ms at 16 kHz
constexpr size_t kVoiceAdpcmPayloadBytes = 4u + (kVoiceFrameSamples / 2u); // 164 B
constexpr size_t kMaxVoicePayloadBytes = 240u;
constexpr float kVoiceProximityFullGainMeters = 2.5f;
constexpr float kVoiceProximityMaxMeters = 38.0f;

inline const char *VoiceChannelModeName(VoiceChannelMode mode)
{
	switch(mode){
	case VoiceChannelMode::Off:         return "MUTED";
	case VoiceChannelMode::Proximity3D: return "PROXIMITY 3D";
	case VoiceChannelMode::TeamRadio:   return "TEAM RADIO";
	}
	return "MUTED";
}

struct VoiceWirePacket {
	uint8_t speakerPlayerId = kInvalidPlayerId;
	VoiceChannelMode mode = VoiceChannelMode::Proximity3D;
	VoiceCodecId codec = VoiceCodecId::ImaAdpcm16k;
	uint16_t seq = 0;
	std::vector<uint8_t> encoded;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(speakerPlayerId);
		w.WriteU8(static_cast<uint8_t>(mode));
		w.WriteU8(static_cast<uint8_t>(codec));
		w.WriteU16(seq);
		const uint16_t len = static_cast<uint16_t>(std::min<size_t>(kMaxVoicePayloadBytes, encoded.size()));
		w.WriteU16(len);
		if(len > 0)
			w.WriteBytes(encoded.data(), len);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t modeRaw = 0, codecRaw = 0;
		uint16_t len = 0;
		if(!r.ReadU8(speakerPlayerId) || !r.ReadU8(modeRaw) || !r.ReadU8(codecRaw) ||
		   !r.ReadU16(seq) || !r.ReadU16(len))
			return false;
		if(modeRaw > static_cast<uint8_t>(VoiceChannelMode::TeamRadio) ||
		   codecRaw > static_cast<uint8_t>(VoiceCodecId::Opus16k) ||
		   len == 0 || len > kMaxVoicePayloadBytes || r.Remaining() < len)
			return false;
		mode = static_cast<VoiceChannelMode>(modeRaw);
		codec = static_cast<VoiceCodecId>(codecRaw);
		encoded.resize(len);
		return r.ReadBytes(encoded.data(), len);
	}
};

// Stateless-per-frame 4-bit IMA ADPCM codec:
// Each 20 ms frame (320 samples @ 16 kHz) carries its own initial predictor & step index,
// so dropped UDP packets on Channel::AmbientVoice never corrupt subsequent frames.
class ImaAdpcmCodec {
public:
	static constexpr int kIndexTable[16] = {
		-1, -1, -1, -1, 2, 4, 6, 8,
		-1, -1, -1, -1, 2, 4, 6, 8
	};
	static constexpr int kStepTable[89] = {
		7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
		34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
		157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
		724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
		3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
		15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
	};

	static void Encode20ms(const int16_t pcm[kVoiceFrameSamples], std::vector<uint8_t> &out)
	{
		out.resize(kVoiceAdpcmPayloadBytes);
		int predictor = pcm[0];
		// Pick initial stepIndex from the initial transient slope so stateless 20 ms frames
		// never suffer startup slope overload on voice/tone attacks.
		int initDiff = 0;
		for(size_t i = 1; i < 8u && i < kVoiceFrameSamples; ++i){
			const int d = std::abs(int(pcm[i]) - int(pcm[i - 1]));
			if(d > initDiff) initDiff = d;
		}
		int stepIndex = 0;
		while(stepIndex < 88 && kStepTable[stepIndex] < (initDiff / 2))
			++stepIndex;

		out[0] = static_cast<uint8_t>(predictor & 0xFF);
		out[1] = static_cast<uint8_t>((predictor >> 8) & 0xFF);
		out[2] = static_cast<uint8_t>(stepIndex);
		out[3] = 0u;

		auto encodeSample = [&](int sample) -> uint8_t {
			const int step = kStepTable[stepIndex];
			int diff = sample - predictor;
			uint8_t code = 0;
			if(diff < 0){
				code = 8u;
				diff = -diff;
			}
			int vpdiff = step >> 3;
			if(diff >= step){ code |= 4u; diff -= step; vpdiff += step; }
			if(diff >= (step >> 1)){ code |= 2u; diff -= (step >> 1); vpdiff += (step >> 1); }
			if(diff >= (step >> 2)){ code |= 1u; vpdiff += (step >> 2); }

			if(code & 8u) predictor -= vpdiff;
			else predictor += vpdiff;
			predictor = std::clamp(predictor, -32768, 32767);
			stepIndex = std::clamp(stepIndex + kIndexTable[code], 0, 88);
			return code;
		};

		for(size_t i = 0; i < kVoiceFrameSamples; i += 2){
			const uint8_t lo = encodeSample(pcm[i]);
			const uint8_t hi = encodeSample(pcm[i + 1]);
			out[4u + (i / 2u)] = static_cast<uint8_t>((lo & 0x0Fu) | ((hi & 0x0Fu) << 4u));
		}
	}

	static bool Decode20ms(const uint8_t *data, size_t len, int16_t pcmOut[kVoiceFrameSamples])
	{
		if(data == nullptr || len != kVoiceAdpcmPayloadBytes)
			return false;

		int predictor = static_cast<int16_t>(
			static_cast<uint16_t>(data[0]) | (static_cast<uint16_t>(data[1]) << 8u));
		int stepIndex = std::clamp(static_cast<int>(data[2]), 0, 88);

		auto decodeNibble = [&](uint8_t code) -> int16_t {
			const int step = kStepTable[stepIndex];
			int vpdiff = step >> 3;
			if(code & 4u) vpdiff += step;
			if(code & 2u) vpdiff += (step >> 1);
			if(code & 1u) vpdiff += (step >> 2);
			if(code & 8u) predictor -= vpdiff;
			else predictor += vpdiff;
			predictor = std::clamp(predictor, -32768, 32767);
			stepIndex = std::clamp(stepIndex + kIndexTable[code & 0x0Fu], 0, 88);
			return static_cast<int16_t>(predictor);
		};

		for(size_t i = 0; i < kVoiceFrameSamples; i += 2){
			const uint8_t packed = data[4u + (i / 2u)];
			pcmOut[i]     = decodeNibble(packed & 0x0Fu);
			pcmOut[i + 1] = decodeNibble((packed >> 4u) & 0x0Fu);
		}
		return true;
	}
};

// RMS energy + hangover Voice Activity Detector so silent mics send 0 packets/sec.
class VoiceActivityDetector {
public:
	explicit VoiceActivityDetector(float rmsThreshold = 120.0f, int hangoverFrames = 8)
		: rmsThreshold_(rmsThreshold), hangoverFrames_(hangoverFrames) {}

	bool ProcessFrame(const int16_t pcm[kVoiceFrameSamples])
	{
		double sumSq = 0.0;
		for(size_t i = 0; i < kVoiceFrameSamples; ++i){
			const double s = static_cast<double>(pcm[i]);
			sumSq += s * s;
		}
		const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(kVoiceFrameSamples)));
		lastRms_ = rms;
		if(rms >= rmsThreshold_){
			hangoverRemaining_ = hangoverFrames_;
			return true;
		}
		if(hangoverRemaining_ > 0){
			--hangoverRemaining_;
			return true;
		}
		return false;
	}

	float LastRms() const { return lastRms_; }
	void Reset() { hangoverRemaining_ = 0; lastRms_ = 0.0f; }

private:
	float rmsThreshold_ = 220.0f;
	int hangoverFrames_ = 6;
	int hangoverRemaining_ = 0;
	float lastRms_ = 0.0f;
};

// Ordered per-speaker 8-slot jitter buffer with 2-frame (40 ms) prebuffer and smooth underrun fade.
class VoiceJitterBuffer {
public:
	static constexpr size_t kSlots = 8u;
	static constexpr size_t kPrebufferFrames = 2u;

	void Reset()
	{
		for(auto &s : slots_) s.valid = false;
		primed_ = false;
		hasReadSeq_ = false;
		nextReadSeq_ = 0;
		queuedCount_ = 0;
		lastOutSample_ = 0.0f;
	}

	bool PushEncoded(uint16_t seq, VoiceCodecId codec, const uint8_t *data, size_t len)
	{
		if(codec != VoiceCodecId::ImaAdpcm16k)
			return false;
		int16_t decoded[kVoiceFrameSamples]{};
		if(!ImaAdpcmCodec::Decode20ms(data, len, decoded))
			return false;
		return PushDecodedPcm(seq, decoded);
	}

	bool PushDecodedPcm(uint16_t seq, const int16_t decoded[kVoiceFrameSamples])
	{
		if(decoded == nullptr)
			return false;

		if(!hasReadSeq_){
			nextReadSeq_ = seq;
			hasReadSeq_ = true;
		}else{
			const int16_t delta = static_cast<int16_t>(seq - nextReadSeq_);
			if(delta < 0)
				return false; // Late packet already played past
			if(delta >= static_cast<int16_t>(kSlots)){
				// Jump forward on long silence/burst gap.
				for(auto &s : slots_) s.valid = false;
				queuedCount_ = 0;
				nextReadSeq_ = seq;
				primed_ = false;
			}
		}

		Slot &slot = slots_[seq % kSlots];
		if(!slot.valid || slot.seq != seq){
			if(!slot.valid) ++queuedCount_;
			slot.valid = true;
			slot.seq = seq;
			std::memcpy(slot.pcm.data(), decoded, sizeof(int16_t) * kVoiceFrameSamples);
		}
		if(queuedCount_ >= kPrebufferFrames)
			primed_ = true;
		return true;
	}

	// Pops next 20 ms frame into float [-1, 1]. Returns true if real audio was played,
	// or false while filling with smooth fade-to-zero concealment on underrun.
	bool PopFloatFrame(float outPcm[kVoiceFrameSamples])
	{
		if(!primed_ || !hasReadSeq_){
			FadeToSilence(outPcm);
			return false;
		}
		Slot &slot = slots_[nextReadSeq_ % kSlots];
		if(slot.valid && slot.seq == nextReadSeq_){
			for(size_t i = 0; i < kVoiceFrameSamples; ++i)
				outPcm[i] = static_cast<float>(slot.pcm[i]) * (1.0f / 32768.0f);
			lastOutSample_ = outPcm[kVoiceFrameSamples - 1u];
			slot.valid = false;
			if(queuedCount_ > 0) --queuedCount_;
			++nextReadSeq_;
			if(queuedCount_ == 0)
				primed_ = false;
			return true;
		}
		++nextReadSeq_;
		if(queuedCount_ == 0)
			primed_ = false;
		FadeToSilence(outPcm);
		return false;
	}

	size_t QueuedFrames() const { return queuedCount_; }

private:
	struct Slot {
		bool valid = false;
		uint16_t seq = 0;
		std::array<int16_t, kVoiceFrameSamples> pcm{};
	};

	void FadeToSilence(float outPcm[kVoiceFrameSamples])
	{
		float s = lastOutSample_;
		for(size_t i = 0; i < kVoiceFrameSamples; ++i){
			s *= 0.96f;
			outPcm[i] = s;
		}
		lastOutSample_ = std::fabs(s) < 1e-5f ? 0.0f : s;
	}

	std::array<Slot, kSlots> slots_{};
	bool primed_ = false;
	bool hasReadSeq_ = false;
	uint16_t nextReadSeq_ = 0;
	size_t queuedCount_ = 0;
	float lastOutSample_ = 0.0f;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_VOICE_CHAT_H
