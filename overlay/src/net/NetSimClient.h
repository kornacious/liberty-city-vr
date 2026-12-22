#pragma once
#ifndef LIBERTYVR_NET_SIM_CLIENT_H
#define LIBERTYVR_NET_SIM_CLIENT_H

#include "NetCoordinator.h"
#include "NetMatchRules.h"
#include "NetProtocol.h"
#include "NetQuantize.h"
#include "NetSpawnResolver.h"
#include "NetVrPassenger.h"
#include "NetVrRigCodec.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lcvr::net {

namespace sim_math {

inline Quat MulQuat(const Quat &a, const Quat &b)
{
	return NormalizeQuat({
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
	});
}

inline Quat YawPitchQuat(float yawRad, float pitchRad)
{
	const float sy = std::sin(yawRad * 0.5f);
	const float cy = std::cos(yawRad * 0.5f);
	const float sp = std::sin(pitchRad * 0.5f);
	const float cp = std::cos(pitchRad * 0.5f);
	return NormalizeQuat({ cy * sp, sy * sp, sy * cp, cy * cp });
}

inline Quat YawQuat(float yawRad)
{
	return { 0.0f, 0.0f, std::sin(yawRad * 0.5f), std::cos(yawRad * 0.5f) };
}

inline void QuatToBasis(const Quat &qIn, Vec3 &right, Vec3 &forward, Vec3 &up)
{
	const Quat q = NormalizeQuat(qIn);
	const float x = q.x, y = q.y, z = q.z, w = q.w;
	right = {
		1.0f - 2.0f * (y * y + z * z),
		2.0f * (x * y + z * w),
		2.0f * (x * z - y * w)
	};
	forward = {
		2.0f * (x * y - z * w),
		1.0f - 2.0f * (x * x + z * z),
		2.0f * (y * z + x * w)
	};
	up = {
		2.0f * (x * z + y * w),
		2.0f * (y * z - x * w),
		1.0f - 2.0f * (x * x + y * y)
	};
}

inline Vec3 RotateLocalByYaw(const Vec3 &local, float yawRad)
{
	const float c = std::cos(yawRad);
	const float s = std::sin(yawRad);
	return {
		local.x * c - local.y * s,
		local.x * s + local.y * c,
		local.z
	};
}

inline float WrapAngle(float rad)
{
	if(!std::isfinite(rad))
		return 0.0f;
	rad = std::fmod(rad, kTwoPi);
	if(rad > kPi) rad -= kTwoPi;
	else if(rad < -kPi) rad += kTwoPi;
	return rad;
}

// Safe inner envelope of GTA III's [-2000, +2000] sector grid (NUMSECTORS_X/Y).
inline Vec3 ClampToWorldSectorGrid(const Vec3 &p)
{
	constexpr float kSafeMaxXY = 1950.0f;
	return {
		std::isfinite(p.x) ? std::clamp(p.x, -kSafeMaxXY, kSafeMaxXY) : 0.0f,
		std::isfinite(p.y) ? std::clamp(p.y, -kSafeMaxXY, kSafeMaxXY) : 0.0f,
		std::isfinite(p.z) ? std::clamp(p.z, -80.0f, 420.0f) : 15.0f
	};
}

} // namespace sim_math

// Reconstructed world-space first-person headset camera for simulating what a VR client sees.
struct SimulatedHmdCamera {
	Vec3 eyePos{};
	Quat worldRot{ 0.0f, 0.0f, 0.0f, 1.0f };
	Vec3 right{ 1.0f, 0.0f, 0.0f };
	Vec3 forward{ 0.0f, 1.0f, 0.0f };
	Vec3 up{ 0.0f, 0.0f, 1.0f };
	float horizontalFovDeg = 96.0f;
};

struct WorldHandVisual {
	Vec3 worldPos{};
	Quat worldRot{ 0.0f, 0.0f, 0.0f, 1.0f };
	Vec3 aimDir{ 0.0f, 1.0f, 0.0f };
	VrHandPropKind propKind = VrHandPropKind::Unarmed;
	uint8_t weaponType = 0;
	float grip = 0.0f;
	float trigger = 0.0f;
};

inline SimulatedHmdCamera ComputeSimulatedHeadsetCamera(const NetVrRigSnapshot &rig,
                                                        float horizontalFovDeg = 96.0f)
{
	SimulatedHmdCamera out{};
	out.horizontalFovDeg = std::clamp(horizontalFovDeg, 55.0f, 130.0f);

	const float eyeHeight = kStandingPelvisToEyeZ - kCrouchEyeDropZ * std::clamp(rig.crouchFraction, 0.0f, 1.0f);
	const Vec3 localEye{
		rig.headLocalOffset.x,
		rig.headLocalOffset.y,
		rig.headLocalOffset.z + eyeHeight
	};
	const Vec3 worldOff = sim_math::RotateLocalByYaw(localEye, rig.bodyYawRad);
	out.eyePos = {
		rig.rootPos.x + worldOff.x,
		rig.rootPos.y + worldOff.y,
		rig.rootPos.z + worldOff.z
	};
	out.worldRot = sim_math::MulQuat(sim_math::YawQuat(rig.bodyYawRad), rig.headRot);
	sim_math::QuatToBasis(out.worldRot, out.right, out.forward, out.up);
	return out;
}

inline WorldHandVisual ComputeWorldHandVisual(const NetVrRigSnapshot &rig, int handIdx)
{
	const NetVrHandPose &h = (handIdx == 0) ? rig.leftHand : rig.rightHand;
	const Vec3 off = sim_math::RotateLocalByYaw(h.localPos, rig.bodyYawRad);
	WorldHandVisual out{};
	out.worldPos = {
		rig.rootPos.x + off.x,
		rig.rootPos.y + off.y,
		rig.rootPos.z + off.z
	};
	out.worldRot = sim_math::MulQuat(sim_math::YawQuat(rig.bodyYawRad), h.localRot);
	Vec3 r{}, f{}, u{};
	sim_math::QuatToBasis(out.worldRot, r, f, u);
	out.aimDir = f;
	out.propKind = h.propKind;
	out.weaponType = h.weaponType;
	out.grip = h.grip;
	out.trigger = h.trigger;
	return out;
}

// Projects a 3D world position into a 2D viewport rectangle (vpX, vpY, vpW, vpH).
// Returns false if behind the camera or outside a generous frustum guard band.
inline bool ProjectWorldToViewport(const SimulatedHmdCamera &cam,
                                   const Vec3 &worldPos,
                                   float vpX, float vpY, float vpW, float vpH,
                                   float &outScreenX, float &outScreenY, float &outDepthMeters)
{
	if(vpW <= 1.0f || vpH <= 1.0f)
		return false;
	const float dx = worldPos.x - cam.eyePos.x;
	const float dy = worldPos.y - cam.eyePos.y;
	const float dz = worldPos.z - cam.eyePos.z;

	const float cx = dx * cam.right.x + dy * cam.right.y + dz * cam.right.z;
	const float cy = dx * cam.forward.x + dy * cam.forward.y + dz * cam.forward.z;
	const float cz = dx * cam.up.x + dy * cam.up.y + dz * cam.up.z;

	if(cy <= 0.15f)
		return false;

	const float halfFovX = cam.horizontalFovDeg * (kPi / 360.0f);
	const float tanHalfX = std::tan(halfFovX);
	const float tanHalfY = tanHalfX * (vpH / vpW);
	if(tanHalfX <= 1e-4f || tanHalfY <= 1e-4f)
		return false;

	const float ndcX = cx / (cy * tanHalfX);
	const float ndcY = cz / (cy * tanHalfY);
	if(std::fabs(ndcX) > 1.35f || std::fabs(ndcY) > 1.35f)
		return false;

	outScreenX = vpX + (ndcX * 0.5f + 0.5f) * vpW;
	outScreenY = vpY + (0.5f - ndcY * 0.5f) * vpH;
	outDepthMeters = cy;
	return true;
}

