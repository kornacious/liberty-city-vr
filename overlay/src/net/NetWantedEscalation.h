#pragma once
#ifndef LIBERTYVR_NET_WANTED_ESCALATION_H
#define LIBERTYVR_NET_WANTED_ESCALATION_H

#include "NetManifest.h"
#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace lcvr::net {

// Standard GTA III ModelIndices constants (data-free, portable to host tests & headless server).
constexpr uint16_t kModelCop = 1u;
constexpr uint16_t kModelSwat = 2u;
constexpr uint16_t kModelFbi = 3u;
constexpr uint16_t kModelArmy = 4u;
constexpr uint16_t kModelMedic = 5u;
constexpr uint16_t kModelFireman = 6u;

constexpr uint16_t kModelFiretruck = 97u;
constexpr uint16_t kModelAmbulance = 106u;
constexpr uint16_t kModelFbiCar = 107u;
constexpr uint16_t kModelPolice = 116u;
constexpr uint16_t kModelEnforcer = 117u;
constexpr uint16_t kModelRhino = 122u;
constexpr uint16_t kModelBarracks = 123u;
constexpr uint16_t kModelChopper = 140u;

// Standard GTA III weapon types for police escalation tiers.
constexpr uint8_t kWeaponUnarmed = 0u;
constexpr uint8_t kWeaponBat = 1u;
constexpr uint8_t kWeaponColt45 = 2u;
constexpr uint8_t kWeaponUzi = 3u;
constexpr uint8_t kWeaponShotgun = 4u;
constexpr uint8_t kWeaponAk47 = 5u;
constexpr uint8_t kWeaponM16 = 6u;

inline constexpr bool IsPoliceVehicleModelId(uint16_t modelId)
{
	return modelId == kModelPolice ||
	       modelId == kModelEnforcer ||
	       modelId == kModelFbiCar ||
	       modelId == kModelBarracks ||
	       modelId == kModelRhino;
}

inline constexpr bool IsEmergencyServiceVehicleModelId(uint16_t modelId)
{
	return modelId == kModelAmbulance || modelId == kModelFiretruck;
}

inline constexpr bool IsPolicePedModelId(uint16_t modelId)
{
	return modelId == kModelCop ||
	       modelId == kModelSwat ||
	       modelId == kModelFbi ||
	       modelId == kModelArmy;
}

inline constexpr bool IsEmergencyServicePedModelId(uint16_t modelId)
{
	return modelId == kModelMedic || modelId == kModelFireman;
}

inline constexpr uint16_t DriverModelForServiceVehicle(uint16_t vehModelId)
{
	switch(vehModelId){
	case kModelPolice:    return kModelCop;
	case kModelEnforcer:  return kModelSwat;
	case kModelFbiCar:    return kModelFbi;
	case kModelBarracks:
	case kModelRhino:     return kModelArmy;
	case kModelAmbulance: return kModelMedic;
	case kModelFiretruck: return kModelFireman;
	default:              return kModelCop;
	}
}

inline constexpr uint16_t InitialHealthForServiceVehicle(uint16_t vehModelId)
{
	switch(vehModelId){
	case kModelRhino:     return 2500u;
	case kModelBarracks:
	case kModelEnforcer:
	case kModelFiretruck: return 1400u;
	case kModelFbiCar:    return 1150u;
	case kModelAmbulance: return 1100u;
	default:              return 1000u;
	}
}

// Per-star authentic GTA III force composition profile (1..6 stars).
struct WantedForceProfile {
	uint8_t stars = 0;
	uint8_t pursuitVehicles = 0;
	uint8_t heavyVehicles = 0; // Enforcer (4*), Rhino (6*)
	uint8_t onFootOfficers = 0;
	bool roadblockEnabled = false;
	bool helicopterEnabled = false;
	uint16_t primaryVehicleModel = kModelPolice;
	uint16_t heavyVehicleModel = kModelPolice;
	uint16_t roadblockVehicleModel = kModelPolice;
	uint16_t officerModel = kModelCop;
	uint8_t officerWeaponType = kWeaponColt45;
	uint16_t officerHealth = 100u;
	uint16_t officerFireIntervalMs = 1250u;
	uint8_t officerDamagePerHit = 6u;
	float officerAccuracy = 0.32f;
	float pursuitSpeedMps = 13.0f;
	uint16_t heliBurstIntervalMs = 2200u;
};

