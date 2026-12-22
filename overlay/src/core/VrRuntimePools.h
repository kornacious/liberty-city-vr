#pragma once
#ifndef LIBERTYVR_VR_RUNTIME_POOLS_H
#define LIBERTYVR_VR_RUNTIME_POOLS_H

#include <algorithm>
#include <cstdint>
#include "VrSettingsStore.h"
#include "WorldSession.h"

namespace VrRuntimePools {

// Startup-configurable heap pool capacities (Fastman92-style).
// Keeps compile-time save-coupled tables untouched so Classic and Upstate save
// binary layouts remain 100% compatible while allowing users and mods to raise
// vehicle, ped, object, dummy, building, and ptrnode headroom safely at launch.
struct PoolLimits {
	int32_t ptrNodes = 50000;
	int32_t entryInfos = 12000;
	int32_t peds = 220;
	int32_t vehicles = 160;
	int32_t buildings = 7000;
	int32_t treadables = 1214;
	int32_t objects = 460;
	int32_t dummies = 3400;
	int32_t audioScriptObjects = 256;
	int32_t cutsceneObjects = 50;
};

struct Clamps {
	static constexpr int32_t kMaxPtrNodes = 250000;
	static constexpr int32_t kMaxEntryInfos = 80000;
	static constexpr int32_t kMaxPeds = 220;        // bounded by VrRagdoll MAX_POSES on clients
	static constexpr int32_t kMaxVehicles = 256;    // safe vehicle pool headroom on clients
	// Authoritative PC dedicated server skips client VrRagdoll and scales pools for N x single-player clusters.
	static constexpr int32_t kServerMaxPeds = 768;
	static constexpr int32_t kServerMaxVehicles = 512;
	static constexpr int32_t kMaxBuildings = 150000;
	static constexpr int32_t kMaxTreadables = 8192;
	static constexpr int32_t kMaxObjects = 20000;
	static constexpr int32_t kMaxDummies = 60000;
	static constexpr int32_t kMaxAudioScriptObjects = 512;
	static constexpr int32_t kMaxCutsceneObjects = 128;
};

inline PoolLimits Sanitize(const PoolLimits &requested, const PoolLimits &defaults, bool isMultiplayerServer = false)
{
	PoolLimits out = requested;
	out.ptrNodes = std::clamp(out.ptrNodes, defaults.ptrNodes, Clamps::kMaxPtrNodes);
	out.entryInfos = std::clamp(out.entryInfos, defaults.entryInfos, Clamps::kMaxEntryInfos);
	out.peds = std::clamp(out.peds, defaults.peds, isMultiplayerServer ? Clamps::kServerMaxPeds : Clamps::kMaxPeds);
	out.vehicles = std::clamp(out.vehicles, defaults.vehicles, isMultiplayerServer ? Clamps::kServerMaxVehicles : Clamps::kMaxVehicles);
	out.buildings = std::clamp(out.buildings, defaults.buildings, Clamps::kMaxBuildings);
	out.treadables = std::clamp(out.treadables, defaults.treadables, Clamps::kMaxTreadables);
	out.objects = std::clamp(out.objects, defaults.objects, Clamps::kMaxObjects);
	out.dummies = std::clamp(out.dummies, defaults.dummies, Clamps::kMaxDummies);
	out.audioScriptObjects = std::clamp(out.audioScriptObjects, defaults.audioScriptObjects, Clamps::kMaxAudioScriptObjects);
	out.cutsceneObjects = std::clamp(out.cutsceneObjects, defaults.cutsceneObjects, Clamps::kMaxCutsceneObjects);
	return out;
}

inline PoolLimits LoadFromStore(const VrSettingsStore::Store &store, const PoolLimits &defaults, bool isDesktopPcvr, bool isMultiplayerServer = false)
{
	PoolLimits req = defaults;
	if(isMultiplayerServer){
		// Scale server pools so multiple player clusters across Portland/Staunton/Shoreside
		// each get full single-player traffic, ped, police, and roadblock density.
		if(req.peds < Clamps::kServerMaxPeds) req.peds = Clamps::kServerMaxPeds;
		if(req.vehicles < Clamps::kServerMaxVehicles) req.vehicles = Clamps::kServerMaxVehicles;
		if(req.ptrNodes < 200000) req.ptrNodes = 200000;
		if(req.entryInfos < 60000) req.entryInfos = 60000;
		if(req.objects < 4096) req.objects = 4096;
	}else if(isDesktopPcvr && req.vehicles < 160){
		// On Desktop PCVR, raise default vehicle headroom safely from 110 -> 160 so
		// heavy traffic / mod packs never hit the classic 110-vehicle cap.
		req.vehicles = 160;
	}
	req.ptrNodes = store.GetInt("Pools", "PtrNodes", req.ptrNodes);
	req.entryInfos = store.GetInt("Pools", "EntryInfos", req.entryInfos);
	req.peds = store.GetInt("Pools", "Peds", req.peds);
	req.vehicles = store.GetInt("Pools", "Vehicles", req.vehicles);
	req.buildings = store.GetInt("Pools", "Buildings", req.buildings);
	req.treadables = store.GetInt("Pools", "Treadables", req.treadables);
	req.objects = store.GetInt("Pools", "Objects", req.objects);
	req.dummies = store.GetInt("Pools", "Dummies", req.dummies);
	req.audioScriptObjects = store.GetInt("Pools", "AudioScriptObjects", req.audioScriptObjects);
	req.cutsceneObjects = store.GetInt("Pools", "CutsceneObjects", req.cutsceneObjects);
	return Sanitize(req, defaults, isMultiplayerServer);
}

inline PoolLimits &Active()
{
	static PoolLimits limits{};
	return limits;
}

inline void Configure(const PoolLimits &defaults, bool isDesktopPcvr)
{
	Active() = LoadFromStore(VrSettingsStore::Global(), defaults, isDesktopPcvr, WorldSession::IsMultiplayerServer());
}

} // namespace VrRuntimePools

#endif // LIBERTYVR_VR_RUNTIME_POOLS_H