// Desktop keyboard + mouse inputs driving a Virtual VR Puppet client without a headset.
struct VrPuppetInputs {
	float moveForward = 0.0f; // -1..+1 (W/S)
	float moveRight = 0.0f;   // -1..+1 (D/A)
	bool sprint = false;
	bool crouch = false;
	bool aimHeld = false;
	bool firePressed = false;
	bool fireHeld = false;
	float yawDeltaRad = 0.0f;
	float pitchDeltaRad = 0.0f;
};

struct PuppetGroundQuery {
	void *user = nullptr;
	bool (*probeGround)(float x, float y, float refZ, float &outGroundZ, void *user) = nullptr;
	bool (*canMoveTo)(const Vec3 &fromPos, const Vec3 &toPos, bool inVehicle, void *user) = nullptr;
	bool (*findNextPathTarget)(const Vec3 &fromPos, const Vec3 &goalPos, bool inVehicle, Vec3 &outTarget, void *user) = nullptr;
};

// Synthesizes a complete 6DoF NetVrRigSnapshot from WASD + Mouse inputs (or AI steering).
class VrPuppetController {
public:
	void Reset(const Vec3 &spawnPos, float headingRad = 0.0f)
	{
		pos_ = sim_math::ClampToWorldSectorGrid(spawnPos);
		vel_ = {};
		hmdYawRad_ = sim_math::WrapAngle(headingRad);
		hmdPitchRad_ = 0.0f;
		bodyYawRad_ = hmdYawRad_;
		crouchFrac_ = 0.0f;
		walkPhase_ = 0.0f;
		recoilKick_ = 0.0f;
		tickSeq_ = 0;
		inVehicle_ = false;
		vehicleNetId_ = kInvalidEntityId;
		vehicleSeat_ = 7;
	}

	void SetWeaponType(uint8_t weaponType) { weaponType_ = weaponType; }
	uint8_t WeaponType() const { return weaponType_; }
	void CycleWeapon(int dir = 1)
	{
		static constexpr uint8_t kWeapons[6] = { 2, 3, 4, 5, 6, 7 }; // Pistol, Uzi, Shotgun, AK, M16, Sniper
		int idx = 0;
		for(int i = 0; i < 6; ++i){
			if(kWeapons[i] == weaponType_){ idx = i; break; }
		}
		idx = (idx + 6 + (dir % 6)) % 6;
		weaponType_ = kWeapons[idx];
	}

	void SetVehicleState(bool inVehicle, uint16_t vehicleNetId, uint8_t seat)
	{
		inVehicle_ = inVehicle;
		vehicleNetId_ = inVehicle ? vehicleNetId : kInvalidEntityId;
		vehicleSeat_ = inVehicle ? seat : 7;
	}

	bool InVehicle() const { return inVehicle_; }
	uint16_t VehicleNetId() const { return vehicleNetId_; }
	uint8_t VehicleSeat() const { return vehicleSeat_; }
	const Vec3 &Position() const { return pos_; }
	void SetPosition(const Vec3 &p) { pos_ = p; }
	float HmdYawRad() const { return hmdYawRad_; }
	float HmdPitchRad() const { return hmdPitchRad_; }
	float BodyYawRad() const { return bodyYawRad_; }

