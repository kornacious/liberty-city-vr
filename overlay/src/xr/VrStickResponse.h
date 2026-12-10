#pragma once
#ifndef LIBERTYVR_VR_STICK_RESPONSE_H
#define LIBERTYVR_VR_STICK_RESPONSE_H

#include <algorithm>
#include <cmath>

namespace VrStickResponse {

inline constexpr int kMinDeadzonePercent = 5;
inline constexpr int kMaxDeadzonePercent = 30;
inline constexpr int kDefaultDeadzonePercent = 12;

inline constexpr int kMinCurvePercent = 100;
inline constexpr int kMaxCurvePercent = 250;
inline constexpr int kDefaultCurvePercent = 100;

inline float
ClampDeadzone(float deadzone)
{
	if(!std::isfinite(deadzone))
		return kDefaultDeadzonePercent * 0.01f;
	return std::max(kMinDeadzonePercent * 0.01f,
	                std::min(kMaxDeadzonePercent * 0.01f, deadzone));
}

inline float
ClampCurveExponent(float exponent)
{
	if(!std::isfinite(exponent))
		return 1.0f;
	return std::max(kMinCurvePercent * 0.01f,
	                std::min(kMaxCurvePercent * 0.01f, exponent));
}

// Smooth radial deadzone with full [0, 1] rescaling and optional expo/gamma
// curve (exponent >= 1.0 gives finer low-speed walking/turning precision
// without the classic 0 -> 38/128 jump at the deadzone edge).
inline void
ApplyRadialResponse(float rawX, float rawY, float deadzone, float curveExponent,
                    float *outX, float *outY)
{
	if(!outX || !outY)
		return;
	const float dz = ClampDeadzone(deadzone);
	const float exp = ClampCurveExponent(curveExponent);
	if(!std::isfinite(rawX) || !std::isfinite(rawY)){
		*outX = 0.0f;
		*outY = 0.0f;
		return;
	}
	const float x = std::max(-1.0f, std::min(1.0f, rawX));
	const float y = std::max(-1.0f, std::min(1.0f, rawY));
	const float mag = std::sqrt(x * x + y * y);
	if(mag <= dz || mag <= 1e-6f){
		*outX = 0.0f;
		*outY = 0.0f;
		return;
	}
	const float clampedMag = std::min(1.0f, mag);
	const float rescaled = (clampedMag - dz) / (1.0f - dz);
	const float curved = (exp > 1.001f) ? std::pow(rescaled, exp) : rescaled;
	const float scale = curved / mag;
	*outX = std::max(-1.0f, std::min(1.0f, x * scale));
	*outY = std::max(-1.0f, std::min(1.0f, y * scale));
}

// 1D smooth deadzone + expo curve for single-axis inputs (smooth turn, look).
inline float
ApplyAxisResponse(float raw, float deadzone, float curveExponent)
{
	const float dz = ClampDeadzone(deadzone);
	const float exp = ClampCurveExponent(curveExponent);
	if(!std::isfinite(raw))
		return 0.0f;
	const float v = std::max(-1.0f, std::min(1.0f, raw));
	const float a = std::fabs(v);
	if(a <= dz)
		return 0.0f;
	const float rescaled = (a - dz) / (1.0f - dz);
	const float curved = (exp > 1.001f) ? std::pow(rescaled, exp) : rescaled;
	return v < 0.0f ? -curved : curved;
}

// Maps capacitive touch + analog trigger/grip onto natural UltimateXR hand pose
// weights: index finger rests gently on the trigger when touched (0.26) and
// extends straight (0.0) when lifted; analog pull smoothly blends to 1.0.
inline float
ComputeTriggerPoseWeight(float rawTrigger, bool triggerTouch, bool hasTouchSensor)
{
	const float t = std::max(0.0f, std::min(1.0f, std::isfinite(rawTrigger) ? rawTrigger : 0.0f));
	if(!hasTouchSensor)
		return t;
	if(!triggerTouch && t < 0.05f)
		return 0.0f;
	// Gently rest the index finger on the trigger at 0.26 on capacitive contact,
	// then interpolate smoothly across [0.26, 1.0] as the trigger is squeezed.
	return 0.26f + t * 0.74f;
}

// Returns thumbs-up lift amount in [0, 1] when capacitive thumb sensors report
// the thumb is lifted off the stick/thumbrest while gripping.
inline float
ComputeThumbsUpWeight(float rawGrip, bool thumbTouch, bool hasTouchSensor)
{
	if(!hasTouchSensor || thumbTouch)
		return 0.0f;
	const float g = std::max(0.0f, std::min(1.0f, std::isfinite(rawGrip) ? rawGrip : 0.0f));
	if(g < 0.35f)
		return 0.0f;
	return std::min(1.0f, (g - 0.35f) / 0.45f);
}

} // namespace VrStickResponse

#endif
