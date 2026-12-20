#pragma once
#ifndef LIBERTYVR_VR_REMOTE_BODY_IK_H
#define LIBERTYVR_VR_REMOTE_BODY_IK_H

#include "NetQuantize.h"
#include "NetVrRigCodec.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace VrRemoteBodyIK {

using Vec3 = lcvr::net::Vec3;
using Quat = lcvr::net::Quat;

struct RemoteVrHandTarget {
	Vec3 worldPos{};
	Quat worldRot{};
	float grip = 0.0f;
	float trigger = 0.0f;
	uint8_t propKind = 0;
	uint8_t weaponType = 0;
	bool valid = false;
};

struct RemoteVrWeaponPose {
	Vec3 worldPos{};
	Quat worldRot{};
	uint8_t handIndex = 1;
	uint8_t weaponType = 0;
	bool valid = false;
};

struct RemoteVrRigInput {
	Vec3 rootPos{};
	float bodyYawRad = 0.0f;
	float crouchFraction = 0.0f;
	Vec3 headWorldPos{};
	Quat headWorldRot{};
	RemoteVrHandTarget leftHand{};
	RemoteVrHandTarget rightHand{};
	RemoteVrWeaponPose heldWeapon{};
	bool inVehicle = false;
	bool active = false;
};

struct TwoBoneArmSolution {
	Vec3 shoulder{};
	Vec3 elbow{};
	Vec3 wrist{};
	Vec3 upperDir{};
	Vec3 forearmDir{};
	float forearmStretch = 1.0f;
	bool valid = false;
};