	NetVrRigSnapshot Step(const VrPuppetInputs &in,
	                      float dtSec,
	                      ArenaMapId arena,
	                      const PuppetGroundQuery *ground = nullptr)
	{
		const float dt = std::clamp(std::isfinite(dtSec) ? dtSec : 0.016f, 0.001f, 0.1f);
		const float yawDelta = std::isfinite(in.yawDeltaRad) ? std::clamp(in.yawDeltaRad, -1.5f, 1.5f) : 0.0f;
		const float pitchDelta = std::isfinite(in.pitchDeltaRad) ? std::clamp(in.pitchDeltaRad, -1.5f, 1.5f) : 0.0f;
		const float moveFwd = std::isfinite(in.moveForward) ? std::clamp(in.moveForward, -1.0f, 1.0f) : 0.0f;
		const float moveRgt = std::isfinite(in.moveRight) ? std::clamp(in.moveRight, -1.0f, 1.0f) : 0.0f;

		hmdYawRad_ = sim_math::WrapAngle(hmdYawRad_ + yawDelta);
		hmdPitchRad_ = std::clamp(hmdPitchRad_ + pitchDelta, -1.35f, 1.35f);

		const float speed = inVehicle_
			? (in.sprint ? 16.0f : 11.5f)
			: (in.crouch ? 1.8f : (in.sprint ? 5.2f : 3.5f));
		const float fwdX = -std::sin(hmdYawRad_);
		const float fwdY = std::cos(hmdYawRad_);
		const float rgtX = std::cos(hmdYawRad_);
		const float rgtY = std::sin(hmdYawRad_);

		float vx = fwdX * moveFwd + rgtX * moveRgt;
		float vy = fwdY * moveFwd + rgtY * moveRgt;
		const float len = std::sqrt(vx * vx + vy * vy);
		if(len > 1.0f){ vx /= len; vy /= len; }
		vel_ = { vx * speed, vy * speed, 0.0f };

		const float nextX = pos_.x + vel_.x * dt;
		const float nextY = pos_.y + vel_.y * dt;
		if(ground != nullptr && ground->canMoveTo != nullptr && len > 1e-4f){
			const Vec3 candXY{ nextX, nextY, pos_.z };
			const Vec3 candX{ nextX, pos_.y, pos_.z };
			const Vec3 candY{ pos_.x, nextY, pos_.z };
			if(ground->canMoveTo(pos_, candXY, inVehicle_, ground->user)){
				pos_.x = nextX;
				pos_.y = nextY;
			}else if(std::fabs(nextX - pos_.x) > 1e-4f && ground->canMoveTo(pos_, candX, inVehicle_, ground->user)){
				pos_.x = nextX;
				vel_.y = 0.0f;
			}else if(std::fabs(nextY - pos_.y) > 1e-4f && ground->canMoveTo(pos_, candY, inVehicle_, ground->user)){
				pos_.y = nextY;
				vel_.x = 0.0f;
			}else{
				vel_.x = 0.0f;
				vel_.y = 0.0f;
			}
		}else{
			pos_.x = nextX;
			pos_.y = nextY;
		}

		// Respect bounded FEM_MA / Portland arena limits and always stay inside GTA III's sector grid.
		const ArenaBoundaryResult bound = EvaluateArenaBoundary(arena, pos_);
		if(!bound.inside){
			pos_.x = bound.clampedPos.x;
			pos_.y = bound.clampedPos.y;
		}
		pos_ = sim_math::ClampToWorldSectorGrid(pos_);

		if(ground != nullptr && ground->probeGround != nullptr){
			float gz = pos_.z;
			if(ground->probeGround(pos_.x, pos_.y, pos_.z, gz, ground->user) && std::isfinite(gz)){
				pos_.z = std::clamp(gz + (inVehicle_ ? 0.85f : 1.02f), -80.0f, 420.0f);
			}
		}

		// Natural VR torso follow: head can glance +/- 22 deg before torso catches up, or aligns while moving/aiming.
		const float yawDiff = sim_math::WrapAngle(hmdYawRad_ - bodyYawRad_);
		const float leadLimit = (len > 0.1f || in.aimHeld || inVehicle_) ? 0.05f : 0.38f;
		if(std::fabs(yawDiff) > leadLimit){
			const float followRate = (len > 0.1f || in.aimHeld || inVehicle_) ? 10.0f : 5.0f;
			bodyYawRad_ = sim_math::WrapAngle(bodyYawRad_ + yawDiff * std::min(1.0f, followRate * dt));
		}

		const float targetCrouch = in.crouch ? 1.0f : 0.0f;
		crouchFrac_ += (targetCrouch - crouchFrac_) * std::min(1.0f, 10.0f * dt);
		if(len > 0.1f && !inVehicle_)
			walkPhase_ += dt * (in.sprint ? 11.0f : 7.5f);
		if(in.firePressed)
			recoilKick_ = 1.0f;
		recoilKick_ = std::max(0.0f, recoilKick_ - dt * 8.0f);

		NetVrRigSnapshot snap{};
		snap.tickSeq = tickSeq_++;
		snap.rootPos = pos_;
		snap.velocity = vel_;
		snap.bodyYawRad = bodyYawRad_;
		snap.crouchFraction = crouchFrac_;
		snap.postureFlags = VR_POSTURE_ALIVE | VR_POSTURE_GROUNDED;
		if(in.sprint && len > 0.1f && !inVehicle_) snap.postureFlags |= VR_POSTURE_SPRINTING;
		if(in.aimHeld) snap.postureFlags |= (VR_POSTURE_LASER_ON | VR_POSTURE_SCOPE_AIM);

		const float relHeadYaw = sim_math::WrapAngle(hmdYawRad_ - bodyYawRad_);
		const float bobZ = (len > 0.1f && !inVehicle_) ? std::sin(walkPhase_) * 0.03f : 0.0f;
		snap.headLocalOffset = ClampHeadLocalOffset({ 0.0f, 0.04f, bobZ });
		snap.headRot = sim_math::YawPitchQuat(relHeadYaw, hmdPitchRad_);

		// Pelvis-relative hand Z offsets (rootPos.z is pelvis center ~1.02 m above street).
		const float handZBase = 0.06f - 0.22f * crouchFrac_;
		const float swing = (len > 0.1f && !inVehicle_) ? std::sin(walkPhase_) * 0.10f : 0.0f;
		if(inVehicle_ && vehicleSeat_ == 0){
			// Driving left hand on steering wheel rim; right hand aims out window when firing drive-by sidearms.
			snap.leftHand.localPos = { -0.20f, 0.34f, 0.18f };
			snap.leftHand.localRot = sim_math::YawPitchQuat(0.15f, -0.15f);
			snap.leftHand.propKind = VrHandPropKind::SteeringWheel;
			snap.leftHand.grip = 1.0f;

			const bool driverDriveBy = (in.aimHeld || in.fireHeld || in.firePressed) &&
				(weaponType_ == 2u || weaponType_ == 3u);
			if(driverDriveBy){
				snap.rightHand.localPos = { -0.34f, 0.36f, 0.32f };
				snap.rightHand.localRot = sim_math::YawPitchQuat(relHeadYaw, hmdPitchRad_ + recoilKick_ * 0.14f);
				snap.rightHand.propKind = VrHandPropKind::Weapon;
				snap.rightHand.weaponType = weaponType_;
				snap.rightHand.grip = 0.9f;
				snap.rightHand.trigger = (in.fireHeld || in.firePressed) ? 1.0f : 0.0f;
			}else{
				snap.rightHand.localPos = { 0.20f, 0.34f, 0.18f };
				snap.rightHand.localRot = sim_math::YawPitchQuat(-0.15f, -0.15f);
				snap.rightHand.propKind = VrHandPropKind::SteeringWheel;
				snap.rightHand.grip = 1.0f;
			}
		}else{
			const float aimPitch = hmdPitchRad_ + recoilKick_ * 0.14f;
			const float aimY = in.aimHeld ? 0.42f : 0.28f;
			const float aimZ = in.aimHeld ? (0.46f - 0.28f * crouchFrac_) : (handZBase + 0.08f);
			const float rightX = in.aimHeld ? 0.08f : 0.22f;

			snap.rightHand.localPos = { rightX, aimY - recoilKick_ * 0.04f, aimZ };
			snap.rightHand.localRot = sim_math::YawPitchQuat(relHeadYaw, aimPitch);
			snap.rightHand.propKind = (weaponType_ > 0) ? VrHandPropKind::Weapon : VrHandPropKind::Unarmed;
			snap.rightHand.weaponType = weaponType_;
			snap.rightHand.grip = (weaponType_ > 0) ? 0.9f : 0.2f;
			snap.rightHand.trigger = (in.fireHeld || in.firePressed) ? 1.0f : 0.0f;

			if(in.aimHeld && weaponType_ >= 4){
				// Two-handed rifle/shotgun foregrip support.
				snap.leftHand.localPos = { -0.02f, aimY + 0.18f, aimZ - 0.03f };
				snap.leftHand.localRot = sim_math::YawPitchQuat(relHeadYaw + 0.2f, aimPitch);
				snap.leftHand.propKind = VrHandPropKind::Unarmed;
				snap.leftHand.grip = 0.9f;
			}else{
				snap.leftHand.localPos = { -0.22f, 0.14f + swing, handZBase };
				snap.leftHand.localRot = sim_math::YawPitchQuat(0.1f, -0.25f + swing);
				snap.leftHand.propKind = VrHandPropKind::Unarmed;
				snap.leftHand.grip = 0.2f;
			}
		}

		snap.inVehicle = inVehicle_;
		snap.vehicleNetId = vehicleNetId_;
		snap.vehicleSeat = vehicleSeat_;
		lastSnap_ = snap;
		return snap;
	}

	const NetVrRigSnapshot &LastSnapshot() const { return lastSnap_; }

