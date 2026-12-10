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

// Pure low-pass alpha for distance air absorption (high-frequency rolloff only,
// without adding extra broadband gain attenuation on top of GTA's distance curve).
inline float ComputeAirAbsorptionAlpha(float distanceMetres, float sampleRate = 48000.0f)
{
	const float air = ComputeDistanceAirAbsorption(distanceMetres);
	if(air <= 0.001f)
		return 1.0f;
	return ComputeOcclusionParams(air, sampleRate).alpha;
}

// 4-point Catmull-Rom / Hermite cubic interpolation for low-rate GTA III SFX
// (6-22 kHz resampled to 48 kHz), cleaning up upper-band imaging artifacts
// before KEMAR pinna filtering.
inline float HermiteInterpolate(float ym1, float y0, float y1, float y2, float t)
{
	const float c0 = y0;
	const float c1 = 0.5f * (y1 - ym1);
	const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
	const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
	return ((c3 * t + c2) * t + c1) * t + c0;
}

// Lightweight 4-line stereo Feedback Delay Network (FDN) room reverb driven by
// GTA III's existing 5-ray acoustic reflection probe (+Y, -Y, -X, +X, +Z).
// Uses mutually prime delay lengths with an orthogonal 4x4 Hadamard feedback
// matrix (unconditionally stable for feedback < 1.0) and per-line low-pass
// air/wall damping.
struct StereoFdnReverb
{
	static constexpr int kDelay0 = 677;  // ~14.1 ms @ 48 kHz
	static constexpr int kDelay1 = 941;  // ~19.6 ms
	static constexpr int kDelay2 = 1277; // ~26.6 ms
	static constexpr int kDelay3 = 1699; // ~35.4 ms

	float buf0[kDelay0] = {};
	float buf1[kDelay1] = {};
	float buf2[kDelay2] = {};
	float buf3[kDelay3] = {};
	float damp[4] = {};
	int idx0 = 0, idx1 = 0, idx2 = 0, idx3 = 0;

	float wetGain = 0.0f;
	float feedback = 0.45f;
	float dampAlpha = 0.45f;
	float activeEnergy = 0.0f;

	void Reset()
	{
		for(float &v : buf0) v = 0.0f;
		for(float &v : buf1) v = 0.0f;
		for(float &v : buf2) v = 0.0f;
		for(float &v : buf3) v = 0.0f;
		for(float &v : damp) v = 0.0f;
		idx0 = idx1 = idx2 = idx3 = 0;
		wetGain = 0.0f;
		feedback = 0.45f;
		dampAlpha = 0.45f;
		activeEnergy = 0.0f;
	}

	// Configures reverb parameters from the 5 reflection ray distances (metres):
	// [0]=+Y, [1]=-Y, [2]=-X, [3]=+X, [4]=+Z (ceiling).
	void ConfigureFromProbe(const float distances[5])
	{
		if(!distances){
			wetGain = 0.0f;
			return;
		}
		float wallSum = 0.0f;
		int closeWalls = 0;
		for(int i = 0; i < 4; ++i){
			const float d = std::isfinite(distances[i]) ? std::max(0.5f, std::min(50.0f, distances[i])) : 50.0f;
			wallSum += d;
			if(d < 14.0f) ++closeWalls;
		}
		const float avgWall = wallSum * 0.25f;
		const float ceiling = std::isfinite(distances[4]) ? std::max(0.5f, std::min(50.0f, distances[4])) : 50.0f;

		const float wallEnclosure = 1.0f - std::min(1.0f, std::max(0.0f, (avgWall - 3.0f) / 30.0f));
		const float ceilingEnclosure = ceiling < 22.0f ? (1.0f - std::max(0.0f, (ceiling - 2.5f) / 19.5f)) : 0.0f;
		// Tunnels/interiors (low ceiling + nearby walls) get lush reverb;
		// narrow alleys (2+ close walls, open sky) get moderate urban slapback;
		// wide-open streets stay clean/dry.
		const float closeWallBonus = closeWalls >= 2 ? float(closeWalls) * 0.10f : 0.0f;
		const float enclosure = std::min(1.0f,
			wallEnclosure * 0.45f + ceilingEnclosure * 0.65f + closeWallBonus);
		if(enclosure < 0.12f){
			wetGain = 0.0f;
			feedback = 0.38f;
			dampAlpha = 0.55f;
			return;
		}
		const float scaled = (enclosure - 0.12f) / 0.88f;
		wetGain = std::min(0.36f, scaled * 0.34f);
		// Larger enclosed spaces (Porter Tunnel) have longer RT60 than tiny garages.
		const float roomSize = std::min(1.0f, std::max(0.0f, (avgWall - 2.0f) / 20.0f));
		feedback = std::min(0.82f, 0.42f + scaled * 0.26f + roomSize * ceilingEnclosure * 0.14f);
		dampAlpha = 0.55f - scaled * 0.22f;
	}

