#pragma once
#ifndef LIBERTYVR_NET_VR_RIG_CODEC_H
#define LIBERTYVR_NET_VR_RIG_CODEC_H

#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace lcvr::net {

constexpr uint8_t kInvalidAnimId = 0xFFu;
constexpr uint8_t kMaxSafeAnimId = 209u;     // ANIM_STD_NUM - 1 (portable across PCVR + Quest)
constexpr uint8_t kMaxSafeAnimGroup = 18u;   // ASSOCGRP_PANICCHUNKY (portable across PCVR + Quest)
constexpr size_t kMaxPedAnimLayers = 3u;
constexpr size_t kPedAnimLayerWireBytes = 5u;

constexpr size_t kCalibratedWeaponPoseWireBytes = 11u;
constexpr size_t kVrRigSnapshotWireBytes = 78;
constexpr size_t kVehicleSnapshotWireBytes = 40;
constexpr size_t kAmbientPedSnapshotMinWireBytes = 29;
constexpr size_t kAmbientPedSnapshotMaxWireBytes =
	kAmbientPedSnapshotMinWireBytes + kMaxPedAnimLayers * kPedAnimLayerWireBytes; // 44 bytes
constexpr size_t kAmbientPedSnapshotWireBytes = kAmbientPedSnapshotMinWireBytes;

enum PedAnimLayerFlags : uint8_t {
	PED_ANIM_FLAG_RUNNING           = 1u << 0u,
	PED_ANIM_FLAG_REPEAT            = 1u << 1u,
	PED_ANIM_FLAG_PARTIAL           = 1u << 2u,
	PED_ANIM_FLAG_FADEOUT_WHEN_DONE = 1u << 3u
};

// Compact 5-byte wire representation of one live GTA III CAnimBlendAssociation slot.
struct NetPedAnimLayer {
	uint8_t animId = kInvalidAnimId; // GTA III AnimationId [0..209], 0xFF = empty
	float blendWeight = 0.0f;        // [0..1]
	float normTime = 0.0f;           // [0..1] = currentTime / totalLength
	float speed = 1.0f;              // [0..2.55]
	uint8_t flags = 0;               // PedAnimLayerFlags

	bool Valid() const { return animId <= kMaxSafeAnimId && blendWeight > 0.004f; }
	bool IsRunning() const { return (flags & PED_ANIM_FLAG_RUNNING) != 0u; }
	bool IsRepeating() const { return (flags & PED_ANIM_FLAG_REPEAT) != 0u; }
	bool IsPartial() const { return (flags & PED_ANIM_FLAG_PARTIAL) != 0u; }

	void Encode(ByteWriter &w) const
	{
		const uint8_t safeId = (animId <= kMaxSafeAnimId) ? animId : kInvalidAnimId;
		const uint8_t wq = static_cast<uint8_t>(std::lround(ClampF(blendWeight, 0.0f, 1.0f) * 255.0f));
		const uint8_t tq = static_cast<uint8_t>(std::lround(ClampF(normTime, 0.0f, 1.0f) * 255.0f));
		const uint8_t sq = static_cast<uint8_t>(std::lround(ClampF(speed, 0.0f, 2.55f) * 100.0f));
		w.WriteU8(safeId);
		w.WriteU8(wq);
		w.WriteU8(tq);
		w.WriteU8(sq);
		w.WriteU8(static_cast<uint8_t>(flags & 0x0Fu));
	}

	bool Decode(ByteReader &r)
	{
		uint8_t id = kInvalidAnimId, wq = 0, tq = 0, sq = 100, fl = 0;
		if(!r.ReadU8(id) || !r.ReadU8(wq) || !r.ReadU8(tq) || !r.ReadU8(sq) || !r.ReadU8(fl))
			return false;
		animId = (id <= kMaxSafeAnimId) ? id : kInvalidAnimId;
		blendWeight = static_cast<float>(wq) / 255.0f;
		normTime = static_cast<float>(tq) / 255.0f;
		speed = static_cast<float>(sq) * 0.01f;
		flags = static_cast<uint8_t>(fl & 0x0Fu);
		return true;
	}
};

inline NetPedAnimLayer InterpolateSingleAnimLayer(const NetPedAnimLayer &a, const NetPedAnimLayer &b, float t)
{
	if(!a.Valid() && !b.Valid())
		return {};
	if(!a.Valid())
		return b;
	if(!b.Valid())
		return a;
	if(a.animId != b.animId)
		return (t >= 0.5f) ? b : a;

	NetPedAnimLayer out = (t >= 0.5f) ? b : a;
	out.blendWeight = a.blendWeight + (b.blendWeight - a.blendWeight) * t;
	out.speed = a.speed + (b.speed - a.speed) * t;
	if(b.IsRepeating()){
		float diff = b.normTime - a.normTime;
		if(diff < -0.5f) diff += 1.0f;
		else if(diff > 0.5f) diff -= 1.0f;
		float nt = std::fmod(a.normTime + diff * t, 1.0f);
		if(nt < 0.0f) nt += 1.0f;
		out.normTime = ClampF(nt, 0.0f, 1.0f);
	}else if(b.normTime >= a.normTime){
		out.normTime = ClampF(a.normTime + (b.normTime - a.normTime) * t, 0.0f, 1.0f);
	}else{
		out.normTime = (t >= 0.5f) ? b.normTime : a.normTime;
	}
	return out;
}

inline uint8_t InterpolateAnimLayerStack(const std::array<NetPedAnimLayer, kMaxPedAnimLayers> &aLayers,
                                         uint8_t aCount,
                                         const std::array<NetPedAnimLayer, kMaxPedAnimLayers> &bLayers,
                                         uint8_t bCount,
                                         float t,
                                         std::array<NetPedAnimLayer, kMaxPedAnimLayers> &outLayers)
{
	outLayers = {};
	const size_t ac = std::min<size_t>(aCount, kMaxPedAnimLayers);
	const size_t bc = std::min<size_t>(bCount, kMaxPedAnimLayers);
	if(ac == 0 && bc == 0)
		return 0;
	if(ac == 0){
		for(size_t i = 0; i < bc; ++i) outLayers[i] = bLayers[i];
		return static_cast<uint8_t>(bc);
	}
	if(bc == 0){
		for(size_t i = 0; i < ac; ++i) outLayers[i] = aLayers[i];
		return static_cast<uint8_t>(ac);
	}

	std::array<NetPedAnimLayer, kMaxPedAnimLayers * 2u> cands{};
	size_t candCount = 0;

	for(size_t bi = 0; bi < bc; ++bi){
		const NetPedAnimLayer &lb = bLayers[bi];
		if(!lb.Valid())
			continue;
		const NetPedAnimLayer *matchA = nullptr;
		for(size_t ai = 0; ai < ac; ++ai){
			if(aLayers[ai].Valid() && aLayers[ai].animId == lb.animId){
				matchA = &aLayers[ai];
				break;
			}
		}
		NetPedAnimLayer merged{};
		if(matchA != nullptr){
			merged = InterpolateSingleAnimLayer(*matchA, lb, t);
		}else{
			merged = lb;
			merged.blendWeight = lb.blendWeight * t;
		}
		if(merged.blendWeight > 0.015f && candCount < cands.size())
			cands[candCount++] = merged;
	}

	for(size_t ai = 0; ai < ac; ++ai){
		const NetPedAnimLayer &la = aLayers[ai];
		if(!la.Valid())
			continue;
		bool inB = false;
		for(size_t bi = 0; bi < bc; ++bi){
			if(bLayers[bi].Valid() && bLayers[bi].animId == la.animId){
				inB = true;
				break;
			}
		}
		if(!inB){
			NetPedAnimLayer fading = la;
			fading.blendWeight = la.blendWeight * (1.0f - t);
			if(fading.blendWeight > 0.015f && candCount < cands.size())
				cands[candCount++] = fading;
		}
	}

	if(candCount == 0){
		outLayers[0] = (t >= 0.5f) ? bLayers[0] : aLayers[0];
		return outLayers[0].Valid() ? 1u : 0u;
	}

	// Keep the strongest partial overlay (e.g., punch/hit/chat/carjack) alongside the top full-body layers.
	std::sort(cands.begin(), cands.begin() + static_cast<std::ptrdiff_t>(candCount),
		[](const NetPedAnimLayer &x, const NetPedAnimLayer &y) {
			return x.blendWeight > y.blendWeight;
		});

	size_t outCount = 0;
	int bestPartialIdx = -1;
	for(size_t i = 0; i < candCount; ++i){
		if(cands[i].IsPartial()){
			bestPartialIdx = static_cast<int>(i);
			break;
		}
	}
	if(bestPartialIdx >= 0)
		outLayers[outCount++] = cands[static_cast<size_t>(bestPartialIdx)];
	for(size_t i = 0; i < candCount && outCount < kMaxPedAnimLayers; ++i){
		if(static_cast<int>(i) == bestPartialIdx)
			continue;
		outLayers[outCount++] = cands[i];
	}
	return static_cast<uint8_t>(outCount);
}
// GTA III CPed::GetPosition().z is pelvis center (~1.02 m above ground); standing eye level is +0.64 m above pelvis (~1.66 m above street).
constexpr float kStandingPelvisToEyeZ = 0.64f;
constexpr float kCrouchEyeDropZ = 0.42f;

