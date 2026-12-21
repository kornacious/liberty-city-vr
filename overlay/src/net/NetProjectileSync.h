#pragma once
#ifndef LIBERTYVR_NET_PROJECTILE_SYNC_H
#define LIBERTYVR_NET_PROJECTILE_SYNC_H

#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lcvr {
namespace net {

// GTA III eWeaponType numeric values (kept decoupled from re3 headers for host-native testing).
constexpr uint8_t kWeaponTypeRocketLauncher = 8u;
constexpr uint8_t kWeaponTypeFlamethrower   = 9u;
constexpr uint8_t kWeaponTypeMolotov        = 10u;
constexpr uint8_t kWeaponTypeGrenade        = 11u;

// GTA III eExplosionType numeric values.
constexpr uint8_t kExplosionTypeGrenade = 0u;
constexpr uint8_t kExplosionTypeMolotov = 1u;
constexpr uint8_t kExplosionTypeRocket  = 2u;

enum class NetProjectileType : uint8_t {
	Grenade = 0,
	Molotov = 1,
	Rocket = 2
};

enum class NetProjectileOp : uint8_t {
	Launch = 0,
	StateSync = 1,
	Detonate = 2
};

struct ProjectileSpec {
	NetProjectileType type = NetProjectileType::Grenade;
	uint8_t weaponType = kWeaponTypeGrenade;
	uint8_t explosionType = kExplosionTypeGrenade;
	uint16_t defaultFuseMs = 2000u;
	float gravityMps2 = 20.0f; // Matches re3 GRAVITY = 0.008 * 50^2
	float elasticity = 0.50f;
	float blastRadiusMeters = 8.5f;
	uint16_t pedMaxDamage = 180u;
	uint16_t vehicleMaxDamage = 520u;
	uint8_t playerMaxDamage = 95u;
	float blastImpulseMps = 12.0f;
	uint8_t groundFireCount = 0u;
	bool detonateOnImpact = false;
};

inline bool WeaponTypeToProjectileType(uint8_t weaponType, NetProjectileType &out)
{
	switch(weaponType){
	case kWeaponTypeGrenade:        out = NetProjectileType::Grenade; return true;
	case kWeaponTypeMolotov:        out = NetProjectileType::Molotov; return true;
	case kWeaponTypeRocketLauncher: out = NetProjectileType::Rocket;  return true;
	default: return false;
	}
}

inline uint8_t ProjectileTypeToWeaponType(NetProjectileType type)
{
	switch(type){
	case NetProjectileType::Grenade: return kWeaponTypeGrenade;
	case NetProjectileType::Molotov: return kWeaponTypeMolotov;
	case NetProjectileType::Rocket:  return kWeaponTypeRocketLauncher;
	}
	return kWeaponTypeGrenade;
}

inline ProjectileSpec GetProjectileSpec(NetProjectileType type)
{
	switch(type){
	case NetProjectileType::Grenade:
		return {
			NetProjectileType::Grenade, kWeaponTypeGrenade, kExplosionTypeGrenade,
			2000u, 20.0f, 0.50f, 8.5f, 180u, 520u, 95u, 12.0f, 0u, false
		};
	case NetProjectileType::Molotov:
		return {
			NetProjectileType::Molotov, kWeaponTypeMolotov, kExplosionTypeMolotov,
			2000u, 20.0f, 0.0f, 6.5f, 95u, 240u, 55u, 5.0f, 4u, true
		};
	case NetProjectileType::Rocket:
		return {
			NetProjectileType::Rocket, kWeaponTypeRocketLauncher, kExplosionTypeRocket,
			1400u, 0.0f, 0.0f, 10.5f, 250u, 980u, 100u, 18.0f, 0u, true
		};
	}
	return GetProjectileSpec(NetProjectileType::Grenade);
}

// Wire packet payload for PacketType::ProjectileEvent (Channel::Events, reliable sequenced).
struct NetProjectileEvent {
	NetProjectileOp op = NetProjectileOp::Launch;
	NetProjectileType type = NetProjectileType::Grenade;
	uint8_t instigatorPlayerId = kInvalidPlayerId;
	uint16_t projectileId = 0;
	uint16_t clientSeq = 0;
	uint16_t fuseRemainingMs = 2000;
	Vec3 position{};
	Vec3 velocity{}; // World-space velocity in meters/second (re3 MoveSpeed * 50)

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(static_cast<uint8_t>(op));
		w.WriteU8(static_cast<uint8_t>(type));
		w.WriteU8(instigatorPlayerId);
		w.WriteU16(projectileId);
		w.WriteU16(clientSeq);
		w.WriteU16(fuseRemainingMs);
		w.WriteF32(position.x);
		w.WriteF32(position.y);
		w.WriteF32(position.z);
		w.WriteF32(velocity.x);
		w.WriteF32(velocity.y);
		w.WriteF32(velocity.z);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t opRaw = 0;
		uint8_t typeRaw = 0;
		if(!r.ReadU8(opRaw) || !r.ReadU8(typeRaw) || !r.ReadU8(instigatorPlayerId) ||
		   !r.ReadU16(projectileId) || !r.ReadU16(clientSeq) || !r.ReadU16(fuseRemainingMs) ||
		   !r.ReadF32(position.x) || !r.ReadF32(position.y) || !r.ReadF32(position.z) ||
		   !r.ReadF32(velocity.x) || !r.ReadF32(velocity.y) || !r.ReadF32(velocity.z))
			return false;
		if(opRaw > static_cast<uint8_t>(NetProjectileOp::Detonate) ||
		   typeRaw > static_cast<uint8_t>(NetProjectileType::Rocket))
			return false;
		if(!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
		   !std::isfinite(velocity.x) || !std::isfinite(velocity.y) || !std::isfinite(velocity.z))
			return false;