	// Builds a lag-compensated VR DamageClaim from the dominant weapon hand against the best remote target.
	bool BuildShotClaim(uint32_t nowMs,
	                    const std::vector<std::pair<uint8_t, NetVrRigSnapshot>> &remoteTargets,
	                    DamageClaim &outClaim) const
	{
		const WorldHandVisual gun = ComputeWorldHandVisual(lastSnap_, 1);
		const Vec3 origin = gun.worldPos;
		const Vec3 dir = gun.aimDir;

		uint8_t bestId = kInvalidPlayerId;
		float bestAlong = 95.0f;
		for(const auto &kv : remoteTargets){
			const Vec3 head = kv.second.WorldHeadCenter();
			const Vec3 toTarget{ head.x - origin.x, head.y - origin.y, head.z - origin.z };
			const float along = toTarget.x * dir.x + toTarget.y * dir.y + toTarget.z * dir.z;
			if(along <= 0.2f || along >= bestAlong)
				continue;
			const Vec3 closest{ origin.x + dir.x * along, origin.y + dir.y * along, origin.z + dir.z * along };
			const float ex = head.x - closest.x;
			const float ey = head.y - closest.y;
			const float ez = head.z - closest.z;
			if(ex * ex + ey * ey + ez * ez <= 0.70f * 0.70f){
				bestAlong = along;
				bestId = kv.first;
			}
		}
		if(bestId == kInvalidPlayerId)
			return false;

		outClaim.targetPlayerId = bestId;
		outClaim.clientShotServerTimeMs = nowMs;
		outClaim.rayOrigin = origin;
		outClaim.rayDir = dir;
		outClaim.maxRangeMeters = 95.0f;
		outClaim.weaponType = weaponType_;
		outClaim.baseDamage = (weaponType_ >= 5) ? 45 : 35;
		return true;
	}

private:
	Vec3 pos_{ 892.75f, -425.75f, 15.82f };
	Vec3 vel_{};
	float hmdYawRad_ = 0.0f;
	float hmdPitchRad_ = 0.0f;
	float bodyYawRad_ = 0.0f;
	float crouchFrac_ = 0.0f;
	float walkPhase_ = 0.0f;
	float recoilKick_ = 0.0f;
	uint8_t weaponType_ = 2; // Pistol
	uint16_t tickSeq_ = 0;
	bool inVehicle_ = false;
	uint16_t vehicleNetId_ = kInvalidEntityId;
	uint8_t vehicleSeat_ = 7;
	NetVrRigSnapshot lastSnap_{};
};

enum class SimVrBotBehavior : uint8_t {
	PatrolAndCombat = 0,
	StreetDriverAndTraffic = 1,
	StationaryIkTarget = 2
};

inline const char *SimVrBotBehaviorName(SimVrBotBehavior b)
{
	switch(b){
	case SimVrBotBehavior::PatrolAndCombat:        return "Patrol & Combat";
	case SimVrBotBehavior::StreetDriverAndTraffic: return "Street Driver & Traffic Sync";
	case SimVrBotBehavior::StationaryIkTarget:     return "Stationary IK Target";
	}
	return "Patrol & Combat";
}

// A real NetClientSession-backed virtual VR peer (either WASD/Mouse Puppet or Autonomous Sim-VR Bot)
// that connects through the real ENet UDP / Loopback transport & AEAD handshake.
class VirtualVrPeerInstance {
public:
	VirtualVrPeerInstance(std::string displayName,
	                      bool isPuppet,
	                      SimVrBotBehavior behavior,
	                      uint8_t seedSlot,
	                      const SessionManifest &clientManifest,
	                      std::unique_ptr<INetTransport> transport,
	                      uint64_t cryptoSeed = 0)
		: name_(std::move(displayName))
		, isPuppet_(isPuppet)
		, behavior_(behavior)
		, seedSlot_(seedSlot)
		, client_(std::make_unique<NetClientSession>(clientManifest, name_, std::move(transport), cryptoSeed))
	{
		const auto seeds = GetArenaStreetSeeds(clientManifest.arena);
		const Vec3 s = seeds[seedSlot % seeds.size()];
		puppet_.Reset({ s.x, s.y, s.z + 1.02f }, static_cast<float>(seedSlot) * 1.1f);
	}

	bool Connect(const std::string &hostIp, uint16_t port)
	{
		return client_ && client_->Connect(hostIp, port);
	}

	void Disconnect()
	{
		if(client_) client_->Disconnect();
	}

	const std::string &Name() const { return name_; }
	bool IsPuppet() const { return isPuppet_; }
	SimVrBotBehavior Behavior() const { return behavior_; }
	void SetBehavior(SimVrBotBehavior b) { behavior_ = b; }
	NetClientSession *Client() { return client_.get(); }
	const NetClientSession *Client() const { return client_.get(); }
	VrPuppetController &Puppet() { return puppet_; }
	const VrPuppetController &Puppet() const { return puppet_; }

	static constexpr uint16_t kPursuitPoliceCarModelId = 116; // MI_POLICE
	static constexpr uint16_t kPursuitCopPedModelId = 1;      // MI_COP

	void RequestSpawnDriverVehicle(uint16_t modelId = 112)
	{
		if(!client_ || client_->GetState() != NetClientSession::State::Connected || !initializedSpawn_)
			return;
		desiredVehicleModel_ = modelId;
		pendingVehicleSpawn_ = true;
		forceImmediateRigSend_ = true;

		// Reuse an already-owned driver vehicle of the same model rather than spawning duplicates on repeated F presses.
		for(const auto &kv : client_->KnownEntities()){
			if(kv.second.kind == NetEntityKind::Vehicle &&
			   kv.second.ownerPlayerId == client_->LocalPlayerId() &&
			   kv.second.modelId == modelId &&
			   (modelId == kPursuitPoliceCarModelId || kv.second.modelId != kPursuitPoliceCarModelId)){
				if(client_->LocalVehicleId() != kv.first)
					client_->RequestVehicleSeat(kv.first, 0);
				pendingVehicleSpawn_ = false;
				return;
			}
		}

		const Vec3 safePos = sim_math::ClampToWorldSectorGrid(puppet_.Position());
		client_->RequestEntitySpawn(
			NetEntityKind::Vehicle, modelId, safePos, OwnershipTier::PromotedActive);
	}