	bool IsActive() const
	{
		return wetGain > 0.001f || activeEnergy > 1.0f;
	}

	void Process(float inL, float inR, float &outL, float &outR)
	{
		const float d0 = buf0[idx0];
		const float d1 = buf1[idx1];
		const float d2 = buf2[idx2];
		const float d3 = buf3[idx3];

		// Per-line 1-pole low-pass damping simulating wall high-frequency absorption.
		damp[0] += dampAlpha * (d0 - damp[0]);
		damp[1] += dampAlpha * (d1 - damp[1]);
		damp[2] += dampAlpha * (d2 - damp[2]);
		damp[3] += dampAlpha * (d3 - damp[3]);

		// Normalized 4x4 Hadamard orthogonal mixing matrix (norm = 1.0).
		const float s0 = 0.5f * ( damp[0] + damp[1] + damp[2] + damp[3]);
		const float s1 = 0.5f * ( damp[0] - damp[1] + damp[2] - damp[3]);
		const float s2 = 0.5f * ( damp[0] + damp[1] - damp[2] - damp[3]);
		const float s3 = 0.5f * ( damp[0] - damp[1] - damp[2] + damp[3]);

		const float fb = feedback;
		buf0[idx0] = inL + s0 * fb;
		buf1[idx1] = inR + s1 * fb;
		buf2[idx2] = inL + s2 * fb;
		buf3[idx3] = inR + s3 * fb;

		if(++idx0 >= kDelay0) idx0 = 0;
		if(++idx1 >= kDelay1) idx1 = 0;
		if(++idx2 >= kDelay2) idx2 = 0;
		if(++idx3 >= kDelay3) idx3 = 0;

		const float wetL = (d0 + d2) * 0.5f;
		const float wetR = (d1 + d3) * 0.5f;
		activeEnergy = activeEnergy * 0.999f + (std::fabs(wetL) + std::fabs(wetR)) * 0.001f;
		outL = wetL * wetGain;
		outR = wetR * wetGain;
	}
};

// Lightweight <120 Hz sub-bass / explosion envelope follower for driving subtle
// OpenXR controller rumble from heavy audio transients.
struct SubBassHapticDetector
{
	float lpState = 0.0f;
	float envelope = 0.0f;

	void Reset()
	{
		lpState = 0.0f;
		envelope = 0.0f;
	}

	// Feeds one mono sample normalized to [-1, +1] at 48 kHz and returns
	// haptic intensity in [0, 1] above the sub-bass threshold.
	float ProcessSample(float monoNormalized)
	{
		// ~120 Hz 1-pole LPF at 48 kHz: alpha ~= 0.0155
		lpState += 0.0155f * (monoNormalized - lpState);
		const float mag = std::fabs(lpState);
		const float alpha = mag > envelope ? 0.025f : 0.0004f;
		envelope += alpha * (mag - envelope);
		if(envelope <= 0.24f)
			return 0.0f;
		return std::min(1.0f, (envelope - 0.24f) / 0.42f);
	}
};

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
