#pragma once
#ifndef LIBERTYVR_VR_COMFORT_VIGNETTE_H
#define LIBERTYVR_VR_COMFORT_VIGNETTE_H

#include <algorithm>
#include <cmath>

namespace VrComfortVignette {

inline constexpr int kMinStrengthPercent = 0;
inline constexpr int kMaxStrengthPercent = 100;
inline constexpr int kDefaultStrengthPercent = 30;

inline int
ClampStrengthPercent(int percent)
{
	return std::max(kMinStrengthPercent, std::min(kMaxStrengthPercent, percent));
}

// Computes instantaneous target tunneling vignette opacity in [0, 1] from:
// - on-foot locomotion speed normalized to [0, 1]
// - smooth-turn angular rate normalized to [0, 1]
// - vehicle lateral acceleration / yaw cornering rate normalized to [0, 1]
inline float
ComputeTarget(bool enabled, int strengthPercent,
              float walkSpeedNorm, float smoothTurnNorm,
              float vehicleLateralNorm, bool inVehicle)
{
	if(!enabled || strengthPercent <= 0)
		return 0.0f;
	const float maxStrength = ClampStrengthPercent(strengthPercent) * 0.01f;
	const float walk = std::isfinite(walkSpeedNorm) ? std::max(0.0f, std::min(1.0f, walkSpeedNorm)) : 0.0f;
	const float turn = std::isfinite(smoothTurnNorm) ? std::max(0.0f, std::min(1.0f, smoothTurnNorm)) : 0.0f;
	const float lat  = std::isfinite(vehicleLateralNorm) ? std::max(0.0f, std::min(1.0f, vehicleLateralNorm)) : 0.0f;

	float motion = 0.0f;
	if(inVehicle){
		// Vehicle cornering and lateral G-forces drive tunnel comfort without
		// darkening straight-line cruising unnecessarily.
		const float latDrive = lat > 0.16f ? (lat - 0.16f) / 0.84f : 0.0f;
		motion = std::max(latDrive, turn * 0.90f);
	}else{
		const float walkDrive = walk > 0.14f ? ((walk - 0.14f) / 0.86f) * 0.72f : 0.0f;
		const float turnDrive = turn > 0.06f ? ((turn - 0.06f) / 0.94f) * 1.0f : 0.0f;
		motion = std::max(walkDrive, turnDrive);
	}
	return std::max(0.0f, std::min(1.0f, motion * maxStrength));
}

// Asymmetric exponential smoothing: fast ramp-in (~0.10 s) to shield against
// sudden vection onset, gentle release (~0.32 s) to prevent jarring pops.
inline float
SmoothStep(float current, float target, float dtSeconds)
{
	const float cur = std::isfinite(current) ? std::max(0.0f, std::min(1.0f, current)) : 0.0f;
	const float tgt = std::isfinite(target) ? std::max(0.0f, std::min(1.0f, target)) : 0.0f;
	if(!std::isfinite(dtSeconds) || dtSeconds <= 0.0f)
		return cur;
	const float clampedDt = std::min(dtSeconds, 0.25f);
	const float tau = (tgt > cur) ? 0.10f : 0.32f;
	const float alpha = 1.0f - std::exp(-clampedDt / tau);
	const float next = cur + (tgt - cur) * alpha;
	return (next < 0.002f && tgt <= 0.0f) ? 0.0f : std::max(0.0f, std::min(1.0f, next));
}

} // namespace VrComfortVignette

#endif
