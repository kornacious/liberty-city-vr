#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

class CCopPed;
class CEntity;
class CPed;
class CPlayerPed;
class CVehicle;
class CWanted;

// Explicit engine session mode separating singleplayer, passive render-debug
// observation, authoritative multiplayer server simulation, and multiplayer client.
namespace WorldSession {

enum class EngineMode : uint8_t {
    SinglePlayer = 0,
    RenderDebugViewer = 1,
    MultiplayerServer = 2,
    MultiplayerClient = 3,
};

inline EngineMode mode = EngineMode::SinglePlayer;
// Legacy compatibility flags (kept in sync by SetMode; RenderDebug/unit tests may still toggle viewer).
inline bool viewer = false;
inline bool ambient = false;
inline bool multiplayerServer = false;
inline bool perPlayerWanted = false;
inline std::map<std::string,int> settings;

inline EngineMode Mode() {
    if (mode != EngineMode::SinglePlayer) return mode;
    if (multiplayerServer) return EngineMode::MultiplayerServer;
    if (viewer) return EngineMode::RenderDebugViewer;
    return EngineMode::SinglePlayer;
}

inline void SetMode(EngineMode m) {
    mode = m;
    viewer = (m == EngineMode::RenderDebugViewer || m == EngineMode::MultiplayerServer);
    multiplayerServer = (m == EngineMode::MultiplayerServer);
}

inline bool IsSinglePlayer() { return Mode() == EngineMode::SinglePlayer; }
inline bool IsRenderDebugViewer() { return Mode() == EngineMode::RenderDebugViewer; }
inline bool IsMultiplayerServer() { return Mode() == EngineMode::MultiplayerServer; }
inline bool IsMultiplayerClient() { return Mode() == EngineMode::MultiplayerClient; }
// True for desktop host modes without a local single-player protagonist (RenderDebugViewer or MultiplayerServer).
inline bool IsNonPlayerSession() { return IsRenderDebugViewer() || IsMultiplayerServer(); }
// Backward-compatible alias used by viewer/settings-routing helpers.
inline bool IsViewer() { return IsNonPlayerSession(); }

inline bool IsPerPlayerWanted() { return IsMultiplayerServer() && perPlayerWanted; }
inline void SetPerPlayerWanted(bool enabled) { perPlayerWanted = enabled; }

// Active CWanted for the currently focused entity/player (per-player CPlayerPed::m_pWanted when
// IsPerPlayerWanted() is enabled, shared authoritative CWanted in SharedCoop, or neutral in viewer).
CWanted *Wanted();
// Highest-wanted CWanted across all connected players (used by CStreaming & CHeli spawning).
CWanted *HighestWanted();

// Detaches cops from a server CPlayerPed::m_pWanted before deleting that proxy (or on server reset).
void DetachPlayerPedWanted(CPlayerPed *ped);
void ResetServerWantedPools();
// Removes a cop from whichever CWanted (shared or per-player) currently tracks it.
bool UnregisterCopFromAllWanted(CCopPed *cop);

inline float observation[3] = {-180.f, 180.f, 35.f};
inline void Observe(float x, float y, float z) {
    observation[0]=x; observation[1]=y; observation[2]=z;
}

struct ServerFocusTarget {
    CPlayerPed *ped = nullptr;
    CVehicle *vehicle = nullptr;
    uint8_t playerId = 0xFFu;
    uint8_t wantedStars = 0u;
    bool alive = true;
};

// Active focus player proxy on a multiplayer server (nullptr in single-player or pure viewer).
CPlayerPed *FocusPlayerPed();
void SetFocusPlayerPed(CPlayerPed *ped);
void SetServerFocusTargets(const ServerFocusTarget *targets, size_t count);
void ClearServerFocusTargets();
// Binds FindPlayerPed()/CWorld::Players[0].m_pPed to the nearest appropriate player for an entity.
void BindFocusForEntity(CEntity *entity);
// Binds focus to the nearest connected player (optionally preferring wanted players within maxWantedDist).
void BindNearestFocusTarget(float x, float y, float z, bool preferWanted, float maxWantedDist = 1e6f);
// Binds focus to the highest-wanted connected player (or first connected player).
void BindHighestWantedFocus();

// Server-side native engine event hooks (all null/no-op in single-player).
using NpcWeaponFireCallback = void (*)(CEntity *shooter, int32_t weaponType,
                                       float srcX, float srcY, float srcZ,
                                       float tgtX, float tgtY, float tgtZ,
                                       CEntity *victim,
                                       float impX, float impY, float impZ);
using HeliFireRoundCallback = void (*)(float srcX, float srcY, float srcZ,
                                       float tgtX, float tgtY, float tgtZ,
                                       CEntity *victim,
                                       float impX, float impY, float impZ,
                                       int32_t damage);
using PlayerProxyDamagedCallback = void (*)(CPlayerPed *victimPlayer, CEntity *attacker,
                                            int32_t weaponType, float damage);
using PlayerArrestAttemptCallback = bool (*)(CPlayerPed *victimPlayer, CCopPed *cop);

inline NpcWeaponFireCallback onNpcWeaponFire = nullptr;
inline HeliFireRoundCallback onHeliFireRound = nullptr;
inline PlayerProxyDamagedCallback onPlayerProxyDamaged = nullptr;
inline PlayerArrestAttemptCallback onPlayerArrestAttempt = nullptr;

void NotifyNpcWeaponFire(CEntity *shooter, int32_t weaponType,
                         float srcX, float srcY, float srcZ,
                         float tgtX, float tgtY, float tgtZ,
                         CEntity *victim,
                         float impX, float impY, float impZ);
void NotifyHeliFireRound(float srcX, float srcY, float srcZ,
                         float tgtX, float tgtY, float tgtZ,
                         CEntity *victim,
                         float impX, float impY, float impZ,
                         int32_t damage);
void NotifyPlayerProxyDamaged(CPlayerPed *victimPlayer, CEntity *attacker,
                              int32_t weaponType, float damage);
bool HandlePlayerArrestAttempt(CPlayerPed *victimPlayer, CCopPed *cop);

// V3 Distributed Client-Authoritative World hooks (all null/no-op in single-player).
using WorldEntityLifecycleCallback = void (*)(CEntity *entity);
using PedSayCallback = void (*)(CPed *ped, uint16_t soundId);
using BuiltCopReplicaCountCallback = int32_t (*)();
using TrafficPoliceRoomCallback = bool (*)(int32_t &outRandomDelta, int32_t &outLawDelta);
using UnbuiltSpotBlockedCallback = bool (*)(float x, float y, float z, float radius,
                                            bool checkVehicles, bool checkPeds);
using CanRunCarAiCallback = bool (*)(const CVehicle *veh);
using PostWorldPhysicsCallback = void (*)();
using ShouldBlockPedDamageCallback = bool (*)(CPed *ped, CEntity *attacker, int32_t weaponType, float damage);
using ShouldBlockPedSetDieCallback = bool (*)(CPed *ped);
using ShouldBlockVehicleDamageCallback = bool (*)(CVehicle *veh, CEntity *attacker, int32_t weaponType, float damage);
using ShouldBlockVehicleCollisionDamageCallback = bool (*)(const CVehicle *veh);
using ShouldBlockVehicleBlowUpCallback = bool (*)(CVehicle *veh, CEntity *culprit);
using VehicleResprayedCallback = void (*)(CVehicle *veh, uint8_t colour1, uint8_t colour2);
using PickupTakenCallback = void (*)(int16_t modelIndex, float x, float y, float z);
using PassengerArrestCallback = bool (*)(CVehicle *veh, CCopPed *cop);

inline WorldEntityLifecycleCallback onWorldEntityAdded = nullptr;
inline WorldEntityLifecycleCallback onWorldEntityRemoved = nullptr;
inline PedSayCallback onPedSay = nullptr;
inline BuiltCopReplicaCountCallback getBuiltCopReplicaCount = nullptr;
inline TrafficPoliceRoomCallback getTrafficPoliceRoom = nullptr;
inline UnbuiltSpotBlockedCallback isSpawnSpotBlockedByUnbuilt = nullptr;
inline CanRunCarAiCallback canRunCarAi = nullptr;
inline PostWorldPhysicsCallback onPostWorldPhysics = nullptr;
inline ShouldBlockPedDamageCallback shouldBlockPedDamage = nullptr;
inline ShouldBlockPedSetDieCallback shouldBlockPedSetDie = nullptr;
inline ShouldBlockVehicleDamageCallback shouldBlockVehicleDamage = nullptr;
inline ShouldBlockVehicleCollisionDamageCallback shouldBlockVehicleCollisionDamage = nullptr;
inline ShouldBlockVehicleBlowUpCallback shouldBlockVehicleBlowUp = nullptr;
inline VehicleResprayedCallback onVehicleResprayed = nullptr;
inline PickupTakenCallback onPickupTaken = nullptr;
inline PassengerArrestCallback onTryArrestLocalPassenger = nullptr;
inline bool allowHighStarEvasionDecay = false;
inline bool singlePlayerHighStarEvasionDecay = false;
inline bool singlePlayerAutoUnflipCar = false;
inline bool comfortCurbDragRecovery = true;

inline void ClearDistributedClientHooks() {
    onWorldEntityAdded = nullptr;
    onWorldEntityRemoved = nullptr;
    onPedSay = nullptr;
    getBuiltCopReplicaCount = nullptr;
    getTrafficPoliceRoom = nullptr;
    isSpawnSpotBlockedByUnbuilt = nullptr;
    canRunCarAi = nullptr;
    onPostWorldPhysics = nullptr;
    shouldBlockPedDamage = nullptr;
    shouldBlockPedSetDie = nullptr;
    shouldBlockVehicleDamage = nullptr;
    shouldBlockVehicleCollisionDamage = nullptr;
    shouldBlockVehicleBlowUp = nullptr;
    onVehicleResprayed = nullptr;
    onPickupTaken = nullptr;
    onTryArrestLocalPassenger = nullptr;
    allowHighStarEvasionDecay = false;
}

inline void NotifyWorldEntityAdded(CEntity *entity) {
    if(IsMultiplayerClient() && onWorldEntityAdded != nullptr && entity != nullptr)
        onWorldEntityAdded(entity);
}

inline void NotifyWorldEntityRemoved(CEntity *entity) {
    if(IsMultiplayerClient() && onWorldEntityRemoved != nullptr && entity != nullptr)
        onWorldEntityRemoved(entity);
}

inline void NotifyPedSay(CPed *ped, uint16_t soundId) {
    if(IsMultiplayerClient() && onPedSay != nullptr && ped != nullptr)
        onPedSay(ped, soundId);
}

inline bool IsSpawnSpotBlockedByUnbuilt(float x, float y, float z, float radius,
                                        bool checkVehicles, bool checkPeds) {
    if(!IsMultiplayerClient() || isSpawnSpotBlockedByUnbuilt == nullptr)
        return false;
    return isSpawnSpotBlockedByUnbuilt(x, y, z, radius, checkVehicles, checkPeds);
}

inline bool CanRunCarAi(const CVehicle *veh) {
    if(!IsMultiplayerClient() || canRunCarAi == nullptr || veh == nullptr)
        return true;
    return canRunCarAi(veh);
}

inline void NotifyPostWorldPhysics() {
    if(IsMultiplayerClient() && onPostWorldPhysics != nullptr)
        onPostWorldPhysics();
}

inline bool ShouldBlockPedDamage(CPed *ped, CEntity *attacker, int32_t weaponType, float damage) {
    if(!IsMultiplayerClient() || shouldBlockPedDamage == nullptr || ped == nullptr)
        return false;
    return shouldBlockPedDamage(ped, attacker, weaponType, damage);
}

inline bool ShouldBlockPedSetDie(CPed *ped) {
    if(!IsMultiplayerClient() || shouldBlockPedSetDie == nullptr || ped == nullptr)
        return false;
    return shouldBlockPedSetDie(ped);
}

inline bool ShouldBlockVehicleDamage(CVehicle *veh, CEntity *attacker, int32_t weaponType, float damage) {
    if(!IsMultiplayerClient() || shouldBlockVehicleDamage == nullptr || veh == nullptr)
        return false;
    return shouldBlockVehicleDamage(veh, attacker, weaponType, damage);
}

inline bool ShouldBlockVehicleCollisionDamage(const CVehicle *veh) {
    if(!IsMultiplayerClient() || shouldBlockVehicleCollisionDamage == nullptr || veh == nullptr)
        return false;
    return shouldBlockVehicleCollisionDamage(veh);
}

inline bool ShouldBlockVehicleBlowUp(CVehicle *veh, CEntity *culprit) {
    if(!IsMultiplayerClient() || shouldBlockVehicleBlowUp == nullptr || veh == nullptr)
        return false;
    return shouldBlockVehicleBlowUp(veh, culprit);
}

inline void NotifyVehicleResprayed(CVehicle *veh, uint8_t colour1, uint8_t colour2) {
    if(IsMultiplayerClient() && onVehicleResprayed != nullptr && veh != nullptr)
        onVehicleResprayed(veh, colour1, colour2);
}

inline void NotifyPickupTaken(int16_t modelIndex, float x, float y, float z) {
    if(IsMultiplayerClient() && onPickupTaken != nullptr)
        onPickupTaken(modelIndex, x, y, z);
}

inline bool TryArrestLocalPassenger(CVehicle *veh, CCopPed *cop) {
    if(!IsMultiplayerClient() || onTryArrestLocalPassenger == nullptr || veh == nullptr || cop == nullptr)
        return false;
    return onTryArrestLocalPassenger(veh, cop);
}

inline bool AllowHighStarEvasionDecay() {
    return IsMultiplayerClient() ? allowHighStarEvasionDecay : singlePlayerHighStarEvasionDecay;
}

struct ScopedPopulationCopRoom {
    uint32_t *numCopPtr = nullptr;
    uint32_t addedDelta = 0;

