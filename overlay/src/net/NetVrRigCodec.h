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

constexpr size_t kVrRigSnapshotWireBytes = 48;
constexpr size_t kVehicleSnapshotWireBytes = 34;
constexpr size_t kAmbientPedSnapshotWireBytes = 20;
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

struct NetVrHandPose {
	Vec3 localPos{};   // Root-relative meters (clamped ±2.54 m at 2 cm steps)
	Quat localRot{};   // Root-relative orientation
	float grip = 0.0f;
	float trigger = 0.0f;
	VrHandPropKind propKind = VrHandPropKind::Unarmed;
	uint8_t weaponType = 0; // GTA III eWeaponType or prop sub-id
	uint8_t propFlags = 0;  // 4-bit reload/fire/grip sub-flags
};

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

	// Returns world-space head center (incorporating crouch and clamped roomscale offset)
	// for VR-aligned lag-compensated head hitbox checks.
	Vec3 WorldHeadCenter() const
	{
		const Vec3 clamped = ClampHeadLocalOffset(headLocalOffset);
		const float standingEyeZ = kStandingPelvisToEyeZ - ClampF(crouchFraction, 0.0f, 1.0f) * kCrouchEyeDropZ;
		return {
			rootPos.x + clamped.x,
			rootPos.y + clamped.y,
			rootPos.z + standingEyeZ + clamped.z
		};
	}

	void Encode(ByteWriter &w) const
	{
		const size_t start = w.Size();
		w.WriteU8(playerId);
		w.WriteU16(tickSeq);
		w.WriteU16(PackFloatU16(rootPos.x, kWorldMinXY, kWorldMaxXY));
		w.WriteU16(PackFloatU16(rootPos.y, kWorldMinXY, kWorldMaxXY));
		w.WriteU16(PackFloatU16(rootPos.z, kWorldMinZ, kWorldMaxZ));
		w.WriteI8(PackFloatI8(velocity.x, kMaxSyncSpeedMps));
		w.WriteI8(PackFloatI8(velocity.y, kMaxSyncSpeedMps));
		w.WriteI8(PackFloatI8(velocity.z, kMaxSyncSpeedMps));
		w.WriteU8(PackAngleU8(bodyYawRad));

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

		(void)start;
	}

	bool Decode(ByteReader &r)
	{
		if(r.Remaining() < kVrRigSnapshotWireBytes)
			return false;

		uint16_t px = 0, py = 0, pz = 0, packedPosture = 0;
		int8_t vx = 0, vy = 0, vz = 0;
		uint8_t yawQ = 0;
		int8_t hx = 0, hy = 0, hz = 0;
		uint32_t hq = 0;

		if(!r.ReadU8(playerId) || !r.ReadU16(tickSeq) ||
		   !r.ReadU16(px) || !r.ReadU16(py) || !r.ReadU16(pz) ||
		   !r.ReadI8(vx) || !r.ReadI8(vy) || !r.ReadI8(vz) ||
		   !r.ReadU8(yawQ) || !r.ReadU16(packedPosture) ||
		   !r.ReadI8(hx) || !r.ReadI8(hy) || !r.ReadI8(hz) ||
		   !r.ReadU32(hq))
			return false;

		rootPos = {
			UnpackFloatU16(px, kWorldMinXY, kWorldMaxXY),
			UnpackFloatU16(py, kWorldMinXY, kWorldMaxXY),
			UnpackFloatU16(pz, kWorldMinZ, kWorldMaxZ)
		};
		velocity = {
			UnpackFloatI8(vx, kMaxSyncSpeedMps),
			UnpackFloatI8(vy, kMaxSyncSpeedMps),
			UnpackFloatI8(vz, kMaxSyncSpeedMps)
		};
		bodyYawRad = UnpackAngleU8(yawQ);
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
		   !r.ReadI8(steerQ) || !r.ReadI8(throttleQ) || !r.ReadU8(weaponAimMode))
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

	static constexpr uint16_t kDriverModelMask = 0x0FFFu;
	static constexpr uint16_t kFlagSirenOn = 1u << 12u;
	static constexpr uint16_t kFlagDriverDead = 1u << 13u;
	static constexpr uint16_t kFlagLightsOn = 1u << 14u;
	static constexpr uint16_t kFlagEngineOn = 1u << 15u;

	static constexpr uint16_t PackFlags(uint16_t driverModelId,
	                                    bool sirenOn,
	                                    bool driverDead = false,
	                                    bool lightsOn = false,
	                                    bool engineOn = false)
	{
		return static_cast<uint16_t>(
			(driverModelId & kDriverModelMask) |
			(sirenOn ? kFlagSirenOn : 0u) |
			(driverDead ? kFlagDriverDead : 0u) |
			(lightsOn ? kFlagLightsOn : 0u) |
			(engineOn ? kFlagEngineOn : 0u));
	}

	uint16_t DriverModelId() const { return static_cast<uint16_t>(flags & kDriverModelMask); }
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
		w.WriteU16(PackFloatU16(position.x, kWorldMinXY, kWorldMaxXY));
		w.WriteU16(PackFloatU16(position.y, kWorldMinXY, kWorldMaxXY));
		w.WriteU16(PackFloatU16(position.z, kWorldMinZ, kWorldMaxZ));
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
		uint16_t px = 0, py = 0, pz = 0;
		uint32_t q = 0;
		int16_t lvx = 0, lvy = 0, lvz = 0;
		int8_t avx = 0, avy = 0, avz = 0, st = 0, th = 0;
		if(!r.ReadU16(entityId) || !r.ReadU16(leaseEpoch) ||
		   !r.ReadU16(modelId) || !r.ReadU16(tickSeq) ||
		   !r.ReadU16(px) || !r.ReadU16(py) || !r.ReadU16(pz) ||
		   !r.ReadU32(q) ||
		   !r.ReadI16(lvx) || !r.ReadI16(lvy) || !r.ReadI16(lvz) ||
		   !r.ReadI8(avx) || !r.ReadI8(avy) || !r.ReadI8(avz) ||
		   !r.ReadU16(health) || !r.ReadI8(st) || !r.ReadI8(th) ||
		   !r.ReadU16(flags) || !r.ReadU8(damageMask))
			return false;
		position = {
			UnpackFloatU16(px, kWorldMinXY, kWorldMaxXY),
			UnpackFloatU16(py, kWorldMinXY, kWorldMaxXY),
			UnpackFloatU16(pz, kWorldMinZ, kWorldMaxZ)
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
	Dead = 10
};