inline WantedForceProfile ComputeWantedForceProfile(uint8_t stars, HostTier lowestTier)
{
	WantedForceProfile p{};
	stars = std::min<uint8_t>(stars, 6u);
	p.stars = stars;
	if(stars == 0u)
		return p;

	const bool compact = (lowestTier == HostTier::StandaloneHeadset);

	switch(stars){
	case 1:
		p.pursuitVehicles = 1;
		p.heavyVehicles = 0;
		p.onFootOfficers = compact ? 1 : 2;
		p.roadblockEnabled = false;
		p.helicopterEnabled = false;
		p.primaryVehicleModel = kModelPolice;
		p.heavyVehicleModel = kModelPolice;
		p.roadblockVehicleModel = kModelPolice;
		p.officerModel = kModelCop;
		p.officerWeaponType = kWeaponBat;
		p.officerHealth = 100u;
		p.officerFireIntervalMs = 1400u;
		p.officerDamagePerHit = 5u;
		p.officerAccuracy = 0.25f;
		p.pursuitSpeedMps = 12.0f;
		break;
	case 2:
		p.pursuitVehicles = 2;
		p.heavyVehicles = 0;
		p.onFootOfficers = compact ? 2 : 3;
		p.roadblockEnabled = false;
		p.helicopterEnabled = false;
		p.primaryVehicleModel = kModelPolice;
		p.heavyVehicleModel = kModelPolice;
		p.roadblockVehicleModel = kModelPolice;
		p.officerModel = kModelCop;
		p.officerWeaponType = kWeaponColt45;
		p.officerHealth = 100u;
		p.officerFireIntervalMs = 1250u;
		p.officerDamagePerHit = 6u;
		p.officerAccuracy = 0.30f;
		p.pursuitSpeedMps = 13.5f;
		break;
	case 3:
		p.pursuitVehicles = 2;
		p.heavyVehicles = 0;
		p.onFootOfficers = compact ? 2 : 4;
		p.roadblockEnabled = true;
		p.helicopterEnabled = true;
		p.primaryVehicleModel = kModelPolice;
		p.heavyVehicleModel = kModelPolice;
		p.roadblockVehicleModel = kModelPolice;
		p.officerModel = kModelCop;
		p.officerWeaponType = kWeaponColt45;
		p.officerHealth = 110u;
		p.officerFireIntervalMs = 1100u;
		p.officerDamagePerHit = 7u;
		p.officerAccuracy = 0.35f;
		p.pursuitSpeedMps = 15.0f;
		p.heliBurstIntervalMs = 2200u;
		break;
	case 4:
		p.pursuitVehicles = compact ? 1 : 2;
		p.heavyVehicles = 1;
		p.onFootOfficers = compact ? 3 : 4;
		p.roadblockEnabled = true;
		p.helicopterEnabled = true;
		p.primaryVehicleModel = kModelPolice;
		p.heavyVehicleModel = kModelEnforcer;
		p.roadblockVehicleModel = kModelEnforcer;
		p.officerModel = kModelSwat;
		p.officerWeaponType = kWeaponUzi;
		p.officerHealth = 135u;
		p.officerFireIntervalMs = 850u;
		p.officerDamagePerHit = 7u;
		p.officerAccuracy = 0.38f;
		p.pursuitSpeedMps = 15.5f;
		p.heliBurstIntervalMs = 1850u;
		break;
	case 5:
		p.pursuitVehicles = compact ? 2 : 3;
		p.heavyVehicles = 0;
		p.onFootOfficers = compact ? 3 : 5;
		p.roadblockEnabled = true;
		p.helicopterEnabled = true;
		p.primaryVehicleModel = kModelFbiCar;
		p.heavyVehicleModel = kModelFbiCar;
		p.roadblockVehicleModel = kModelFbiCar;
		p.officerModel = kModelFbi;
		p.officerWeaponType = kWeaponAk47;
		p.officerHealth = 150u;
		p.officerFireIntervalMs = 780u;
		p.officerDamagePerHit = 9u;
		p.officerAccuracy = 0.42f;
		p.pursuitSpeedMps = 17.5f;
		p.heliBurstIntervalMs = 1550u;
		break;
	case 6:
	default:
		p.pursuitVehicles = 1;
		p.heavyVehicles = compact ? 1 : 2;
		p.onFootOfficers = compact ? 3 : 5;
		p.roadblockEnabled = true;
		p.helicopterEnabled = true;
		p.primaryVehicleModel = kModelBarracks;
		p.heavyVehicleModel = kModelRhino;
		p.roadblockVehicleModel = kModelBarracks;
		p.officerModel = kModelArmy;
		p.officerWeaponType = kWeaponM16;
		p.officerHealth = 175u;
		p.officerFireIntervalMs = 700u;
		p.officerDamagePerHit = 11u;
		p.officerAccuracy = 0.46f;
		p.pursuitSpeedMps = 14.0f;
		p.heliBurstIntervalMs = 1300u;
		break;
	}
	return p;
}

// Roadblock geometry: 2 vehicles parked perpendicular across a road + 2 officers in cover behind them.
struct RoadblockSlot {
	Vec3 position{};
	float yawRad = 0.0f;
};

struct RoadblockLayout {
	std::array<RoadblockSlot, 2> vehicles{};
	std::array<RoadblockSlot, 2> officers{};
};