enum VrPostureBits : uint16_t {
	VR_POSTURE_CROUCH_MASK = 0x003Fu, // 6-bit normalized crouch [0..63]
	VR_POSTURE_SPRINTING   = 1u << 6u,
	VR_POSTURE_GROUNDED    = 1u << 7u,
	VR_POSTURE_SURRENDER   = 1u << 8u,
	VR_POSTURE_PDA_OPEN    = 1u << 9u,
	VR_POSTURE_TELEPORT    = 1u << 10u,
	VR_POSTURE_DUAL_WIELD  = 1u << 11u,
	VR_POSTURE_SCOPE_AIM   = 1u << 12u,
	VR_POSTURE_LASER_ON    = 1u << 13u,
	VR_POSTURE_ALIVE       = 1u << 14u,
	VR_POSTURE_STEALTH_ACT = 1u << 15u
};

enum class VrHandPropKind : uint8_t {
	Unarmed = 0,
	Weapon = 1,
	TwoHandSupport = 2,
	ReloadMagazine = 3,
	ReloadSlide = 4,
	SteeringWheel = 5,
	BikeHandlebar = 6,
	HandbrakeLever = 7,
	DoorHandle = 8,
	LovePadPda = 9,
	ThrownProp = 10
};

enum class NetPlayerBodyAnimMode : uint8_t {
	NormalVrIk = 0, // Upper body driven by VrBodyIK, lower body by locomotion/seated anim
	Knockdown = 1,  // Full-body fall/knockdown (VrBodyIK suspended so torso + legs stay attached)
	GetUp = 2,      // Full-body get-up from floor (VrBodyIK suspended until standing)
	Dead = 3,       // Full-body death collapse (VrBodyIK suspended)
	EnteringCar = 4,// Full-body car door open / climb-in animation
	ExitingCar = 5, // Full-body car door open / climb-out animation
	Carjacking = 6  // Full-body pull driver out of car animation
};

struct NetVrHandPose {
	Vec3 localPos{};   // Root-relative meters (clamped ±2.54 m at 2 cm steps)
	Quat localRot{};   // Root-relative orientation
	float grip = 0.0f;
	float trigger = 0.0f;
	VrHandPropKind propKind = VrHandPropKind::Unarmed;
	uint8_t weaponType = 0; // GTA III eWeaponType or prop sub-id
	uint8_t propFlags = 0;  // 4-bit reload/fire/grip sub-flags
};

// Compact 11-byte calibrated 6DoF pose of the VR player's held weapon atomic (root-relative).
// Eliminates per-weapon IK orientation drift by streaming the exact first-person calibrated transform
// (including recoil spring, grip offsets, and two-handed forend lock) at 0.12 mm / <0.08 deg precision.
struct NetCalibratedWeaponPose {
	bool valid = false;
	uint8_t handIndex = 1;  // 0 = left, 1 = right
	uint8_t weaponType = 0; // GTA III eWeaponType [0..63]
	Vec3 localPos{};        // Body-root-relative meters (clamped +/-4.0 m)
	Quat localRot{};        // Body-root-relative GTA III weapon DFF CMatrix orientation

	static int16_t PackPosI16(float v)
	{
		return static_cast<int16_t>(std::lround(ClampF(v, -4.0f, 4.0f) * 8191.0f));
	}
	static float UnpackPosI16(int16_t q)
	{
		return static_cast<float>(q) / 8191.0f;
	}

	void Encode(ByteWriter &w) const
	{
		const uint8_t hdr =
			(valid ? 1u : 0u) |
			((handIndex & 1u) << 1u) |
			((weaponType & 0x3Fu) << 2u);
		w.WriteU8(hdr);
		w.WriteI16(PackPosI16(localPos.x));
		w.WriteI16(PackPosI16(localPos.y));
		w.WriteI16(PackPosI16(localPos.z));
		w.WriteU32(PackQuatSmallestThree(localRot));
	}

	bool Decode(ByteReader &r)
	{
		uint8_t hdr = 0;
		int16_t lx = 0, ly = 0, lz = 0;
		uint32_t rq = 0;
		if(!r.ReadU8(hdr) || !r.ReadI16(lx) || !r.ReadI16(ly) || !r.ReadI16(lz) || !r.ReadU32(rq))
			return false;
		valid = (hdr & 1u) != 0u;
		handIndex = static_cast<uint8_t>((hdr >> 1u) & 1u);
		weaponType = static_cast<uint8_t>((hdr >> 2u) & 0x3Fu);
		localPos = { UnpackPosI16(lx), UnpackPosI16(ly), UnpackPosI16(lz) };
		localRot = UnpackQuatSmallestThree(rq);
		return true;
	}
};

// Deterministic shotgun pellet ray direction shared by server-rewind hit validation
// and every client's remote tracer renderer so all 6 pellets match identically everywhere.
inline Vec3 ComputeShotgunPelletDir(const Vec3 &aimDirIn, uint16_t spreadSeed, uint8_t pelletIdx)
{
	const float len = std::sqrt(aimDirIn.x * aimDirIn.x + aimDirIn.y * aimDirIn.y + aimDirIn.z * aimDirIn.z);
	const Vec3 fwd = (len > 1e-5f)
		? Vec3{ aimDirIn.x / len, aimDirIn.y / len, aimDirIn.z / len }
		: Vec3{ 0.0f, 1.0f, 0.0f };
	const Vec3 refUp = (std::fabs(fwd.z) < 0.95f) ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
	// right = Cross(fwd, refUp), up = Cross(right, fwd)
	Vec3 right{
		fwd.y * refUp.z - fwd.z * refUp.y,
		fwd.z * refUp.x - fwd.x * refUp.z,
		fwd.x * refUp.y - fwd.y * refUp.x
	};
	const float rLen = std::sqrt(right.x * right.x + right.y * right.y + right.z * right.z);
	if(rLen > 1e-5f){ right.x /= rLen; right.y /= rLen; right.z /= rLen; }
	Vec3 up{
		right.y * fwd.z - right.z * fwd.y,
		right.z * fwd.x - right.x * fwd.z,
		right.x * fwd.y - right.y * fwd.x
	};

	uint32_t h = static_cast<uint32_t>(spreadSeed) * 747796405u + static_cast<uint32_t>(pelletIdx + 1u) * 2891336453u;
	h ^= h >> 16u; h *= 0x7FEB352Du; h ^= h >> 15u;
	const float u1 = static_cast<float>(h & 0xFFFFu) / 65535.0f;
	const float u2 = static_cast<float>((h >> 16u) & 0xFFFFu) / 65535.0f;
	// 6-pellet cone (~4.2 deg half-angle, pellet 0 near center for crisp close-range aim).
	const float maxSpread = (pelletIdx == 0) ? 0.015f : 0.074f;
	const float radius = maxSpread * std::sqrt(u1);
	const float theta = u2 * kTwoPi;
	const float ox = std::cos(theta) * radius;
	const float oy = std::sin(theta) * radius;
	Vec3 d{
		fwd.x + right.x * ox + up.x * oy,
		fwd.y + right.y * ox + up.y * oy,
		fwd.z + right.z * ox + up.z * oy
	};
	const float dLen = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
	if(dLen > 1e-5f){ d.x /= dLen; d.y /= dLen; d.z /= dLen; }
	return d;
}

struct NetVrRigSnapshot {
	uint8_t playerId = kInvalidPlayerId;
	uint16_t tickSeq = 0;
	Vec3 rootPos{};
	Vec3 velocity{};
	float bodyYawRad = 0.0f;
	float crouchFraction = 0.0f; // [0..1]
	uint16_t postureFlags = VR_POSTURE_GROUNDED | VR_POSTURE_ALIVE;
	Vec3 headLocalOffset{};      // Clamped to 0.45 m horizontal anti-wall-clip envelope
	Quat headRot{};
	NetVrHandPose leftHand{};
	NetVrHandPose rightHand{};
	uint16_t vehicleNetId = kInvalidEntityId;
	uint8_t vehicleSeat = 7;     // 0=driver, 1..3=passengers, 7=on-foot
	bool inVehicle = false;
	bool handbrakeEngaged = false;
	bool sirenOn = false;
	bool doorHandlePulling = false;
	bool twoHandSupportLocked = false;
	float vehicleSteerOrLean = 0.0f;  // [-1..+1]
	float vehicleThrottleBrake = 0.0f;// [-1..+1]
	uint8_t weaponAimMode = 0;
	NetPedAnimLayer bodyAnim{};       // Live GTA III primary/body anim layer (exact directional fall/enter/exit/death/jump)
	NetCalibratedWeaponPose heldWeaponPose{}; // Direct calibrated 6DoF held weapon transform (root-relative)

