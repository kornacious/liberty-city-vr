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

// A world may be observed without a player, or simulated as an authoritative
// multi-player server with multiple remote player proxies. Single-player remains the default.
namespace WorldSession {

inline bool viewer = false;
inline bool ambient = false;
inline bool multiplayerServer = false;
inline std::map<std::string,int> settings;

// Neutral law-enforcement state for ambient AI when there is no player entity,
// or the shared authoritative server CWanted pool when multiplayerServer is true.
CWanted *Wanted();

inline float observation[3] = {-180.f, 180.f, 35.f};
inline bool IsViewer() { return viewer; }
inline bool IsMultiplayerServer() { return multiplayerServer; }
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
// Binds focus to the nearest connected player (optionally preferring wanted players).
void BindNearestFocusTarget(float x, float y, float z, bool preferWanted);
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
