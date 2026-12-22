#include "common.h"
#include "WorldSession.h"
#include "Wanted.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "Vehicle.h"
#include "Entity.h"
#include "World.h"
#include "Timer.h"

#include <cmath>
#include <vector>

namespace {
CPlayerPed *gFocusPlayerPed = nullptr;
std::vector<WorldSession::ServerFocusTarget> gFocusTargets;
} // namespace

CWanted *WorldSession::Wanted(){
    if(multiplayerServer){
        static CWanted serverWanted;
        static bool serverInit = false;
        if(!serverInit){
            serverWanted.Initialise();
            serverInit = true;
        }
        return &serverWanted;
    }
    if(auto player=FindPlayerPed())return player->m_pWanted;
    static CWanted neutral;static bool initialized=false;
    if(!initialized){neutral.Initialise();initialized=true;}
    return &neutral;
}

CPlayerPed *WorldSession::FocusPlayerPed(){
    return multiplayerServer ? gFocusPlayerPed : nullptr;
}

void WorldSession::SetFocusPlayerPed(CPlayerPed *ped){
    gFocusPlayerPed = ped;
    if(multiplayerServer){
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
    if(viewer){
        CWorld::Players[CWorld::PlayerInFocus].m_pPed = nullptr;
    }
}

void WorldSession::BindNearestFocusTarget(float x, float y, float z, bool preferWanted){
    if(!multiplayerServer || gFocusTargets.empty())
        return;
    const ServerFocusTarget *bestWanted = nullptr;
    float bestWantedDistSq = 1e20f;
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
    if(!multiplayerServer || entity == nullptr || gFocusTargets.empty())
        return;
    bool preferWanted = false;
    if(entity->IsPed()){
        CPed *ped = static_cast<CPed *>(entity);
        if(ped->m_nPedType == PEDTYPE_COP)
            preferWanted = true;
    }else if(entity->IsVehicle()){
        CVehicle *veh = static_cast<CVehicle *>(entity);
        if(veh->bIsLawEnforcer || veh->IsHeli())
            preferWanted = true;
    }
    const CVector pos = entity->GetPosition();
    BindNearestFocusTarget(pos.x, pos.y, pos.z, preferWanted);
}

void WorldSession::BindHighestWantedFocus(){
    if(!multiplayerServer || gFocusTargets.empty()){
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
    if(multiplayerServer && onNpcWeaponFire != nullptr)
        onNpcWeaponFire(shooter, weaponType, srcX, srcY, srcZ, tgtX, tgtY, tgtZ, victim, impX, impY, impZ);
}

void WorldSession::NotifyHeliFireRound(float srcX, float srcY, float srcZ,
                                       float tgtX, float tgtY, float tgtZ,
                                       CEntity *victim,
                                       float impX, float impY, float impZ,
                                       int32_t damage){
    if(multiplayerServer && onHeliFireRound != nullptr)
        onHeliFireRound(srcX, srcY, srcZ, tgtX, tgtY, tgtZ, victim, impX, impY, impZ, damage);
}

void WorldSession::NotifyPlayerProxyDamaged(CPlayerPed *victimPlayer, CEntity *attacker,
                                            int32_t weaponType, float damage){
    if(multiplayerServer && onPlayerProxyDamaged != nullptr)
        onPlayerProxyDamaged(victimPlayer, attacker, weaponType, damage);
}

bool WorldSession::HandlePlayerArrestAttempt(CPlayerPed *victimPlayer, CCopPed *cop){
    if(multiplayerServer && onPlayerArrestAttempt != nullptr)
        return onPlayerArrestAttempt(victimPlayer, cop);
    return multiplayerServer;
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