	// V3 foot-slide-free locomotion blend weights (WALK, RUN, RUNFAST, IDLE, STARTWALK) [0..255]
	// + normalized stride phase [0..255] + wanted/invulnerability flags byte.
	std::array<uint8_t, 5> locoWeight{ 0u, 0u, 0u, 255u, 0u };
	uint8_t locoPhase = 0u;
	uint8_t wantedAndFlags = 0u; // bits 0..2: stars (0..6), bit 3: borrowed, bit 4: invulnerable

	uint8_t WantedStars() const { return std::min<uint8_t>(static_cast<uint8_t>(wantedAndFlags & 0x07u), 6u); }
	bool WantedBorrowed() const { return (wantedAndFlags & (1u << 3u)) != 0u; }
	bool Invulnerable() const { return (wantedAndFlags & (1u << 4u)) != 0u; }
	void SetWantedAndFlags(uint8_t stars, bool borrowed, bool invulnerable)
	{
		wantedAndFlags = static_cast<uint8_t>(
			(std::min<uint8_t>(stars, 6u) & 0x07u) |
			(borrowed ? (1u << 3u) : 0u) |
			(invulnerable ? (1u << 4u) : 0u));
	}

	// Returns world-space head center (incorporating crouch and yaw-rotated clamped roomscale offset)
	// for VR-aligned lag-compensated head hitbox checks matching VrRemoteBodyIK.
	Vec3 WorldHeadCenter() const
	{
		const Vec3 clamped = ClampHeadLocalOffset(headLocalOffset);
		const float c = std::cos(bodyYawRad);
		const float s = std::sin(bodyYawRad);
		const float worldOffX = clamped.x * c - clamped.y * s;
		const float worldOffY = clamped.x * s + clamped.y * c;
		const float standingEyeZ = kStandingPelvisToEyeZ - ClampF(crouchFraction, 0.0f, 1.0f) * kCrouchEyeDropZ;
		return {
			rootPos.x + worldOffX,
			rootPos.y + worldOffY,
			rootPos.z + standingEyeZ + clamped.z
		};
	}

	void Encode(ByteWriter &w) const
	{
		const size_t start = w.Size();
		w.WriteU8(playerId);
		w.WriteU16(tickSeq);
		w.WriteF32(ClampF(rootPos.x, kWorldMinXY, kWorldMaxXY));
		w.WriteF32(ClampF(rootPos.y, kWorldMinXY, kWorldMaxXY));
		w.WriteF32(ClampF(rootPos.z, kWorldMinZ, kWorldMaxZ));
		w.WriteI8(PackFloatI8(velocity.x, kMaxSyncSpeedMps));
		w.WriteI8(PackFloatI8(velocity.y, kMaxSyncSpeedMps));
		w.WriteI8(PackFloatI8(velocity.z, kMaxSyncSpeedMps));
		float normYaw = std::fmod(bodyYawRad, kTwoPi);
		if(normYaw < 0.0f) normYaw += kTwoPi;
		const uint16_t yawQ16 = static_cast<uint16_t>(std::lround((normYaw / kTwoPi) * 65535.0f)) & 0xFFFFu;
		w.WriteU16(yawQ16);

		const uint16_t crouchQ = static_cast<uint16_t>(std::lround(ClampF(crouchFraction, 0.0f, 1.0f) * 63.0f)) & VR_POSTURE_CROUCH_MASK;
		const uint16_t packedPosture = static_cast<uint16_t>((postureFlags & ~VR_POSTURE_CROUCH_MASK) | crouchQ);
		w.WriteU16(packedPosture);

		const Vec3 safeHead = ClampHeadLocalOffset(headLocalOffset);
		w.WriteI8(PackFloatI8(safeHead.x, 1.27f));
		w.WriteI8(PackFloatI8(safeHead.y, 1.27f));
		w.WriteI8(PackFloatI8(safeHead.z, 1.27f));
		w.WriteU32(PackQuatSmallestThree(headRot));

		auto writeHand = [&](const NetVrHandPose &h) {
			w.WriteI8(PackFloatI8(h.localPos.x, 2.54f));
			w.WriteI8(PackFloatI8(h.localPos.y, 2.54f));
			w.WriteI8(PackFloatI8(h.localPos.z, 2.54f));
			w.WriteU32(PackQuatSmallestThree(h.localRot));
			w.WriteU8(PackDualNibbleCurls(h.grip, h.trigger));
			const uint16_t itemWord =
				(static_cast<uint16_t>(static_cast<uint8_t>(h.propKind) & 0x0Fu)) |
				(static_cast<uint16_t>(h.weaponType & 0xFFu) << 4u) |
				(static_cast<uint16_t>(h.propFlags & 0x0Fu) << 12u);
			w.WriteU16(itemWord);
		};
		writeHand(leftHand);
		writeHand(rightHand);

		w.WriteU16(vehicleNetId);
		uint8_t seatFlags = static_cast<uint8_t>(vehicleSeat & 0x07u);
		if(handbrakeEngaged)     seatFlags |= (1u << 3u);
		if(sirenOn)              seatFlags |= (1u << 4u);
		if(doorHandlePulling)    seatFlags |= (1u << 5u);
		if(twoHandSupportLocked) seatFlags |= (1u << 6u);
		if(inVehicle)            seatFlags |= (1u << 7u);
		w.WriteU8(seatFlags);
		w.WriteI8(PackFloatI8(vehicleSteerOrLean, 1.0f));
		w.WriteI8(PackFloatI8(vehicleThrottleBrake, 1.0f));
		w.WriteU8(weaponAimMode);
		bodyAnim.Encode(w);
		heldWeaponPose.Encode(w);
		for(uint8_t lw : locoWeight)
			w.WriteU8(lw);
		w.WriteU8(locoPhase);
		w.WriteU8(wantedAndFlags);

		(void)start;
	}

	bool Decode(ByteReader &r)
	{
		if(r.Remaining() < kVrRigSnapshotWireBytes)
			return false;

		float px = 0.0f, py = 0.0f, pz = 0.0f;
		uint16_t yawQ16 = 0, packedPosture = 0;
		int8_t vx = 0, vy = 0, vz = 0;
		int8_t hx = 0, hy = 0, hz = 0;
		uint32_t hq = 0;

		if(!r.ReadU8(playerId) || !r.ReadU16(tickSeq) ||
		   !r.ReadF32(px) || !r.ReadF32(py) || !r.ReadF32(pz) ||
		   !r.ReadI8(vx) || !r.ReadI8(vy) || !r.ReadI8(vz) ||
		   !r.ReadU16(yawQ16) || !r.ReadU16(packedPosture) ||
		   !r.ReadI8(hx) || !r.ReadI8(hy) || !r.ReadI8(hz) ||
		   !r.ReadU32(hq))
			return false;
		if(!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz))
			return false;

		rootPos = {
			ClampF(px, kWorldMinXY, kWorldMaxXY),
			ClampF(py, kWorldMinXY, kWorldMaxXY),
			ClampF(pz, kWorldMinZ, kWorldMaxZ)
		};
		velocity = {
			UnpackFloatI8(vx, kMaxSyncSpeedMps),
			UnpackFloatI8(vy, kMaxSyncSpeedMps),
			UnpackFloatI8(vz, kMaxSyncSpeedMps)
		};
		bodyYawRad = (static_cast<float>(yawQ16) / 65535.0f) * kTwoPi;
		crouchFraction = static_cast<float>(packedPosture & VR_POSTURE_CROUCH_MASK) / 63.0f;
		postureFlags = static_cast<uint16_t>(packedPosture & ~VR_POSTURE_CROUCH_MASK);
		headLocalOffset = ClampHeadLocalOffset({
			UnpackFloatI8(hx, 1.27f),
			UnpackFloatI8(hy, 1.27f),
			UnpackFloatI8(hz, 1.27f)
		});
		headRot = UnpackQuatSmallestThree(hq);

		auto readHand = [&](NetVrHandPose &h) -> bool {
			int8_t lx = 0, ly = 0, lz = 0;
			uint32_t q = 0;
			uint8_t curls = 0;
			uint16_t itemWord = 0;
			if(!r.ReadI8(lx) || !r.ReadI8(ly) || !r.ReadI8(lz) ||
			   !r.ReadU32(q) || !r.ReadU8(curls) || !r.ReadU16(itemWord))
				return false;
			h.localPos = {
				UnpackFloatI8(lx, 2.54f),
				UnpackFloatI8(ly, 2.54f),
				UnpackFloatI8(lz, 2.54f)
			};
			h.localRot = UnpackQuatSmallestThree(q);
			UnpackDualNibbleCurls(curls, h.grip, h.trigger);
			const uint8_t kindRaw = static_cast<uint8_t>(itemWord & 0x0Fu);
			h.propKind = kindRaw <= static_cast<uint8_t>(VrHandPropKind::ThrownProp)
				? static_cast<VrHandPropKind>(kindRaw)
				: VrHandPropKind::Unarmed;
			h.weaponType = static_cast<uint8_t>((itemWord >> 4u) & 0xFFu);
			h.propFlags = static_cast<uint8_t>((itemWord >> 12u) & 0x0Fu);
			return true;
		};

		if(!readHand(leftHand) || !readHand(rightHand))
			return false;

