#pragma once
#ifndef LIBERTYVR_NET_STORY_COOP_H
#define LIBERTYVR_NET_STORY_COOP_H

#include "NetCoopDifficulty.h"
#include "NetCoopDowned.h"
#include "NetProtocol.h"
#include "NetQuantize.h"
#include "monocypher.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace lcvr::net {

enum class CoopMissionPhase : uint8_t {
	FreeRoamBetweenMissions = 0,
	CutscenePlaying = 1,
	MissionActive = 2,
	MissionPassed = 3,
	MissionFailed = 4
};

enum class CoopLeadReason : uint8_t {
	InitialHost = 0,
	DedicatedAutoElect = 1,
	ManualTransfer = 2,
	Failover = 3
};

struct CoopLeadAssignEvent {
	uint8_t leadPlayerId = kInvalidPlayerId;
	uint64_t campaignId = 0;
	CoopLeadReason reason = CoopLeadReason::InitialHost;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(leadPlayerId);
		w.WriteU64(campaignId);
		w.WriteU8(static_cast<uint8_t>(reason));
	}

	bool Decode(ByteReader &r)
	{
		uint8_t rsn = 0;
		if(!r.ReadU8(leadPlayerId) || !r.ReadU64(campaignId) || !r.ReadU8(rsn))
			return false;
		if(rsn > static_cast<uint8_t>(CoopLeadReason::Failover))
			return false;
		reason = static_cast<CoopLeadReason>(rsn);
		return true;
	}
};

struct CoopBuildingSwapEntry {
	Vec3 pos{};
	uint16_t oldModelId = 0;
	uint16_t newModelId = 0;

	void Encode(ByteWriter &w) const
	{
		w.WriteF32(pos.x);
		w.WriteF32(pos.y);
		w.WriteF32(pos.z);
		w.WriteU16(oldModelId);
		w.WriteU16(newModelId);
	}

	bool Decode(ByteReader &r)
	{
		return r.ReadF32(pos.x) && r.ReadF32(pos.y) && r.ReadF32(pos.z) &&
		       r.ReadU16(oldModelId) && r.ReadU16(newModelId);
	}
};

struct CoopHiddenEntityEntry {
	Vec3 pos{};
	uint16_t modelId = 0;

	void Encode(ByteWriter &w) const
	{
		w.WriteF32(pos.x);
		w.WriteF32(pos.y);
		w.WriteF32(pos.z);
		w.WriteU16(modelId);
	}

	bool Decode(ByteReader &r)
	{
		return r.ReadF32(pos.x) && r.ReadF32(pos.y) && r.ReadF32(pos.z) &&
		       r.ReadU16(modelId);
	}
};

struct CoopMissionObjectEntry {
	uint16_t modelId = 0;
	Vec3 pos{};
	Quat rot{ 0.0f, 0.0f, 0.0f, 1.0f };
	uint8_t flags = 1u; // bit 0: visible

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(modelId);
		w.WriteF32(pos.x);
		w.WriteF32(pos.y);
		w.WriteF32(pos.z);
		w.WriteF32(rot.x);
		w.WriteF32(rot.y);
		w.WriteF32(rot.z);
		w.WriteF32(rot.w);
		w.WriteU8(flags);
	}

	bool Decode(ByteReader &r)
	{
		return r.ReadU16(modelId) &&
		       r.ReadF32(pos.x) && r.ReadF32(pos.y) && r.ReadF32(pos.z) &&
		       r.ReadF32(rot.x) && r.ReadF32(rot.y) && r.ReadF32(rot.z) && r.ReadF32(rot.w) &&
		       r.ReadU8(flags);
	}
};