inline RoadblockLayout ComputeRoadblockLayout(const Vec3 &roadCenter, float roadForwardYawRad)
{
	// GTA III convention: forward = (-sin(yaw), cos(yaw)), right = (cos(yaw), sin(yaw)).
	const float fx = -std::sin(roadForwardYawRad);
	const float fy = std::cos(roadForwardYawRad);
	const float rx = std::cos(roadForwardYawRad);
	const float ry = std::sin(roadForwardYawRad);

	constexpr float kHalfPi = 1.57079632679f;
	const float perpYawLeft = roadForwardYawRad + kHalfPi;
	const float perpYawRight = roadForwardYawRad - kHalfPi;
	// Officers face back toward the oncoming wanted player (-forward).
	const float facePlayerYaw = roadForwardYawRad + 3.14159265359f;

	RoadblockLayout out{};
	out.vehicles[0].position = { roadCenter.x - rx * 3.1f, roadCenter.y - ry * 3.1f, roadCenter.z };
	out.vehicles[0].yawRad = perpYawLeft;
	out.vehicles[1].position = { roadCenter.x + rx * 3.1f, roadCenter.y + ry * 3.1f, roadCenter.z };
	out.vehicles[1].yawRad = perpYawRight;

	out.officers[0].position = { roadCenter.x - rx * 2.4f + fx * 2.8f, roadCenter.y - ry * 2.4f + fy * 2.8f, roadCenter.z };
	out.officers[0].yawRad = facePlayerYaw;
	out.officers[1].position = { roadCenter.x + rx * 2.4f + fx * 2.8f, roadCenter.y + ry * 2.4f + fy * 2.8f, roadCenter.z };
	out.officers[1].yawRad = facePlayerYaw;
	return out;
}

// Server-authoritative crime heat & evasion cooldown ledger.
enum class CrimeKind : uint8_t {
	CivilianKilled = 0,
	PoliceKilled = 1,
	PoliceAssaulted = 2,
	VehicleDestroyed = 3,
	Carjack = 4
};

inline constexpr uint32_t CrimeHeatPoints(CrimeKind kind)
{
	switch(kind){
	case CrimeKind::CivilianKilled:   return 45u;
	case CrimeKind::PoliceKilled:     return 120u;
	case CrimeKind::PoliceAssaulted:  return 35u;
	case CrimeKind::VehicleDestroyed: return 75u;
	case CrimeKind::Carjack:          return 25u;
	}
	return 20u;
}

inline constexpr uint8_t StarsForCrimeHeat(uint32_t heat)
{
	if(heat >= 1150u) return 6u;
	if(heat >= 760u)  return 5u;
	if(heat >= 460u)  return 4u;
	if(heat >= 240u)  return 3u;
	if(heat >= 110u)  return 2u;
	if(heat >= 40u)   return 1u;
	return 0u;
}

inline constexpr uint32_t MinHeatForStars(uint8_t stars)
{
	switch(stars){
	case 0: return 0u;
	case 1: return 40u;
	case 2: return 110u;
	case 3: return 240u;
	case 4: return 460u;
	case 5: return 760u;
	default: return 1150u;
	}
}

class WantedCrimeTracker {
public:
	static constexpr uint32_t kDecayStar1Ms = 26000u;
	static constexpr uint32_t kDecayHighStarMs = 36000u;

	struct Entry {
		uint32_t heat = 0;
		uint8_t stars = 0;
		uint32_t lastCrimeMs = 0;
		uint32_t lastPoliceSightMs = 0;
	};

	void Reset() { entries_.clear(); }
	void RemovePlayer(uint8_t playerId) { entries_.erase(playerId); }

	// Returns true if the player's star level changed.
	bool RecordCrime(uint8_t playerId, CrimeKind kind, uint8_t maxStars, uint32_t nowMs, uint8_t &outStars)
	{
		maxStars = std::clamp<uint8_t>(maxStars, 1u, 6u);
		Entry &e = entries_[playerId];
		e.heat = std::min<uint32_t>(e.heat + CrimeHeatPoints(kind), MinHeatForStars(maxStars) + 200u);
		e.lastCrimeMs = nowMs;
		e.lastPoliceSightMs = nowMs;
		const uint8_t nextStars = std::min<uint8_t>(maxStars, StarsForCrimeHeat(e.heat));
		const bool changed = (nextStars != e.stars);
		e.stars = nextStars;
		outStars = e.stars;
		return changed;
	}

	void ForceStars(uint8_t playerId, uint8_t stars, uint32_t nowMs)
	{
		stars = std::min<uint8_t>(stars, 6u);
		Entry &e = entries_[playerId];
		e.stars = stars;
		e.heat = MinHeatForStars(stars);
		e.lastCrimeMs = nowMs;
		e.lastPoliceSightMs = nowMs;
	}

	// Synchronizes a player's star level without discarding accumulated crime heat
	// above MinHeatForStars(stars) when stars are raised or unchanged.
	void SyncStarsPreserveHeat(uint8_t playerId, uint8_t stars, uint32_t nowMs)
	{
		stars = std::min<uint8_t>(stars, 6u);
		Entry &e = entries_[playerId];
		const uint32_t minHeat = MinHeatForStars(stars);
		if(stars < e.stars)
			e.heat = minHeat;
		else if(e.heat < minHeat)
			e.heat = minHeat;
		e.stars = stars;
		e.lastCrimeMs = nowMs;
		e.lastPoliceSightMs = nowMs;
	}