	void Step(uint32_t nowMs,
	          float dtSec,
	          const VrPuppetInputs *manualInputs,
	          const PuppetGroundQuery *ground = nullptr)
	{
		if(!client_)
			return;
		client_->Step(nowMs);
		if(client_->GetState() != NetClientSession::State::Connected)
			return;

		const SessionManifest &srv = client_->ServerManifest();
		if(!initializedSpawn_){
			const auto seeds = GetArenaStreetSeeds(srv.arena);
			const Vec3 s = seeds[(seedSlot_ + client_->LocalPlayerId()) % seeds.size()];
			Vec3 spawnPos{ s.x, s.y, s.z + 1.02f };
			if(ground && ground->probeGround){
				float gz = s.z;
				if(ground->probeGround(s.x, s.y, s.z, gz, ground->user))
					spawnPos.z = gz + 1.02f;
			}
			puppet_.Reset(spawnPos, static_cast<float>(client_->LocalPlayerId()) * 1.2f);
			initializedSpawn_ = true;
			forceImmediateRigSend_ = true;
			lastRigSendMs_ = nowMs;
			lastAmbientSendMs_ = nowMs;
			lastBotFireMs_ = nowMs;
		}

		// Handle elimination respawns from coordinator.
		const auto &dmg = client_->ReceivedDamageEvents();
		while(processedDamage_ < dmg.size()){
			const DamageOutcome &d = dmg[processedDamage_++];
			if(d.targetId == client_->LocalPlayerId() && d.killed){
				puppet_.SetVehicleState(false, kInvalidEntityId, 7);
				Vec3 rpos = sim_math::ClampToWorldSectorGrid(d.respawnPos);
				if(ground && ground->probeGround){
					float gz = rpos.z;
					if(ground->probeGround(rpos.x, rpos.y, rpos.z, gz, ground->user))
						rpos.z = std::clamp(gz + 1.02f, -80.0f, 420.0f);
				}
				puppet_.SetPosition(rpos);
				hasBotSubTarget_ = false;
			}
		}

		// Claim newly spawned owned vehicle if requested (by Puppet F key or StreetDriver bot).
		if(pendingVehicleSpawn_ || (behavior_ == SimVrBotBehavior::StreetDriverAndTraffic && !isPuppet_)){
			uint16_t ownedVeh = kInvalidEntityId;
			for(const auto &kv : client_->KnownEntities()){
				if(kv.second.kind == NetEntityKind::Vehicle &&
				   kv.second.ownerPlayerId == client_->LocalPlayerId() &&
				   kv.second.modelId == desiredVehicleModel_){
					ownedVeh = kv.first;
					break;
				}
			}
			if(ownedVeh != kInvalidEntityId){
				pendingVehicleSpawn_ = false;
				if(client_->LocalVehicleId() != ownedVeh){
					client_->RequestVehicleSeat(ownedVeh, 0);
					forceImmediateRigSend_ = true;
				}
			}else if(!isPuppet_ && !botSpawnedEntities_ && rigSnapshotsSent_ >= 4u){
				botSpawnedEntities_ = true;
				forceImmediateRigSend_ = true;
				client_->RequestEntitySpawn(
					NetEntityKind::Vehicle, desiredVehicleModel_, sim_math::ClampToWorldSectorGrid(puppet_.Position()), OwnershipTier::PromotedActive);
				if(!srv.serverOwnsAmbientWorld && srv.traffic != TrafficDensityMode::Off){
					// Pick an ambient ped spawn on the VR anti-pop-in ring (154 m, inside [148.5, 175.5] m)
					// clearing >= 158 m from remote peers and preferring the direction toward the bot's waypoint.
					const auto seeds = GetArenaStreetSeeds(srv.arena);
					const Vec3 wp = seeds[botWaypointIdx_ % seeds.size()];
					Vec3 bestPedPos{ puppet_.Position().x + 154.0f, puppet_.Position().y, puppet_.Position().z };
					bool foundClear = false;
					float bestWpDistSq = 1e18f;
					float fallbackMinPeerDistSq = -1.0f;
					for(int k = 0; k < 32; ++k){
						const float ang = (static_cast<float>(k) / 32.0f) * kTwoPi;
						const Vec3 cand{
							puppet_.Position().x + std::cos(ang) * 154.0f,
							puppet_.Position().y + std::sin(ang) * 154.0f,
							puppet_.Position().z
						};
						float minPeerDistSq = 1e18f;
						const uint32_t estSrvMs = client_->EstimatedServerTimeMs(nowMs);
						for(uint8_t pid = 0; pid < srv.maxPlayers; ++pid){
							if(pid == client_->LocalPlayerId()) continue;
							NetVrRigSnapshot rs{};
							if(client_->SampleRemoteRig(pid, estSrvMs, rs)){
								const float dx = cand.x - rs.rootPos.x;
								const float dy = cand.y - rs.rootPos.y;
								minPeerDistSq = std::min(minPeerDistSq, dx * dx + dy * dy);
							}
						}
						const float wdx = cand.x - wp.x;
						const float wdy = cand.y - wp.y;
						const float wpDistSq = wdx * wdx + wdy * wdy;
						if(minPeerDistSq >= 158.0f * 158.0f){
							if(!foundClear || wpDistSq < bestWpDistSq){
								foundClear = true;
								bestWpDistSq = wpDistSq;
								bestPedPos = cand;
							}
						}else if(!foundClear && minPeerDistSq > fallbackMinPeerDistSq){
							fallbackMinPeerDistSq = minPeerDistSq;
							bestPedPos = cand;
						}
					}
					bestPedPos = sim_math::ClampToWorldSectorGrid(bestPedPos);
					client_->RequestEntitySpawn(
						NetEntityKind::AmbientPed, 7, bestPedPos, OwnershipTier::CruiseOwned);
				}
			}
		}

		if(client_->LocalVehicleId() != kInvalidEntityId && client_->LocalVehicleSeat() < 4){
			puppet_.SetVehicleState(true, client_->LocalVehicleId(), client_->LocalVehicleSeat());
		}else{
			puppet_.SetVehicleState(false, kInvalidEntityId, 7);
		}

		// Spawn/despawn viewer-safe synchronized pursuit police units (MI_POLICE + MI_COP) when wanted stars are active.
		uint16_t ownedPursuitCar = kInvalidEntityId;
		uint16_t ownedPursuitCop = kInvalidEntityId;
		for(const auto &kv : client_->KnownEntities()){
			if(kv.second.ownerPlayerId != client_->LocalPlayerId())
				continue;
			if(kv.second.kind == NetEntityKind::Vehicle && kv.second.modelId == kPursuitPoliceCarModelId)
				ownedPursuitCar = kv.first;
			else if(kv.second.kind == NetEntityKind::AmbientPed && kv.second.modelId == kPursuitCopPedModelId)
				ownedPursuitCop = kv.first;
		}
		const uint8_t effStars = (srv.wanted == WantedPolicy::Disabled) ? 0u : client_->EffectiveWantedStars();
		const bool shouldHavePursuit =
			!srv.serverOwnsAmbientWorld &&
			(effStars > 0u) &&
			(isPuppet_ || behavior_ == SimVrBotBehavior::StreetDriverAndTraffic) &&
			(rigSnapshotsSent_ >= 4u);
		if(shouldHavePursuit){
			const float yaw = puppet_.BodyYawRad();
			const float fx = -std::sin(yaw);
			const float fy = std::cos(yaw);
			const float rx = std::cos(yaw);
			const float ry = std::sin(yaw);
			if(ownedPursuitCar == kInvalidEntityId && !requestedPursuitCar_){
				requestedPursuitCar_ = true;
				Vec3 carPos{
					puppet_.Position().x - fx * 15.0f,
					puppet_.Position().y - fy * 15.0f,
					puppet_.Position().z
				};
				const ArenaBoundaryResult bound = EvaluateArenaBoundary(srv.arena, carPos);
				if(!bound.inside){
					carPos.x = bound.clampedPos.x;
					carPos.y = bound.clampedPos.y;
				}
				carPos = sim_math::ClampToWorldSectorGrid(carPos);
				if(ground != nullptr && ground->probeGround != nullptr){
					float gz = carPos.z;
					if(ground->probeGround(carPos.x, carPos.y, carPos.z, gz, ground->user))
						carPos.z = std::clamp(gz + 0.85f, -80.0f, 420.0f);
				}
				simPursuitCarPos_ = carPos;
				simPursuitCarYaw_ = yaw;
				hasPursuitCarState_ = true;
				prevPursuitStepMs_ = nowMs;
				forceImmediateRigSend_ = true;
				client_->RequestEntitySpawn(
					NetEntityKind::Vehicle, kPursuitPoliceCarModelId, carPos, OwnershipTier::PromotedActive);
			}
			if(ownedPursuitCop == kInvalidEntityId && !requestedPursuitCop_){
				requestedPursuitCop_ = true;
				Vec3 copPos{
					puppet_.Position().x - fx * 17.5f + rx * 2.2f,
					puppet_.Position().y - fy * 17.5f + ry * 2.2f,
					puppet_.Position().z
				};
				const ArenaBoundaryResult bound = EvaluateArenaBoundary(srv.arena, copPos);
				if(!bound.inside){
					copPos.x = bound.clampedPos.x;
					copPos.y = bound.clampedPos.y;
				}
				copPos = sim_math::ClampToWorldSectorGrid(copPos);
				if(ground != nullptr && ground->probeGround != nullptr){
					float gz = copPos.z;
					if(ground->probeGround(copPos.x, copPos.y, copPos.z, gz, ground->user))
						copPos.z = std::clamp(gz + 1.02f, -80.0f, 420.0f);
				}
				client_->RequestEntitySpawn(
					NetEntityKind::AmbientPed, kPursuitCopPedModelId, copPos, OwnershipTier::PromotedActive);
			}
		}else if(effStars == 0u){
			requestedPursuitCar_ = false;
			requestedPursuitCop_ = false;
			hasPursuitCarState_ = false;
			if(ownedPursuitCar != kInvalidEntityId)
				client_->ReportWaveEnemyKilled(ownedPursuitCar);
			if(ownedPursuitCop != kInvalidEntityId){
				client_->ReportWaveEnemyKilled(ownedPursuitCop);
				simPedPositions_.erase(ownedPursuitCop);
			}
		}

		// Compute Puppet or Autonomous Bot inputs.
		VrPuppetInputs in{};
		if(isPuppet_ && manualInputs != nullptr){
			in = *manualInputs;
		}else if(!isPuppet_){
			in = ComputeBotInputs(nowMs, dtSec, srv, ground);
		}

		const NetVrRigSnapshot rig = puppet_.Step(in, dtSec, srv.arena, ground);

		// Send VR rig snapshot at tier-recommended rate (and immediately on first connected tick).
		const uint8_t activePlayers = static_cast<uint8_t>(std::max<size_t>(1, client_->KnownRemoteRigCount() + 1));
		const uint32_t intervalMs = 1000u / RecommendedSnapshotHz(srv.hostTier, activePlayers);
		if(forceImmediateRigSend_ || (nowMs - lastRigSendMs_ >= intervalMs)){
			forceImmediateRigSend_ = false;
			lastRigSendMs_ = nowMs;
			if(client_->SendVrRigSnapshot(rig))
				++rigSnapshotsSent_;

			// Stream any owned PromotedActive vehicles at snapshot cadence.
			const float snapDt = std::clamp(
				static_cast<float>(nowMs - prevPursuitStepMs_) * 0.001f, 0.01f, 0.25f);
			prevPursuitStepMs_ = nowMs;
			for(const auto &kv : client_->KnownEntities()){
				const ManagedNetEntity &ent = kv.second;
				if(ent.kind == NetEntityKind::Vehicle && ent.ownerPlayerId == client_->LocalPlayerId() &&
				   ent.tier == OwnershipTier::PromotedActive){
					NetVehicleSnapshot vs{};
					vs.entityId = ent.entityId;
					vs.leaseEpoch = ent.leaseEpoch;
					vs.modelId = ent.modelId;
					vs.tickSeq = rig.tickSeq;
					if(ent.modelId == kPursuitPoliceCarModelId && client_->LocalVehicleId() != ent.entityId){
						if(!hasPursuitCarState_){
							simPursuitCarPos_ = ent.position;
							simPursuitCarYaw_ = rig.bodyYawRad;
							hasPursuitCarState_ = true;
						}
						const float dx = rig.rootPos.x - simPursuitCarPos_.x;
						const float dy = rig.rootPos.y - simPursuitCarPos_.y;
						const float dist = std::hypot(dx, dy);
						if(dist > 0.5f)
							simPursuitCarYaw_ = std::atan2(-dx, dy);
						float chaseSpeed = 0.0f;
						if(dist > 11.5f){
							const float step = std::min(dist - 11.5f, 15.5f * snapDt);
							simPursuitCarPos_.x += (dx / dist) * step;
							simPursuitCarPos_.y += (dy / dist) * step;
							chaseSpeed = step / snapDt;
						}
						const ArenaBoundaryResult bound = EvaluateArenaBoundary(srv.arena, simPursuitCarPos_);
						if(!bound.inside){
							simPursuitCarPos_.x = bound.clampedPos.x;
							simPursuitCarPos_.y = bound.clampedPos.y;
						}
						simPursuitCarPos_ = sim_math::ClampToWorldSectorGrid(simPursuitCarPos_);
						if(ground != nullptr && ground->probeGround != nullptr){
							float gz = simPursuitCarPos_.z;
							if(ground->probeGround(simPursuitCarPos_.x, simPursuitCarPos_.y, simPursuitCarPos_.z, gz, ground->user))
								simPursuitCarPos_.z = std::clamp(gz + 0.85f, -80.0f, 420.0f);
						}else{
							simPursuitCarPos_.z = rig.rootPos.z - 0.15f;
						}
						vs.position = simPursuitCarPos_;
						vs.orientation = sim_math::YawQuat(simPursuitCarYaw_);
						vs.linearVel = { -std::sin(simPursuitCarYaw_) * chaseSpeed, std::cos(simPursuitCarYaw_) * chaseSpeed, 0.0f };
						vs.flags = NetVehicleSnapshot::PackFlags(kPursuitCopPedModelId, true, false);
					}else{
						vs.position = (client_->LocalVehicleId() == ent.entityId)
							? Vec3{ rig.rootPos.x, rig.rootPos.y, rig.rootPos.z - 0.15f }
							: ent.position;
						vs.orientation = sim_math::YawQuat(rig.bodyYawRad);
						vs.linearVel = rig.velocity;
						vs.flags = NetVehicleSnapshot::PackFlags(0, ent.modelId == kPursuitPoliceCarModelId, false);
					}
					vs.health = 1000;
					client_->SendVehicleSnapshot(vs);
				}
			}
		}

		// Stream owned Cruise ambient peds/cars at 8 Hz.
		if(nowMs - lastAmbientSendMs_ >= 125u){
			lastAmbientSendMs_ = nowMs;
			std::vector<NetAmbientPedSnapshot> peds;
			std::vector<NetVehicleSnapshot> cars;
			const float phase = static_cast<float>(nowMs) * 0.0012f;
			for(const auto &kv : client_->KnownEntities()){
				const ManagedNetEntity &ent = kv.second;
				if(ent.ownerPlayerId != client_->LocalPlayerId())
					continue;
				if(ent.kind == NetEntityKind::AmbientPed){
					auto itPos = simPedPositions_.find(ent.entityId);
					if(itPos == simPedPositions_.end())
						itPos = simPedPositions_.emplace(ent.entityId, ent.position).first;
					Vec3 &sp = itPos->second;
					const float dx = puppet_.Position().x - sp.x;
					const float dy = puppet_.Position().y - sp.y;
					const float d = std::hypot(dx, dy);
					const bool isPursuitCop = (ent.modelId == kPursuitCopPedModelId);
					const float stopDist = isPursuitCop ? 5.5f : 12.0f;
					float heading = sim_math::WrapAngle(phase + ent.entityId);
					Vec3 prevSp = sp;
					if(d > stopDist){
						const float stepM = isPursuitCop ? 0.45f : 0.225f; // 3.6 m/s cop jog vs 1.8 m/s civ walk at 8 Hz
						sp.x += (dx / d) * stepM;
						sp.y += (dy / d) * stepM;
						heading = std::atan2(-dx, dy);
					}else{
						sp.x += std::cos(phase + ent.entityId) * 0.12f;
						sp.y += std::sin(phase + ent.entityId) * 0.12f;
					}
					if(isPursuitCop && ground != nullptr && ground->probeGround != nullptr){
						float gz = sp.z;
						if(ground->probeGround(sp.x, sp.y, sp.z, gz, ground->user))
							sp.z = std::clamp(gz + 1.02f, -80.0f, 420.0f);
					}
					sp = sim_math::ClampToWorldSectorGrid(sp);
					NetAmbientPedSnapshot ps{};
					ps.entityId = ent.entityId;
					ps.leaseEpoch = ent.leaseEpoch;
					ps.modelId = ent.modelId;
					ps.position = sp;
					ps.velocity = { (sp.x - prevSp.x) * 8.0f, (sp.y - prevSp.y) * 8.0f, (sp.z - prevSp.z) * 8.0f };
					ps.headingRad = heading;
					ps.health = 100;
					peds.push_back(ps);
				}else if(ent.kind == NetEntityKind::Vehicle && ent.tier == OwnershipTier::CruiseOwned){
					NetVehicleSnapshot vs{};
					vs.entityId = ent.entityId;
					vs.leaseEpoch = ent.leaseEpoch;
					vs.modelId = ent.modelId;
					vs.tickSeq = rig.tickSeq;
					vs.position = ent.position;
					vs.orientation = sim_math::YawQuat(0.0f);
					vs.health = 1000;
					cars.push_back(vs);
				}
			}
			if(!peds.empty() || !cars.empty())
				client_->SendAmbientBatch(peds, cars);
		}

		// Fire weapon raycast claim against players OR synced world peds/vehicles, and broadcast WeaponFireEvent for VFX/SFX.
		if(in.firePressed){
			const WorldHandVisual gun = ComputeWorldHandVisual(puppet_.LastSnapshot(), 1);
			const Vec3 origin = gun.worldPos;
			const Vec3 dir = gun.aimDir;
			Vec3 impactPos{ origin.x + dir.x * 65.0f, origin.y + dir.y * 65.0f, origin.z + dir.z * 65.0f };
			bool hasImpact = false;

			const uint32_t shotServerMs = client_->EstimatedServerTimeMs(nowMs);
			std::vector<std::pair<uint8_t, NetVrRigSnapshot>> remotes;
			for(uint8_t pid = 0; pid < srv.maxPlayers; ++pid){
				if(pid == client_->LocalPlayerId()) continue;
				NetVrRigSnapshot rsnap{};
				if(client_->SampleRemoteRig(pid, shotServerMs, rsnap))
					remotes.emplace_back(pid, rsnap);
			}
			DamageClaim claim{};
			if(puppet_.BuildShotClaim(shotServerMs, remotes, claim)){
				client_->SendDamageClaim(claim);
				for(const auto &kv : remotes){
					if(kv.first == claim.targetPlayerId){
						impactPos = kv.second.WorldHeadCenter();
						hasImpact = true;
						break;
					}
				}
			}else{
				uint16_t bestEnt = kInvalidEntityId;
				NetEntityKind bestKind = NetEntityKind::AmbientPed;
				float bestAlong = 80.0f;
				Vec3 bestCenter{};
				for(const auto &kv : client_->KnownEntities()){
					const ManagedNetEntity &e = kv.second;
					if(e.destroyed || e.entityId == client_->LocalVehicleId())
						continue;
					const float maxRange = (e.kind == NetEntityKind::Vehicle) ? 80.0f : 65.0f;
					const float hitRad = (e.kind == NetEntityKind::Vehicle) ? 1.95f : 0.65f;
					Vec3 center = e.position;
					if(e.kind == NetEntityKind::AmbientPed){
						NetAmbientPedSnapshot ps{};
						if(client_->GetAmbientPedSnapshot(e.entityId, ps)) center = ps.position;
						center.z += 0.15f;
					}else if(e.kind == NetEntityKind::Vehicle){
						NetVehicleSnapshot vs{};
						if(client_->GetVehicleSnapshot(e.entityId, vs)) center = vs.position;
					}else{
						continue;
					}
					const float dx = center.x - origin.x;
					const float dy = center.y - origin.y;
					const float dz = center.z - origin.z;
					const float along = dx * dir.x + dy * dir.y + dz * dir.z;
					if(along <= 0.3f || along >= std::min(bestAlong, maxRange))
						continue;
					const float px = (origin.x + dir.x * along) - center.x;
					const float py = (origin.y + dir.y * along) - center.y;
					const float pz = (origin.z + dir.z * along) - center.z;
					if(px * px + py * py + pz * pz <= hitRad * hitRad){
						bestAlong = along;
						bestEnt = e.entityId;
						bestKind = e.kind;
						bestCenter = center;
					}
				}
				if(bestEnt != kInvalidEntityId){
					const bool isHitscanFirearm = (puppet_.WeaponType() >= 2u && puppet_.WeaponType() <= 7u);
					if(!isHitscanFirearm){
						const uint16_t dmgAmt = (bestKind == NetEntityKind::Vehicle) ? 260u : 100u;
						client_->SendWorldEntityDamage(bestEnt, dmgAmt, puppet_.WeaponType());
					}
					impactPos = bestCenter;
					hasImpact = true;
				}
			}
			uint8_t hitKind = WEAPON_HIT_WORLD;
			uint16_t hitEid = kInvalidEntityId;
			if(claim.targetPlayerId != kInvalidPlayerId){
				hitKind = WEAPON_HIT_PLAYER;
			}
			const bool isHitscanFirearm = (puppet_.WeaponType() >= 2u && puppet_.WeaponType() <= 7u);
			client_->SendWeaponFire(puppet_.WeaponType(), 1u, origin, dir, impactPos, hasImpact && !isHitscanFirearm,
				shotServerMs, 0u, hitKind, hitEid);
		}
	}

private:
	VrPuppetInputs ComputeBotInputs(uint32_t nowMs, float dtSec, const SessionManifest &srv, const PuppetGroundQuery *ground)
	{
		VrPuppetInputs in{};
		const float t = static_cast<float>(nowMs) * 0.001f + static_cast<float>(seedSlot_) * 1.7f;
		if(behavior_ == SimVrBotBehavior::StationaryIkTarget){
			// Gently look left/right & crouch periodically so VrBodyIK is easy to inspect.
			const float targetYaw = std::sin(t * 0.7f) * 0.65f;
			in.yawDeltaRad = sim_math::WrapAngle(targetYaw - puppet_.HmdYawRad()) * std::min(1.0f, 3.0f * dtSec);
			in.pitchDeltaRad = (std::sin(t * 1.1f) * 0.25f - puppet_.HmdPitchRad()) * std::min(1.0f, 3.0f * dtSec);
			in.crouch = std::sin(t * 0.5f) > 0.65f;
			in.aimHeld = std::sin(t * 0.9f) > 0.0f;
			return in;
		}

		const auto seeds = GetArenaStreetSeeds(srv.arena);
		const Vec3 wp = seeds[botWaypointIdx_ % seeds.size()];
		const Vec3 p = puppet_.Position();
		const float goalDx = wp.x - p.x;
		const float goalDy = wp.y - p.y;
		const float goalDist = std::hypot(goalDx, goalDy);
		if(goalDist < 5.0f){
			botWaypointIdx_ = (botWaypointIdx_ + 1u) % static_cast<uint32_t>(seeds.size());
			hasBotSubTarget_ = false;
		}

		Vec3 steerTarget = wp;
		if(ground != nullptr && ground->findNextPathTarget != nullptr){
			const float subDist = hasBotSubTarget_
				? std::hypot(botSubTarget_.x - p.x, botSubTarget_.y - p.y)
				: 0.0f;
			if(!hasBotSubTarget_ || subDist < 2.4f || (nowMs - lastPathQueryMs_) >= 450u){
				lastPathQueryMs_ = nowMs;
				Vec3 nextNode{};
				const bool forVeh = client_ && client_->LocalVehicleId() != kInvalidEntityId;
				if(ground->findNextPathTarget(p, wp, forVeh, nextNode, ground->user)){
					botSubTarget_ = nextNode;
					hasBotSubTarget_ = true;
				}
			}
			if(hasBotSubTarget_)
				steerTarget = botSubTarget_;
		}

		const float dx = steerTarget.x - p.x;
		const float dy = steerTarget.y - p.y;
		const float desiredYaw = std::atan2(-dx, dy);
		const float yawErr = sim_math::WrapAngle(desiredYaw - puppet_.HmdYawRad());
		in.yawDeltaRad = yawErr * std::min(1.0f, 4.5f * dtSec);
		in.pitchDeltaRad = (0.0f - puppet_.HmdPitchRad()) * std::min(1.0f, 4.0f * dtSec);
		// Match realistic GTA III player jog (~2.9 m/s on foot, ~11.5 m/s in car; never faster than players).
		in.moveForward = 0.82f;
		in.sprint = false;

		if(behavior_ == SimVrBotBehavior::PatrolAndCombat && IsPvpCombatMode(srv.mode)){
			in.aimHeld = (goalDist < 45.0f);
			if(nowMs - lastBotFireMs_ >= 1600u){
				lastBotFireMs_ = nowMs;
				in.firePressed = true;
				in.fireHeld = true;
			}
		}
		if(behavior_ == SimVrBotBehavior::StreetDriverAndTraffic &&
		   srv.wanted != WantedPolicy::Disabled && !botReportedTestWanted_ && nowMs >= 1500u){
			botReportedTestWanted_ = true;
			client_->ReportLocalWantedLevel(std::min<uint8_t>(2u, srv.maxWantedStars));
		}
		return in;
	}