		op = static_cast<NetProjectileOp>(opRaw);
		type = static_cast<NetProjectileType>(typeRaw);
		fuseRemainingMs = std::min<uint16_t>(fuseRemainingMs, 6000u);
		position.x = ClampF(position.x, -3000.0f, 3000.0f);
		position.y = ClampF(position.y, -3000.0f, 3000.0f);
		position.z = ClampF(position.z, -200.0f, 800.0f);
		const float speedSq = velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z;
		constexpr float kMaxSpeed = 150.0f;
		if(speedSq > kMaxSpeed * kMaxSpeed){
			const float s = kMaxSpeed / std::sqrt(speedSq);
			velocity.x *= s;
			velocity.y *= s;
			velocity.z *= s;
		}
		return true;
	}
};

struct BlastEvaluation {
	bool inRange = false;
	float distanceMeters = 0.0f;
	float falloff = 0.0f; // [0..1]
	uint16_t damage = 0;
	Vec3 impulseMps{};
};

inline BlastEvaluation EvaluateBlastFalloff(NetProjectileType type,
                                            const Vec3 &blastCenter,
                                            const Vec3 &targetPos,
                                            bool isVehicle,
                                            bool isPlayer)
{
	BlastEvaluation out{};
	const ProjectileSpec spec = GetProjectileSpec(type);
	const float dx = targetPos.x - blastCenter.x;
	const float dy = targetPos.y - blastCenter.y;
	const float dz = targetPos.z - blastCenter.z;
	const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
	const float effectiveRadius = isVehicle ? (spec.blastRadiusMeters + 1.5f) : spec.blastRadiusMeters;
	if(!std::isfinite(dist) || dist >= effectiveRadius)
		return out;

	const float norm = std::clamp(dist / std::max(0.1f, effectiveRadius), 0.0f, 1.0f);
	const float falloff = std::clamp(1.0f - std::pow(norm, 1.35f), 0.0f, 1.0f);
	const float maxDmg = isPlayer
		? static_cast<float>(spec.playerMaxDamage)
		: (isVehicle ? static_cast<float>(spec.vehicleMaxDamage) : static_cast<float>(spec.pedMaxDamage));

	out.inRange = true;
	out.distanceMeters = dist;
	out.falloff = falloff;
	out.damage = static_cast<uint16_t>(std::max<long>(1L, std::lround(maxDmg * falloff)));

	const float horizLen = std::hypot(dx, dy);
	const float ux = (horizLen > 0.05f) ? (dx / horizLen) : 0.0f;
	const float uy = (horizLen > 0.05f) ? (dy / horizLen) : 1.0f;
	const float impulseScale = spec.blastImpulseMps * falloff * (isVehicle ? 0.55f : 1.0f);
	out.impulseMps = {
		ux * impulseScale,
		uy * impulseScale,
		std::max(1.5f, impulseScale * 0.65f)
	};
	return out;
}

