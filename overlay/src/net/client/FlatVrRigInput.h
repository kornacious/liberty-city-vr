#pragma once
#ifndef LIBERTYVR_NET_CLIENT_FLAT_VR_RIG_INPUT_H
#define LIBERTYVR_NET_CLIENT_FLAT_VR_RIG_INPUT_H

#include "NetVrRigCodec.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lcvr {
namespace net {

enum class FlatHandMode : uint8_t {
	RightHand = 0,
	LeftHand = 1,
	DualWield = 2
};

inline const char *FlatHandModeName(FlatHandMode mode)
{
	switch(mode){
	case FlatHandMode::RightHand: return "RIGHT HAND";
	case FlatHandMode::LeftHand:  return "LEFT HAND";
	case FlatHandMode::DualWield: return "DUAL WIELD";
	default:                      return "RIGHT HAND";
	}
}

struct FlatVrInputState {
	float bodyYawRad = 0.0f;
	float lookYawRad = 0.0f;
	float lookPitchRad = 0.0f;
	float crouchFraction = 0.0f;
	bool aiming = false;
	bool firing = false;
	bool inVehicle = false;
	uint8_t vehicleSeat = 7;
	uint8_t activeWeaponType = 0;
	FlatHandMode handMode = FlatHandMode::RightHand;
};

struct FlatSimulatedRigPose {
	bool active = false;
	Vec3 headLocalOffset{};
	Quat headRot{ 0.0f, 0.0f, 0.0f, 1.0f };
	NetVrHandPose leftHand{};
	NetVrHandPose rightHand{};
	bool laserOn = false;
	bool scopeAim = false;
};

namespace flat_math {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

inline float WrapAngle(float rad)
{
	if(!std::isfinite(rad))
		return 0.0f;
	rad = std::fmod(rad, kTwoPi);
	if(rad > kPi) rad -= kTwoPi;
	else if(rad < -kPi) rad += kTwoPi;
	return rad;
}

inline Quat NormalizeQuat(const Quat &q)
{
	const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	if(!(len > 1e-6f))
		return { 0.0f, 0.0f, 0.0f, 1.0f };
	return { q.x / len, q.y / len, q.z / len, q.w / len };
}

// Semantic right-handed basis quaternion where identity faces +Y (GTA III forward),
// +X is right, and +Z is up. Yaw rotates around +Z (CCW), pitch tilts nose up/down around +X.
inline Quat YawPitchQuat(float yawRad, float pitchRad)
{
	const float sy = std::sin(yawRad * 0.5f);
	const float cy = std::cos(yawRad * 0.5f);
	const float sp = std::sin(pitchRad * 0.5f);
	const float cp = std::cos(pitchRad * 0.5f);
	return NormalizeQuat({
		cy * sp,
		sy * sp,
		sy * cp,
		cy * cp
	});
}

inline Vec3 ForwardFromYawPitch(float yawRad, float pitchRad)
{
	const float cp = std::cos(pitchRad);
	return {
		-std::sin(yawRad) * cp,
		std::cos(yawRad) * cp,
		std::sin(pitchRad)
	};
}

inline Vec3 RightFromYaw(float yawRad)
{
	return { std::cos(yawRad), std::sin(yawRad), 0.0f };
}

} // namespace flat_math

// Synthesize a full 6DoF body-local VR rig pose (head + left/right hands + weapon orientation)
// from flatscreen keyboard/mouse state so VR players and Studio see authentic 6DoF aiming,
// left-hand / right-hand / dual-wield, steering-wheel grip, and passenger drive-by postures.
inline FlatSimulatedRigPose BuildFlatSimulatedRigPose(const FlatVrInputState &in)
{
	FlatSimulatedRigPose out{};
	out.active = true;

	const float relYaw = flat_math::WrapAngle(in.lookYawRad - in.bodyYawRad);
	const float pitch = std::clamp(in.lookPitchRad, -1.25f, 1.25f);
	const float crouch = std::clamp(in.crouchFraction, 0.0f, 1.0f);

	out.headLocalOffset = { 0.0f, 0.0f, -0.35f * crouch };
	out.headRot = flat_math::YawPitchQuat(relYaw, pitch);

	const Vec3 aimDir = flat_math::ForwardFromYawPitch(relYaw, pitch);
	const Vec3 aimRight = flat_math::RightFromYaw(relYaw);
	const Quat aimQ = flat_math::YawPitchQuat(relYaw, pitch);
	const bool hasWeapon = (in.activeWeaponType > 0u);
	const float trig = in.firing ? 1.0f : 0.0f;

	if(in.inVehicle && in.vehicleSeat == 0u && !in.aiming && !in.firing){
		// Seated driver with both hands gripping the steering wheel.
		out.leftHand.localPos = { -0.22f, 0.34f, 0.16f };
		out.leftHand.localRot = flat_math::YawPitchQuat(0.10f, 0.15f);
		out.leftHand.propKind = VrHandPropKind::SteeringWheel;
		out.leftHand.grip = 0.9f;
		out.leftHand.trigger = 0.0f;

		out.rightHand.localPos = { 0.22f, 0.34f, 0.16f };
		out.rightHand.localRot = flat_math::YawPitchQuat(-0.10f, 0.15f);
		out.rightHand.propKind = VrHandPropKind::SteeringWheel;
		out.rightHand.grip = 0.9f;
		out.rightHand.trigger = 0.0f;
		return out;
	}

	const bool useRight = hasWeapon && (in.handMode == FlatHandMode::RightHand || in.handMode == FlatHandMode::DualWield);
	const bool useLeft  = hasWeapon && (in.handMode == FlatHandMode::LeftHand  || in.handMode == FlatHandMode::DualWield);

	// Base shoulder heights relative to pelvis center (ped root).
	const float eyeZ = (in.inVehicle ? 0.50f : 0.62f) - 0.35f * crouch;
	const float shoulderZ = eyeZ - 0.18f;
	const float aimReach = in.aiming ? 0.42f : 0.34f;
	const float aimZ = in.aiming ? (eyeZ - 0.04f) : (shoulderZ - 0.04f);

	auto setIdleHand = [&](NetVrHandPose &hand, float sideSign) {
		hand.localPos = {
			sideSign * 0.24f,
			in.inVehicle ? 0.28f : 0.16f,
			in.inVehicle ? (shoulderZ - 0.14f) : (shoulderZ - 0.22f)
		};
		hand.localRot = flat_math::YawPitchQuat(relYaw * 0.35f, -0.35f);
		hand.propKind = in.inVehicle && in.vehicleSeat == 0u ? VrHandPropKind::SteeringWheel : VrHandPropKind::Unarmed;
		hand.weaponType = 0;
		hand.grip = in.inVehicle && in.vehicleSeat == 0u ? 0.85f : 0.15f;
		hand.trigger = 0.0f;
	};

	auto setWeaponHand = [&](NetVrHandPose &hand, float sideSign) {
		const float latOffset = (in.aiming && in.handMode != FlatHandMode::DualWield) ? (sideSign * 0.06f) : (sideSign * 0.18f);
		hand.localPos = {
			aimRight.x * latOffset + aimDir.x * aimReach,
			aimRight.y * latOffset + aimDir.y * aimReach,
			aimZ + aimDir.z * aimReach
		};
		hand.localRot = aimQ;
		hand.propKind = VrHandPropKind::Weapon;
		hand.weaponType = in.activeWeaponType;
		hand.grip = 0.95f;
		hand.trigger = trig;
	};

	if(useRight) setWeaponHand(out.rightHand, +1.0f);
	else         setIdleHand(out.rightHand, +1.0f);

	if(useLeft)  setWeaponHand(out.leftHand, -1.0f);
	else         setIdleHand(out.leftHand, -1.0f);

	out.laserOn = hasWeapon && in.aiming;
	out.scopeAim = hasWeapon && in.aiming && (in.activeWeaponType == 8u); // WEAPONTYPE_SNIPERRIFLE
	return out;
}

inline void ComputeFlatAimRay(const Vec3 &eyePos, float worldYawRad, float pitchRad,
                              Vec3 &outOrigin, Vec3 &outDir)
{
	const float clampedPitch = std::clamp(pitchRad, -1.25f, 1.25f);
	outDir = flat_math::ForwardFromYawPitch(worldYawRad, clampedPitch);
	outOrigin = {
		eyePos.x + outDir.x * 0.45f,
		eyePos.y + outDir.y * 0.45f,
		eyePos.z + outDir.z * 0.45f
	};
}

} // namespace net
} // namespace lcvr

#endif // LIBERTYVR_NET_CLIENT_FLAT_VR_RIG_INPUT_H
