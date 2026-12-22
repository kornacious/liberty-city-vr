#pragma once
#ifndef LIBERTYVR_NET_CLIENT_POOL_GUARDS_H
#define LIBERTYVR_NET_CLIENT_POOL_GUARDS_H

#include "Heli.h"
#include "Ped.h"
#include "Pools.h"
#include "Vehicle.h"

namespace lcvr {
namespace net {

// Generation-checked pool handle resolution: prevents entity use-after-free even if
// an engine subsystem or restart sequence recycles a pool slot underneath a cached ref.
inline CPed *ResolvePedPoolRef(int32 &poolRef)
{
	if(poolRef < 0)
		return nil;
	CPedPool *pool = CPools::GetPedPool();
	if(pool == nil){
		poolRef = -1;
		return nil;
	}
	CPed *ped = pool->GetAt(poolRef);
	if(ped == nil)
		poolRef = -1;
	return ped;
}

inline CVehicle *ResolveVehiclePoolRef(int32 &poolRef)
{
	if(poolRef < 0)
		return nil;
	CVehiclePool *pool = CPools::GetVehiclePool();
	if(pool == nil){
		poolRef = -1;
		return nil;
	}
	CVehicle *veh = pool->GetAt(poolRef);
	if(veh == nil)
		poolRef = -1;
	return veh;
}

inline CHeli *ResolveHeliPoolRef(int32 &poolRef)
{
	CVehicle *veh = ResolveVehiclePoolRef(poolRef);
	if(veh == nil || !veh->IsHeli()){
		poolRef = -1;
		return nil;
	}
	return static_cast<CHeli *>(veh);
}

} // namespace net
} // namespace lcvr

#endif // LIBERTYVR_NET_CLIENT_POOL_GUARDS_H