struct CoopMissionStateSnapshot {
	static constexpr size_t kMaxBuildingSwaps = 25u;
	static constexpr size_t kMaxHiddenEntities = 20u;
	static constexpr size_t kMaxMissionObjects = 32u;
	CoopMissionPhase phase = CoopMissionPhase::FreeRoamBetweenMissions;
	uint16_t missionSeq = 0;
	std::string missionTitle;
	std::string objectiveText;
	uint32_t timerMs = 0;
	bool timerActive = false;
	uint16_t counterValue = 0;
	uint16_t counterMax = 0;
	std::string counterLabel;
	// Bits 0..2: Callahan Bridge repaired, Porter Tunnel open, Shoreside Lift Bridge open
	uint8_t islandUnlockMask = 0;
	uint32_t buildingSwapHash = 0;
	uint8_t sharedLivesRemaining = 3;
	uint8_t sharedLivesMax = 3;
	uint16_t hiddenPackagesCollected = 0;
	// Active story special character model names loaded on Lead into MI_SPECIAL01..04 (e.g. "misty", "eight", "luigi")
	std::array<std::string, 4> specialCharNames{};
	// True when Lead's MI_PLAYER is currently "playerp" (orange prison jumpsuit during Give Me Liberty)
	bool leadWearingPrisonOutfit = false;
	// True while Lead's CGame::playingIntro is active (blocks non-lead bridge traffic spawns between BET & JB)
	bool leadPlayingIntro = false;
	// Active SWAP_NEAREST_BUILDING_MODEL & hidden-entity entries (e.g. Luigi's Club door, Callahan Bridge)
	std::vector<CoopBuildingSwapEntry> buildingSwaps;
	std::vector<CoopHiddenEntityEntry> hiddenEntities;
	// Active MISSION_OBJECT props spawned by Lead's main.scm (bridge debris, roadblocks, mission props)
	uint32_t missionObjectsHash = 0;
	std::vector<CoopMissionObjectEntry> missionObjects;
	// Monotonic sequence bumped when Listen-Host reloads the Story Co-op world in-session
	// (New Game or Load Save) without shutting down the server or disconnecting peers.
	uint16_t worldReloadSeq = 0;
	bool worldReloadIsNewGame = false;
	// Active CPager text on Lead (replicated to non-lead CUserDisplay::Pager)
	std::string pagerText;
	// Monotonic sequence bumped for each distinct native CPager message on Lead
	// (0 when no pager is active); prevents non-lead peers from ever repeating a pager.
	uint16_t pagerSeq = 0;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(static_cast<uint8_t>(phase));
		w.WriteU16(missionSeq);
		w.WriteString(missionTitle, 48);
		w.WriteString(objectiveText, 240);
		w.WriteU32(timerMs);
		w.WriteU8(timerActive ? 1u : 0u);
		w.WriteU16(counterValue);
		w.WriteU16(counterMax);
		w.WriteString(counterLabel, 24);
		w.WriteU8(islandUnlockMask);
		w.WriteU32(buildingSwapHash);
		w.WriteU8(sharedLivesRemaining);
		w.WriteU8(sharedLivesMax);
		w.WriteU16(hiddenPackagesCollected);
		for(size_t i = 0; i < 4; ++i)
			w.WriteString(specialCharNames[i], 15);
		const uint8_t leadFlags =
			(leadWearingPrisonOutfit ? 1u : 0u) |
			(leadPlayingIntro ? 2u : 0u);
		w.WriteU8(leadFlags);
		const uint8_t bsc = static_cast<uint8_t>(std::min(buildingSwaps.size(), kMaxBuildingSwaps));
		w.WriteU8(bsc);
		for(uint8_t i = 0; i < bsc; ++i)
			buildingSwaps[i].Encode(w);
		const uint8_t hec = static_cast<uint8_t>(std::min(hiddenEntities.size(), kMaxHiddenEntities));
		w.WriteU8(hec);
		for(uint8_t i = 0; i < hec; ++i)
			hiddenEntities[i].Encode(w);
		w.WriteU32(missionObjectsHash);
		const uint8_t moc = static_cast<uint8_t>(std::min(missionObjects.size(), kMaxMissionObjects));
		w.WriteU8(moc);
		for(uint8_t i = 0; i < moc; ++i)
			missionObjects[i].Encode(w);
		w.WriteU16(worldReloadSeq);
		w.WriteU8(worldReloadIsNewGame ? 1u : 0u);
		w.WriteString(pagerText, 192);
		w.WriteU16(pagerSeq);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t ph = 0, tAct = 0;
		if(!r.ReadU8(ph) || !r.ReadU16(missionSeq) ||
		   !r.ReadString(missionTitle, 48) || !r.ReadString(objectiveText, 240) ||
		   !r.ReadU32(timerMs) || !r.ReadU8(tAct) ||
		   !r.ReadU16(counterValue) || !r.ReadU16(counterMax) ||
		   !r.ReadString(counterLabel, 24) || !r.ReadU8(islandUnlockMask) ||
		   !r.ReadU32(buildingSwapHash) || !r.ReadU8(sharedLivesRemaining) ||
		   !r.ReadU8(sharedLivesMax) || !r.ReadU16(hiddenPackagesCollected))
			return false;
		if(ph > static_cast<uint8_t>(CoopMissionPhase::MissionFailed))
			return false;
		for(size_t i = 0; i < 4; ++i){
			if(r.Remaining() > 0){
				if(!r.ReadString(specialCharNames[i], 15))
					return false;
			}else{
				specialCharNames[i].clear();
			}
		}
		leadWearingPrisonOutfit = false;
		leadPlayingIntro = false;
		buildingSwaps.clear();
		hiddenEntities.clear();
		missionObjectsHash = 0;
		missionObjects.clear();
		worldReloadSeq = 0;
		worldReloadIsNewGame = false;
		pagerText.clear();
		pagerSeq = 0;
		if(r.Remaining() >= 1){
			uint8_t leadFlags = 0;
			if(!r.ReadU8(leadFlags))
				return false;
			leadWearingPrisonOutfit = (leadFlags & 1u) != 0u;
			leadPlayingIntro = (leadFlags & 2u) != 0u;
		}
		if(r.Remaining() >= 2){
			uint8_t bsc = 0;
			if(!r.ReadU8(bsc) || bsc > kMaxBuildingSwaps)
				return false;
			buildingSwaps.reserve(bsc);
			for(uint8_t i = 0; i < bsc; ++i){
				CoopBuildingSwapEntry bs{};
				if(!bs.Decode(r))
					return false;
				buildingSwaps.push_back(bs);
			}
			uint8_t hec = 0;
			if(!r.ReadU8(hec) || hec > kMaxHiddenEntities)
				return false;
			hiddenEntities.reserve(hec);
			for(uint8_t i = 0; i < hec; ++i){
				CoopHiddenEntityEntry he{};
				if(!he.Decode(r))
					return false;
				hiddenEntities.push_back(he);
			}
			if(r.Remaining() >= 5){
				uint8_t moc = 0;
				if(!r.ReadU32(missionObjectsHash) || !r.ReadU8(moc) || moc > kMaxMissionObjects)
					return false;
				missionObjects.reserve(moc);
				for(uint8_t i = 0; i < moc; ++i){
					CoopMissionObjectEntry mo{};
					if(!mo.Decode(r))
						return false;
					missionObjects.push_back(mo);
				}
				if(r.Remaining() >= 3){
					uint8_t isNew = 0;
					if(!r.ReadU16(worldReloadSeq) || !r.ReadU8(isNew))
						return false;
					worldReloadIsNewGame = (isNew != 0u);
					if(r.Remaining() >= 1){
						if(!r.ReadString(pagerText, 192))
							return false;
						if(r.Remaining() >= 2){
							if(!r.ReadU16(pagerSeq))
								return false;
						}
					}
				}
			}
		}
		phase = static_cast<CoopMissionPhase>(ph);
		timerActive = (tAct != 0u);
		return true;
	}
};

enum class CoopBlipKind : uint8_t {
	Coord = 0,
	Entity = 1,
	MissionCorona = 2
};

struct CoopMissionBlipEntry {
	uint8_t blipIndex = 0;
	CoopBlipKind kind = CoopBlipKind::Coord;
	uint16_t linkedNetId = kInvalidEntityId;
	Vec3 pos{};
	uint8_t colour = 0;
	uint8_t sprite = 0;
	uint8_t displayMode = 3; // BLIP_DISPLAY_BOTH
	bool bright = true;
	float coronaRadius = 0.0f;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(blipIndex);
		w.WriteU8(static_cast<uint8_t>(kind));
		w.WriteU16(linkedNetId);
		w.WriteF32(pos.x);
		w.WriteF32(pos.y);
		w.WriteF32(pos.z);
		w.WriteU8(colour);
		w.WriteU8(sprite);
		w.WriteU8(displayMode);
		w.WriteU8(bright ? 1u : 0u);
		w.WriteF32(coronaRadius);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t k = 0, br = 0;
		if(!r.ReadU8(blipIndex) || !r.ReadU8(k) || !r.ReadU16(linkedNetId) ||
		   !r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z) ||
		   !r.ReadU8(colour) || !r.ReadU8(sprite) || !r.ReadU8(displayMode) ||
		   !r.ReadU8(br) || !r.ReadF32(coronaRadius))
			return false;
		if(k > static_cast<uint8_t>(CoopBlipKind::MissionCorona))
			return false;
		kind = static_cast<CoopBlipKind>(k);
		bright = (br != 0u);
		return true;
	}
};

enum class CoopWorldMarkerKind : uint8_t {
	ObjectiveBlue = 0,     // HighlightImportantArea glowing blue ring
	MissionStartPurple = 1 // ADD_SPHERE / mission-start glowing purple cylinder
};

struct CoopMissionMarkerEntry {
	Vec3 pos{};
	float radius = 2.0f;
	CoopWorldMarkerKind kind = CoopWorldMarkerKind::ObjectiveBlue;

	void Encode(ByteWriter &w) const
	{
		w.WriteF32(pos.x);
		w.WriteF32(pos.y);
		w.WriteF32(pos.z);
		w.WriteF32(radius);
		w.WriteU8(static_cast<uint8_t>(kind));
	}

	bool Decode(ByteReader &r)
	{
		uint8_t k = 0;
		if(!r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z) ||
		   !r.ReadF32(radius) || !r.ReadU8(k))
			return false;
		if(k > static_cast<uint8_t>(CoopWorldMarkerKind::MissionStartPurple))
			return false;
		kind = static_cast<CoopWorldMarkerKind>(k);
		return true;
	}
};

