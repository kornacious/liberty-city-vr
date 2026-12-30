#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

class CCopPed;
class CEntity;
class CPed;
class CRunningScript;
class CVehicle;
class CWanted;

// Explicit engine session mode separating singleplayer, passive render-debug
// observation, and V3 distributed multiplayer clients.
namespace WorldSession {

enum class EngineMode : uint8_t {
    SinglePlayer = 0,
    RenderDebugViewer = 1,
    MultiplayerClient = 2,
};

inline EngineMode mode = EngineMode::SinglePlayer;
// Legacy compatibility flag (kept in sync by SetMode; RenderDebug/unit tests may toggle viewer directly).
inline bool viewer = false;
inline bool ambient = false;
inline std::map<std::string,int> settings;

inline EngineMode Mode() {
    if (mode != EngineMode::SinglePlayer) return mode;
    if (viewer) return EngineMode::RenderDebugViewer;
    return EngineMode::SinglePlayer;
}

inline void SetMode(EngineMode m) {
    mode = m;
    viewer = (m == EngineMode::RenderDebugViewer);
}

inline bool IsSinglePlayer() { return Mode() == EngineMode::SinglePlayer; }
inline bool IsRenderDebugViewer() { return Mode() == EngineMode::RenderDebugViewer; }
inline bool IsMultiplayerClient() { return Mode() == EngineMode::MultiplayerClient; }
// True for desktop host modes without a local single-player protagonist (RenderDebugViewer).
inline bool IsNonPlayerSession() { return IsRenderDebugViewer(); }
// Backward-compatible alias used by viewer/settings-routing helpers.
inline bool IsViewer() { return IsRenderDebugViewer(); }

// Active CWanted (local player's CWanted in SP/MP, or neutral CWanted in render-debug viewer).
CWanted *Wanted();

inline float observation[3] = {-180.f, 180.f, 35.f};
inline void Observe(float x, float y, float z) {
    observation[0]=x; observation[1]=y; observation[2]=z;
}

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
// Phase V3-11: Story / Mission Co-op hooks (all null/no-op in single-player & missionless MP).
using StoryCoopOpcodeCallback = int8_t (*)(CRunningScript *script, int32_t command);
using StoryCoopMissionPassedAutosaveCallback = bool (*)();
using StoryCoopMissionRetryCallback = bool (*)(int32_t missionScriptIndex);
using StoryCoopMissionTerminatedCallback = void (*)(bool wasMissionFlag, bool deatharrestExecuted);
using ImportantAreaHighlightedCallback = void (*)(float x1, float y1, float x2, float y2, float z);
using ResolveNpcPassengerSeatCallback = int32_t (*)(CVehicle *veh, CPed *passenger, int32_t requestedSeat);
using CutsceneHeadAddedCallback = void (*)(void *parentObj, void *headObj, int32_t modelId);
using CutsceneHeadAnimSetCallback = void (*)(void *headObj, const char *animName);
using AllCoopPlayersOutsideGarageCallback = bool (*)(float x1, float y1, float z1, float x2, float y2, float z2, float margin);
using ShouldSuppressStoryCoopDeathArrestCallback = bool (*)();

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
inline StoryCoopOpcodeCallback onStoryCoopScriptOpcode = nullptr;
inline StoryCoopMissionPassedAutosaveCallback onStoryCoopMissionPassedAutosave = nullptr;
inline StoryCoopMissionRetryCallback onStoryCoopMissionRetry = nullptr;
inline StoryCoopMissionTerminatedCallback onStoryCoopMissionTerminated = nullptr;
inline ImportantAreaHighlightedCallback onImportantAreaHighlighted = nullptr;
inline ResolveNpcPassengerSeatCallback onResolveNpcPassengerSeat = nullptr;
inline CutsceneHeadAddedCallback onCutsceneHeadAdded = nullptr;
inline CutsceneHeadAnimSetCallback onCutsceneHeadAnimSet = nullptr;
inline AllCoopPlayersOutsideGarageCallback areAllCoopPlayersOutsideGarage = nullptr;
inline ShouldSuppressStoryCoopDeathArrestCallback shouldSuppressStoryCoopDeathArrest = nullptr;
inline bool allowHighStarEvasionDecay = false;
inline bool singlePlayerHighStarEvasionDecay = false;
inline bool singlePlayerAutoUnflipCar = false;
inline bool comfortCurbDragRecovery = true;

// Shared persistent world rendering toggles (VR menu, RenderDebug Graphics, FlatClient F1).
// Intentionally preserved across ClearDistributedClientHooks() so user preferences persist.
inline bool renderParticles = true;
inline bool renderClouds = true;
inline bool worldSpaceClouds = true;
inline bool renderCoronas = true;
inline bool renderWeatherFx = true;

// Shared persistent VR hand style (0 = Auto-Matched Articulated VR Hands, 1 = Ped Outfit Hands).
inline int vrHandStyle = 0;

// Save/load lifecycle hooks for session-only cosmetic player model overrides.
using SaveLifecycleCallback = void (*)();
inline SaveLifecycleCallback onBeforeSave = nullptr;
inline SaveLifecycleCallback onAfterSave = nullptr;
inline SaveLifecycleCallback onAfterLoad = nullptr;

struct ScopedSaveAvatarGuard {
    ScopedSaveAvatarGuard() {
        if(onBeforeSave != nullptr)
            onBeforeSave();
    }
    ~ScopedSaveAvatarGuard() {
        if(onAfterSave != nullptr)
            onAfterSave();
    }
    ScopedSaveAvatarGuard(const ScopedSaveAvatarGuard &) = delete;
    ScopedSaveAvatarGuard &operator=(const ScopedSaveAvatarGuard &) = delete;
};

inline void NotifyAfterLoad() {
    if(onAfterLoad != nullptr)
        onAfterLoad();
}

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
    onStoryCoopScriptOpcode = nullptr;
    onStoryCoopMissionPassedAutosave = nullptr;
    onStoryCoopMissionRetry = nullptr;
    onStoryCoopMissionTerminated = nullptr;
    onImportantAreaHighlighted = nullptr;
    onResolveNpcPassengerSeat = nullptr;
    onCutsceneHeadAdded = nullptr;
    onCutsceneHeadAnimSet = nullptr;
    areAllCoopPlayersOutsideGarage = nullptr;
    shouldSuppressStoryCoopDeathArrest = nullptr;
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

inline int8_t HandleStoryCoopScriptOpcode(CRunningScript *script, int32_t command) {
    if(!IsMultiplayerClient() || onStoryCoopScriptOpcode == nullptr || script == nullptr)
        return -1;
    return onStoryCoopScriptOpcode(script, command);
}

inline bool OnStoryCoopMissionPassedAutosave() {
    if(!IsMultiplayerClient() || onStoryCoopMissionPassedAutosave == nullptr)
        return false;
    return onStoryCoopMissionPassedAutosave();
}

inline bool HandleStoryCoopMissionRetry(int32_t missionScriptIndex) {
    if(!IsMultiplayerClient() || onStoryCoopMissionRetry == nullptr)
        return false;
    return onStoryCoopMissionRetry(missionScriptIndex);
}

inline void NotifyStoryCoopMissionTerminated(bool wasMissionFlag, bool deatharrestExecuted) {
    if(IsMultiplayerClient() && onStoryCoopMissionTerminated != nullptr)
        onStoryCoopMissionTerminated(wasMissionFlag, deatharrestExecuted);
}

inline void NotifyImportantAreaHighlighted(float x1, float y1, float x2, float y2, float z) {
    if(IsMultiplayerClient() && onImportantAreaHighlighted != nullptr)
        onImportantAreaHighlighted(x1, y1, x2, y2, z);
}

inline int32_t ResolveNpcPassengerSeat(CVehicle *veh, CPed *passenger, int32_t requestedSeat) {
    if(!IsMultiplayerClient() || onResolveNpcPassengerSeat == nullptr || veh == nullptr || passenger == nullptr)
        return requestedSeat;
    return onResolveNpcPassengerSeat(veh, passenger, requestedSeat);
}

inline void NotifyCutsceneHeadAdded(void *parentObj, void *headObj, int32_t modelId) {
    if(IsMultiplayerClient() && onCutsceneHeadAdded != nullptr && parentObj != nullptr && headObj != nullptr)
        onCutsceneHeadAdded(parentObj, headObj, modelId);
}

inline void NotifyCutsceneHeadAnimSet(void *headObj, const char *animName) {
    if(IsMultiplayerClient() && onCutsceneHeadAnimSet != nullptr && headObj != nullptr && animName != nullptr)
        onCutsceneHeadAnimSet(headObj, animName);
}

inline bool AreAllCoopPlayersOutsideGarage(float x1, float y1, float z1, float x2, float y2, float z2, float margin) {
    if(!IsMultiplayerClient() || areAllCoopPlayersOutsideGarage == nullptr)
        return true;
    return areAllCoopPlayersOutsideGarage(x1, y1, z1, x2, y2, z2, margin);
}

inline bool ShouldSuppressStoryCoopDeathArrest() {
    if(!IsMultiplayerClient() || shouldSuppressStoryCoopDeathArrest == nullptr)
        return false;
    return shouldSuppressStoryCoopDeathArrest();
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
