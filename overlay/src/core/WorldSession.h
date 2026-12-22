#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

class CCopPed;
class CEntity;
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

}