	void ClearPlayer(uint8_t playerId)
	{
		auto it = entries_.find(playerId);
		if(it != entries_.end()){
			it->second.heat = 0;
			it->second.stars = 0;
		}
	}

	void MarkPoliceSight(uint8_t playerId, uint32_t nowMs)
	{
		auto it = entries_.find(playerId);
		if(it != entries_.end() && it->second.stars > 0u)
			it->second.lastPoliceSightMs = nowMs;
	}

	// Decays stars down by 1 when the player evades police sight & commits no new crime.
	bool StepEvasionDecay(uint8_t playerId, uint32_t nowMs, uint8_t &outStars)
	{
		auto it = entries_.find(playerId);
		if(it == entries_.end() || it->second.stars == 0u){
			outStars = 0u;
			return false;
		}
		Entry &e = it->second;
		const uint32_t threshold = (e.stars == 1u) ? kDecayStar1Ms : kDecayHighStarMs;
		const uint32_t lastActivity = std::max(e.lastCrimeMs, e.lastPoliceSightMs);
		if(nowMs >= lastActivity && (nowMs - lastActivity) >= threshold){
			e.stars = static_cast<uint8_t>(e.stars - 1u);
			e.heat = MinHeatForStars(e.stars);
			e.lastPoliceSightMs = nowMs;
			outStars = e.stars;
			return true;
		}
		outStars = e.stars;
		return false;
	}

	uint8_t GetStars(uint8_t playerId) const
	{
		auto it = entries_.find(playerId);
		return (it != entries_.end()) ? it->second.stars : 0u;
	}

private:
	std::unordered_map<uint8_t, Entry> entries_;
};

// Replicated Police Helicopter wire state (PacketType::PoliceHeliUpdate = 43).
// Up to 2 simultaneous police helicopters (slot 0 = HELI_RANDOM0, slot 1 = HELI_RANDOM1 on 5-6 stars).
constexpr uint8_t kMaxPoliceHeliSlots = 2u;

enum PoliceHeliPhase : uint8_t {
	HELI_PHASE_INACTIVE = 0,
	HELI_PHASE_ACTIVE = 1,
	HELI_PHASE_SMOKING = 2,
	HELI_PHASE_CRASHING = 3,
	HELI_PHASE_FLY_AWAY = 4,
	HELI_PHASE_TAIL_OFF = 5
};

enum PoliceHeliFlags : uint8_t {
	HELI_FLAG_SPOTLIGHT = 1u << 0u,
	HELI_FLAG_FIRING = 1u << 1u,
	HELI_FLAG_SCORCHED = 1u << 2u
};

struct NetPoliceHeliState {
	uint8_t heliSlot = 0; // 0 or 1
	uint8_t phase = HELI_PHASE_INACTIVE;
	uint8_t targetPlayerId = kInvalidPlayerId;
	uint8_t flags = 0;
	uint16_t heliId = 0;
	uint16_t health = 0;
	uint16_t maxHealth = 700u;
	Vec3 position{};
	Vec3 velocity{};
	float yawRad = 0.0f;
	float pitchRad = 0.0f;
	float rollRad = 0.0f;
	Vec3 spotlightTarget{};
	float searchLightIntensity = 0.0f; // 0..1 authentic CHeli::m_fSearchLightIntensity
	float rotorAngle = 0.0f;

