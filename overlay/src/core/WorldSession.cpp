#include "common.h"
#include "WorldSession.h"
#include "Wanted.h"
#include "CopPed.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "Vehicle.h"
#include "Entity.h"
#include "World.h"
#include "Timer.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
CPlayerPed *gFocusPlayerPed = nullptr;
std::vector<WorldSession::ServerFocusTarget> gFocusTargets;

CWanted &SharedServerWanted() {
    static CWanted serverWanted;
    static bool serverInit = false;
    if(!serverInit){
        serverWanted.Initialise();
        serverInit = true;
    }
    return serverWanted;
}

void DetachAllCopsFromWanted(CWanted *w) {
    if(w == nullptr)
        return;
    const int cap = static_cast<int>(ARRAY_SIZE(w->m_pCops));
    for(int i = 0; i < cap; ++i){
        if(CCopPed *cop = w->m_pCops[i]){
            cop->m_bIsInPursuit = false;
            w->m_pCops[i] = nil;
        }
    }
    w->m_CurrentCops = 0;
}

bool RemoveCopFromWanted(CWanted *w, CCopPed *cop) {
    if(w == nullptr || cop == nullptr)
        return false;
    int ourCopId = 0;
    bool found = false;
    int biggestCopId = 0;
    const int cap = static_cast<int>(ARRAY_SIZE(w->m_pCops));
    const int limit = std::min<int>(cap, std::max<int>(w->m_MaxCops, w->m_CurrentCops));
    for(int i = 0; i < limit; ++i){
        if(!found && w->m_pCops[i] == cop){
            w->m_pCops[i] = nil;
            if(w->m_CurrentCops > 0)
                --w->m_CurrentCops;
            found = true;
            ourCopId = i;
            biggestCopId = i;
        }else if(w->m_pCops[i] != nil){
            biggestCopId = i;
        }
    }
    if(found && biggestCopId > ourCopId){
        w->m_pCops[ourCopId] = w->m_pCops[biggestCopId];
        w->m_pCops[biggestCopId] = nil;
    }
    return found;
}
} // namespace

CWanted *WorldSession::Wanted(){
    if(IsMultiplayerServer()){
        if(perPlayerWanted && gFocusPlayerPed != nullptr && gFocusPlayerPed->m_pWanted != nullptr)
            return gFocusPlayerPed->m_pWanted;
        return &SharedServerWanted();
    }
    if(auto player = FindPlayerPed()) return player->m_pWanted;
    static CWanted neutral;
    static bool initialized = false;
    if(!initialized){ neutral.Initialise(); initialized = true; }
    return &neutral;
}

CWanted *WorldSession::HighestWanted(){
    if(IsMultiplayerServer()){
        CWanted *best = &SharedServerWanted();
        if(perPlayerWanted){
            int32 bestLevel = -1;
            for(const auto &t : gFocusTargets){
                if(t.ped != nullptr && t.ped->m_pWanted != nullptr){
                    const int32 lvl = t.ped->m_pWanted->GetWantedLevel();
                    if(lvl > bestLevel){
                        bestLevel = lvl;
                        best = t.ped->m_pWanted;
                    }
                }
            }
        }
        return best;
    }
    return Wanted();
}

void WorldSession::DetachPlayerPedWanted(CPlayerPed *ped){
    if(ped == nullptr)
        return;
    if(gFocusPlayerPed == ped)
        SetFocusPlayerPed(nullptr);
    gFocusTargets.erase(
        std::remove_if(gFocusTargets.begin(), gFocusTargets.end(),
                       [ped](const ServerFocusTarget &t) { return t.ped == ped; }),
        gFocusTargets.end());
    if(ped->m_pWanted != nullptr){
        DetachAllCopsFromWanted(ped->m_pWanted);
        ped->m_pWanted->ClearQdCrimes();
        ped->m_pWanted->Reset();
    }
}

