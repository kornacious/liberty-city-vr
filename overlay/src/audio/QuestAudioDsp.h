#pragma once
#ifndef LIBERTYVR_QUEST_AUDIO_DSP_H
#define LIBERTYVR_QUEST_AUDIO_DSP_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace QuestAudioDsp {

// Soft-knee limiter for the 32-bit stereo accumulation buffer.
// Bit-exact unity passthrough for |x| <= kSoftClipKnee (~-2.5 dBFS); smooth
// C1-continuous asymptotic compression above the knee into [-32767, +32767].
static constexpr int32_t kSoftClipKnee = 24576;
static constexpr int32_t kSoftClipMax = 32767;
static constexpr float kSoftClipHeadroom = float(kSoftClipMax - kSoftClipKnee);

inline int16_t SoftClipSample(int32_t value)
{
	if(value >= -kSoftClipKnee && value <= kSoftClipKnee)
		return static_cast<int16_t>(value);

	const bool negative = value < 0;
	const double mag = negative ? -static_cast<double>(value) : static_cast<double>(value);
	const double excess = mag - static_cast<double>(kSoftClipKnee);
	const double headroom = static_cast<double>(kSoftClipHeadroom);
	const double compressed = static_cast<double>(kSoftClipKnee) +
		(headroom * excess) / (excess + headroom);
	int32_t out = static_cast<int32_t>(std::lrint(compressed));
	if(out > kSoftClipMax)
		out = kSoftClipMax;
	return static_cast<int16_t>(negative ? -out : out);
}

// Per-voice 1-pole low-pass filter for acoustic occlusion / closed-cabin muffling.
struct OnePoleLowPass
{
	float state = 0.0f;

	void Reset() { state = 0.0f; }

	float Process(float input, float alpha)
	{
		if(alpha >= 0.9999f){
			state = input;
			return input;
		}
		state += alpha * (input - state);
		return state;
	}
};

// Maps normalized occlusion [0.0 = clear, 1.0 = fully occluded / closed cabin]
// to a 1-pole LPF coefficient (alpha) and subtle linear gain attenuation.
struct OcclusionParams
{
	float alpha; // 1.0 = bypass, smaller = stronger high-frequency rolloff
	float gain;  // [0.55 .. 1.0]
};

inline OcclusionParams ComputeOcclusionParams(float occlusion, float sampleRate = 48000.0f)
{
	if(!std::isfinite(occlusion) || occlusion <= 0.001f)
		return { 1.0f, 1.0f };
	const float occ = std::min(1.0f, std::max(0.0f, occlusion));
	const float sr = (std::isfinite(sampleRate) && sampleRate >= 8000.0f) ? sampleRate : 48000.0f;
	// Smooth exponential cutoff sweep from 16 kHz (clear) down to 1.2 kHz (fully occluded).
	const float cutoffHz = 16000.0f * std::pow(1200.0f / 16000.0f, occ);
	const float rc = 1.0f / (6.28318530718f * cutoffHz);
	const float dt = 1.0f / sr;
	const float alpha = std::min(1.0f, std::max(0.01f, dt / (rc + dt)));
	const float gain = 1.0f - 0.42f * occ;
	return { alpha, gain };
}

// Subtle distance-based high-frequency air absorption for far-away world sources (> 35 m).
// Returns an occlusion amount in [0.0, 0.45] that blends with explicit/cabin occlusion.
inline float ComputeDistanceAirAbsorption(float distanceMetres)
{
	if(!std::isfinite(distanceMetres) || distanceMetres <= 35.0f)
		return 0.0f;
	const float t = std::min(1.0f, (distanceMetres - 35.0f) / 105.0f);
	return t * 0.45f;
}

// Diegetic 3D car radio stereo balance in the game's LEFT-positive listener frame
// (X left, Y forward, Z up). Turning the head shifts the dashboard radio across the
// ears while preserving stereo width so music never collapses to mono.
struct DashboardRadioGains
{
	float leftGain;
	float rightGain;
};

inline DashboardRadioGains ComputeDashboardRadioPan(float relX, float relY, float stereoWidth = 0.55f)
{
	if(!std::isfinite(relX) || !std::isfinite(relY))
		return { 1.0f, 1.0f };
	const float width = std::min(1.0f, std::max(0.0f, std::isfinite(stereoWidth) ? stereoWidth : 0.55f));
	const float horizDist = std::hypot(relX, relY);
	if(horizDist < 1e-4f)
		return { 1.0f, 1.0f };

	// sinAzimuth in [-1 (right), +1 (left)] in LEFT-positive coordinates.
	const float sinLeft = std::max(-1.0f, std::min(1.0f, relX / horizDist));
	// Blend between pure centered stereo (width=0) and directional pan (width=1).
	const float panBias = sinLeft * 0.45f * width;
	const float left = std::min(1.25f, std::max(0.35f, 1.0f + panBias));
	const float right = std::min(1.25f, std::max(0.35f, 1.0f - panBias));

	// Gentle rear-facing attenuation when looking backward away from the dash.
	const float rearFactor = (relY < 0.0f) ? (1.0f + 0.15f * std::max(-1.0f, relY / horizDist)) : 1.0f;
	return { left * rearFactor, right * rearFactor };
}

} // namespace QuestAudioDsp

#endif