struct CoopMissionBlipBatch {
	static constexpr size_t kMaxBlips = 24u;
	static constexpr size_t kMaxMarkers = 12u;
	uint16_t missionSeq = 0;
	std::vector<CoopMissionBlipEntry> blips;
	std::vector<CoopMissionMarkerEntry> markers;

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(missionSeq);
		const uint8_t count = static_cast<uint8_t>(std::min(blips.size(), kMaxBlips));
		w.WriteU8(count);
		for(uint8_t i = 0; i < count; ++i)
			blips[i].Encode(w);
		const uint8_t mcount = static_cast<uint8_t>(std::min(markers.size(), kMaxMarkers));
		w.WriteU8(mcount);
		for(uint8_t i = 0; i < mcount; ++i)
			markers[i].Encode(w);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t count = 0;
		if(!r.ReadU16(missionSeq) || !r.ReadU8(count))
			return false;
		if(count > kMaxBlips)
			return false;
		blips.clear();
		blips.reserve(count);
		for(uint8_t i = 0; i < count; ++i){
			CoopMissionBlipEntry e{};
			if(!e.Decode(r)) return false;
			blips.push_back(e);
		}
		markers.clear();
		if(r.Remaining() > 0){
			uint8_t mcount = 0;
			if(!r.ReadU8(mcount) || mcount > kMaxMarkers)
				return false;
			markers.reserve(mcount);
			for(uint8_t i = 0; i < mcount; ++i){
				CoopMissionMarkerEntry m{};
				if(!m.Decode(r)) return false;
				markers.push_back(m);
			}
		}
		return true;
	}
};

enum class CoopCutsceneAction : uint8_t {
	Start = 0,
	Tick = 1,
	SkipVote = 2,
	EndAndRegroup = 3
};

struct CoopCutsceneActorEntry {
	uint16_t modelId = 0;
	uint8_t isHead = 0;
	int8_t parentIdx = -1;
	std::string modelName;
	std::string animName;

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(modelId);
		w.WriteU8(isHead);
		w.WriteI8(parentIdx);
		w.WriteString(modelName, 23);
		w.WriteString(animName, 23);
	}

	bool Decode(ByteReader &r)
	{
		return r.ReadU16(modelId) && r.ReadU8(isHead) && r.ReadI8(parentIdx) &&
		       r.ReadString(modelName, 23) && r.ReadString(animName, 23);
	}
};

struct CoopCutsceneDoorState {
	uint16_t modelId = 0;
	Vec3 pos{};
	float headingRad = 0.0f;

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(modelId);
		w.WriteF32(pos.x);
		w.WriteF32(pos.y);
		w.WriteF32(pos.z);
		w.WriteF32(headingRad);
	}

	bool Decode(ByteReader &r)
	{
		return r.ReadU16(modelId) &&
		       r.ReadF32(pos.x) && r.ReadF32(pos.y) && r.ReadF32(pos.z) &&
		       r.ReadF32(headingRad);
	}
};

struct CoopCutsceneSyncEvent {
	static constexpr size_t kMaxActors = 32u;
	static constexpr size_t kMaxDoors = 8u;
	CoopCutsceneAction action = CoopCutsceneAction::Start;
	std::string cutsceneName;
	uint32_t cutsceneTimeMs = 0;
	Vec3 regroupPos{};
	float regroupHeadingRad = 0.0f;
	uint8_t skipVoteMask = 0;
	uint8_t requiredVotes = 1;
	uint8_t senderPlayerId = kInvalidPlayerId;
	// Full cutscene replication payload (populated for Start):
	Vec3 cutsceneOffset{};
	int8_t currLevel = 1; // Lead's CGame::currLevel (Portland=1, Staunton=2, Shoreside=3)
	Vec3 camStartPos{};   // Lead's initial cutscene camera world position for exact island streaming
	std::array<std::string, 4> specialModelNames{}; // MI_SPECIAL01..04
	std::array<std::string, 5> cutObjModelNames{};  // MI_CUTOBJ01..05
	std::vector<CoopCutsceneActorEntry> actors;
	std::vector<CoopCutsceneDoorState> doors;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(static_cast<uint8_t>(action));
		w.WriteString(cutsceneName, 16);
		w.WriteU32(cutsceneTimeMs);
		w.WriteF32(regroupPos.x);
		w.WriteF32(regroupPos.y);
		w.WriteF32(regroupPos.z);
		w.WriteF32(regroupHeadingRad);
		w.WriteU8(skipVoteMask);
		w.WriteU8(requiredVotes);
		w.WriteU8(senderPlayerId);
		w.WriteF32(cutsceneOffset.x);
		w.WriteF32(cutsceneOffset.y);
		w.WriteF32(cutsceneOffset.z);
		for(size_t i = 0; i < 4; ++i)
			w.WriteString(specialModelNames[i], 15);
		for(size_t i = 0; i < 5; ++i)
			w.WriteString(cutObjModelNames[i], 15);
		const uint8_t ac = static_cast<uint8_t>(std::min(actors.size(), kMaxActors));
		w.WriteU8(ac);
		for(uint8_t i = 0; i < ac; ++i)
			actors[i].Encode(w);
		w.WriteI8(currLevel);
		const uint8_t dc = static_cast<uint8_t>(std::min(doors.size(), kMaxDoors));
		w.WriteU8(dc);
		for(uint8_t i = 0; i < dc; ++i)
			doors[i].Encode(w);
		w.WriteF32(camStartPos.x);
		w.WriteF32(camStartPos.y);
		w.WriteF32(camStartPos.z);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t act = 0;
		if(!r.ReadU8(act) || !r.ReadString(cutsceneName, 16) || !r.ReadU32(cutsceneTimeMs) ||
		   !r.ReadF32(regroupPos.x) || !r.ReadF32(regroupPos.y) || !r.ReadF32(regroupPos.z) ||
		   !r.ReadF32(regroupHeadingRad) || !r.ReadU8(skipVoteMask) ||
		   !r.ReadU8(requiredVotes) || !r.ReadU8(senderPlayerId))
			return false;
		if(act > static_cast<uint8_t>(CoopCutsceneAction::EndAndRegroup))
			return false;
		action = static_cast<CoopCutsceneAction>(act);
		actors.clear();
		doors.clear();
		currLevel = 1;
		camStartPos = {};
		if(r.Remaining() >= 12){
			if(!r.ReadF32(cutsceneOffset.x) || !r.ReadF32(cutsceneOffset.y) || !r.ReadF32(cutsceneOffset.z))
				return false;
			for(size_t i = 0; i < 4; ++i){
				if(!r.ReadString(specialModelNames[i], 15))
					return false;
			}
			for(size_t i = 0; i < 5; ++i){
				if(!r.ReadString(cutObjModelNames[i], 15))
					return false;
			}
			uint8_t ac = 0;
			if(!r.ReadU8(ac) || ac > kMaxActors)
				return false;
			actors.reserve(ac);
			for(uint8_t i = 0; i < ac; ++i){
				CoopCutsceneActorEntry ae{};
				if(!ae.Decode(r))
					return false;
				actors.push_back(std::move(ae));
			}
			if(r.Remaining() >= 2){
				uint8_t dc = 0;
				if(!r.ReadI8(currLevel) || !r.ReadU8(dc) || dc > kMaxDoors)
					return false;
				doors.reserve(dc);
				for(uint8_t i = 0; i < dc; ++i){
					CoopCutsceneDoorState ds{};
					if(!ds.Decode(r))
						return false;
					doors.push_back(ds);
				}
				if(r.Remaining() >= 12){
					if(!r.ReadF32(camStartPos.x) || !r.ReadF32(camStartPos.y) || !r.ReadF32(camStartPos.z))
						return false;
				}
			}
		}
		return true;
	}
};