		uint8_t seatFlags = 0;
		int8_t steerQ = 0, throttleQ = 0;
		if(!r.ReadU16(vehicleNetId) || !r.ReadU8(seatFlags) ||
		   !r.ReadI8(steerQ) || !r.ReadI8(throttleQ) || !r.ReadU8(weaponAimMode) ||
		   !bodyAnim.Decode(r) || !heldWeaponPose.Decode(r) ||
		   !r.ReadU8(locoWeight[0]) || !r.ReadU8(locoWeight[1]) || !r.ReadU8(locoWeight[2]) ||
		   !r.ReadU8(locoWeight[3]) || !r.ReadU8(locoWeight[4]) ||
		   !r.ReadU8(locoPhase) || !r.ReadU8(wantedAndFlags))
			return false;

		vehicleSeat = static_cast<uint8_t>(seatFlags & 0x07u);
		handbrakeEngaged = (seatFlags & (1u << 3u)) != 0;
		sirenOn = (seatFlags & (1u << 4u)) != 0;
		doorHandlePulling = (seatFlags & (1u << 5u)) != 0;
		twoHandSupportLocked = (seatFlags & (1u << 6u)) != 0;
		inVehicle = (seatFlags & (1u << 7u)) != 0;
		vehicleSteerOrLean = UnpackFloatI8(steerQ, 1.0f);
		vehicleThrottleBrake = UnpackFloatI8(throttleQ, 1.0f);
		return true;
	}
};

enum VehicleDamageBits : uint8_t {
	VEH_DMG_BONNET       = 1u << 0u,
	VEH_DMG_BOOT         = 1u << 1u,
	VEH_DMG_DOOR_FL      = 1u << 2u,
	VEH_DMG_DOOR_FR      = 1u << 3u,
	VEH_DMG_BUMP_FRONT   = 1u << 4u,
	VEH_DMG_BUMP_REAR    = 1u << 5u,
	VEH_DMG_WINDSCREEN   = 1u << 6u,
	VEH_DMG_ENGINE_SMOKE = 1u << 7u
};

struct NetVehicleSnapshot {
	uint16_t entityId = kInvalidEntityId;
	uint16_t leaseEpoch = 0;
	uint16_t modelId = 0;
	uint16_t tickSeq = 0;
	Vec3 position{};
	Quat orientation{};
	Vec3 linearVel{};
	Vec3 angularVel{}; // rad/s clamped ±12.7
	uint16_t health = 1000;
	float steerAngle = 0.0f;    // [-1..+1]
	float throttleBrake = 0.0f; // [-1..+1]
	uint16_t flags = 0;         // bits 0..11: AI driverModelId (0=none), 12: siren, 13: driverDead, 14: lights, 15: engine
	uint8_t damageMask = 0;

	static constexpr uint16_t kDriverModelMask = 0x03FFu;
	static constexpr uint16_t kFlagHornOn = 1u << 10u;
	static constexpr uint16_t kFlagBraking = 1u << 11u;
	static constexpr uint16_t kFlagSirenOn = 1u << 12u;
	static constexpr uint16_t kFlagDriverDead = 1u << 13u;
	static constexpr uint16_t kFlagLightsOn = 1u << 14u;
	static constexpr uint16_t kFlagEngineOn = 1u << 15u;

	static constexpr uint16_t PackFlags(uint16_t driverModelId,
	                                    bool sirenOn,
	                                    bool driverDead = false,
	                                    bool lightsOn = false,
	                                    bool engineOn = false,
	                                    bool hornOn = false,
	                                    bool braking = false)
	{
		return static_cast<uint16_t>(
			(driverModelId & kDriverModelMask) |
			(hornOn ? kFlagHornOn : 0u) |
			(braking ? kFlagBraking : 0u) |
			(sirenOn ? kFlagSirenOn : 0u) |
			(driverDead ? kFlagDriverDead : 0u) |
			(lightsOn ? kFlagLightsOn : 0u) |
			(engineOn ? kFlagEngineOn : 0u));
	}

	uint16_t DriverModelId() const { return static_cast<uint16_t>(flags & kDriverModelMask); }
	bool HornOn() const { return (flags & kFlagHornOn) != 0u; }
	bool Braking() const { return (flags & kFlagBraking) != 0u; }
	bool SirenOn() const { return (flags & kFlagSirenOn) != 0u; }
	bool DriverDead() const { return (flags & kFlagDriverDead) != 0u; }
	bool LightsOn() const { return (flags & kFlagLightsOn) != 0u; }
	bool EngineOn() const { return (flags & kFlagEngineOn) != 0u; }

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(entityId);
		w.WriteU16(leaseEpoch);
		w.WriteU16(modelId);
		w.WriteU16(tickSeq);
		w.WriteF32(ClampF(position.x, kWorldMinXY, kWorldMaxXY));
		w.WriteF32(ClampF(position.y, kWorldMinXY, kWorldMaxXY));
		w.WriteF32(ClampF(position.z, kWorldMinZ, kWorldMaxZ));
		w.WriteU32(PackQuatSmallestThree(orientation));
		w.WriteI16(static_cast<int16_t>(std::lround(ClampF(linearVel.x, -100.0f, 100.0f) * 256.0f)));
		w.WriteI16(static_cast<int16_t>(std::lround(ClampF(linearVel.y, -100.0f, 100.0f) * 256.0f)));
		w.WriteI16(static_cast<int16_t>(std::lround(ClampF(linearVel.z, -100.0f, 100.0f) * 256.0f)));
		w.WriteI8(PackFloatI8(angularVel.x, 12.7f));
		w.WriteI8(PackFloatI8(angularVel.y, 12.7f));
		w.WriteI8(PackFloatI8(angularVel.z, 12.7f));
		w.WriteU16(health);
		w.WriteI8(PackFloatI8(steerAngle, 1.0f));
		w.WriteI8(PackFloatI8(throttleBrake, 1.0f));
		w.WriteU16(flags);
		w.WriteU8(damageMask);
	}

	bool Decode(ByteReader &r)
	{
		if(r.Remaining() < kVehicleSnapshotWireBytes)
			return false;
		float px = 0.0f, py = 0.0f, pz = 0.0f;
		uint32_t q = 0;
		int16_t lvx = 0, lvy = 0, lvz = 0;
		int8_t avx = 0, avy = 0, avz = 0, st = 0, th = 0;
		if(!r.ReadU16(entityId) || !r.ReadU16(leaseEpoch) ||
		   !r.ReadU16(modelId) || !r.ReadU16(tickSeq) ||
		   !r.ReadF32(px) || !r.ReadF32(py) || !r.ReadF32(pz) ||
		   !r.ReadU32(q) ||
		   !r.ReadI16(lvx) || !r.ReadI16(lvy) || !r.ReadI16(lvz) ||
		   !r.ReadI8(avx) || !r.ReadI8(avy) || !r.ReadI8(avz) ||
		   !r.ReadU16(health) || !r.ReadI8(st) || !r.ReadI8(th) ||
		   !r.ReadU16(flags) || !r.ReadU8(damageMask))
			return false;
		if(!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz))
			return false;
		position = {
			ClampF(px, kWorldMinXY, kWorldMaxXY),
			ClampF(py, kWorldMinXY, kWorldMaxXY),
			ClampF(pz, kWorldMinZ, kWorldMaxZ)
		};
		orientation = UnpackQuatSmallestThree(q);
		linearVel = { lvx / 256.0f, lvy / 256.0f, lvz / 256.0f };
		angularVel = {
			UnpackFloatI8(avx, 12.7f),
			UnpackFloatI8(avy, 12.7f),
			UnpackFloatI8(avz, 12.7f)
		};
		steerAngle = UnpackFloatI8(st, 1.0f);
		throttleBrake = UnpackFloatI8(th, 1.0f);
		return true;
	}
};

enum class NetPedAnimState : uint8_t {
	Idle = 0,
	Walk = 1,
	Run = 2,
	SprintFlee = 3,
	DuckCower = 4,
	HitStagger = 5,
	Knockdown = 6,
	GetUp = 7,
	MeleeAttack = 8,
	GunAimFire = 9,
	Dead = 10,
	IdleChat = 11,
	EnteringCar = 12,
	ExitingCar = 13,
	Carjacking = 14
};

enum class EntityInteractionKind : uint8_t {
	MeleeHit = 0,
	BulletHit = 1,
	GunshotPanic = 2,
	VehicleBump = 3,
	VehicleHijack = 4,
	VehicleRam = 5
};

inline void ComputeBridgeStateAndLiftFromPhase(uint16_t bridgePhaseMs, uint8_t &outState, uint8_t &outLiftQ)
{
	float liftRatio = 0.0f;
	if(bridgePhaseMs < 10000u){
		outState = 2u; // STATE_LIFT_PART_MOVING_DOWN
		liftRatio = 1.0f - static_cast<float>(bridgePhaseMs) / 10000.0f;
	}else if(bridgePhaseMs < 40000u){
		outState = 3u; // STATE_LIFT_PART_IS_DOWN
		liftRatio = 0.0f;
	}else if(bridgePhaseMs < 50000u){
		outState = 4u; // STATE_LIFT_PART_ABOUT_TO_MOVE_UP
		liftRatio = 0.0f;
	}else if(bridgePhaseMs < 60000u){
		outState = 5u; // STATE_LIFT_PART_MOVING_UP
		liftRatio = static_cast<float>(bridgePhaseMs - 50000u) / 10000.0f;
	}else{
		outState = 1u; // STATE_LIFT_PART_IS_UP
		liftRatio = 1.0f;
	}
	outLiftQ = static_cast<uint8_t>(std::lround(ClampF(liftRatio, 0.0f, 1.0f) * 255.0f));
}