void WorldSession::ResetServerWantedPools(){
    for(const auto &t : gFocusTargets){
        if(t.ped != nullptr && t.ped->m_pWanted != nullptr){
            DetachAllCopsFromWanted(t.ped->m_pWanted);
            t.ped->m_pWanted->Reset();
        }
    }
    CWanted &sw = SharedServerWanted();
    DetachAllCopsFromWanted(&sw);
    sw.Reset();
}

bool WorldSession::UnregisterCopFromAllWanted(CCopPed *cop){
    if(cop == nullptr)
        return false;
    bool removed = RemoveCopFromWanted(&SharedServerWanted(), cop);
    for(const auto &t : gFocusTargets){
        if(t.ped != nullptr && t.ped->m_pWanted != nullptr){
            if(RemoveCopFromWanted(t.ped->m_pWanted, cop))
                removed = true;
        }
    }
    return removed;
}

CPlayerPed *WorldSession::FocusPlayerPed(){
    return IsMultiplayerServer() ? gFocusPlayerPed : nullptr;
}

void WorldSession::SetFocusPlayerPed(CPlayerPed *ped){
    gFocusPlayerPed = ped;
    if(IsMultiplayerServer()){
        CWorld::Players[CWorld::PlayerInFocus].m_pPed = ped;
    }
}

void WorldSession::SetServerFocusTargets(const ServerFocusTarget *targets, size_t count){
    gFocusTargets.clear();
    if(targets != nullptr && count > 0u){
        gFocusTargets.assign(targets, targets + count);
    }
    if(gFocusTargets.empty()){
        SetFocusPlayerPed(nullptr);
    }else if(gFocusPlayerPed == nullptr){
        SetFocusPlayerPed(gFocusTargets.front().ped);
    }else{
        bool stillValid = false;
        for(const auto &t : gFocusTargets){
            if(t.ped == gFocusPlayerPed){
                stillValid = true;
                break;
            }
        }
        if(!stillValid)
            SetFocusPlayerPed(gFocusTargets.front().ped);
    }
}

void WorldSession::ClearServerFocusTargets(){
    gFocusTargets.clear();
    gFocusPlayerPed = nullptr;
    if(IsNonPlayerSession()){
        CWorld::Players[CWorld::PlayerInFocus].m_pPed = nullptr;
    }
}

void WorldSession::BindNearestFocusTarget(float x, float y, float z, bool preferWanted, float maxWantedDist){
    if(!IsMultiplayerServer() || gFocusTargets.empty())
        return;
    const ServerFocusTarget *bestWanted = nullptr;
    float bestWantedDistSq = maxWantedDist * maxWantedDist;
    const ServerFocusTarget *bestAny = nullptr;
    float bestAnyDistSq = 1e20f;

    for(const auto &t : gFocusTargets){
        if(t.ped == nullptr) continue;
        const CVector pos = (t.vehicle != nullptr) ? t.vehicle->GetPosition() : t.ped->GetPosition();
        const float dx = pos.x - x;
        const float dy = pos.y - y;
        const float dz = pos.z - z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if(d2 < bestAnyDistSq){
            bestAnyDistSq = d2;
            bestAny = &t;
        }
        if(preferWanted && t.alive && t.wantedStars > 0u && d2 < bestWantedDistSq){
            bestWantedDistSq = d2;
            bestWanted = &t;
        }
    }
    const ServerFocusTarget *chosen = (preferWanted && bestWanted != nullptr) ? bestWanted : bestAny;
    if(chosen != nullptr)
        SetFocusPlayerPed(chosen->ped);
}