struct CoopScriptedCameraState {
	bool active = false;
	Vec3 pos{};
	Vec3 forward{ 0.0f, 1.0f, 0.0f };
	Vec3 up{ 0.0f, 0.0f, 1.0f };
	float fovDeg = 70.0f;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(active ? 1u : 0u);
		if(active){
			w.WriteF32(pos.x); w.WriteF32(pos.y); w.WriteF32(pos.z);
			w.WriteF32(forward.x); w.WriteF32(forward.y); w.WriteF32(forward.z);
			w.WriteF32(up.x); w.WriteF32(up.y); w.WriteF32(up.z);
			w.WriteF32(fovDeg);
		}
	}

	bool Decode(ByteReader &r)
	{
		uint8_t a = 0;
		if(!r.ReadU8(a))
			return false;
		active = (a != 0u);
		if(active){
			if(!r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z) ||
			   !r.ReadF32(forward.x) || !r.ReadF32(forward.y) || !r.ReadF32(forward.z) ||
			   !r.ReadF32(up.x) || !r.ReadF32(up.y) || !r.ReadF32(up.z) ||
			   !r.ReadF32(fovDeg))
				return false;
			if(!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
				return false;
		}
		return true;
	}
};

struct VehicleNpcPassengersPacket {
	uint16_t vehicleNetId = kInvalidEntityId;
	std::array<uint16_t, 3> passengerModels{ 0u, 0u, 0u }; // seats 1..3 (0 = empty)
	uint8_t deadMask = 0;    // bit 0..2 = seat 1..3 NPC dead
	uint8_t missionMask = 0; // bit 0..2 = seat 1..3 NPC is MISSION_CHAR

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(vehicleNetId);
		w.WriteU16(passengerModels[0]);
		w.WriteU16(passengerModels[1]);
		w.WriteU16(passengerModels[2]);
		w.WriteU8(deadMask);
		w.WriteU8(missionMask);
	}

	bool Decode(ByteReader &r)
	{
		return r.ReadU16(vehicleNetId) &&
		       r.ReadU16(passengerModels[0]) &&
		       r.ReadU16(passengerModels[1]) &&
		       r.ReadU16(passengerModels[2]) &&
		       r.ReadU8(deadMask) &&
		       r.ReadU8(missionMask);
	}
};

enum class CoopObjectiveTriggerKind : uint8_t {
	MissionPickupCollected = 0,
	MissionGarageEntered = 1,
	MissionCoronaReached = 2,
	MissionVehicleInteracted = 3,
	DownedReported = 4,
	BustedReported = 5,
	ReviveHoldPulse = 6,
	RequestLeadTransfer = 7,
	PlayerProfileSync = 8,
	CrewWarpToCoord = 9,
	MissionObjectDamaged = 10,
	CutsceneVehicleYield = 11
};

struct CoopObjectiveTriggerEvent {
	CoopObjectiveTriggerKind kind = CoopObjectiveTriggerKind::MissionPickupCollected;
	uint8_t senderPlayerId = kInvalidPlayerId;
	uint8_t auxByte = 0;      // e.g. targetPlayerId for revive/lead-transfer, garageIndex, etc.
	uint16_t entityNetId = kInvalidEntityId;
	uint16_t modelIndex = 0;
	Vec3 pos{};
	// Optional player profile fields for PlayerProfileSync (sidecar persistence)
	int32_t money = 0;
	uint8_t health = 100;
	uint8_t armour = 0;
	uint16_t weaponMask = 0;
	uint16_t avatarId = 0;
	std::array<uint16_t, 13> weaponAmmo{};

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(static_cast<uint8_t>(kind));
		w.WriteU8(senderPlayerId);
		w.WriteU8(auxByte);
		w.WriteU16(entityNetId);
		w.WriteU16(modelIndex);
		w.WriteF32(pos.x);
		w.WriteF32(pos.y);
		w.WriteF32(pos.z);
		w.WriteU32(static_cast<uint32_t>(money));
		w.WriteU8(health);
		w.WriteU8(armour);
		w.WriteU16(weaponMask);
		if(kind == CoopObjectiveTriggerKind::PlayerProfileSync){
			w.WriteU16(avatarId);
			for(uint16_t a : weaponAmmo)
				w.WriteU16(a);
		}
	}

	bool Decode(ByteReader &r)
	{
		uint8_t k = 0;
		uint32_t rawMoney = 0;
		if(!r.ReadU8(k) || !r.ReadU8(senderPlayerId) || !r.ReadU8(auxByte) ||
		   !r.ReadU16(entityNetId) || !r.ReadU16(modelIndex) ||
		   !r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z) ||
		   !r.ReadU32(rawMoney) || !r.ReadU8(health) || !r.ReadU8(armour) || !r.ReadU16(weaponMask))
			return false;
		if(k > static_cast<uint8_t>(CoopObjectiveTriggerKind::CutsceneVehicleYield))
			return false;
		kind = static_cast<CoopObjectiveTriggerKind>(k);
		money = static_cast<int32_t>(rawMoney);
		avatarId = 0;
		weaponAmmo.fill(0u);
		if(kind == CoopObjectiveTriggerKind::PlayerProfileSync && r.Remaining() >= 28u){
			if(!r.ReadU16(avatarId))
				return false;
			for(size_t i = 0; i < weaponAmmo.size(); ++i){
				if(!r.ReadU16(weaponAmmo[i]))
					return false;
			}
		}
		return true;
	}
};

enum class CoopMoneyReason : uint8_t {
	MissionPayout = 0,
	HiddenPackage = 1,
	SideBonus = 2,
	ImportExportBonus = 3,
	ProfileRestore = 4
};

struct CoopMoneyNotification {
	int32_t deltaOrAmount = 0;
	CoopMoneyReason reason = CoopMoneyReason::MissionPayout;
	uint8_t targetPlayerId = kInvalidPlayerId; // kInvalidPlayerId = broadcast to all crew
	std::string label;

	void Encode(ByteWriter &w) const
	{
		w.WriteU32(static_cast<uint32_t>(deltaOrAmount));
		w.WriteU8(static_cast<uint8_t>(reason));
		w.WriteU8(targetPlayerId);
		w.WriteString(label, 48);
	}

