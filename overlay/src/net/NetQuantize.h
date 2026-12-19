#pragma once
#ifndef LIBERTYVR_NET_QUANTIZE_H
#define LIBERTYVR_NET_QUANTIZE_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lcvr::net {

struct Vec3 {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
};

struct Quat {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float w = 1.0f;
};

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kInvSqrt2 = 0.70710678118654752440f;

// Liberty City playable bounds (classic + Upstate headroom).
// uint16 over [-2500, +2500] gives ~0.076 m resolution; [-100, +500] Z gives ~0.009 m.
constexpr float kWorldMinXY = -2500.0f;
constexpr float kWorldMaxXY = 2500.0f;
constexpr float kWorldMinZ = -100.0f;
constexpr float kWorldMaxZ = 500.0f;
constexpr float kMaxSyncSpeedMps = 63.5f; // ~228 km/h headroom for fast cars/jets/explosions

inline float ClampF(float v, float lo, float hi)
{
	if(!std::isfinite(v))
		return lo;
	return std::max(lo, std::min(hi, v));
}

inline Vec3 LerpVec3(const Vec3 &a, const Vec3 &b, float t)
{
	const float u = ClampF(t, 0.0f, 1.0f);
	return {
		a.x + (b.x - a.x) * u,
		a.y + (b.y - a.y) * u,
		a.z + (b.z - a.z) * u
	};
}

inline Quat NormalizeQuat(Quat q)
{
	const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
	if(!std::isfinite(lenSq) || lenSq < 1e-10f)
		return { 0.0f, 0.0f, 0.0f, 1.0f };
	const float inv = 1.0f / std::sqrt(lenSq);
	return { q.x * inv, q.y * inv, q.z * inv, q.w * inv };
}

inline Quat SlerpQuat(Quat a, Quat b, float t)
{
	a = NormalizeQuat(a);
	b = NormalizeQuat(b);
	float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	if(dot < 0.0f){
		dot = -dot;
		b = { -b.x, -b.y, -b.z, -b.w };
	}
	const float u = ClampF(t, 0.0f, 1.0f);
	if(dot > 0.9995f){
		return NormalizeQuat({
			a.x + (b.x - a.x) * u,
			a.y + (b.y - a.y) * u,
			a.z + (b.z - a.z) * u,
			a.w + (b.w - a.w) * u
		});
	}
	dot = ClampF(dot, -1.0f, 1.0f);
	const float theta0 = std::acos(dot);
	const float theta = theta0 * u;
	const float sinTheta = std::sin(theta);
	const float sinTheta0 = std::sin(theta0);
	const float s0 = std::cos(theta) - dot * (sinTheta / sinTheta0);
	const float s1 = sinTheta / sinTheta0;
	return NormalizeQuat({
		a.x * s0 + b.x * s1,
		a.y * s0 + b.y * s1,
		a.z * s0 + b.z * s1,
		a.w * s0 + b.w * s1
	});
}

inline float QuatAngularErrorDegrees(Quat a, Quat b)
{
	a = NormalizeQuat(a);
	b = NormalizeQuat(b);
	const float dot = ClampF(std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w), 0.0f, 1.0f);
	return 2.0f * std::acos(dot) * (180.0f / kPi);
}

// Smallest-three 32-bit quaternion compression:
// [bits 31..30: largest component index 0..3][bits 29..20: c0][bits 19..10: c1][bits 9..0: c2]
// Each remaining component lies in [-1/sqrt(2), +1/sqrt(2)] quantized to 10 bits (< 0.15 deg error).
inline uint32_t PackQuatSmallestThree(Quat q)
{
	q = NormalizeQuat(q);
	const float comps[4] = { q.x, q.y, q.z, q.w };
	uint32_t maxIdx = 0;
	float maxAbs = std::fabs(comps[0]);
	for(uint32_t i = 1; i < 4; ++i){
		const float a = std::fabs(comps[i]);
		if(a > maxAbs){
			maxAbs = a;
			maxIdx = i;
		}
	}
	const float sign = comps[maxIdx] < 0.0f ? -1.0f : 1.0f;
	uint32_t packed = (maxIdx & 0x3u) << 30u;
	uint32_t shift = 20u;
	for(uint32_t i = 0; i < 4; ++i){
		if(i == maxIdx) continue;
		const float v = ClampF(comps[i] * sign, -kInvSqrt2, kInvSqrt2);
		const float norm = (v + kInvSqrt2) / (2.0f * kInvSqrt2); // [0..1]
		const uint32_t q10 = static_cast<uint32_t>(std::lround(norm * 1023.0f)) & 0x3FFu;
		packed |= (q10 << shift);
		shift -= 10u;
	}
	return packed;
}