void WorldSession::BindFocusForEntity(CEntity *entity){
    if(!IsMultiplayerServer() || entity == nullptr || gFocusTargets.empty())
        return;
    bool preferWanted = false;
    float maxWantedDist = 1e6f;
    if(entity->IsPed()){
        CPed *ped = static_cast<CPed *>(entity);
        if(ped->m_nPedType == PEDTYPE_COP){
            preferWanted = true;
            // In PerPlayer wanted mode, cops on another island (e.g. 0-star Portland) stay bound
            // to their local 0-star player rather than aggroing across islands on a 5-star player.
            if(perPlayerWanted)
                maxWantedDist = 220.0f;
        }
    }else if(entity->IsVehicle()){
        CVehicle *veh = static_cast<CVehicle *>(entity);
        if(veh->IsHeli()){
            preferWanted = true;
        }else if(veh->bIsLawEnforcer){
            preferWanted = true;
            if(perPlayerWanted)
                maxWantedDist = 240.0f;
        }
    }
    const CVector pos = entity->GetPosition();
    BindNearestFocusTarget(pos.x, pos.y, pos.z, preferWanted, maxWantedDist);
}

void WorldSession::BindHighestWantedFocus(){
    if(!IsMultiplayerServer() || gFocusTargets.empty()){
        SetFocusPlayerPed(nullptr);
        return;
    }
    const ServerFocusTarget *best = &gFocusTargets.front();
    for(const auto &t : gFocusTargets){
        if(t.ped == nullptr) continue;
        if(best->ped == nullptr ||
           (t.alive && !best->alive) ||
           (t.alive == best->alive && t.wantedStars > best->wantedStars)){
            best = &t;
        }
    }
    SetFocusPlayerPed(best->ped);
}

void WorldSession::NotifyNpcWeaponFire(CEntity *shooter, int32_t weaponType,
                                       float srcX, float srcY, float srcZ,
                                       float tgtX, float tgtY, float tgtZ,
                                       CEntity *victim,
                                       float impX, float impY, float impZ){
    if(IsMultiplayerServer() && onNpcWeaponFire != nullptr)
        onNpcWeaponFire(shooter, weaponType, srcX, srcY, srcZ, tgtX, tgtY, tgtZ, victim, impX, impY, impZ);
}

void WorldSession::NotifyHeliFireRound(float srcX, float srcY, float srcZ,
                                       float tgtX, float tgtY, float tgtZ,
                                       CEntity *victim,
                                       float impX, float impY, float impZ,
                                       int32_t damage){
    if(IsMultiplayerServer() && onHeliFireRound != nullptr)
        onHeliFireRound(srcX, srcY, srcZ, tgtX, tgtY, tgtZ, victim, impX, impY, impZ, damage);
}

void WorldSession::NotifyPlayerProxyDamaged(CPlayerPed *victimPlayer, CEntity *attacker,
                                            int32_t weaponType, float damage){
    if(IsMultiplayerServer() && onPlayerProxyDamaged != nullptr)
        onPlayerProxyDamaged(victimPlayer, attacker, weaponType, damage);
}

bool WorldSession::HandlePlayerArrestAttempt(CPlayerPed *victimPlayer, CCopPed *cop){
    if(IsMultiplayerServer() && onPlayerArrestAttempt != nullptr)
        return onPlayerArrestAttempt(victimPlayer, cop);
    return IsMultiplayerServer();
}

#ifdef LIBERTYVR_DESKTOP
void CTimer::UpdateObservationTime(uint64 timeNs,uint64 stepNs){
    m_snPreviousTimeInMilliseconds=m_snTimeInMilliseconds;
    m_snTimeInMilliseconds=m_snTimeInMillisecondsNonClipped=uint32(timeNs/1000000);
    m_snTimeInMillisecondsPauseMode=m_snTimeInMilliseconds;
    ms_fTimeStep=ms_fTimeStepNonClipped=float(double(stepNs)*50./1e9);
    ++m_FrameCounter;
#ifdef FIX_BUGS
    const uint64 ticks=timeNs/1000000000*30+(timeNs%1000000000)*30/1000000000;
    m_GameFramesPassed=ticks>=m_GameFrameCounter?uint32(ticks-m_GameFrameCounter):0;
    m_GameFrameCounter=ticks;m_GameFrameRemainder=uint32((timeNs/1000000*30)%1000);
    m_LogicalFramesPassed=m_GameFramesPassed;m_LogicalFrameCounter=uint32(ticks);
#endif
}
#endif