	bool Decode(ByteReader &r)
	{
		uint32_t raw = 0;
		uint8_t rsn = 0;
		if(!r.ReadU32(raw) || !r.ReadU8(rsn) || !r.ReadU8(targetPlayerId) || !r.ReadString(label, 48))
			return false;
		if(rsn > static_cast<uint8_t>(CoopMoneyReason::ProfileRestore))
			return false;
		deltaOrAmount = static_cast<int32_t>(raw);
		reason = static_cast<CoopMoneyReason>(rsn);
		return true;
	}
};

struct CoopStoredCarEntry {
	uint8_t hideoutIndex = 0; // 0=Portland, 1=Staunton, 2=Shoreside
	uint8_t slotIndex = 0;
	uint16_t modelId = 0;
	uint8_t colour1 = 0xFFu;
	uint8_t colour2 = 0xFFu;
	int8_t extra0 = -2;
	int8_t extra1 = -2;
	uint8_t bombType = 0;
	uint8_t flags = 0; // bit0=bulletProof, bit1=fireProof, bit2=explosionProof, bit3=collisionProof, bit4=meleeProof

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(hideoutIndex);
		w.WriteU8(slotIndex);
		w.WriteU16(modelId);
		w.WriteU8(colour1);
		w.WriteU8(colour2);
		w.WriteI8(extra0);
		w.WriteI8(extra1);
		w.WriteU8(bombType);
		w.WriteU8(flags);
	}

	bool Decode(ByteReader &r)
	{
		return r.ReadU8(hideoutIndex) && r.ReadU8(slotIndex) && r.ReadU16(modelId) &&
		       r.ReadU8(colour1) && r.ReadU8(colour2) && r.ReadI8(extra0) &&
		       r.ReadI8(extra1) && r.ReadU8(bombType) && r.ReadU8(flags);
	}
};

struct CoopHideoutGarageSnapshot {
	static constexpr size_t kMaxStoredCars = 12u;
	uint32_t importExportBitmask0 = 0; // Portland IE garage collected bitmask
	uint32_t importExportBitmask1 = 0; // Shoreside IE garage collected bitmask
	uint32_t craneBitmask = 0;         // Portland Harbor crane collected bitmask
	std::vector<CoopStoredCarEntry> storedCars;

	void Encode(ByteWriter &w) const
	{
		w.WriteU32(importExportBitmask0);
		w.WriteU32(importExportBitmask1);
		w.WriteU32(craneBitmask);
		const uint8_t count = static_cast<uint8_t>(std::min(storedCars.size(), kMaxStoredCars));
		w.WriteU8(count);
		for(uint8_t i = 0; i < count; ++i)
			storedCars[i].Encode(w);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t count = 0;
		if(!r.ReadU32(importExportBitmask0) || !r.ReadU32(importExportBitmask1) ||
		   !r.ReadU32(craneBitmask) || !r.ReadU8(count))
			return false;
		if(count > kMaxStoredCars)
			return false;
		storedCars.clear();
		storedCars.reserve(count);
		for(uint8_t i = 0; i < count; ++i){
			CoopStoredCarEntry e{};
			if(!e.Decode(r)) return false;
			storedCars.push_back(e);
		}
		return true;
	}
};

// ============================================================================
// Chunked, BLAKE2b-256 Verified Co-op Save Mirror Transfer (MTU-safe <= 960 B)
// ============================================================================
constexpr size_t kCoopSaveChunkBytes = 960u;
constexpr uint32_t kCoopSaveMaxBytes = 1048576u; // 1 MiB safety cap (> 806 KB Upstate save)

struct CoopSaveChunkMetaPacket {
	uint32_t transferId = 0;
	uint64_t campaignId = 0;
	bool upstateVariant = false;
	uint32_t totalBytes = 0;
	uint16_t totalChunks = 0;
	std::array<uint8_t, 32> blake2bHash{};
	std::string missionLabel;
	std::string metadataText; // Serialized .coopmeta sidecar (truncated <= 1024 B if huge)

	void Encode(ByteWriter &w) const
	{
		w.WriteU32(transferId);
		w.WriteU64(campaignId);
		w.WriteU8(upstateVariant ? 1u : 0u);
		w.WriteU32(totalBytes);
		w.WriteU16(totalChunks);
		w.WriteBytes(blake2bHash.data(), blake2bHash.size());
		w.WriteString(missionLabel, 48);
		const uint16_t metaLen = static_cast<uint16_t>(std::min<size_t>(metadataText.size(), 1050u));
		w.WriteU16(metaLen);
		if(metaLen > 0u)
			w.WriteBytes(reinterpret_cast<const uint8_t *>(metadataText.data()), metaLen);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t up = 0;
		uint16_t metaLen = 0;
		if(!r.ReadU32(transferId) || !r.ReadU64(campaignId) || !r.ReadU8(up) ||
		   !r.ReadU32(totalBytes) || !r.ReadU16(totalChunks) ||
		   !r.ReadBytes(blake2bHash.data(), blake2bHash.size()) ||
		   !r.ReadString(missionLabel, 48) || !r.ReadU16(metaLen))
			return false;
		if(totalBytes == 0u || totalBytes > kCoopSaveMaxBytes || totalChunks == 0u || metaLen > 1050u)
			return false;
		if(r.Remaining() < metaLen)
			return false;
		metadataText.resize(metaLen);
		if(metaLen > 0u && !r.ReadBytes(reinterpret_cast<uint8_t *>(metadataText.data()), metaLen))
			return false;
		upstateVariant = (up != 0u);
		return true;
	}
};

struct CoopSaveChunkDataPacket {
	uint32_t transferId = 0;
	uint16_t chunkIndex = 0;
	std::vector<uint8_t> bytes;

	void Encode(ByteWriter &w) const
	{
		w.WriteU32(transferId);
		w.WriteU16(chunkIndex);
		const uint16_t len = static_cast<uint16_t>(std::min<size_t>(bytes.size(), kCoopSaveChunkBytes));
		w.WriteU16(len);
		if(len > 0u)
			w.WriteBytes(bytes.data(), len);
	}

	bool Decode(ByteReader &r)
	{
		uint16_t len = 0;
		if(!r.ReadU32(transferId) || !r.ReadU16(chunkIndex) || !r.ReadU16(len))
			return false;
		if(len == 0u || len > kCoopSaveChunkBytes || r.Remaining() < len)
			return false;
		bytes.resize(len);
		return r.ReadBytes(bytes.data(), len);
	}
};

struct CoopSaveChunkAckPacket {
	uint32_t transferId = 0;
	uint8_t playerId = kInvalidPlayerId;
	bool verifiedOk = false;

	void Encode(ByteWriter &w) const
	{
		w.WriteU32(transferId);
		w.WriteU8(playerId);
		w.WriteU8(verifiedOk ? 1u : 0u);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t ok = 0;
		if(!r.ReadU32(transferId) || !r.ReadU8(playerId) || !r.ReadU8(ok))
			return false;
		verifiedOk = (ok != 0u);
		return true;
	}
};

inline std::array<uint8_t, 32> ComputeCoopSaveDigest(const uint8_t *data, size_t len)
{
	std::array<uint8_t, 32> out{};
	crypto_blake2b(out.data(), out.size(), data, len);
	return out;
}

