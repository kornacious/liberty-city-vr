#pragma once
#ifndef LIBERTYVR_VR_AIM_SMOOTHING_H
#define LIBERTYVR_VR_AIM_SMOOTHING_H

#include <algorithm>
#include <cmath>

namespace VrAimSmoothing {

struct Vec3 {
	float x, y, z;
};

inline float
Dot(const Vec3 &a, const Vec3 &b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float
LengthSq(const Vec3 &v)
{
	return Dot(v, v);
}

inline float
Length(const Vec3 &v)
{
	return std::sqrt(LengthSq(v));
}

inline Vec3
Normalize(const Vec3 &v, const Vec3 &fallback = { 0.0f, 1.0f, 0.0f })
{
	const float lenSq = LengthSq(v);
	if(!std::isfinite(lenSq) || lenSq <= 1e-10f)
		return fallback;
	const float inv = 1.0f / std::sqrt(lenSq);
	return { v.x * inv, v.y * inv, v.z * inv };
}

// One-Euro adaptive low-pass filter for 3D unit aim direction vectors.
// Suppresses high-frequency hand micro-tremor when aiming slowly (e.g., sniper
// scope) while preserving crisp zero-lag tracking during rapid target flicks.
struct OneEuroDirectionFilter {
	bool initialized = false;
	Vec3 filtered = { 0.0f, 1.0f, 0.0f };
	Vec3 derivFiltered = { 0.0f, 0.0f, 0.0f };

	void Reset()
	{
		initialized = false;
		filtered = { 0.0f, 1.0f, 0.0f };
		derivFiltered = { 0.0f, 0.0f, 0.0f };
	}

	static float SmoothingAlpha(float dt, float cutoffHz)
	{
		const float tau = 1.0f / (6.28318530718f * std::max(cutoffHz, 0.05f));
		return 1.0f / (1.0f + tau / std::max(dt, 1e-4f));
	}

	Vec3 Filter(const Vec3 &rawDir, float dtSeconds,
	            float minCutoffHz = 1.8f, float beta = 20.0f,
	            float dCutoffHz = 1.0f)
	{
		const Vec3 dir = Normalize(rawDir);
		if(!initialized || !std::isfinite(dtSeconds) || dtSeconds <= 0.0f || dtSeconds > 0.25f){
			filtered = dir;
			derivFiltered = { 0.0f, 0.0f, 0.0f };
			initialized = true;
			return filtered;
		}
		const Vec3 dRaw = {
			(dir.x - filtered.x) / dtSeconds,
			(dir.y - filtered.y) / dtSeconds,
			(dir.z - filtered.z) / dtSeconds
		};
		const float aD = SmoothingAlpha(dtSeconds, dCutoffHz);
		derivFiltered.x += aD * (dRaw.x - derivFiltered.x);
		derivFiltered.y += aD * (dRaw.y - derivFiltered.y);
		derivFiltered.z += aD * (dRaw.z - derivFiltered.z);

		const float speed = Length(derivFiltered);
		const float cutoff = std::max(minCutoffHz, minCutoffHz + beta * speed);
		const float a = SmoothingAlpha(dtSeconds, cutoff);
		filtered.x += a * (dir.x - filtered.x);
		filtered.y += a * (dir.y - filtered.y);
		filtered.z += a * (dir.z - filtered.z);
		filtered = Normalize(filtered, dir);
		return filtered;
	}
};

// Virtual shoulder stock stabilization for two-handed rifles & snipers.
// Anchors the rear pivot softly toward the firing shoulder when the trigger
// hand is brought near the cheek/shoulder, reducing rotational jitter while
// keeping full natural wrist control when hip-firing.
inline Vec3
ApplyVirtualStock(const Vec3 &weaponDir, const Vec3 &triggerHandPos,
                  const Vec3 &supportHandPos, const Vec3 &shoulderPos,
                  float maxBlend = 0.58f)
{
	const Vec3 baseDir = Normalize(weaponDir);
	const Vec3 toHand = {
		triggerHandPos.x - shoulderPos.x,
		triggerHandPos.y - shoulderPos.y,
		triggerHandPos.z - shoulderPos.z
	};
	const float distToShoulder = Length(toHand);
	if(!std::isfinite(distToShoulder) || distToShoulder > 0.42f)
		return baseDir;

	const Vec3 stockLine = {
		supportHandPos.x - shoulderPos.x,
		supportHandPos.y - shoulderPos.y,
		supportHandPos.z - shoulderPos.z
	};
	if(LengthSq(stockLine) < 0.04f)
		return baseDir;
	const Vec3 stockDir = Normalize(stockLine, baseDir);
	// Only engage when weapon is broadly aligned with the shoulder-to-foregrip line.
	const float align = Dot(baseDir, stockDir);
	if(align < 0.65f)
		return baseDir;

	const float proximity = 1.0f - std::max(0.0f, std::min(1.0f, (distToShoulder - 0.14f) / 0.28f));
	const float alignWeight = std::max(0.0f, std::min(1.0f, (align - 0.65f) / 0.30f));
	const float blend = std::max(0.0f, std::min(maxBlend, proximity * alignWeight * maxBlend));
	const Vec3 blended = {
		baseDir.x + (stockDir.x - baseDir.x) * blend,
		baseDir.y + (stockDir.y - baseDir.y) * blend,
		baseDir.z + (stockDir.z - baseDir.z) * blend
	};
	return Normalize(blended, baseDir);
}

// Physics-based grenade / Molotov launch velocity in GTA III projectile units
// (~0.46 is a standard medium throw). Blends real hand velocity (m/s) with
// gentle aim-direction throw assist so soft tosses drop nearby and fast throws
// arc smoothly downrange.
inline Vec3
ComputeThrowLaunchVelocity(const Vec3 &aimDirection, const Vec3 &handVelocityMps,
                           float baselineSpeed = 0.46f)
{
	const Vec3 aim = Normalize(aimDirection);
	const float handSpeed = Length(handVelocityMps);
	if(!std::isfinite(handSpeed) || handSpeed < 0.45f){
		// Trigger-release without a physical throw swing: fall back to a gentle
		// aim-aligned toss so seated / accessibility players remain fully able to throw.
		return { aim.x * baselineSpeed, aim.y * baselineSpeed, aim.z * baselineSpeed };
	}
	const Vec3 handDir = Normalize(handVelocityMps, aim);
	// Blend 72% physical throw direction + 28% forward aim assist for natural VR accuracy,
	// plus subtle upward lob lift so grenades feel intuitive rather than diving into the floor.
	Vec3 launchDir = {
		handDir.x * 0.72f + aim.x * 0.28f,
		handDir.y * 0.72f + aim.y * 0.28f,
		handDir.z * 0.72f + aim.z * 0.28f + 0.10f
	};
	launchDir = Normalize(launchDir, aim);
	// Map physical hand speed [0.45 .. 6.5 m/s] into GTA III launch speed [0.22 .. 0.88].
	const float scaled = 0.18f + handSpeed * 0.115f;
	const float finalSpeed = std::max(0.22f, std::min(0.88f, scaled));
	return { launchDir.x * finalSpeed, launchDir.y * finalSpeed, launchDir.z * finalSpeed };
}

// Subtle damped visual recoil spring (kickback meters + muzzle rise radians).
struct RecoilKickSpring {
	float backMeters = 0.0f;
	float pitchRad = 0.0f;

	void Reset()
	{
		backMeters = 0.0f;
		pitchRad = 0.0f;
	}

	void Trigger(float kickMeters, float kickPitchRad, bool twoHanded)
	{
		const float scale = twoHanded ? 0.55f : 1.0f;
		backMeters = std::min(0.065f, backMeters + kickMeters * scale);
		pitchRad = std::min(0.26f, pitchRad + kickPitchRad * scale);
	}

	void Step(float dtSeconds)
	{
		if(!std::isfinite(dtSeconds) || dtSeconds <= 0.0f)
			return;
		const float dt = std::min(dtSeconds, 0.10f);
		const float decay = std::exp(-dt * 15.0f);
		backMeters *= decay;
		pitchRad *= decay;
		if(backMeters < 0.0005f) backMeters = 0.0f;
		if(pitchRad < 0.0008f) pitchRad = 0.0f;
	}
};

} // namespace VrAimSmoothing

#endif