	std::string name_;
	bool isPuppet_ = false;
	SimVrBotBehavior behavior_ = SimVrBotBehavior::PatrolAndCombat;
	uint8_t seedSlot_ = 0;
	std::unique_ptr<NetClientSession> client_;
	VrPuppetController puppet_;
	bool initializedSpawn_ = false;
	bool forceImmediateRigSend_ = false;
	bool pendingVehicleSpawn_ = false;
	bool botSpawnedEntities_ = false;
	bool botReportedTestWanted_ = false;
	bool requestedPursuitCar_ = false;
	bool requestedPursuitCop_ = false;
	bool hasPursuitCarState_ = false;
	Vec3 simPursuitCarPos_{};
	float simPursuitCarYaw_ = 0.0f;
	uint32_t prevPursuitStepMs_ = 0;
	uint32_t rigSnapshotsSent_ = 0;
	uint16_t desiredVehicleModel_ = 112; // MI_KURUMA
	uint32_t botWaypointIdx_ = 1;
	bool hasBotSubTarget_ = false;
	Vec3 botSubTarget_{};
	uint32_t lastPathQueryMs_ = 0;
	uint32_t lastRigSendMs_ = 0;
	uint32_t lastAmbientSendMs_ = 0;
	uint32_t lastBotFireMs_ = 0;
	size_t processedDamage_ = 0;
	std::unordered_map<uint16_t, Vec3> simPedPositions_;
};