// Reassembles chunked Co-op save mirror transfers and verifies BLAKE2b-256 integrity.
class CoopSaveMirrorAssembler {
public:
	void Reset()
	{
		active_ = false;
		meta_ = CoopSaveChunkMetaPacket{};
		buffer_.clear();
		received_.clear();
		receivedCount_ = 0u;
	}

	bool Begin(const CoopSaveChunkMetaPacket &meta)
	{
		Reset();
		const uint32_t expectedChunks = (meta.totalBytes + kCoopSaveChunkBytes - 1u) / kCoopSaveChunkBytes;
		if(meta.totalBytes == 0u || meta.totalBytes > kCoopSaveMaxBytes ||
		   meta.totalChunks == 0u || meta.totalChunks != expectedChunks)
			return false;
		meta_ = meta;
		buffer_.assign(meta.totalBytes, 0u);
		received_.assign(meta.totalChunks, 0u);
		receivedCount_ = 0u;
		active_ = true;
		return true;
	}

	bool AcceptChunk(const CoopSaveChunkDataPacket &chunk, bool &outComplete, bool &outHashOk)
	{
		outComplete = false;
		outHashOk = false;
		if(!active_ || chunk.transferId != meta_.transferId || chunk.chunkIndex >= meta_.totalChunks)
			return false;
		const size_t offset = static_cast<size_t>(chunk.chunkIndex) * kCoopSaveChunkBytes;
		const size_t expectedLen = std::min(kCoopSaveChunkBytes, buffer_.size() - offset);
		if(chunk.bytes.size() != expectedLen)
			return false;
		std::memcpy(buffer_.data() + offset, chunk.bytes.data(), expectedLen);
		if(received_[chunk.chunkIndex] == 0u){
			received_[chunk.chunkIndex] = 1u;
			++receivedCount_;
		}
		if(receivedCount_ == meta_.totalChunks){
			outComplete = true;
			const auto actualHash = ComputeCoopSaveDigest(buffer_.data(), buffer_.size());
			outHashOk = (crypto_verify32(actualHash.data(), meta_.blake2bHash.data()) == 0);
		}
		return true;
	}

	bool IsActive() const { return active_; }
	const CoopSaveChunkMetaPacket &Meta() const { return meta_; }
	const std::vector<uint8_t> &Buffer() const { return buffer_; }
	uint16_t ReceivedChunks() const { return receivedCount_; }

private:
	bool active_ = false;
	CoopSaveChunkMetaPacket meta_{};
	std::vector<uint8_t> buffer_;
	std::vector<uint8_t> received_;
	uint16_t receivedCount_ = 0u;
};

// Computes safe circular crew regroup positions spaced around the Lead's post-cutscene point.
inline Vec3 ComputeCrewRegroupOffsetPos(const Vec3 &leadPos, float leadHeadingRad, uint8_t slotIndex)
{
	if(slotIndex == 0u)
		return leadPos;
	// Place teammates in a clean semi-circle behind/beside the Lead (~2.0 m radius).
	static constexpr float kOffsetsRad[3] = { 2.35f, -2.35f, 3.14159265f };
	const float ang = leadHeadingRad + kOffsetsRad[(slotIndex - 1u) % 3u];
	const float radius = 2.0f;
	return {
		leadPos.x - std::sin(ang) * radius,
		leadPos.y + std::cos(ang) * radius,
		leadPos.z
	};
}

// Story Co-op proximity retention & vehicle-aware regroup policy constants.
constexpr float kCoopRetainPositionMaxDistMeters = 250.0f;
constexpr float kCoopVehicleRoadSearchRadiusMeters = 65.0f;
constexpr float kCoopVehicleRoadMaxHeightDeltaMeters = 18.0f;

// Oriented 2D corridor + Z band representing a cutscene vehicle's exclusion zone
// (e.g., Joey's garage interior + driveway exit for Cipriani's Chauffeur, or any live
// scripted/widescreen cutscene vehicle trajectory).
struct CoopObstructionZone {
	bool active = false;
	Vec3 center{};
	float forwardX = 0.0f;
	float forwardY = 1.0f;
	float halfWidth = 0.0f;
	float halfLength = 0.0f;
	float minZ = -1000.0f;
	float maxZ = 1000.0f;
};

inline bool IsPointInCoopObstructionZone(const Vec3 &pos, float entityRadiusM, const CoopObstructionZone &zone)
{
	if(!zone.active)
		return false;
	const float pad = std::max(0.0f, entityRadiusM);
	if(pos.z + pad < zone.minZ || pos.z - pad > zone.maxZ)
		return false;
	const float dx = pos.x - zone.center.x;
	const float dy = pos.y - zone.center.y;
	const float along = dx * zone.forwardX + dy * zone.forwardY;
	const float across = dx * zone.forwardY - dy * zone.forwardX;
	return std::fabs(along) <= (zone.halfLength + pad) &&
	       std::fabs(across) <= (zone.halfWidth + pad);
}

// Covers Joey's sealed garage interior (jogarageint / jolightbeams / joeysdoor threshold)
// oriented 45 deg facing Southeast (+0.7071, -0.7071) toward Trenton street (rd_Road1A50).
// Note: Joey's garage uses scripted door objects (joeysdoor) rather than CGarages::aGarages[],
// so non-lead players must never be placed or retained inside this interior box.
inline CoopObstructionZone MakeJoeyGarageInteriorZone()
{
	CoopObstructionZone z{};
	z.active = true;
	z.center = { 1184.5f, -859.0f, 15.0f };
	z.forwardX = 0.70710678f;
	z.forwardY = -0.70710678f;
	z.halfWidth = 11.5f;
	z.halfLength = 10.5f;
	z.minZ = 12.0f;
	z.maxZ = 21.0f;
	return z;
}

inline bool IsPointInsideJoeyGarageInterior(const Vec3 &pos, float entityRadiusM = 0.5f)
{
	return IsPointInCoopObstructionZone(pos, entityRadiusM, MakeJoeyGarageInteriorZone());
}

// Covers Joey's garage interior, doorway (joeysdoor ~1191.4, -867.4), and Southeast driveway
// exit out onto rd_Road1A50 (~1197.8, -879.1) where Toni's Mafia Sentinel drives out in
// Cipriani's Chauffeur.
inline CoopObstructionZone MakeCiprianiChauffeurJoeyGarageCorridor()
{
	CoopObstructionZone z{};
	z.active = true;
	z.center = { 1189.0f, -865.0f, 15.0f };
	z.forwardX = 0.70710678f;
	z.forwardY = -0.70710678f;
	z.halfWidth = 11.5f;
	z.halfLength = 19.5f;
	z.minZ = 12.0f;
	z.maxZ = 21.0f;
	return z;
}