struct NetWorldEnvironmentSnapshot {
	uint8_t gameHour = 12;
	uint8_t gameMinute = 0;
	uint16_t msPerGameMinute = 1000;
	int8_t oldWeather = 0;    // 0=Sunny, 1=Cloudy, 2=Rainy, 3=Foggy
	int8_t newWeather = 0;
	int8_t forcedWeather = -1; // -1 = none, 0..3 = forced
	uint8_t weatherInterpQ = 0; // [0..255] -> [0.0..1.0]
	uint16_t trafficLightPhaseMs = 0; // CTimer::GetTimeInMilliseconds() % 16384
	uint32_t serverTimeMs = 0;
	uint8_t bridgeState = 0xFFu; // 0..5 = CBridge::State (0xFF = unspecified)
	uint8_t bridgeLiftQ = 0u;    // [0..255] -> [0.0..1.0] Shoreside lift deck progress
	std::array<uint16_t, 4> trainTrackPosQ{ 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu }; // legacy/telemetry lead CTrain wagons (0.25m units)
	uint32_t worldCyclePhaseMs = 0xFFFFFFFFu; // CTimer & 0x3FFFF (262,144 ms: locks traffic lights 0x4000, bridge 0x10000, El-Train 0x20000 & Subway 0x40000)
	uint16_t bridgePhaseMs = 0xFFFFu;         // uint16 elapsed ms in CBridge::Update() cycle (0xFFFF = locked/unspecified)

	float WeatherInterp() const { return static_cast<float>(weatherInterpQ) / 255.0f; }
	void SetWeatherInterp(float v)
	{
		weatherInterpQ = static_cast<uint8_t>(std::lround(ClampF(v, 0.0f, 1.0f) * 255.0f));
	}

	float BridgeLiftRatio() const { return static_cast<float>(bridgeLiftQ) / 255.0f; }
	void SetBridgeLiftRatio(float v)
	{
		bridgeLiftQ = static_cast<uint8_t>(std::lround(ClampF(v, 0.0f, 1.0f) * 255.0f));
	}

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(gameHour % 24u);
		w.WriteU8(gameMinute % 60u);
		w.WriteU16(msPerGameMinute);
		w.WriteI8(oldWeather);
		w.WriteI8(newWeather);
		w.WriteI8(forcedWeather);
		w.WriteU8(weatherInterpQ);
		w.WriteU16(static_cast<uint16_t>(trafficLightPhaseMs & 16383u));
		w.WriteU32(serverTimeMs);
		w.WriteU8(bridgeState <= 5u ? bridgeState : 0xFFu);
		w.WriteU8(bridgeLiftQ);
		for(uint16_t q : trainTrackPosQ)
			w.WriteU16(q);
		w.WriteU32(worldCyclePhaseMs);
		w.WriteU16(bridgePhaseMs);
	}

	bool Decode(ByteReader &r)
	{
		if(!r.ReadU8(gameHour) || !r.ReadU8(gameMinute) || !r.ReadU16(msPerGameMinute) ||
		   !r.ReadI8(oldWeather) || !r.ReadI8(newWeather) || !r.ReadI8(forcedWeather) ||
		   !r.ReadU8(weatherInterpQ) || !r.ReadU16(trafficLightPhaseMs) || !r.ReadU32(serverTimeMs))
			return false;
		bridgeState = 0xFFu;
		bridgeLiftQ = 0u;
		trainTrackPosQ = { 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu };
		worldCyclePhaseMs = 0xFFFFFFFFu;
		bridgePhaseMs = 0xFFFFu;
		if(r.Remaining() >= 1){
			uint8_t bs = 0xFFu;
			if(r.ReadU8(bs) && bs <= 5u)
				bridgeState = bs;
		}
		if(r.Remaining() >= 9){
			(void)r.ReadU8(bridgeLiftQ);
			for(uint16_t &q : trainTrackPosQ)
				(void)r.ReadU16(q);
		}
		if(r.Remaining() >= 6){
			(void)r.ReadU32(worldCyclePhaseMs);
			(void)r.ReadU16(bridgePhaseMs);
		}
		gameHour %= 24u;
		gameMinute %= 60u;
		oldWeather = static_cast<int8_t>(std::clamp<int>(oldWeather, 0, 3));
		newWeather = static_cast<int8_t>(std::clamp<int>(newWeather, 0, 3));
		if(forcedWeather < -1 || forcedWeather > 3) forcedWeather = -1;
		trafficLightPhaseMs &= 16383u;
		if(worldCyclePhaseMs != 0xFFFFFFFFu)
			worldCyclePhaseMs &= 0x3FFFFu;
		return true;
	}
};

enum class WorldEffectKind : uint8_t {
	Explosion = 0,       // subType = eExplosionType
	Fire = 1,            // subType = flame strength * 10
	ProjectileLaunch = 2,// subType = eWeaponType (Grenade, Molotov, RocketLauncher)
	PropBreak = 3,       // modelId = destructible street prop model index
	PedSpeech = 4,       // subType = DMAudio SOUND_PED_* ID, modelId = entityId (ped or car)
	WaterCannon = 5,     // modelId = firetruck entityId, position = turret pos, direction = spray dir
	HeliTracer = 6       // position = heli muzzle, direction = aim dir, magnitude = range
};

struct WorldEffectNotification {
	uint8_t instigatorPlayerId = kInvalidPlayerId;
	WorldEffectKind kind = WorldEffectKind::Explosion;
	uint8_t subType = 0;
	uint16_t modelId = 0;
	Vec3 position{};
	Vec3 direction{ 0.0f, 1.0f, 0.0f };
	float magnitude = 1.0f;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(instigatorPlayerId);
		w.WriteU8(static_cast<uint8_t>(kind));
		w.WriteU8(subType);
		w.WriteU16(modelId);
		w.WriteF32(position.x);
		w.WriteF32(position.y);
		w.WriteF32(position.z);
		w.WriteF32(direction.x);
		w.WriteF32(direction.y);
		w.WriteF32(direction.z);
		w.WriteF32(magnitude);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t kindRaw = 0;
		if(!r.ReadU8(instigatorPlayerId) || !r.ReadU8(kindRaw) || !r.ReadU8(subType) ||
		   !r.ReadU16(modelId) ||
		   !r.ReadF32(position.x) || !r.ReadF32(position.y) || !r.ReadF32(position.z) ||
		   !r.ReadF32(direction.x) || !r.ReadF32(direction.y) || !r.ReadF32(direction.z) ||
		   !r.ReadF32(magnitude))
			return false;
		if(kindRaw > static_cast<uint8_t>(WorldEffectKind::HeliTracer))
			return false;
		if(!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
		   !std::isfinite(direction.x) || !std::isfinite(direction.y) || !std::isfinite(direction.z) ||
		   !std::isfinite(magnitude))
			return false;
		kind = static_cast<WorldEffectKind>(kindRaw);
		position.x = ClampF(position.x, -3000.0f, 3000.0f);
		position.y = ClampF(position.y, -3000.0f, 3000.0f);
		position.z = ClampF(position.z, -200.0f, 800.0f);
		magnitude = ClampF(magnitude, 0.0f, 100.0f);
		return true;
	}
};

struct NetAmbientPedSnapshot {
	uint16_t entityId = kInvalidEntityId;
	uint16_t leaseEpoch = 0;
	uint16_t modelId = 0;
	Vec3 position{};
	Vec3 velocity{};
	float headingRad = 0.0f;
	uint8_t animState = 0;
	uint8_t health = 100;
	uint16_t weaponAndFlags = 0;
	uint8_t animGroup = 0;      // GTA III AssocGroupId [0..18] (man, woman, gang1, fat, old, panicchunky, etc.)
	uint8_t animLayerCount = 0; // [0..kMaxPedAnimLayers] live CAnimBlendAssociation layers
	std::array<NetPedAnimLayer, kMaxPedAnimLayers> animLayers{};