enum class EntityInteractionKind : uint8_t {
	MeleeHit = 0,
	BulletHit = 1,
	GunshotPanic = 2,
	VehicleBump = 3,
	VehicleHijack = 4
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

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(entityId);
		w.WriteU16(leaseEpoch);
		w.WriteU16(modelId);
		w.WriteU16(PackFloatU16(position.x, kWorldMinXY, kWorldMaxXY));
		w.WriteU16(PackFloatU16(position.y, kWorldMinXY, kWorldMaxXY));
		w.WriteU16(PackFloatU16(position.z, kWorldMinZ, kWorldMaxZ));
		w.WriteI8(PackFloatI8(velocity.x, 20.0f));
		w.WriteI8(PackFloatI8(velocity.y, 20.0f));
		w.WriteI8(PackFloatI8(velocity.z, 20.0f));
		w.WriteU8(PackAngleU8(headingRad));
		w.WriteU8(animState);
		w.WriteU8(health);
		w.WriteU16(weaponAndFlags);
	}

	bool Decode(ByteReader &r)
	{
		if(r.Remaining() < kAmbientPedSnapshotWireBytes)
			return false;
		uint16_t px = 0, py = 0, pz = 0;
		int8_t vx = 0, vy = 0, vz = 0;
		uint8_t hq = 0;
		if(!r.ReadU16(entityId) || !r.ReadU16(leaseEpoch) || !r.ReadU16(modelId) ||
		   !r.ReadU16(px) || !r.ReadU16(py) || !r.ReadU16(pz) ||
		   !r.ReadI8(vx) || !r.ReadI8(vy) || !r.ReadI8(vz) ||
		   !r.ReadU8(hq) || !r.ReadU8(animState) || !r.ReadU8(health) ||
		   !r.ReadU16(weaponAndFlags))
			return false;
		position = {
			UnpackFloatU16(px, kWorldMinXY, kWorldMaxXY),
			UnpackFloatU16(py, kWorldMinXY, kWorldMaxXY),
			UnpackFloatU16(pz, kWorldMinZ, kWorldMaxZ)
		};
		velocity = {
			UnpackFloatI8(vx, 20.0f),
			UnpackFloatI8(vy, 20.0f),
			UnpackFloatI8(vz, 20.0f)
		};
		headingRad = UnpackAngleU8(hq);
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
	static constexpr size_t kCapacity = 8;
	static constexpr uint32_t kDefaultInterpDelayMs = 110;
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
	static constexpr size_t kCapacity = 8;
	static constexpr uint32_t kDefaultInterpDelayMs = 120;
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
		const bool useHermite = (spanMs <= 450u) && (v0Sq > 0.0025f || v1Sq > 0.0025f || distSq <= 0.0025f);
		out.position = useHermite
			? HermiteVec3(a.snap.position, a.snap.velocity, b.snap.position, b.snap.velocity, dtSec, t)
			: LerpVec3(a.snap.position, b.snap.position, t);
		out.velocity = LerpVec3(a.snap.velocity, b.snap.velocity, t);
		out.headingRad = LerpAngle(a.snap.headingRad, b.snap.headingRad, t);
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