// Builds an oriented corridor along any live scripted/widescreen cutscene vehicle path.
inline CoopObstructionZone MakeScriptedVehicleCorridor(const Vec3 &vehPos,
                                                       const Vec3 &vehForward,
                                                       const Vec3 *destPos = nullptr,
                                                       float halfWidthM = 4.2f,
                                                       float backMarginM = 5.0f,
                                                       float forwardLengthM = 22.0f)
{
	float fx = vehForward.x;
	float fy = vehForward.y;
	float fwdLen = forwardLengthM;
	if(destPos != nullptr){
		const float ddx = destPos->x - vehPos.x;
		const float ddy = destPos->y - vehPos.y;
		const float dlen = std::sqrt(ddx * ddx + ddy * ddy);
		if(dlen >= 2.0f && dlen <= 60.0f){
			fx = ddx / dlen;
			fy = ddy / dlen;
			fwdLen = std::max(forwardLengthM, dlen + 6.0f);
		}
	}
	const float flen = std::sqrt(fx * fx + fy * fy);
	if(flen > 1e-4f){
		fx /= flen;
		fy /= flen;
	}else{
		fx = 0.0f;
		fy = 1.0f;
	}
	const float back = std::max(2.0f, backMarginM);
	const float totalLen = back + fwdLen;
	const float centerOffset = (fwdLen - back) * 0.5f;
	CoopObstructionZone z{};
	z.active = true;
	z.center = { vehPos.x + fx * centerOffset, vehPos.y + fy * centerOffset, vehPos.z };
	z.forwardX = fx;
	z.forwardY = fy;
	z.halfWidth = std::max(2.0f, halfWidthM);
	z.halfLength = totalLen * 0.5f;
	z.minZ = vehPos.z - 3.0f;
	z.maxZ = vehPos.z + 5.0f;
	return z;
}

inline std::string ToLowerAsciiCoop(const std::string &in)
{
	std::string out;
	out.reserve(in.size());
	for(unsigned char ch : in)
		out.push_back(static_cast<char>(std::tolower(ch)));
	return out;
}

// Intro cutscenes (Bank Robbery / Callahan Bridge prison break) always require full regroup.
inline bool IsIntroCutsceneRequiringMandatoryRegroup(const std::string &cutsceneName)
{
	const std::string lower = ToLowerAsciiCoop(cutsceneName);
	return lower == "bet" || lower == "jb";
}

// Matches Cipriani's Chauffeur cutscene/mission identifiers (Joey's 4th mission).
inline bool IsCiprianiChauffeurCutscene(const std::string &cutsceneName, const std::string &missionTitle)
{
	const std::string cn = ToLowerAsciiCoop(cutsceneName);
	if(cn == "j4_eth" || cn == "joey4" || cn == "j4_tbc" || cn.rfind("j4_", 0) == 0)
		return true;
	const std::string mt = ToLowerAsciiCoop(missionTitle);
	if(mt.find("cipriani") != std::string::npos || mt.find("chauffeur") != std::string::npos)
		return true;
	return false;
}

enum class CoopRegroupTriggerReason : uint8_t {
	CutsceneEnd = 0,
	MissionStartNoCutscene = 1,
	CrewWarpToCoord = 2,
	ScriptLeadPromoted = 3,
	CutsceneVehicleObstruction = 4,
	GarageTrapForced = 5,
	IntroOrReloadForced = 6
};

enum class CoopPlayerVehicleRole : uint8_t {
	OnFoot = 0,
	DriverRoadVehicle = 1,
	DriverNonRoadVehicle = 2,
	PassengerInPlayerVehicle = 3,
	PassengerInNpcOrNonRoadVehicle = 4
};

enum class CoopRegroupDecisionKind : uint8_t {
	RetainPosition = 0,
	NudgeClearOfObstructionWithVehicle = 1,
	NudgeClearOfObstructionOnFoot = 2,
	TeleportWithVehicleToRoadNearLead = 3,
	FollowDriverVehicle = 4,
	TeleportOnFootNearLead = 5
};

struct CoopRegroupInput {
	CoopRegroupTriggerReason reason = CoopRegroupTriggerReason::CutsceneEnd;
	CoopPlayerVehicleRole vehicleRole = CoopPlayerVehicleRole::OnFoot;
	Vec3 playerPos{};
	Vec3 leadPos{};
	float maxRetainDistMeters = kCoopRetainPositionMaxDistMeters;
	bool mandatoryIntroOrReload = false;
	bool forcedYield = false;
	bool playerInsideSealedGarage = false;
	CoopObstructionZone obstructionZone{};
	float entityRadiusMeters = 0.8f;
};

inline CoopRegroupDecisionKind DecideCoopNonLeadRegroup(const CoopRegroupInput &in)
{
	if(in.mandatoryIntroOrReload || in.reason == CoopRegroupTriggerReason::IntroOrReloadForced)
		return CoopRegroupDecisionKind::TeleportOnFootNearLead;

	if(in.reason == CoopRegroupTriggerReason::GarageTrapForced){
		if(in.vehicleRole == CoopPlayerVehicleRole::DriverRoadVehicle)
			return CoopRegroupDecisionKind::NudgeClearOfObstructionWithVehicle;
		if(in.vehicleRole == CoopPlayerVehicleRole::PassengerInPlayerVehicle)
			return CoopRegroupDecisionKind::FollowDriverVehicle;
		return CoopRegroupDecisionKind::TeleportOnFootNearLead;
	}

	const float dx = in.playerPos.x - in.leadPos.x;
	const float dy = in.playerPos.y - in.leadPos.y;
	const float maxD = std::max(0.0f, in.maxRetainDistMeters);
	const bool withinRange = (dx * dx + dy * dy) <= (maxD * maxD);
	const bool obstructed =
		(in.reason == CoopRegroupTriggerReason::CutsceneVehicleObstruction) ||
		in.forcedYield ||
		in.playerInsideSealedGarage ||
		IsPointInCoopObstructionZone(in.playerPos, in.entityRadiusMeters, in.obstructionZone);

	if(withinRange){
		if(!obstructed)
			return CoopRegroupDecisionKind::RetainPosition;
		if(in.vehicleRole == CoopPlayerVehicleRole::DriverRoadVehicle)
			return CoopRegroupDecisionKind::NudgeClearOfObstructionWithVehicle;
		if(in.vehicleRole == CoopPlayerVehicleRole::PassengerInPlayerVehicle)
			return CoopRegroupDecisionKind::FollowDriverVehicle;
		return CoopRegroupDecisionKind::NudgeClearOfObstructionOnFoot;
	}

	if(in.vehicleRole == CoopPlayerVehicleRole::DriverRoadVehicle)
		return CoopRegroupDecisionKind::TeleportWithVehicleToRoadNearLead;
	if(in.vehicleRole == CoopPlayerVehicleRole::PassengerInPlayerVehicle)
		return CoopRegroupDecisionKind::FollowDriverVehicle;
	return CoopRegroupDecisionKind::TeleportOnFootNearLead;
}

// Data-free server-side Story Co-op session coordinator state (runs identically in Listen-Host and libertyvr-server).
class StoryCoopCoordinatorState {
public:
	void Reset(uint64_t campaignId = 0, uint8_t sharedLivesMax = 3u)
	{
		campaignId_ = campaignId;
		scriptLeadPlayerId_ = kInvalidPlayerId;
		worldReloadSeq_ = 0u;
		worldReloadIsNewGame_ = false;
		missionState_ = CoopMissionStateSnapshot{};
		missionState_.sharedLivesMax = sharedLivesMax;
		missionState_.sharedLivesRemaining = sharedLivesMax;
		blipBatch_ = CoopMissionBlipBatch{};
		garageSnapshot_ = CoopHideoutGarageSnapshot{};
		cutsceneActive_ = false;
		cutsceneSkipVoteMask_ = 0u;
		downed_.Reset(sharedLivesMax);
	}