struct EntitySyncReport {
	size_t connectedPlayers = 0;
	size_t totalVehicles = 0;
	size_t totalAmbientPeds = 0;
	size_t activeLeases = 0;
	size_t cruiseLeases = 0;
	float maxEntityDriftCm = 0.0f;
	float maxPlayerDriftCm = 0.0f;
};

inline EntitySyncReport EvaluateEntitySyncSummary(
	const NetCoordinator &server,
	const std::vector<std::unique_ptr<VirtualVrPeerInstance>> &virtualPeers,
	uint32_t nowMs)
{
	EntitySyncReport rpt{};
	rpt.connectedPlayers = server.ConnectedPlayerCount();

	for(const auto &kv : server.Ownership().Entities()){
		const ManagedNetEntity &e = kv.second;
		if(e.kind == NetEntityKind::Vehicle) ++rpt.totalVehicles;
		else if(e.kind == NetEntityKind::AmbientPed) ++rpt.totalAmbientPeds;
		if(e.tier == OwnershipTier::PromotedActive) ++rpt.activeLeases;
		else if(e.tier == OwnershipTier::CruiseOwned) ++rpt.cruiseLeases;

		for(const auto &vp : virtualPeers){
			if(!vp || !vp->Client() || vp->Client()->GetState() != NetClientSession::State::Connected)
				continue;
			const NetClientSession &cli = *vp->Client();
			if(e.kind == NetEntityKind::Vehicle){
				NetVehicleSnapshot srvSnap{}, cliSnap{};
				if(server.GetLatestVehicleSnapshot(e.entityId, srvSnap) &&
				   cli.GetVehicleSnapshot(e.entityId, cliSnap)){
					const float d = std::sqrt(
						(srvSnap.position.x - cliSnap.position.x) * (srvSnap.position.x - cliSnap.position.x) +
						(srvSnap.position.y - cliSnap.position.y) * (srvSnap.position.y - cliSnap.position.y) +
						(srvSnap.position.z - cliSnap.position.z) * (srvSnap.position.z - cliSnap.position.z));
					rpt.maxEntityDriftCm = std::max(rpt.maxEntityDriftCm, d * 100.0f);
				}
			}else if(e.kind == NetEntityKind::AmbientPed){
				NetAmbientPedSnapshot srvSnap{}, cliSnap{};
				if(server.GetLatestAmbientPedSnapshot(e.entityId, srvSnap) &&
				   cli.GetAmbientPedSnapshot(e.entityId, cliSnap)){
					const float d = std::sqrt(
						(srvSnap.position.x - cliSnap.position.x) * (srvSnap.position.x - cliSnap.position.x) +
						(srvSnap.position.y - cliSnap.position.y) * (srvSnap.position.y - cliSnap.position.y) +
						(srvSnap.position.z - cliSnap.position.z) * (srvSnap.position.z - cliSnap.position.z));
					rpt.maxEntityDriftCm = std::max(rpt.maxEntityDriftCm, d * 100.0f);
				}
			}
		}
	}

	const auto board = server.GetScoreboard();
	for(const auto &row : board){
		NetVrRigSnapshot srvRig{};
		if(!server.GetLatestPlayerRig(row.playerId, srvRig))
			continue;
		for(const auto &vp : virtualPeers){
			if(!vp || !vp->Client() || vp->Client()->GetState() != NetClientSession::State::Connected)
				continue;
			if(vp->Client()->LocalPlayerId() == row.playerId)
				continue;
			NetVrRigSnapshot cliRig{};
			if(vp->Client()->SampleRemoteRig(row.playerId, vp->Client()->EstimatedServerTimeMs(nowMs), cliRig)){
				const float d = std::sqrt(
					(srvRig.rootPos.x - cliRig.rootPos.x) * (srvRig.rootPos.x - cliRig.rootPos.x) +
					(srvRig.rootPos.y - cliRig.rootPos.y) * (srvRig.rootPos.y - cliRig.rootPos.y) +
					(srvRig.rootPos.z - cliRig.rootPos.z) * (srvRig.rootPos.z - cliRig.rootPos.z));
				rpt.maxPlayerDriftCm = std::max(rpt.maxPlayerDriftCm, d * 100.0f);
			}
		}
	}
	return rpt;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_SIM_CLIENT_H
