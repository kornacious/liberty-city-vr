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
	float targetWetGain = 0.0f;
	float targetFeedback = 0.45f;
	float targetDampAlpha = 0.45f;
	float activeEnergy = 0.0f;

	void Reset()
	{
		for(float &v : buf0) v = 0.0f;
		for(float &v : buf1) v = 0.0f;
		for(float &v : buf2) v = 0.0f;
		for(float &v : buf3) v = 0.0f;
		for(float &v : damp) v = 0.0f;
		idx0 = idx1 = idx2 = idx3 = 0;
		wetGain = targetWetGain = 0.0f;
		feedback = targetFeedback = 0.45f;
		dampAlpha = targetDampAlpha = 0.45f;
		activeEnergy = 0.0f;
	}

	// Computes target reverb parameters from the 5 reflection ray distances (metres):
	// [0]=+Y, [1]=-Y, [2]=-X, [3]=+X, [4]=+Z (ceiling).
	void ComputeProbeTargets(const float distances[5], float &outWet, float &outFb, float &outDamp) const
	{
		if(!distances){
			outWet = 0.0f;
			outFb = 0.38f;
			outDamp = 0.55f;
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
		const float closeWallBonus = closeWalls >= 2 ? float(closeWalls) * 0.10f : 0.0f;
		const float enclosure = std::min(1.0f,
			wallEnclosure * 0.45f + ceilingEnclosure * 0.65f + closeWallBonus);
		if(enclosure < 0.12f){
			outWet = 0.0f;
			outFb = 0.38f;
			outDamp = 0.55f;
			return;
		}
		const float scaled = (enclosure - 0.12f) / 0.88f;
		outWet = std::min(0.36f, scaled * 0.34f);
		const float roomSize = std::min(1.0f, std::max(0.0f, (avgWall - 2.0f) / 20.0f));
		outFb = std::min(0.82f, 0.42f + scaled * 0.26f + roomSize * ceilingEnclosure * 0.14f);
		outDamp = 0.55f - scaled * 0.22f;
	}

	// Immediate configuration (kept for deterministic tests and reset).
	void ConfigureFromProbe(const float distances[5])
	{
		ComputeProbeTargets(distances, targetWetGain, targetFeedback, targetDampAlpha);
		wetGain = targetWetGain;
		feedback = targetFeedback;
		dampAlpha = targetDampAlpha;
	}

	// Smooth RT configuration: updates targets so Process() ramps cleanly per sample
	// with zero zipper noise when crossing doorways or tunnel portals.
	void ConfigureFromProbeSmooth(const float distances[5])
	{
		ComputeProbeTargets(distances, targetWetGain, targetFeedback, targetDampAlpha);
	}

	bool IsActive() const
	{
		return wetGain > 0.001f || targetWetGain > 0.001f || activeEnergy > 1.0f;
	}

	void Process(float inL, float inR, float &outL, float &outR)
	{
		// ~80 ms time-constant per-sample parameter glide at 48 kHz (alpha ~= 0.00026).
		constexpr float kParamGlide = 0.00026f;
		wetGain   += (targetWetGain - wetGain) * kParamGlide;
		feedback  += (targetFeedback - feedback) * kParamGlide;
		dampAlpha += (targetDampAlpha - dampAlpha) * kParamGlide;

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

// Lightweight <120 Hz stereo sub-bass / explosion envelope follower for driving
// L/R-localized, frequency-modulated OpenXR controller haptics.
struct SubBassHapticDetector
{
	struct StereoResult
	{
		float left;
		float right;
		float freqHz;
	};

	float lpState = 0.0f;
	float envelope = 0.0f;
	float lpStateL = 0.0f;
	float lpStateR = 0.0f;
	float lpDeepL = 0.0f;
	float lpDeepR = 0.0f;
	float lpDeep2L = 0.0f;
	float lpDeep2R = 0.0f;
	float envelopeL = 0.0f;
	float envelopeR = 0.0f;
	float deepEnv = 0.0f;

	void Reset()
	{
		lpState = 0.0f;
		envelope = 0.0f;
		lpStateL = lpStateR = 0.0f;
		lpDeepL = lpDeepR = 0.0f;
		lpDeep2L = lpDeep2R = 0.0f;
		envelopeL = envelopeR = 0.0f;
		deepEnv = 0.0f;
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

	// Feeds stereo L/R samples normalized to [-1, +1] at 48 kHz and returns
	// independent L/R intensities [0, 1] plus dominant bass frequency [55..115 Hz].
	StereoResult ProcessStereo(float leftNorm, float rightNorm)
	{
		// ~120 Hz band (full sub-bass) + cascaded 2-pole ~52 Hz deep sub band
		// for crisp frequency discrimination between deep explosions and tighter punches.
		lpStateL += 0.0155f * (leftNorm - lpStateL);
		lpStateR += 0.0155f * (rightNorm - lpStateR);
		lpDeepL  += 0.0068f * (leftNorm - lpDeepL);
		lpDeepR  += 0.0068f * (rightNorm - lpDeepR);
		lpDeep2L += 0.0068f * (lpDeepL - lpDeep2L);
		lpDeep2R += 0.0068f * (lpDeepR - lpDeep2R);

		const float magL = std::fabs(lpStateL);
		const float magR = std::fabs(lpStateR);
		const float magDeep = 0.5f * (std::fabs(lpDeep2L) + std::fabs(lpDeep2R));

		envelopeL += (magL > envelopeL ? 0.025f : 0.0004f) * (magL - envelopeL);
		envelopeR += (magR > envelopeR ? 0.025f : 0.0004f) * (magR - envelopeR);
		deepEnv   += (magDeep > deepEnv ? 0.025f : 0.0004f) * (magDeep - deepEnv);

		const float outL = envelopeL > 0.24f ? std::min(1.0f, (envelopeL - 0.24f) / 0.42f) : 0.0f;
		const float outR = envelopeR > 0.24f ? std::min(1.0f, (envelopeR - 0.24f) / 0.42f) : 0.0f;
		const float totalEnv = std::max(0.5f * (envelopeL + envelopeR), 1e-4f);
		const float deepRatio = std::clamp(deepEnv / totalEnv, 0.0f, 1.0f);
		// Deep explosions (~55 Hz) vs tighter kick/gunshot thumps (~110 Hz).
		const float freqHz = 114.0f - 62.0f * deepRatio;
		return { outL, outR, freqHz };
	}
};

// Continuous vehicle cabin occlusion accounting for roof enclosure, missing/ajar
// doors, and shattered/missing windscreen. Returns [0.0 = open .. 0.62 = sealed].
inline float ComputeVehicleCabinOcclusion(bool enclosedRoof,
                                          int missingDoors,
                                          int ajarDoors,
                                          bool windscreenBroken)
{
	if(!enclosedRoof)
		return 0.0f;
	float occ = 0.58f;
	occ -= float(std::max(0, missingDoors)) * 0.20f;
	occ -= float(std::max(0, ajarDoors)) * 0.12f;
	if(windscreenBroken)
		occ -= 0.16f;
	return std::clamp(occ, 0.0f, 0.62f);
}

// Directional sound emitter cone attenuation (e.g. police sirens, vehicle horns,
// facing ped speech). All vectors are in the same coordinate space (e.g. listener-local).
// Returns linear gain in [outerGain, 1.0] and optional off-axis LPF occlusion bias [0, 0.35].
inline float ComputeDirectionalConeGain(const float emitterPos[3],
                                        const float emitterDir[3],
                                        const float listenerPos[3],
                                        float innerConeDeg,
                                        float outerConeDeg,
                                        float outerGain,
                                        float *outLpfBias = nullptr)
{
	if(outLpfBias) *outLpfBias = 0.0f;
	if(!emitterPos || !emitterDir || !listenerPos || outerConeDeg <= 0.0f)
		return 1.0f;
	const float dx = listenerPos[0] - emitterPos[0];
	const float dy = listenerPos[1] - emitterPos[1];
	const float dz = listenerPos[2] - emitterPos[2];
	const float dLen = std::sqrt(dx*dx + dy*dy + dz*dz);
	const float fLen = std::sqrt(emitterDir[0]*emitterDir[0] +
	                             emitterDir[1]*emitterDir[1] +
	                             emitterDir[2]*emitterDir[2]);
	if(dLen < 0.05f || fLen < 1e-4f)
		return 1.0f;

	const float cosAng = std::clamp(
		(dx * emitterDir[0] + dy * emitterDir[1] + dz * emitterDir[2]) / (dLen * fLen),
		-1.0f, 1.0f);
	const float halfInner = std::clamp(innerConeDeg, 0.0f, 360.0f) * 0.5f * 0.0174532925f;
	const float halfOuter = std::clamp(std::max(innerConeDeg, outerConeDeg), 1.0f, 360.0f) * 0.5f * 0.0174532925f;
	const float cosInner = std::cos(halfInner);
	const float cosOuter = std::cos(halfOuter);
	const float clampedOuter = std::clamp(outerGain, 0.10f, 1.0f);

	if(cosAng >= cosInner)
		return 1.0f;
	if(cosAng <= cosOuter){
		if(outLpfBias) *outLpfBias = (1.0f - clampedOuter) * 0.45f;
		return clampedOuter;
	}
	const float t = (cosInner - cosAng) / std::max(1e-4f, cosInner - cosOuter);
	const float smooth = t * t * (3.0f - 2.0f * t);
	if(outLpfBias) *outLpfBias = smooth * (1.0f - clampedOuter) * 0.45f;
	return 1.0f + (clampedOuter - 1.0f) * smooth;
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