inline Vec3 AddV(const Vec3 &a, const Vec3 &b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline Vec3 SubV(const Vec3 &a, const Vec3 &b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline Vec3 ScaleV(const Vec3 &v, float s) { return { v.x * s, v.y * s, v.z * s }; }
inline float DotV(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float LenSqV(const Vec3 &v) { return DotV(v, v); }
inline float LenV(const Vec3 &v) { return std::sqrt(std::max(0.0f, LenSqV(v))); }

inline bool IsFiniteV(const Vec3 &v)
{
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline Vec3 NormV(const Vec3 &v, const Vec3 &fallback = { 0.0f, 1.0f, 0.0f })
{
	const float l = LenV(v);
	if(!std::isfinite(l) || l < 1e-5f)
		return fallback;
	return ScaleV(v, 1.0f / l);
}

inline Vec3 CrossV(const Vec3 &a, const Vec3 &b)
{
	return {
		a.y * b.z - a.z * b.y,
		a.z * b.x - a.x * b.z,
		a.x * b.y - a.y * b.x
	};
}

inline Quat MulQuat(const Quat &a, const Quat &b)
{
	return lcvr::net::NormalizeQuat({
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
	});
}

inline Quat YawQuatZ(float yawRad)
{
	const float half = yawRad * 0.5f;
	return { 0.0f, 0.0f, std::sin(half), std::cos(half) };
}

inline Vec3 RotateZ(const Vec3 &v, float yawRad)
{
	const float c = std::cos(yawRad);
	const float s = std::sin(yawRad);
	return {
		v.x * c - v.y * s,
		v.x * s + v.y * c,
		v.z
	};
}

// Converts a unit quaternion to a GTA III orthonormal basis (+X right, +Y forward, +Z up).
inline void QuatToBasis(const Quat &rawQ, Vec3 &rightOut, Vec3 &forwardOut, Vec3 &upOut)
{
	const Quat q = lcvr::net::NormalizeQuat(rawQ);
	const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
	const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
	const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

	rightOut   = { 1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz),        2.0f * (xz - wy) };
	forwardOut = { 2.0f * (xy - wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx) };
	upOut      = { 2.0f * (xz + wy),        2.0f * (yz - wx),        1.0f - 2.0f * (xx + yy) };
}

// Converts a quantized Semantic 6DoF NetVrRigSnapshot into world-space IK targets
// consumable identically by both PC Classic rigid and Original Xbox skinned ped solvers.
inline RemoteVrRigInput BuildRemoteVrRigInput(const lcvr::net::NetVrRigSnapshot &snap)
{
	RemoteVrRigInput out{};
	out.rootPos = snap.rootPos;
	out.bodyYawRad = snap.bodyYawRad;
	out.crouchFraction = lcvr::net::ClampF(snap.crouchFraction, 0.0f, 1.0f);
	out.inVehicle = snap.inVehicle;
	out.active = (snap.postureFlags & lcvr::net::VR_POSTURE_ALIVE) != 0;

	const Quat bodyQ = YawQuatZ(snap.bodyYawRad);
	const Vec3 clampedHead = lcvr::net::ClampHeadLocalOffset(snap.headLocalOffset);
	const Vec3 headWorldOff = RotateZ(clampedHead, snap.bodyYawRad);
	const float eyeZ = lcvr::net::kStandingPelvisToEyeZ - out.crouchFraction * lcvr::net::kCrouchEyeDropZ;
	out.headWorldPos = {
		snap.rootPos.x + headWorldOff.x,
		snap.rootPos.y + headWorldOff.y,
		snap.rootPos.z + eyeZ + headWorldOff.z
	};
	out.headWorldRot = MulQuat(bodyQ, snap.headRot);

	auto buildHand = [&](const lcvr::net::NetVrHandPose &h) -> RemoteVrHandTarget {
		RemoteVrHandTarget t{};
		t.worldPos = AddV(snap.rootPos, RotateZ(h.localPos, snap.bodyYawRad));
		t.worldRot = MulQuat(bodyQ, h.localRot);
		t.grip = lcvr::net::ClampF(h.grip, 0.0f, 1.0f);
		t.trigger = lcvr::net::ClampF(h.trigger, 0.0f, 1.0f);
		t.propKind = static_cast<uint8_t>(h.propKind);
		t.weaponType = h.weaponType;
		t.valid = IsFiniteV(t.worldPos);
		return t;
	};
	out.leftHand = buildHand(snap.leftHand);
	out.rightHand = buildHand(snap.rightHand);
	if(snap.heldWeaponPose.valid){
		out.heldWeapon.worldPos = AddV(snap.rootPos, RotateZ(snap.heldWeaponPose.localPos, snap.bodyYawRad));
		out.heldWeapon.worldRot = MulQuat(bodyQ, snap.heldWeaponPose.localRot);
		out.heldWeapon.handIndex = snap.heldWeaponPose.handIndex;
		out.heldWeapon.weaponType = snap.heldWeaponPose.weaponType;
		out.heldWeapon.valid = IsFiniteV(out.heldWeapon.worldPos);
	}
	return out;
}

// Pure analytical 2-bone arm IK solver for remote VR player avatars (zero mutable static state).
inline TwoBoneArmSolution SolveRemoteTwoBoneArm(const Vec3 &shoulder,
                                                const Vec3 &targetWrist,
                                                const Vec3 &elbowPoleDir,
                                                float upperLen,
                                                float lowerLen,
                                                float maxForearmStretch = 1.35f)
{
	TwoBoneArmSolution out{};
	if(!IsFiniteV(shoulder) || !IsFiniteV(targetWrist) || !IsFiniteV(elbowPoleDir) ||
	   !std::isfinite(upperLen) || !std::isfinite(lowerLen) ||
	   upperLen < 0.05f || lowerLen < 0.05f){
		return out;
	}

	const Vec3 delta = SubV(targetWrist, shoulder);
	const float targetDist = LenV(delta);
	if(targetDist < 0.02f)
		return out;

	const Vec3 aim = ScaleV(delta, 1.0f / targetDist);
	const float naturalReach = upperLen + lowerLen;
	const float clampedMaxStretch = std::max(1.0f, std::min(2.25f, maxForearmStretch));
	const float extraLower = std::min(std::max(0.0f, targetDist - naturalReach),
	                                  lowerLen * (clampedMaxStretch - 1.0f));
	const float solvedLower = lowerLen + extraLower;
	const float maxReach = upperLen + solvedLower;
	const float minReach = std::max(0.02f, std::fabs(upperLen - solvedLower) + 0.005f);
	const float d = lcvr::net::ClampF(targetDist, minReach, maxReach);
	const Vec3 wrist = AddV(shoulder, ScaleV(aim, d));

	Vec3 pole = SubV(elbowPoleDir, ScaleV(aim, DotV(elbowPoleDir, aim)));
	if(LenSqV(pole) < 1e-6f){
		const Vec3 fallbackAxis = std::fabs(aim.z) < 0.9f ? Vec3{ 0.0f, 0.0f, -1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
		pole = SubV(fallbackAxis, ScaleV(aim, DotV(fallbackAxis, aim)));
	}
	pole = NormV(pole, { 0.0f, 0.0f, -1.0f });

	const float aa = upperLen;
	const float cc = solvedLower;
	const float along = lcvr::net::ClampF((aa * aa - cc * cc + d * d) / (2.0f * d), 0.0f, aa);
	const float perp = std::sqrt(std::max(0.0f, aa * aa - along * along));

	out.shoulder = shoulder;
	out.elbow = AddV(AddV(shoulder, ScaleV(aim, along)), ScaleV(pole, perp));
	out.wrist = wrist;
	out.upperDir = NormV(SubV(out.elbow, shoulder), aim);
	out.forearmDir = NormV(SubV(out.wrist, out.elbow), aim);
	out.forearmStretch = solvedLower / lowerLen;
	out.valid = IsFiniteV(out.elbow) && IsFiniteV(out.wrist);
	return out;
}

} // namespace VrRemoteBodyIK

#endif // LIBERTYVR_VR_REMOTE_BODY_IK_H