	size_t WireBytes() const
	{
		return kAmbientPedSnapshotMinWireBytes +
			std::min<size_t>(animLayerCount, kMaxPedAnimLayers) * kPedAnimLayerWireBytes;
	}

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(entityId);
		w.WriteU16(leaseEpoch);
		w.WriteU16(modelId);
		w.WriteF32(ClampF(position.x, kWorldMinXY, kWorldMaxXY));
		w.WriteF32(ClampF(position.y, kWorldMinXY, kWorldMaxXY));
		w.WriteF32(ClampF(position.z, kWorldMinZ, kWorldMaxZ));
		w.WriteI8(PackFloatI8(velocity.x, 20.0f));
		w.WriteI8(PackFloatI8(velocity.y, 20.0f));
		w.WriteI8(PackFloatI8(velocity.z, 20.0f));
		float normAng = std::fmod(headingRad, kTwoPi);
		if(normAng < 0.0f) normAng += kTwoPi;
		const uint16_t hq = static_cast<uint16_t>(std::lround((normAng / kTwoPi) * 65535.0f)) & 0xFFFFu;
		w.WriteU16(hq);
		w.WriteU8(animState);
		w.WriteU8(health);
		w.WriteU16(weaponAndFlags);
		w.WriteU8(std::min<uint8_t>(animGroup, kMaxSafeAnimGroup));
		const uint8_t count = static_cast<uint8_t>(std::min<size_t>(animLayerCount, kMaxPedAnimLayers));
		w.WriteU8(count);
		for(uint8_t i = 0; i < count; ++i)
			animLayers[i].Encode(w);
	}

	bool Decode(ByteReader &r)
	{
		if(r.Remaining() < kAmbientPedSnapshotMinWireBytes)
			return false;
		float px = 0.0f, py = 0.0f, pz = 0.0f;
		int8_t vx = 0, vy = 0, vz = 0;
		uint16_t hq = 0;
		uint8_t rawGroup = 0, rawCount = 0;
		if(!r.ReadU16(entityId) || !r.ReadU16(leaseEpoch) || !r.ReadU16(modelId) ||
		   !r.ReadF32(px) || !r.ReadF32(py) || !r.ReadF32(pz) ||
		   !r.ReadI8(vx) || !r.ReadI8(vy) || !r.ReadI8(vz) ||
		   !r.ReadU16(hq) || !r.ReadU8(animState) || !r.ReadU8(health) ||
		   !r.ReadU16(weaponAndFlags) || !r.ReadU8(rawGroup) || !r.ReadU8(rawCount))
			return false;
		if(rawCount > kMaxPedAnimLayers || r.Remaining() < static_cast<size_t>(rawCount) * kPedAnimLayerWireBytes)
			return false;
		if(!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz))
			return false;
		animGroup = std::min<uint8_t>(rawGroup, kMaxSafeAnimGroup);
		animLayerCount = rawCount;
		animLayers = {};
		for(uint8_t i = 0; i < animLayerCount; ++i){
			if(!animLayers[i].Decode(r))
				return false;
		}
		position = {
			ClampF(px, kWorldMinXY, kWorldMaxXY),
			ClampF(py, kWorldMinXY, kWorldMaxXY),
			ClampF(pz, kWorldMinZ, kWorldMaxZ)
		};
		velocity = {
			UnpackFloatI8(vx, 20.0f),
			UnpackFloatI8(vy, 20.0f),
			UnpackFloatI8(vz, 20.0f)
		};
		headingRad = (static_cast<float>(hq) / 65535.0f) * kTwoPi;
		return true;
	}
};

// 8-slot snapshot ring buffer for smooth remote 6DoF VR avatar presentation:
// supports target interpolation delay (60-80 ms), cubic Hermite root smoothing,
// Slerp for head + dual hands, and bounded dead-reckoning (<= 100 ms) on dropped packets.
class VrRigSnapshotBuffer {
public:
	static constexpr size_t kCapacity = 8;
	static constexpr uint32_t kDefaultInterpDelayMs = 70;
	static constexpr uint32_t kMaxExtrapolationMs = 100;

	struct Entry {
		uint32_t serverTimeMs = 0;
		NetVrRigSnapshot snap{};
		bool valid = false;
	};

	void Clear()
	{
		count_ = 0;
		for(auto &e : entries_) e.valid = false;
	}

	void Push(uint32_t serverTimeMs, const NetVrRigSnapshot &snap)
	{
		// On a large teleport/respawn jump (e.g. busted -> police station or wasted -> hospital),
		// flush pre-teleport samples so the avatar snaps cleanly instead of streaking across the map.
		if(count_ > 0 && serverTimeMs >= entries_[count_ - 1].serverTimeMs){
			const Vec3 &prev = entries_[count_ - 1].snap.rootPos;
			const float dx = snap.rootPos.x - prev.x;
			const float dy = snap.rootPos.y - prev.y;
			const float dz = snap.rootPos.z - prev.z;
			if(dx * dx + dy * dy + dz * dz > 25.0f * 25.0f){
				Clear();
				entries_[0] = { serverTimeMs, snap, true };
				count_ = 1;
				return;
			}
		}
		// Insert sorted by serverTimeMs; drop duplicates older than existing oldest when full.
		for(size_t i = 0; i < count_; ++i){
			if(entries_[i].serverTimeMs == serverTimeMs){
				entries_[i].snap = snap;
				return;
			}
		}
		if(count_ < kCapacity){
			entries_[count_++] = { serverTimeMs, snap, true };
		}else{
			if(serverTimeMs <= entries_[0].serverTimeMs)
				return;
			for(size_t i = 1; i < kCapacity; ++i)
				entries_[i - 1] = entries_[i];
			entries_[kCapacity - 1] = { serverTimeMs, snap, true };
		}
		std::sort(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(count_),
			[](const Entry &a, const Entry &b) { return a.serverTimeMs < b.serverTimeMs; });
	}

	size_t Count() const { return count_; }

	bool Latest(NetVrRigSnapshot &out) const
	{
		if(count_ == 0)
			return false;
		out = entries_[count_ - 1].snap;
		return true;
	}

	bool Sample(uint32_t renderServerTimeMs, NetVrRigSnapshot &out,
	            uint32_t interpDelayMs = kDefaultInterpDelayMs) const
	{
		if(count_ == 0)
			return false;
		const uint32_t targetTime = renderServerTimeMs > interpDelayMs
			? (renderServerTimeMs - interpDelayMs)
			: 0u;

		if(count_ == 1 || targetTime <= entries_[0].serverTimeMs){
			out = entries_[0].snap;
			return true;
		}

		// Extrapolate bounded <= 100 ms past newest sample on packet loss.
		const Entry &newest = entries_[count_ - 1];
		if(targetTime >= newest.serverTimeMs){
			out = newest.snap;
			const uint32_t aheadMs = std::min(targetTime - newest.serverTimeMs, kMaxExtrapolationMs);
			const float dt = static_cast<float>(aheadMs) * 0.001f;
			out.rootPos.x += out.velocity.x * dt;
			out.rootPos.y += out.velocity.y * dt;
			out.rootPos.z += out.velocity.z * dt;
			return true;
		}

		// Find bracketing pair [a, b].
		size_t idx = 0;
		for(size_t i = 0; i + 1 < count_; ++i){
			if(entries_[i].serverTimeMs <= targetTime && targetTime <= entries_[i + 1].serverTimeMs){
				idx = i;
				break;
			}
		}

		const Entry &a = entries_[idx];
		const Entry &b = entries_[idx + 1];
		const uint32_t spanMs = std::max<uint32_t>(1u, b.serverTimeMs - a.serverTimeMs);
		const float t = ClampF(static_cast<float>(targetTime - a.serverTimeMs) / static_cast<float>(spanMs), 0.0f, 1.0f);
		const float dtSec = static_cast<float>(spanMs) * 0.001f;

		const float dx = b.snap.rootPos.x - a.snap.rootPos.x;
		const float dy = b.snap.rootPos.y - a.snap.rootPos.y;
		const float dz = b.snap.rootPos.z - a.snap.rootPos.z;
		if(dx * dx + dy * dy + dz * dz > 20.0f * 20.0f){
			out = (t >= 0.5f) ? b.snap : a.snap;
			return true;
		}

		out = (t >= 0.5f) ? b.snap : a.snap;
		out.rootPos = (spanMs <= 450u)
			? HermiteVec3(a.snap.rootPos, a.snap.velocity, b.snap.rootPos, b.snap.velocity, dtSec, t)
			: LerpVec3(a.snap.rootPos, b.snap.rootPos, t);
		out.velocity = LerpVec3(a.snap.velocity, b.snap.velocity, t);
		out.bodyYawRad = LerpAngle(a.snap.bodyYawRad, b.snap.bodyYawRad, t);
		out.crouchFraction = a.snap.crouchFraction + (b.snap.crouchFraction - a.snap.crouchFraction) * t;
		out.headLocalOffset = ClampHeadLocalOffset(LerpVec3(a.snap.headLocalOffset, b.snap.headLocalOffset, t));
		out.headRot = SlerpQuat(a.snap.headRot, b.snap.headRot, t);
		out.leftHand = InterpHand(a.snap.leftHand, b.snap.leftHand, t);
		out.rightHand = InterpHand(a.snap.rightHand, b.snap.rightHand, t);
		out.vehicleSteerOrLean = a.snap.vehicleSteerOrLean + (b.snap.vehicleSteerOrLean - a.snap.vehicleSteerOrLean) * t;
		out.vehicleThrottleBrake = a.snap.vehicleThrottleBrake + (b.snap.vehicleThrottleBrake - a.snap.vehicleThrottleBrake) * t;
		out.bodyAnim = InterpolateSingleAnimLayer(a.snap.bodyAnim, b.snap.bodyAnim, t);
		for(size_t li = 0; li < 5u; ++li){
			const float w = static_cast<float>(a.snap.locoWeight[li]) +
			                (static_cast<float>(b.snap.locoWeight[li]) - static_cast<float>(a.snap.locoWeight[li])) * t;
			out.locoWeight[li] = static_cast<uint8_t>(std::clamp<long>(std::lround(w), 0l, 255l));
		}
		{
			float pDiff = static_cast<float>(b.snap.locoPhase) - static_cast<float>(a.snap.locoPhase);
			if(pDiff < -128.0f) pDiff += 256.0f;
			else if(pDiff > 128.0f) pDiff -= 256.0f;
			float ph = std::fmod(static_cast<float>(a.snap.locoPhase) + pDiff * t, 256.0f);
			if(ph < 0.0f) ph += 256.0f;
			out.locoPhase = static_cast<uint8_t>(std::clamp<long>(std::lround(ph), 0l, 255l));
		}
		out.wantedAndFlags = b.snap.wantedAndFlags;
		if(a.snap.heldWeaponPose.valid && b.snap.heldWeaponPose.valid &&
		   a.snap.heldWeaponPose.weaponType == b.snap.heldWeaponPose.weaponType &&
		   a.snap.heldWeaponPose.handIndex == b.snap.heldWeaponPose.handIndex){
			out.heldWeaponPose = b.snap.heldWeaponPose;
			out.heldWeaponPose.localPos = LerpVec3(a.snap.heldWeaponPose.localPos, b.snap.heldWeaponPose.localPos, t);
			out.heldWeaponPose.localRot = SlerpQuat(a.snap.heldWeaponPose.localRot, b.snap.heldWeaponPose.localRot, t);
		}else{
			out.heldWeaponPose = (t >= 0.5f) ? b.snap.heldWeaponPose : a.snap.heldWeaponPose;
		}
		return true;
	}

private:
	static Vec3 HermiteVec3(const Vec3 &p0, const Vec3 &v0, const Vec3 &p1, const Vec3 &v1, float dt, float t)
	{
		const float t2 = t * t;
		const float t3 = t2 * t;
		const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
		const float h10 = t3 - 2.0f * t2 + t;
		const float h01 = -2.0f * t3 + 3.0f * t2;
		const float h11 = t3 - t2;
		return {
			h00 * p0.x + h10 * (v0.x * dt) + h01 * p1.x + h11 * (v1.x * dt),
			h00 * p0.y + h10 * (v0.y * dt) + h01 * p1.y + h11 * (v1.y * dt),
			h00 * p0.z + h10 * (v0.z * dt) + h01 * p1.z + h11 * (v1.z * dt)
		};
	}