inline Quat UnpackQuatSmallestThree(uint32_t packed)
{
	const uint32_t maxIdx = (packed >> 30u) & 0x3u;
	float comps[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	float sumSq = 0.0f;
	uint32_t shift = 20u;
	for(uint32_t i = 0; i < 4; ++i){
		if(i == maxIdx) continue;
		const uint32_t q10 = (packed >> shift) & 0x3FFu;
		const float norm = static_cast<float>(q10) / 1023.0f;
		const float v = norm * (2.0f * kInvSqrt2) - kInvSqrt2;
		comps[i] = v;
		sumSq += v * v;
		shift -= 10u;
	}
	comps[maxIdx] = std::sqrt(std::max(0.0f, 1.0f - sumSq));
	return NormalizeQuat({ comps[0], comps[1], comps[2], comps[3] });
}

inline uint16_t PackFloatU16(float value, float minVal, float maxVal)
{
	const float c = ClampF(value, minVal, maxVal);
	const float t = (c - minVal) / (maxVal - minVal);
	return static_cast<uint16_t>(std::lround(t * 65535.0f));
}

inline float UnpackFloatU16(uint16_t q, float minVal, float maxVal)
{
	const float t = static_cast<float>(q) / 65535.0f;
	return minVal + t * (maxVal - minVal);
}

inline int8_t PackFloatI8(float value, float maxAbs)
{
	const float c = ClampF(value, -maxAbs, maxAbs);
	const float scaled = (c / maxAbs) * 127.0f;
	return static_cast<int8_t>(std::lround(scaled));
}

inline float UnpackFloatI8(int8_t q, float maxAbs)
{
	return (static_cast<float>(q) / 127.0f) * maxAbs;
}

inline uint8_t PackAngleU8(float radians)
{
	if(!std::isfinite(radians))
		return 0;
	float wrapped = std::fmod(radians, kTwoPi);
	if(wrapped < 0.0f) wrapped += kTwoPi;
	return static_cast<uint8_t>(static_cast<int>(std::lround((wrapped / kTwoPi) * 256.0f)) & 0xFF);
}

inline float UnpackAngleU8(uint8_t q)
{
	return (static_cast<float>(q) / 256.0f) * kTwoPi;
}

inline uint8_t PackDualNibbleCurls(float grip, float trigger)
{
	const uint8_t g = static_cast<uint8_t>(std::lround(ClampF(grip, 0.0f, 1.0f) * 15.0f)) & 0x0Fu;
	const uint8_t t = static_cast<uint8_t>(std::lround(ClampF(trigger, 0.0f, 1.0f) * 15.0f)) & 0x0Fu;
	return static_cast<uint8_t>((g << 4u) | t);
}

inline void UnpackDualNibbleCurls(uint8_t packed, float &gripOut, float &triggerOut)
{
	gripOut = static_cast<float>((packed >> 4u) & 0x0Fu) / 15.0f;
	triggerOut = static_cast<float>(packed & 0x0Fu) / 15.0f;
}

// Anti-wall-clip roomscale envelope guard:
// Clamps physical HMD horizontal lean/walk offset relative to the authoritative CPed capsule
// so players cannot push their head hitbox or camera through solid walls in PvP/Co-op.
inline Vec3 ClampHeadLocalOffset(Vec3 localHeadOffset,
                                 float maxHorizMeters = 0.45f,
                                 float minVertMeters = -0.75f,
                                 float maxVertMeters = 0.45f)
{
	if(!std::isfinite(localHeadOffset.x)) localHeadOffset.x = 0.0f;
	if(!std::isfinite(localHeadOffset.y)) localHeadOffset.y = 0.0f;
	if(!std::isfinite(localHeadOffset.z)) localHeadOffset.z = 0.0f;

	const float horizSq = localHeadOffset.x * localHeadOffset.x +
	                      localHeadOffset.y * localHeadOffset.y;
	if(horizSq > maxHorizMeters * maxHorizMeters){
		const float scale = maxHorizMeters / std::sqrt(horizSq);
		localHeadOffset.x *= scale;
		localHeadOffset.y *= scale;
	}
	localHeadOffset.z = ClampF(localHeadOffset.z, minVertMeters, maxVertMeters);
	return localHeadOffset;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_QUANTIZE_H