inline std::vector<Vec3> ComputeMolotovFireSpots(const Vec3 &center, uint16_t seed)
{
	std::vector<Vec3> spots;
	spots.reserve(4u);
	spots.push_back(center);
	const float baseAngle = static_cast<float>(seed % 360u) * 0.0174532925f;
	for(int i = 0; i < 3; ++i){
		const float ang = baseAngle + static_cast<float>(i) * 2.0943951f; // 120 deg spacing
		const float r = 1.45f + static_cast<float>((seed + i * 7) % 5) * 0.16f;
		spots.push_back({
			ClampF(center.x + std::cos(ang) * r, -3000.0f, 3000.0f),
			ClampF(center.y + std::sin(ang) * r, -3000.0f, 3000.0f),
			center.z
		});
	}
	return spots;
}

struct FlameConeHit {
	bool hit = false;
	float distanceMeters = 0.0f;
	float intensity = 0.0f; // [0..1]
};

inline FlameConeHit EvaluateFlamethrowerCone(const Vec3 &muzzlePos,
                                             const Vec3 &aimDirIn,
                                             float maxRangeMeters,
                                             const Vec3 &targetPos,
                                             float targetRadiusMeters)
{
	FlameConeHit out{};
	const float dlen = std::sqrt(aimDirIn.x * aimDirIn.x + aimDirIn.y * aimDirIn.y + aimDirIn.z * aimDirIn.z);
	if(dlen < 1e-5f || maxRangeMeters <= 0.4f)
		return out;
	const Vec3 dir{ aimDirIn.x / dlen, aimDirIn.y / dlen, aimDirIn.z / dlen };

	const float tx = targetPos.x - muzzlePos.x;
	const float ty = targetPos.y - muzzlePos.y;
	const float tz = targetPos.z - muzzlePos.z;
	const float along = tx * dir.x + ty * dir.y + tz * dir.z;
	if(along < 0.25f || along > maxRangeMeters + targetRadiusMeters)
		return out;

	const float clampedAlong = std::clamp(along, 0.25f, maxRangeMeters);
	const float cx = muzzlePos.x + dir.x * clampedAlong;
	const float cy = muzzlePos.y + dir.y * clampedAlong;
	const float cz = muzzlePos.z + dir.z * clampedAlong;
	const float px = targetPos.x - cx;
	const float py = targetPos.y - cy;
	const float pz = targetPos.z - cz;
	const float perpDist = std::sqrt(px * px + py * py + pz * pz);

	const float frac = std::clamp(clampedAlong / std::max(0.5f, maxRangeMeters), 0.0f, 1.0f);
	const float coneRadius = 0.28f + frac * 0.92f;
	if(perpDist > coneRadius + targetRadiusMeters)
		return out;

	out.hit = true;
	out.distanceMeters = clampedAlong;
	out.intensity = std::clamp(1.0f - frac * 0.55f, 0.35f, 1.0f);
	return out;
}

inline void StepBallisticProjectile(NetProjectileType type, Vec3 &pos, Vec3 &vel, float dtSec)
{
	const float dt = std::clamp(dtSec, 0.0f, 0.1f);
	const ProjectileSpec spec = GetProjectileSpec(type);
	vel.z -= spec.gravityMps2 * dt;
	pos.x = ClampF(pos.x + vel.x * dt, -2990.0f, 2990.0f);
	pos.y = ClampF(pos.y + vel.y * dt, -2990.0f, 2990.0f);
	pos.z = ClampF(pos.z + vel.z * dt, -190.0f, 790.0f);
}

} // namespace net
} // namespace lcvr

#endif // LIBERTYVR_NET_PROJECTILE_SYNC_H