	static float LerpAngle(float a, float b, float t)
	{
		float diff = std::fmod(b - a + kPi, kTwoPi);
		if(diff < 0.0f) diff += kTwoPi;
		diff -= kPi;
		return a + diff * t;
	}

	static NetVrHandPose InterpHand(const NetVrHandPose &a, const NetVrHandPose &b, float t)
	{
		NetVrHandPose out = (t >= 0.5f) ? b : a;
		out.localPos = LerpVec3(a.localPos, b.localPos, t);
		out.localRot = SlerpQuat(a.localRot, b.localRot, t);
		out.grip = a.grip + (b.grip - a.grip) * t;
		out.trigger = a.trigger + (b.trigger - a.trigger) * t;
		return out;
	}

	std::array<Entry, kCapacity> entries_{};
	size_t count_ = 0;
};

// 8-slot snapshot ring buffer for smooth 90-120 Hz remote vehicle presentation from 10-30 Hz server ticks:
// cubic Hermite position, Slerp orientation, linear wheel steer/throttle, and damped dead-reckoning on loss.
class VehicleSnapshotBuffer {
public:
	static constexpr size_t kCapacity = 12;
	static constexpr uint32_t kDefaultInterpDelayMs = 95;
	static constexpr uint32_t kMaxExtrapolationMs = 140;

	struct Entry {
		uint32_t serverTimeMs = 0;
		NetVehicleSnapshot snap{};
		bool valid = false;
	};

	void Clear()
	{
		count_ = 0;
		for(auto &e : entries_) e.valid = false;
	}

	void Push(uint32_t serverTimeMs, const NetVehicleSnapshot &snap)
	{
		for(size_t i = 0; i < count_; ++i){
			if(entries_[i].serverTimeMs == serverTimeMs){
				entries_[i].snap = snap;
				return;
			}
		}
		if(count_ < kCapacity){
			entries_[count_++] = { serverTimeMs, snap, true };
		}else{
			if(serverTimeMs <= entries_[0].serverTimeMs)
				return;
			for(size_t i = 1; i < kCapacity; ++i)
				entries_[i - 1] = entries_[i];
			entries_[kCapacity - 1] = { serverTimeMs, snap, true };
		}
		std::sort(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(count_),
			[](const Entry &a, const Entry &b) { return a.serverTimeMs < b.serverTimeMs; });
	}

	size_t Count() const { return count_; }

	bool Latest(NetVehicleSnapshot &out) const
	{
		if(count_ == 0)
			return false;
		out = entries_[count_ - 1].snap;
		return true;
	}

	bool Sample(uint32_t renderServerTimeMs, NetVehicleSnapshot &out,
	            uint32_t interpDelayMs = kDefaultInterpDelayMs) const
	{
		if(count_ == 0)
			return false;
		const uint32_t targetTime = renderServerTimeMs > interpDelayMs
			? (renderServerTimeMs - interpDelayMs)
			: 0u;

		if(count_ == 1 || targetTime <= entries_[0].serverTimeMs){
			out = entries_[0].snap;
			return true;
		}

		const Entry &newest = entries_[count_ - 1];
		if(targetTime >= newest.serverTimeMs){
			out = newest.snap;
			const uint32_t aheadMs = std::min(targetTime - newest.serverTimeMs, kMaxExtrapolationMs);
			if(aheadMs > 0u){
				const float dt = static_cast<float>(aheadMs) * 0.001f;
				const float maxDt = static_cast<float>(kMaxExtrapolationMs) * 0.001f;
				const float u = ClampF(dt / maxDt, 0.0f, 1.0f);
				// C1-continuous linear deceleration to zero at maxDt so cars coast smoothly on packet loss.
				const float effDt = dt * (1.0f - 0.5f * u);
				const float velScale = 1.0f - u;
				out.position.x += out.linearVel.x * effDt;
				out.position.y += out.linearVel.y * effDt;
				out.position.z += out.linearVel.z * effDt;
				out.linearVel.x *= velScale;
				out.linearVel.y *= velScale;
				out.linearVel.z *= velScale;
				out.orientation = IntegrateAngularVel(out.orientation, out.angularVel, effDt);
				out.angularVel.x *= velScale;
				out.angularVel.y *= velScale;
				out.angularVel.z *= velScale;
			}
			return true;
		}

		size_t idx = 0;
		for(size_t i = 0; i + 1 < count_; ++i){
			if(entries_[i].serverTimeMs <= targetTime && targetTime <= entries_[i + 1].serverTimeMs){
				idx = i;
				break;
			}
		}

		const Entry &a = entries_[idx];
		const Entry &b = entries_[idx + 1];
		const uint32_t spanMs = std::max<uint32_t>(1u, b.serverTimeMs - a.serverTimeMs);
		const float t = ClampF(static_cast<float>(targetTime - a.serverTimeMs) / static_cast<float>(spanMs), 0.0f, 1.0f);
		const float dtSec = static_cast<float>(spanMs) * 0.001f;

		const float dx = b.snap.position.x - a.snap.position.x;
		const float dy = b.snap.position.y - a.snap.position.y;
		const float dz = b.snap.position.z - a.snap.position.z;
		const float distSq = dx * dx + dy * dy + dz * dz;
		if(distSq > 25.0f * 25.0f){
			out = (t >= 0.5f) ? b.snap : a.snap;
			return true;
		}

		out = (t >= 0.5f) ? b.snap : a.snap;
		const float v0Sq = a.snap.linearVel.x * a.snap.linearVel.x +
		                   a.snap.linearVel.y * a.snap.linearVel.y +
		                   a.snap.linearVel.z * a.snap.linearVel.z;
		const float v1Sq = b.snap.linearVel.x * b.snap.linearVel.x +
		                   b.snap.linearVel.y * b.snap.linearVel.y +
		                   b.snap.linearVel.z * b.snap.linearVel.z;
		const bool useHermite = (spanMs <= 450u) && (v0Sq > 0.0025f || v1Sq > 0.0025f || distSq <= 0.0025f);
		out.position = useHermite
			? HermiteVec3(a.snap.position, a.snap.linearVel, b.snap.position, b.snap.linearVel, dtSec, t)
			: LerpVec3(a.snap.position, b.snap.position, t);
		out.orientation = SlerpQuat(a.snap.orientation, b.snap.orientation, t);
		out.linearVel = LerpVec3(a.snap.linearVel, b.snap.linearVel, t);
		out.angularVel = LerpVec3(a.snap.angularVel, b.snap.angularVel, t);
		out.steerAngle = a.snap.steerAngle + (b.snap.steerAngle - a.snap.steerAngle) * t;
		out.throttleBrake = a.snap.throttleBrake + (b.snap.throttleBrake - a.snap.throttleBrake) * t;
		return true;
	}

private:
	static Vec3 HermiteVec3(const Vec3 &p0, const Vec3 &v0, const Vec3 &p1, const Vec3 &v1, float dt, float t)
	{
		const float t2 = t * t;
		const float t3 = t2 * t;
		const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
		const float h10 = t3 - 2.0f * t2 + t;
		const float h01 = -2.0f * t3 + 3.0f * t2;
		const float h11 = t3 - t2;
		return {
			h00 * p0.x + h10 * (v0.x * dt) + h01 * p1.x + h11 * (v1.x * dt),
			h00 * p0.y + h10 * (v0.y * dt) + h01 * p1.y + h11 * (v1.y * dt),
			h00 * p0.z + h10 * (v0.z * dt) + h01 * p1.z + h11 * (v1.z * dt)
		};
	}