	void ResetForWorldReload(uint64_t newCampaignId,
	                         const std::vector<uint8_t> &connectedIds,
	                         uint8_t sharedLivesMax,
	                         bool isNewGame)
	{
		campaignId_ = newCampaignId;
		++worldReloadSeq_;
		if(worldReloadSeq_ == 0u)
			worldReloadSeq_ = 1u;
		worldReloadIsNewGame_ = isNewGame;
		missionState_ = CoopMissionStateSnapshot{};
		missionState_.phase = CoopMissionPhase::FreeRoamBetweenMissions;
		missionState_.sharedLivesMax = sharedLivesMax;
		missionState_.sharedLivesRemaining = sharedLivesMax;
		missionState_.leadPlayingIntro = isNewGame;
		missionState_.worldReloadSeq = worldReloadSeq_;
		missionState_.worldReloadIsNewGame = worldReloadIsNewGame_;
		blipBatch_ = CoopMissionBlipBatch{};
		garageSnapshot_ = CoopHideoutGarageSnapshot{};
		cutsceneActive_ = false;
		cutsceneSkipVoteMask_ = 0u;
		downed_.Reset(sharedLivesMax);
		for(uint8_t pid : connectedIds)
			downed_.AddPlayer(pid);
	}

	uint8_t ScriptLeadPlayerId() const { return scriptLeadPlayerId_; }
	uint64_t CampaignId() const { return campaignId_; }
	void SetCampaignId(uint64_t id) { campaignId_ = id; }

	bool OnPlayerJoined(uint8_t playerId, bool isListenHostLocalZero, CoopLeadAssignEvent &outAssign)
	{
		downed_.AddPlayer(playerId);
		if(scriptLeadPlayerId_ == kInvalidPlayerId || (isListenHostLocalZero && playerId == 0u)){
			scriptLeadPlayerId_ = playerId;
			outAssign.leadPlayerId = playerId;
			outAssign.campaignId = campaignId_;
			outAssign.reason = (isListenHostLocalZero && playerId == 0u)
				? CoopLeadReason::InitialHost
				: CoopLeadReason::DedicatedAutoElect;
			return true;
		}
		return false;
	}

	bool OnPlayerLeft(uint8_t playerId, const std::vector<uint8_t> &remainingPlayerIds,
	                  CoopLeadAssignEvent &outAssign)
	{
		downed_.RemovePlayer(playerId);
		if(playerId != scriptLeadPlayerId_)
			return false;
		scriptLeadPlayerId_ = kInvalidPlayerId;
		if(remainingPlayerIds.empty())
			return false;
		// Deterministic failover to lowest remaining active player ID.
		uint8_t nextLead = remainingPlayerIds[0];
		for(uint8_t id : remainingPlayerIds){
			if(id < nextLead) nextLead = id;
		}
		scriptLeadPlayerId_ = nextLead;
		outAssign.leadPlayerId = nextLead;
		outAssign.campaignId = campaignId_;
		outAssign.reason = CoopLeadReason::Failover;
		return true;
	}

	bool TransferLead(uint8_t newLeadPlayerId, const std::vector<uint8_t> &connectedIds,
	                  CoopLeadAssignEvent &outAssign)
	{
		if(newLeadPlayerId == kInvalidPlayerId || newLeadPlayerId == scriptLeadPlayerId_)
			return false;
		if(std::find(connectedIds.begin(), connectedIds.end(), newLeadPlayerId) == connectedIds.end())
			return false;
		scriptLeadPlayerId_ = newLeadPlayerId;
		outAssign.leadPlayerId = newLeadPlayerId;
		outAssign.campaignId = campaignId_;
		outAssign.reason = CoopLeadReason::ManualTransfer;
		return true;
	}

	void ApplyMissionStateFromLead(const CoopMissionStateSnapshot &snap,
	                               const std::vector<uint8_t> &connectedIds,
	                               uint8_t configuredSharedLives)
	{
		const bool wasActive = (missionState_.phase == CoopMissionPhase::MissionActive);
		const bool nowActive = (snap.phase == CoopMissionPhase::MissionActive);
		missionState_ = snap;
		if(!wasActive && nowActive){
			downed_.BeginMission(connectedIds, configuredSharedLives);
		}else if(wasActive && !nowActive){
			downed_.EndMission();
		}
		missionState_.sharedLivesRemaining = downed_.SharedLivesRemaining();
		missionState_.sharedLivesMax = downed_.SharedLivesMax();
		missionState_.worldReloadSeq = worldReloadSeq_;
		missionState_.worldReloadIsNewGame = worldReloadIsNewGame_;
	}

	void SetBlipBatch(const CoopMissionBlipBatch &batch) { blipBatch_ = batch; }
	const CoopMissionBlipBatch &BlipBatch() const { return blipBatch_; }

	void SetGarageSnapshot(const CoopHideoutGarageSnapshot &g) { garageSnapshot_ = g; }
	const CoopHideoutGarageSnapshot &GarageSnapshot() const { return garageSnapshot_; }

	const CoopMissionStateSnapshot &MissionState() const { return missionState_; }
	CoopMissionStateSnapshot &MutableMissionState() { return missionState_; }
	CoopDownedController &Downed() { return downed_; }
	const CoopDownedController &Downed() const { return downed_; }

	bool RecordCutsceneSkipVote(uint8_t playerId, uint8_t totalPlayers, bool isLead)
	{
		if(playerId >= 8u) return false;
		cutsceneSkipVoteMask_ |= static_cast<uint8_t>(1u << playerId);
		if(isLead)
			return true; // Lead skip immediately advances
		uint8_t votes = 0;
		for(uint8_t b = 0; b < 8u; ++b){
			if(cutsceneSkipVoteMask_ & (1u << b)) ++votes;
		}
		const uint8_t needed = std::max<uint8_t>(1u, static_cast<uint8_t>((totalPlayers / 2u) + 1u));
		return votes >= needed;
	}

	void ResetCutsceneState(bool active)
	{
		cutsceneActive_ = active;
		cutsceneSkipVoteMask_ = 0u;
	}

	uint8_t CutsceneSkipVoteMask() const { return cutsceneSkipVoteMask_; }
	bool CutsceneActive() const { return cutsceneActive_; }

private:
	uint64_t campaignId_ = 0;
	uint8_t scriptLeadPlayerId_ = kInvalidPlayerId;
	uint16_t worldReloadSeq_ = 0;
	bool worldReloadIsNewGame_ = false;
	CoopMissionStateSnapshot missionState_{};
	CoopMissionBlipBatch blipBatch_{};
	CoopHideoutGarageSnapshot garageSnapshot_{};
	bool cutsceneActive_ = false;
	uint8_t cutsceneSkipVoteMask_ = 0u;
	CoopDownedController downed_{};
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_STORY_COOP_H