	bool IsActive() const { return phase != HELI_PHASE_INACTIVE; }
	bool SpotlightOn() const { return (flags & HELI_FLAG_SPOTLIGHT) != 0 || searchLightIntensity > 0.02f; }
	bool FiringGuns() const { return (flags & HELI_FLAG_FIRING) != 0; }
	bool Scorched() const { return (flags & HELI_FLAG_SCORCHED) != 0; }

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(heliSlot < kMaxPoliceHeliSlots ? heliSlot : 0u);
		w.WriteU8(phase);
		w.WriteU8(targetPlayerId);
		w.WriteU8(flags);
		w.WriteU16(heliId);
		w.WriteU16(health);
		w.WriteU16(maxHealth);
		w.WriteF32(position.x);
		w.WriteF32(position.y);
		w.WriteF32(position.z);
		w.WriteF32(velocity.x);
		w.WriteF32(velocity.y);
		w.WriteF32(velocity.z);
		w.WriteF32(yawRad);
		w.WriteF32(pitchRad);
		w.WriteF32(rollRad);
		w.WriteF32(spotlightTarget.x);
		w.WriteF32(spotlightTarget.y);
		w.WriteF32(spotlightTarget.z);
		w.WriteF32(searchLightIntensity);
		w.WriteF32(rotorAngle);
	}

	bool Decode(ByteReader &r)
	{
		if(!r.ReadU8(heliSlot) || !r.ReadU8(phase) || !r.ReadU8(targetPlayerId) || !r.ReadU8(flags) ||
		   !r.ReadU16(heliId) || !r.ReadU16(health) || !r.ReadU16(maxHealth) ||
		   !r.ReadF32(position.x) || !r.ReadF32(position.y) || !r.ReadF32(position.z) ||
		   !r.ReadF32(velocity.x) || !r.ReadF32(velocity.y) || !r.ReadF32(velocity.z) ||
		   !r.ReadF32(yawRad) || !r.ReadF32(pitchRad) || !r.ReadF32(rollRad) ||
		   !r.ReadF32(spotlightTarget.x) || !r.ReadF32(spotlightTarget.y) || !r.ReadF32(spotlightTarget.z) ||
		   !r.ReadF32(searchLightIntensity) || !r.ReadF32(rotorAngle))
			return false;
		if(heliSlot >= kMaxPoliceHeliSlots)
			return false;
		if(!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
		   !std::isfinite(velocity.x) || !std::isfinite(velocity.y) || !std::isfinite(velocity.z) ||
		   !std::isfinite(yawRad) || !std::isfinite(pitchRad) || !std::isfinite(rollRad) ||
		   !std::isfinite(spotlightTarget.x) || !std::isfinite(spotlightTarget.y) || !std::isfinite(spotlightTarget.z) ||
		   !std::isfinite(searchLightIntensity) || !std::isfinite(rotorAngle))
			return false;
		position.x = std::clamp(position.x, -3000.0f, 3000.0f);
		position.y = std::clamp(position.y, -3000.0f, 3000.0f);
		position.z = std::clamp(position.z, -100.0f, 500.0f);
		searchLightIntensity = std::clamp(searchLightIntensity, 0.0f, 1.0f);
		return true;
	}
};

struct PoliceHeliDamageEvent {
	uint8_t attackerPlayerId = kInvalidPlayerId;
	uint16_t heliId = 0;
	uint16_t damageAmount = 0;
	uint8_t weaponType = 0;
};

struct PoliceHeliStepEvents {
	bool fireBurst = false;
	Vec3 burstOrigin{};
	Vec3 burstTarget{};
	uint8_t burstTargetPlayerId = kInvalidPlayerId;
	bool crashedExplosion = false;
	Vec3 crashPos{};
};

// Authoritative server-side Police Helicopter orbit, spotlight, gunfire & crash controller.
class PoliceHeliController {
public:
	static constexpr uint16_t kDefaultHeliHealth = 900u;
	static constexpr uint32_t kRespawnCooldownMs = 18000u;

	void Reset()
	{
		state_ = {};
		orbitAngle_ = 0.0f;
		lastFireMs_ = 0;
		crashStartMs_ = 0;
		respawnAfterMs_ = 0;
		firingVisualUntilMs_ = 0;
	}

	const NetPoliceHeliState &State() const { return state_; }
	bool IsActive() const { return state_.IsActive(); }

	void Despawn()
	{
		state_.phase = HELI_PHASE_INACTIVE;
		state_.flags = 0;
		state_.health = 0;
		state_.targetPlayerId = kInvalidPlayerId;
	}

	bool ApplyDamage(uint16_t heliId, uint16_t amount, uint32_t nowMs)
	{
		if(!state_.IsActive() || state_.phase == HELI_PHASE_CRASHING || state_.heliId != heliId || amount == 0u)
			return false;
		if(amount >= state_.health){
			state_.health = 0u;
			state_.phase = HELI_PHASE_CRASHING;
			state_.flags &= ~HELI_FLAG_FIRING;
			crashStartMs_ = nowMs;
			return true;
		}
		state_.health = static_cast<uint16_t>(state_.health - amount);
		if(state_.health <= (state_.maxHealth * 4u) / 10u)
			state_.phase = HELI_PHASE_SMOKING;
		return true;
	}