	static Quat IntegrateAngularVel(const Quat &qIn, const Vec3 &w, float dt)
	{
		const float speedSq = w.x * w.x + w.y * w.y + w.z * w.z;
		if(speedSq < 1e-6f || dt <= 0.0f)
			return NormalizeQuat(qIn);
		const Quat q = NormalizeQuat(qIn);
		const float halfDt = 0.5f * dt;
		// dq/dt = 0.5 * (wx, wy, wz, 0) * q
		const Quat dq{
			(w.x * q.w + w.y * q.z - w.z * q.y) * halfDt,
			(w.y * q.w + w.z * q.x - w.x * q.z) * halfDt,
			(w.z * q.w + w.x * q.y - w.y * q.x) * halfDt,
			(-w.x * q.x - w.y * q.y - w.z * q.z) * halfDt
		};
		return NormalizeQuat({ q.x + dq.x, q.y + dq.y, q.z + dq.z, q.w + dq.w });
	}

	std::array<Entry, kCapacity> entries_{};
	size_t count_ = 0;
};

// 8-slot snapshot ring buffer for smooth remote pedestrian & police presentation from 8-12 Hz updates:
// cubic Hermite position, shortest-arc heading lerp, linear velocity, and damped dead-reckoning on loss.
class AmbientPedSnapshotBuffer {
public:
	static constexpr size_t kCapacity = 12;
	static constexpr uint32_t kDefaultInterpDelayMs = 95;
	static constexpr uint32_t kMaxExtrapolationMs = 140;

	struct Entry {
		uint32_t serverTimeMs = 0;
		NetAmbientPedSnapshot snap{};
		bool valid = false;
	};

	void Clear()
	{
		count_ = 0;
		for(auto &e : entries_) e.valid = false;
	}

	void Push(uint32_t serverTimeMs, const NetAmbientPedSnapshot &snap)
	{
		for(size_t i = 0; i < count_; ++i){
			if(entries_[i].serverTimeMs == serverTimeMs){
				entries_[i].snap = snap;
				return;
			}
		}
		if(count_ < kCapacity){
			entries_[count_++] = { serverTimeMs, snap, true };
		}else{
			if(serverTimeMs <= entries_[0].serverTimeMs)
				return;
			for(size_t i = 1; i < kCapacity; ++i)
				entries_[i - 1] = entries_[i];
			entries_[kCapacity - 1] = { serverTimeMs, snap, true };
		}
		std::sort(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(count_),
			[](const Entry &a, const Entry &b) { return a.serverTimeMs < b.serverTimeMs; });
	}

	size_t Count() const { return count_; }

	bool Latest(NetAmbientPedSnapshot &out) const
	{
		if(count_ == 0)
			return false;
		out = entries_[count_ - 1].snap;
		return true;
	}

	bool Sample(uint32_t renderServerTimeMs, NetAmbientPedSnapshot &out,
	            uint32_t interpDelayMs = kDefaultInterpDelayMs) const
	{
		if(count_ == 0)
			return false;
		const uint32_t targetTime = renderServerTimeMs > interpDelayMs
			? (renderServerTimeMs - interpDelayMs)
			: 0u;

		if(count_ == 1 || targetTime <= entries_[0].serverTimeMs){
			out = entries_[0].snap;
			return true;
		}

		const Entry &newest = entries_[count_ - 1];
		if(targetTime >= newest.serverTimeMs){
			out = newest.snap;
			const uint32_t aheadMs = std::min(targetTime - newest.serverTimeMs, kMaxExtrapolationMs);
			if(aheadMs > 0u){
				const float dt = static_cast<float>(aheadMs) * 0.001f;
				const float maxDt = static_cast<float>(kMaxExtrapolationMs) * 0.001f;
				const float u = ClampF(dt / maxDt, 0.0f, 1.0f);
				const float effDt = dt * (1.0f - 0.5f * u);
				const float velScale = 1.0f - u;
				out.position.x += out.velocity.x * effDt;
				out.position.y += out.velocity.y * effDt;
				out.position.z += out.velocity.z * effDt;
				out.velocity.x *= velScale;
				out.velocity.y *= velScale;
				out.velocity.z *= velScale;
			}
			return true;
		}

		size_t idx = 0;
		for(size_t i = 0; i + 1 < count_; ++i){
			if(entries_[i].serverTimeMs <= targetTime && targetTime <= entries_[i + 1].serverTimeMs){
				idx = i;
				break;
			}
		}

		const Entry &a = entries_[idx];
		const Entry &b = entries_[idx + 1];
		const uint32_t spanMs = std::max<uint32_t>(1u, b.serverTimeMs - a.serverTimeMs);
		const float t = ClampF(static_cast<float>(targetTime - a.serverTimeMs) / static_cast<float>(spanMs), 0.0f, 1.0f);
		const float dtSec = static_cast<float>(spanMs) * 0.001f;

		const float dx = b.snap.position.x - a.snap.position.x;
		const float dy = b.snap.position.y - a.snap.position.y;
		const float dz = b.snap.position.z - a.snap.position.z;
		const float distSq = dx * dx + dy * dy + dz * dz;
		if(distSq > 15.0f * 15.0f){
			out = (t >= 0.5f) ? b.snap : a.snap;
			return true;
		}

		out = (t >= 0.5f) ? b.snap : a.snap;
		const float v0Sq = a.snap.velocity.x * a.snap.velocity.x +
		                   a.snap.velocity.y * a.snap.velocity.y +
		                   a.snap.velocity.z * a.snap.velocity.z;
		const float v1Sq = b.snap.velocity.x * b.snap.velocity.x +
		                   b.snap.velocity.y * b.snap.velocity.y +
		                   b.snap.velocity.z * b.snap.velocity.z;
		const float velDot = a.snap.velocity.x * b.snap.velocity.x + a.snap.velocity.y * b.snap.velocity.y;
		const bool combatOrStop =
			out.animState >= static_cast<uint8_t>(NetPedAnimState::HitStagger) &&
			out.animState <= static_cast<uint8_t>(NetPedAnimState::Dead);
		// Use Hermite only during steady directional locomotion; linear interpolation prevents
		// combat/low-speed overshoot when peds stop, pivot, or throw punches in close quarters.
		const bool useHermite = !combatOrStop && (spanMs <= 350u) &&
			(v0Sq >= 1.2f * 1.2f && v1Sq >= 1.2f * 1.2f && velDot > 0.35f);
		out.position = useHermite
			? HermiteVec3(a.snap.position, a.snap.velocity, b.snap.position, b.snap.velocity, dtSec, t)
			: LerpVec3(a.snap.position, b.snap.position, t);
		out.velocity = LerpVec3(a.snap.velocity, b.snap.velocity, t);
		out.headingRad = LerpAngle(a.snap.headingRad, b.snap.headingRad, t);
		out.animLayerCount = InterpolateAnimLayerStack(
			a.snap.animLayers, a.snap.animLayerCount,
			b.snap.animLayers, b.snap.animLayerCount,
			t, out.animLayers);
		return true;
	}

private:
	static Vec3 HermiteVec3(const Vec3 &p0, const Vec3 &v0, const Vec3 &p1, const Vec3 &v1, float dt, float t)
	{
		const float t2 = t * t;
		const float t3 = t2 * t;
		const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
		const float h10 = t3 - 2.0f * t2 + t;
		const float h01 = -2.0f * t3 + 3.0f * t2;
		const float h11 = t3 - t2;
		return {
			h00 * p0.x + h10 * (v0.x * dt) + h01 * p1.x + h11 * (v1.x * dt),
			h00 * p0.y + h10 * (v0.y * dt) + h01 * p1.y + h11 * (v1.y * dt),
			h00 * p0.z + h10 * (v0.z * dt) + h01 * p1.z + h11 * (v1.z * dt)
		};
	}

	static float LerpAngle(float a, float b, float t)
	{
		float diff = std::fmod(b - a + kPi, kTwoPi);
		if(diff < 0.0f) diff += kTwoPi;
		diff -= kPi;
		return a + diff * t;
	}

	std::array<Entry, kCapacity> entries_{};
	size_t count_ = 0;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_VR_RIG_CODEC_H