    explicit ScopedPopulationCopRoom(uint32_t &numCop) {
        if(IsMultiplayerClient() && getBuiltCopReplicaCount != nullptr) {
            const int32_t d = getBuiltCopReplicaCount();
            if(d > 0) {
                numCopPtr = &numCop;
                addedDelta = static_cast<uint32_t>(d);
                *numCopPtr += addedDelta;
            }
        }
    }
    ~ScopedPopulationCopRoom() {
        if(numCopPtr != nullptr && addedDelta != 0)
            *numCopPtr = (*numCopPtr >= addedDelta) ? (*numCopPtr - addedDelta) : 0u;
    }
    ScopedPopulationCopRoom(const ScopedPopulationCopRoom &) = delete;
    ScopedPopulationCopRoom &operator=(const ScopedPopulationCopRoom &) = delete;
};

struct ScopedTrafficPoliceRoom {
    int32_t *numRandomPtr = nullptr;
    int32_t *numLawPtr = nullptr;
    int32_t randomDelta = 0;
    int32_t lawDelta = 0;

    ScopedTrafficPoliceRoom(int32_t &numRandom, int32_t &numLaw) {
        if(IsMultiplayerClient() && getTrafficPoliceRoom != nullptr) {
            int32_t dRand = 0, dLaw = 0;
            if(getTrafficPoliceRoom(dRand, dLaw) && (dRand > 0 || dLaw > 0)) {
                numRandomPtr = &numRandom;
                numLawPtr = &numLaw;
                randomDelta = dRand;
                lawDelta = dLaw;
                *numRandomPtr -= randomDelta;
                *numLawPtr -= lawDelta;
            }
        }
    }
    ~ScopedTrafficPoliceRoom() {
        if(numRandomPtr != nullptr && randomDelta != 0)
            *numRandomPtr += randomDelta;
        if(numLawPtr != nullptr && lawDelta != 0)
            *numLawPtr += lawDelta;
    }
    ScopedTrafficPoliceRoom(const ScopedTrafficPoliceRoom &) = delete;
    ScopedTrafficPoliceRoom &operator=(const ScopedTrafficPoliceRoom &) = delete;
};

}