	PoliceHeliStepEvents Step(bool wantedHeliActive,
	                          uint8_t stars,
	                          uint8_t targetPlayerId,
	                          const Vec3 &targetPos,
	                          float groundZAtHeli,
	                          float dtSec,
	                          uint32_t nowMs)
	{
		PoliceHeliStepEvents out{};
		dtSec = std::clamp(dtSec, 0.001f, 0.1f);

		if(!wantedHeliActive || stars < 3u || targetPlayerId == kInvalidPlayerId){
			if(state_.IsActive() && state_.phase != HELI_PHASE_CRASHING)
				Despawn();
			if(!state_.IsActive())
				return out;
		}

		// Spawn a new Police Helicopter on 3+ stars if cooldown elapsed.
		if(!state_.IsActive()){
			if(nowMs < respawnAfterMs_)
				return out;
			++nextHeliId_;
			if(nextHeliId_ == 0u) nextHeliId_ = 1u;
			state_ = {};
			state_.phase = HELI_PHASE_ACTIVE;
			state_.heliId = nextHeliId_;
			state_.targetPlayerId = targetPlayerId;
			state_.health = kDefaultHeliHealth;
			state_.maxHealth = kDefaultHeliHealth;
			state_.flags = HELI_FLAG_SPOTLIGHT;
			orbitAngle_ = static_cast<float>(nowMs % 6283u) * 0.001f;
			state_.position = {
				targetPos.x + std::cos(orbitAngle_) * 78.0f,
				targetPos.y + std::sin(orbitAngle_) * 78.0f,
				targetPos.z + 38.0f
			};
			state_.spotlightTarget = targetPos;
			state_.yawRad = std::atan2(-(targetPos.x - state_.position.x), targetPos.y - state_.position.y);
			lastFireMs_ = nowMs;
			return out;
		}

		if(state_.phase == HELI_PHASE_CRASHING){
			// Dramatic spinning spiral descent until hitting ground or 3.2 s fuse.
			state_.yawRad += 3.8f * dtSec;
			state_.rollRad = 0.62f;
			state_.pitchRad = 0.35f;
			state_.velocity.x *= (1.0f - 0.35f * dtSec);
			state_.velocity.y *= (1.0f - 0.35f * dtSec);
			state_.velocity.z = std::clamp(state_.velocity.z - 12.0f * dtSec, -22.0f, -6.0f);
			state_.position.x += state_.velocity.x * dtSec;
			state_.position.y += state_.velocity.y * dtSec;
			state_.position.z += state_.velocity.z * dtSec;
			state_.flags = 0u;
			if(state_.position.z <= groundZAtHeli + 2.2f || (nowMs - crashStartMs_) >= 3200u){
				out.crashedExplosion = true;
				out.crashPos = { state_.position.x, state_.position.y, std::max(state_.position.z, groundZAtHeli + 0.8f) };
				Despawn();
				respawnAfterMs_ = nowMs + kRespawnCooldownMs;
			}
			return out;
		}

		// Active / Smoking pursuit orbit around wanted target.
		state_.targetPlayerId = targetPlayerId;
		orbitAngle_ += 0.48f * dtSec;
		const float orbitRadius = (stars >= 5u) ? 28.0f : 34.0f;
		const float desiredAlt = std::max(targetPos.z + 27.0f, groundZAtHeli + 24.0f);
		const Vec3 desiredPos{
			targetPos.x + std::cos(orbitAngle_) * orbitRadius,
			targetPos.y + std::sin(orbitAngle_) * orbitRadius,
			desiredAlt
		};

		const float dx = desiredPos.x - state_.position.x;
		const float dy = desiredPos.y - state_.position.y;
		const float dz = desiredPos.z - state_.position.z;
		const float hDist = std::hypot(dx, dy);
		const float maxSpeed = (stars >= 5u) ? 26.0f : 22.0f;
		const float desiredSpeed = std::min(maxSpeed, hDist * 1.45f);
		const float targetVx = (hDist > 0.25f) ? (dx / hDist) * desiredSpeed : 0.0f;
		const float targetVy = (hDist > 0.25f) ? (dy / hDist) * desiredSpeed : 0.0f;
		const float targetVz = std::clamp(dz * 1.5f, -10.0f, 10.0f);

		const float accel = std::clamp(dtSec * 2.6f, 0.0f, 1.0f);
		state_.velocity.x += (targetVx - state_.velocity.x) * accel;
		state_.velocity.y += (targetVy - state_.velocity.y) * accel;
		state_.velocity.z += (targetVz - state_.velocity.z) * accel;
		state_.position.x += state_.velocity.x * dtSec;
		state_.position.y += state_.velocity.y * dtSec;
		state_.position.z += state_.velocity.z * dtSec;

		// Point nose roughly toward target while banking into lateral motion.
		const float toTargetYaw = std::atan2(-(targetPos.x - state_.position.x), targetPos.y - state_.position.y);
		float yawDiff = toTargetYaw - state_.yawRad;
		while(yawDiff > 3.14159265f) yawDiff -= 6.2831853f;
		while(yawDiff < -3.14159265f) yawDiff += 6.2831853f;
		state_.yawRad += yawDiff * std::clamp(dtSec * 3.5f, 0.0f, 1.0f);

		const float fwdX = -std::sin(state_.yawRad);
		const float fwdY = std::cos(state_.yawRad);
		const float rightX = std::cos(state_.yawRad);
		const float rightY = std::sin(state_.yawRad);
		const float fwdVel = state_.velocity.x * fwdX + state_.velocity.y * fwdY;
		const float rightVel = state_.velocity.x * rightX + state_.velocity.y * rightY;
		state_.pitchRad = std::clamp(-fwdVel * 0.014f, -0.26f, 0.22f);
		state_.rollRad = std::clamp(rightVel * 0.018f, -0.35f, 0.35f);

		// Smoothly track target with spotlight.
		const float spotAlpha = std::clamp(dtSec * 5.0f, 0.0f, 1.0f);
		state_.spotlightTarget.x += (targetPos.x - state_.spotlightTarget.x) * spotAlpha;
		state_.spotlightTarget.y += (targetPos.y - state_.spotlightTarget.y) * spotAlpha;
		state_.spotlightTarget.z += (targetPos.z - state_.spotlightTarget.z) * spotAlpha;

		// Gunfire bursts when within 58 m horizontal range.
		const float tDist = std::hypot(targetPos.x - state_.position.x, targetPos.y - state_.position.y);
		const WantedForceProfile prof = ComputeWantedForceProfile(stars, HostTier::DesktopPcvr);
		if(tDist <= 58.0f && (nowMs - lastFireMs_) >= prof.heliBurstIntervalMs){
			lastFireMs_ = nowMs;
			firingVisualUntilMs_ = nowMs + 420u;
			out.fireBurst = true;
			out.burstOrigin = {
				state_.position.x + fwdX * 2.2f,
				state_.position.y + fwdY * 2.2f,
				state_.position.z - 1.1f
			};
			out.burstTarget = targetPos;
			out.burstTargetPlayerId = targetPlayerId;
		}
		state_.flags = HELI_FLAG_SPOTLIGHT | (nowMs < firingVisualUntilMs_ ? HELI_FLAG_FIRING : 0u);
		return out;
	}

private:
	NetPoliceHeliState state_{};
	uint16_t nextHeliId_ = 0;
	float orbitAngle_ = 0.0f;
	uint32_t lastFireMs_ = 0;
	uint32_t crashStartMs_ = 0;
	uint32_t respawnAfterMs_ = 0;
	uint32_t firingVisualUntilMs_ = 0;
};

// Emergency-services ambient dispatch queue (Ambulance + Firetruck).
enum class EmergencyServiceKind : uint8_t {
	Ambulance = 0,
	Firetruck = 1
};

enum class EmergencyMissionPhase : uint8_t {
	EnRoute = 0,
	Working = 1,
	Departing = 2,
	Done = 3
};

struct EmergencyDispatchRequest {
	EmergencyServiceKind kind = EmergencyServiceKind::Ambulance;
	Vec3 targetPos{};
	uint16_t targetPedNetId = kInvalidEntityId; // For Ambulance CPR revive
	uint32_t createdMs = 0;
};

class EmergencyDispatchScheduler {
public:
	static constexpr uint32_t kAmbulanceCooldownMs = 20000u;
	static constexpr uint32_t kFiretruckCooldownMs = 22000u;

	void Reset()
	{
		pending_.clear();
		lastAmbulanceMs_ = 0;
		lastFiretruckMs_ = 0;
		hasAmbulance_ = false;
		hasFiretruck_ = false;
	}

	bool QueueAmbulance(const Vec3 &deathPos, uint16_t deadPedNetId, uint32_t nowMs,
	                    size_t activeAmbulances, HostTier lowestTier)
	{
		const size_t cap = (lowestTier == HostTier::StandaloneHeadset) ? 1u : 2u;
		if(activeAmbulances >= cap)
			return false;
		if(hasAmbulance_ && (nowMs - lastAmbulanceMs_) < kAmbulanceCooldownMs)
			return false;
		for(const auto &req : pending_){
			if(req.kind == EmergencyServiceKind::Ambulance &&
			   std::hypot(req.targetPos.x - deathPos.x, req.targetPos.y - deathPos.y) < 35.0f)
				return false;
		}
		lastAmbulanceMs_ = nowMs;
		hasAmbulance_ = true;
		pending_.push_back({ EmergencyServiceKind::Ambulance, deathPos, deadPedNetId, nowMs });
		return true;
	}

	bool QueueFiretruck(const Vec3 &firePos, uint32_t nowMs,
	                    size_t activeFiretrucks, HostTier lowestTier)
	{
		const size_t cap = (lowestTier == HostTier::StandaloneHeadset) ? 1u : 2u;
		if(activeFiretrucks >= cap)
			return false;
		if(hasFiretruck_ && (nowMs - lastFiretruckMs_) < kFiretruckCooldownMs)
			return false;
		for(const auto &req : pending_){
			if(req.kind == EmergencyServiceKind::Firetruck &&
			   std::hypot(req.targetPos.x - firePos.x, req.targetPos.y - firePos.y) < 35.0f)
				return false;
		}
		lastFiretruckMs_ = nowMs;
		hasFiretruck_ = true;
		pending_.push_back({ EmergencyServiceKind::Firetruck, firePos, kInvalidEntityId, nowMs });
		return true;
	}

	bool PopNext(EmergencyDispatchRequest &out)
	{
		if(pending_.empty())
			return false;
		out = pending_.front();
		pending_.erase(pending_.begin());
		return true;
	}

	size_t PendingCount() const { return pending_.size(); }

private:
	std::vector<EmergencyDispatchRequest> pending_;
	uint32_t lastAmbulanceMs_ = 0;
	uint32_t lastFiretruckMs_ = 0;
	bool hasAmbulance_ = false;
	bool hasFiretruck_ = false;
};

// ============================================================================
// V3 Distributed Pure Wanted-Level Arithmetic (PlanWanted + Peer Hold)
// ============================================================================
// Every client runs native singleplayer CWanted + CCopPed + CRoadBlocks + CHeli.
// PlanWanted decides when to write a floor into local CPlayerPed::SetWantedLevel
// without resetting accumulated chaos, preventing shared-mode deadlocks via
// `isBorrowed` and preventing stale 40 ms snapshots from undoing Pay'n'Spray /
// Bribe / death clears via the 3-second WantedPeerHold cap.

constexpr uint32_t kWantedHoldMs = 3000u;

struct WantedPeerHold {
	uint8_t heldCap = 6;
	uint8_t reportedWhenHeld = 0;
	uint32_t expiresAtMs = 0;
	bool active = false;
};

inline void HoldWantedPeer(WantedPeerHold &hold, uint8_t peerCurrentReportedStars,
                           uint8_t newLocalTargetStars, uint32_t nowMs)
{
	if(peerCurrentReportedStars > newLocalTargetStars){
		hold.heldCap = newLocalTargetStars;
		hold.reportedWhenHeld = peerCurrentReportedStars;
		hold.expiresAtMs = nowMs + kWantedHoldMs;
		hold.active = true;
	}
}

inline uint8_t CountedWantedLevel(WantedPeerHold &hold, uint8_t peerReportedStars, uint32_t nowMs)
{
	if(!hold.active)
		return peerReportedStars;
	if(peerReportedStars < hold.reportedWhenHeld || nowMs >= hold.expiresAtMs){
		hold.active = false;
		return peerReportedStars;
	}
	return std::min(peerReportedStars, hold.heldCap);
}

struct WantedPlanInput {
	WantedPolicy policy = WantedPolicy::PerPlayer;
	uint8_t engineStars = 0;
	uint8_t lastAppliedStars = 0;
	uint8_t ownEarnedStars = 0;
	uint8_t maxWantedStars = 6;
	uint8_t vehicleCoOccupantMaxStars = 0;   // Used in PerPlayer (GTA Online shared-car rule)
	uint8_t sessionNonBorrowedMaxStars = 0;  // Used in SharedCoop (excludes borrowers to break deadlock)
};

struct WantedPlanOutput {
	uint8_t targetStars = 0;
	uint8_t newOwnEarnedStars = 0;
	uint8_t newAppliedStars = 0;
	bool shouldWriteEngine = false;
	bool isBorrowed = false;
};

inline WantedPlanOutput PlanWanted(const WantedPlanInput &in)
{
	const uint8_t cap = std::clamp<uint8_t>(in.maxWantedStars, 1u, 6u);
	const uint8_t engine = std::min<uint8_t>(in.engineStars, 6u);
	uint8_t own = std::min<uint8_t>(in.ownEarnedStars, cap);

	// Re-read own earned stars ONLY when the local engine moved away from what we last wrote.
	if(engine > in.lastAppliedStars){
		own = std::min<uint8_t>(engine, cap); // Local crime raised stars
	}else if(engine < in.lastAppliedStars){
		own = std::min<uint8_t>(own, engine); // Death, bust, bribe, or respray lowered stars (never raises own!)
	}

	uint8_t floorStars = 0;
	if(in.policy == WantedPolicy::PerPlayer){
		floorStars = std::min<uint8_t>(in.vehicleCoOccupantMaxStars, cap);
	}else if(in.policy == WantedPolicy::SharedCoop){
		floorStars = std::min<uint8_t>(in.sessionNonBorrowedMaxStars, cap);
	}

	const uint8_t target = (in.policy == WantedPolicy::Disabled)
		? 0u
		: std::min<uint8_t>(std::max<uint8_t>(own, floorStars), cap);

	WantedPlanOutput out{};
	out.targetStars = target;
	out.shouldWriteEngine = (target != engine);
	out.newAppliedStars = target;
	if(in.policy == WantedPolicy::PerPlayer){
		// In PerPlayer, a star adopted from sharing a car becomes yours so police don't abort when you exit.
		out.newOwnEarnedStars = target;
		out.isBorrowed = false;
	}else if(in.policy == WantedPolicy::SharedCoop){
		out.newOwnEarnedStars = own;
		out.isBorrowed = (target > own);
	}else{
		out.newOwnEarnedStars = 0u;
		out.isBorrowed = false;
	}
	return out;
}

inline Vec3 GetNearestPoliceStationSpawn(const Vec3 &pos)
{
	// Authentic GTA III Police Station release points:
	// Portland View, Torrington (Staunton Island), Pike Creek (Shoreside Vale)
	static constexpr std::array<Vec3, 3> kStations = {{
		{ 1142.8f, -675.2f, 14.9f },
		{ 340.5f,  -1123.5f, 25.9f },
		{ -1255.0f, -135.5f, 58.8f }
	}};
	Vec3 best = kStations[0];
	float bestD2 = 1e20f;
	for(const Vec3 &s : kStations){
		const float dx = pos.x - s.x;
		const float dy = pos.y - s.y;
		const float d2 = dx * dx + dy * dy;
		if(d2 < bestD2){
			bestD2 = d2;
			best = s;
		}
	}
	return best;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_WANTED_ESCALATION_H
