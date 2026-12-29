#pragma once
#ifndef LIBERTYVR_NET_PED_ANIM_SYNC_H
#define LIBERTYVR_NET_PED_ANIM_SYNC_H

#include "NetVrRigCodec.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace lcvr::net::anim_sync {

inline RpClump *SafeGetPedClump(CPed *ped)
{
	return (ped != nil && ped->m_rwObject != nil) ? ped->GetClump() : nil;
}

inline AssocGroupId ClampSafeAnimGroup(int32 rawGroup)
{
	if(rawGroup < 0 || rawGroup > static_cast<int32>(kMaxSafeAnimGroup))
		return ASSOCGRP_STD;
	return static_cast<AssocGroupId>(rawGroup);
}

// Resolves a cross-platform-safe AssocGroupId for (pedGroup, animId).
// Non-STD assoc groups in GTA III only populate animIds 0..3 (or 0..4 for PLAYER* groups);
// every other animation lives exclusively in ASSOCGRP_STD.
inline AssocGroupId ResolveSafeAnimGroupForId(AssocGroupId pedGroup, AnimationId animId)
{
	const AssocGroupId safeGroup = ClampSafeAnimGroup(static_cast<int32>(pedGroup));
	if(animId >= ANIM_STD_WALK && animId <= ANIM_STD_IDLE)
		return safeGroup;
	if(animId == ANIM_STD_STARTWALK && safeGroup <= ASSOCGRP_PLAYERBBBAT)
		return safeGroup;
	return ASSOCGRP_STD;
}

inline NetPedAnimLayer CaptureAssociationToLayer(const CAnimBlendAssociation *assoc)
{
	NetPedAnimLayer layer{};
	if(assoc == nil || assoc->hierarchy == nil)
		return layer;
	if(assoc->animId < 0 || assoc->animId >= static_cast<int32>(ANIM_STD_NUM) ||
	   assoc->animId > static_cast<int32>(kMaxSafeAnimId))
		return layer;
	if(!std::isfinite(assoc->blendAmount) || assoc->blendAmount <= 0.015f)
		return layer;

	layer.animId = static_cast<uint8_t>(assoc->animId);
	layer.blendWeight = ClampF(assoc->blendAmount, 0.0f, 1.0f);
	const float totalLen = assoc->hierarchy->totalLength;
	if(std::isfinite(totalLen) && totalLen > 1e-4f && std::isfinite(assoc->currentTime))
		layer.normTime = ClampF(assoc->currentTime / totalLen, 0.0f, 1.0f);
	else
		layer.normTime = 0.0f;
	layer.speed = std::isfinite(assoc->speed) ? ClampF(assoc->speed, 0.0f, 2.55f) : 1.0f;

	uint8_t flags = 0;
	if((assoc->flags & ASSOC_RUNNING) != 0)         flags |= PED_ANIM_FLAG_RUNNING;
	if((assoc->flags & ASSOC_REPEAT) != 0)          flags |= PED_ANIM_FLAG_REPEAT;
	if((assoc->flags & ASSOC_PARTIAL) != 0)         flags |= PED_ANIM_FLAG_PARTIAL;
	if((assoc->flags & ASSOC_FADEOUTWHENDONE) != 0) flags |= PED_ANIM_FLAG_FADEOUT_WHEN_DONE;
	layer.flags = flags;
	return layer;
}

// Captures up to kMaxPedAnimLayers (3) live CAnimBlendAssociation layers + m_animGroup
// from an authoritative simulated CPed so remote clients reconstruct the exact GTA III pose/blend.
inline void CaptureLivePedAnimStack(CPed *ped, NetAmbientPedSnapshot &outSnap)
{
	outSnap.animGroup = 0;
	outSnap.animLayerCount = 0;
	outSnap.animLayers = {};
	if(ped == nil)
		return;
	outSnap.animGroup = static_cast<uint8_t>(ClampSafeAnimGroup(static_cast<int32>(ped->m_animGroup)));

	RpClump *clump = SafeGetPedClump(ped);
	if(clump == nil || !RpAnimBlendClumpIsInitialized(clump))
		return;
	CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump);
	if(clumpData == nil)
		return;

	std::array<NetPedAnimLayer, 16> raw{};
	size_t rawCount = 0;
	for(CAnimBlendLink *link = clumpData->link.next; link != nil; link = link->next){
		CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
		NetPedAnimLayer layer = CaptureAssociationToLayer(assoc);
		if(!layer.Valid())
			continue;

		// Deduplicate by animId, keeping the higher-weight instance.
		bool merged = false;
		for(size_t i = 0; i < rawCount; ++i){
			if(raw[i].animId == layer.animId){
				if(layer.blendWeight > raw[i].blendWeight)
					raw[i] = layer;
				merged = true;
				break;
			}
		}
		if(!merged && rawCount < raw.size())
			raw[rawCount++] = layer;
	}
	if(rawCount == 0)
		return;

	std::sort(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(rawCount),
		[](const NetPedAnimLayer &a, const NetPedAnimLayer &b) {
			return a.blendWeight > b.blendWeight;
		});

	// Preserve the strongest partial/action layer alongside the top full-body layers so
	// punches, hit reactions, carjacking, chat, or sitting are never dropped mid-crossfade.
	size_t outCount = 0;
	int bestPartialIdx = -1;
	for(size_t i = 0; i < rawCount; ++i){
		if(raw[i].IsPartial()){
			bestPartialIdx = static_cast<int>(i);
			break;
		}
	}
	if(bestPartialIdx >= 0)
		outSnap.animLayers[outCount++] = raw[static_cast<size_t>(bestPartialIdx)];
	for(size_t i = 0; i < rawCount && outCount < kMaxPedAnimLayers; ++i){
		if(static_cast<int>(i) == bestPartialIdx)
			continue;
		outSnap.animLayers[outCount++] = raw[i];
	}
	outSnap.animLayerCount = static_cast<uint8_t>(outCount);
}

// Captures the most significant live body animation from a local player ped (prioritizing scripted
// actions like directional knockdowns, get-up, LHS/RHS car enter/exit/jack, jump, fall, or death).
inline void CapturePrimaryPlayerBodyAnim(CPed *ped, NetPedAnimLayer &outLayer)
{
	outLayer = {};
	if(ped == nil)
		return;
	RpClump *clump = SafeGetPedClump(ped);
	if(clump == nil || !RpAnimBlendClumpIsInitialized(clump))
		return;
	CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump);
	if(clumpData == nil)
		return;

	NetPedAnimLayer bestAction{};
	NetPedAnimLayer bestLocomotion{};
	for(CAnimBlendLink *link = clumpData->link.next; link != nil; link = link->next){
		CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
		NetPedAnimLayer layer = CaptureAssociationToLayer(assoc);
		if(!layer.Valid())
			continue;
		const bool isAction = layer.animId > static_cast<uint8_t>(ANIM_STD_STARTWALK);
		if(isAction){
			if(layer.blendWeight > bestAction.blendWeight)
				bestAction = layer;
		}else{
			if(layer.blendWeight > bestLocomotion.blendWeight)
				bestLocomotion = layer;
		}
	}
	if(bestAction.Valid() && bestAction.blendWeight >= 0.08f)
		outLayer = bestAction;
	else if(bestLocomotion.Valid())
		outLayer = bestLocomotion;
}

inline void SyncSingleAssociationToLayer(RpClump *clump,
                                         AssocGroupId pedAnimGroup,
                                         const NetPedAnimLayer &layer,
                                         float clampedDt)
{
	if(clump == nil || !layer.Valid())
		return;
	const AnimationId animId = static_cast<AnimationId>(layer.animId);
	const AssocGroupId targetGroup = ResolveSafeAnimGroupForId(pedAnimGroup, animId);
	CAnimBlendAssociation *tmpl = CAnimManager::GetAnimAssociation(targetGroup, animId);
	if(tmpl == nil || tmpl->hierarchy == nil)
		return;

	CAnimBlendAssociation *assoc = RpAnimBlendClumpGetAssociation(clump, animId);
	if(assoc != nil && assoc->hierarchy != tmpl->hierarchy){
		delete assoc;
		assoc = nil;
	}

	bool created = false;
	if(assoc == nil){
		assoc = CAnimManager::AddAnimation(clump, targetGroup, animId);
		created = true;
	}
	if(assoc == nil || assoc->hierarchy == nil)
		return;

	// Proxy associations are owned exclusively by the replicator: never allow GTA III
	// finish/delete callbacks or auto-fadeout to mutate remote proxy ped gameplay state.
	assoc->callbackType = CAnimBlendAssociation::CB_NONE;
	assoc->callback = nil;
	assoc->callbackArg = nil;
	assoc->flags &= ~(ASSOC_FADEOUTWHENDONE | ASSOC_DELETEFADEDOUT);
	if(layer.IsRunning())
		assoc->flags |= ASSOC_RUNNING;
	else
		assoc->flags &= ~ASSOC_RUNNING;
	if(layer.IsRepeating())
		assoc->flags |= ASSOC_REPEAT;
	else
		assoc->flags &= ~ASSOC_REPEAT;

	const float targetWeight = ClampF(layer.blendWeight, 0.01f, 1.0f);
	assoc->blendDelta = 0.0f;
	if(created){
		assoc->blendAmount = targetWeight;
	}else{
		const float alpha = std::clamp(clampedDt * 18.0f, 0.0f, 1.0f);
		assoc->blendAmount += (targetWeight - assoc->blendAmount) * alpha;
	}
	assoc->speed = ClampF(layer.speed, 0.0f, 2.55f);

	const float totalLen = assoc->hierarchy->totalLength;
	if(std::isfinite(totalLen) && totalLen > 1e-4f){
		const float targetTime = ClampF(layer.normTime, 0.0f, 1.0f) * totalLen;
		if(created || !layer.IsRunning()){
			assoc->SetCurrentTime(targetTime);
		}else{
			float err = targetTime - assoc->currentTime;
			if(layer.IsRepeating()){
				err = std::fmod(err, totalLen);
				if(err > totalLen * 0.5f) err -= totalLen;
				else if(err < -totalLen * 0.5f) err += totalLen;
			}
			if(std::fabs(err) > 0.25f){
				assoc->SetCurrentTime(targetTime);
			}else if(std::fabs(err) > 0.025f){
				float nextT = assoc->currentTime + err * std::clamp(clampedDt * 12.0f, 0.0f, 1.0f);
				if(layer.IsRepeating()){
					nextT = std::fmod(nextT, totalLen);
					if(nextT < 0.0f) nextT += totalLen;
				}else{
					nextT = ClampF(nextT, 0.0f, totalLen);
				}
				assoc->SetCurrentTime(nextT);
			}
		}
	}
}

inline bool IsDeathOrFloorAnimId(int32 animId)
{
	return (animId >= static_cast<int32>(ANIM_STD_KO_FRONT) &&
	        animId <= static_cast<int32>(ANIM_STD_KO_SHOT_LEG_R)) ||
	       animId == static_cast<int32>(ANIM_STD_HIT_FLOOR) ||
	       animId == static_cast<int32>(ANIM_STD_HIT_FLOOR_FRONT) ||
	       animId == static_cast<int32>(ANIM_STD_FALL_COLLAPSE);
}

// Reconstructs a remote ambient ped's live m_animGroup + CAnimBlendAssociation blend stack.
// Returns false when the snapshot has no live layers (caller falls back to UpdatePedLocomotionAnim).
inline bool ApplyReplicatedPedAnimStack(CPed *ped,
                                        const NetAmbientPedSnapshot &snap,
                                        int32 &lastAnimId,
                                        float dtSec,
                                        bool visible = true)
{
	if(ped == nil || snap.animLayerCount == 0)
		return false;
	RpClump *clump = SafeGetPedClump(ped);
	if(clump == nil)
		return false;
	CVisibilityPlugins::SetClumpAlpha(clump, 255);
	ped->bIsVisible = visible;
	if(!RpAnimBlendClumpIsInitialized(clump))
		return false;
	CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump);
	if(clumpData == nil)
		return false;

	const bool isDead = (snap.health == 0) ||
		(snap.animState == static_cast<uint8_t>(NetPedAnimState::Dead));

	std::array<NetPedAnimLayer, kMaxPedAnimLayers> desired{};
	size_t desiredCount = 0;
	const size_t rawCount = std::min<size_t>(snap.animLayerCount, kMaxPedAnimLayers);
	for(size_t i = 0; i < rawCount; ++i){
		const NetPedAnimLayer &l = snap.animLayers[i];
		if(!l.Valid())
			continue;
		// Never apply standing/running locomotion layers onto a dead ped; if the snapshot
		// didn't capture a genuine death/floor animation yet, return false so caller runs
		// the dedicated death-collapse animation immediately.
		if(isDead && !IsDeathOrFloorAnimId(static_cast<int32>(l.animId)))
			continue;
		bool dup = false;
		for(size_t j = 0; j < desiredCount; ++j){
			if(desired[j].animId == l.animId){
				dup = true;
				break;
			}
		}
		if(!dup)
			desired[desiredCount++] = l;
	}
	if(desiredCount == 0)
		return false;

	const float clampedDt = std::clamp(dtSec, 0.001f, 0.05f);
	ped->m_animGroup = ClampSafeAnimGroup(static_cast<int32>(snap.animGroup));

	// Purge stale/conflicting associations and deduplicate existing clump links.
	std::array<uint8_t, kMaxPedAnimLayers> keptSeen{};
	size_t keptSeenCount = 0;
	CAnimBlendLink *link = clumpData->link.next;
	while(link != nil){
		CAnimBlendLink *nextLink = link->next;
		CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
		if(assoc != nil){
			bool inDesired = false;
			for(size_t i = 0; i < desiredCount; ++i){
				if(static_cast<int32>(desired[i].animId) == assoc->animId){
					inDesired = true;
					break;
				}
			}
			bool duplicateExisting = false;
			if(inDesired){
				for(size_t k = 0; k < keptSeenCount; ++k){
					if(static_cast<int32>(keptSeen[k]) == assoc->animId){
						duplicateExisting = true;
						break;
					}
				}
				if(!duplicateExisting && keptSeenCount < keptSeen.size())
					keptSeen[keptSeenCount++] = static_cast<uint8_t>(assoc->animId);
			}
			if(!inDesired || duplicateExisting){
				if(duplicateExisting || assoc->IsPartial() || isDead || assoc->blendAmount <= 0.04f){
					delete assoc;
				}else{
					assoc->callbackType = CAnimBlendAssociation::CB_NONE;
					assoc->callback = nil;
					assoc->blendDelta = 0.0f;
					assoc->blendAmount -= clampedDt * 10.0f;
					if(assoc->blendAmount <= 0.01f)
						delete assoc;
				}
			}
		}
		link = nextLink;
	}

	// Ensure every desired layer is present, phase-locked, and smoothly blended.
	for(size_t i = 0; i < desiredCount; ++i)
		SyncSingleAssociationToLayer(clump, ped->m_animGroup, desired[i], clampedDt);

	lastAnimId = static_cast<int32>(desired[0].animId);
	if(ped->m_movingListNode == nil || isDead)
		RpAnimBlendClumpUpdateAnimations(clump, clampedDt);
	return true;
}

// Replays a single authoritative scripted body animation on a remote player avatar
// (e.g., exact directional knockdown, get-up, death, or LHS/RHS car enter/exit/carjack).
inline bool ApplyReplicatedPlayerBodyAnim(CPed *ped,
                                          const NetPedAnimLayer &layer,
                                          int32 &lastAnimId,
                                          float dtSec,
                                          bool visible = true)
{
	if(ped == nil || !layer.Valid())
		return false;
	RpClump *clump = SafeGetPedClump(ped);
	if(clump == nil)
		return false;
	CVisibilityPlugins::SetClumpAlpha(clump, 255);
	ped->bIsVisible = visible;
	if(!RpAnimBlendClumpIsInitialized(clump))
		return false;
	CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump);
	if(clumpData == nil)
		return false;

	const float clampedDt = std::clamp(dtSec, 0.001f, 0.05f);
	bool keptPrimary = false;
	CAnimBlendLink *link = clumpData->link.next;
	while(link != nil){
		CAnimBlendLink *nextLink = link->next;
		CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
		if(assoc != nil){
			if(assoc->animId == static_cast<int32>(layer.animId) && !keptPrimary){
				keptPrimary = true;
			}else{
				delete assoc;
			}
		}
		link = nextLink;
	}

	NetPedAnimLayer fullWeight = layer;
	fullWeight.blendWeight = std::max(layer.blendWeight, 0.95f);
	SyncSingleAssociationToLayer(clump, ped->m_animGroup, fullWeight, clampedDt);
	lastAnimId = static_cast<int32>(layer.animId);
	if(ped->m_movingListNode == nil)
		RpAnimBlendClumpUpdateAnimations(clump, clampedDt);
	return true;
}

// Captures the 5 native GTA III locomotion channels (ANIM_STD_WALK..ANIM_STD_STARTWALK)
// and dominant stride phase [0..255] directly from a player's clump (CoopIII-style ReadLegs),
// eliminating foot-sliding when remote viewers animate legs underneath 6DoF upper-body VrBodyIK.
inline void CaptureLocomotionLegs(CPed *ped,
                                  std::array<uint8_t, 5> &outWeights,
                                  uint8_t &outPhase)
{
	outWeights = { 0u, 0u, 0u, 255u, 0u };
	outPhase = 0u;
	if(ped == nil)
		return;
	RpClump *clump = SafeGetPedClump(ped);
	if(clump == nil || !RpAnimBlendClumpIsInitialized(clump))
		return;
	CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump);
	if(clumpData == nil)
		return;

	float sums[5] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
	float bestStrideWeight = 0.0f;
	CAnimBlendAssociation *bestStrideAssoc = nil;
	for(CAnimBlendLink *link = clumpData->link.next; link != nil; link = link->next){
		CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
		if(assoc == nil || (assoc->flags & ASSOC_PARTIAL) != 0)
			continue;
		const int32 id = assoc->animId;
		if(id < static_cast<int32>(ANIM_STD_WALK) || id > static_cast<int32>(ANIM_STD_STARTWALK))
			continue;
		if(!std::isfinite(assoc->blendAmount) || assoc->blendAmount <= 0.0f)
			continue;
		sums[id] += assoc->blendAmount;
		if((assoc->flags & ASSOC_MOVEMENT) != 0 && assoc->blendAmount > bestStrideWeight){
			bestStrideWeight = assoc->blendAmount;
			bestStrideAssoc = assoc;
		}
	}
	float totalSum = 0.0f;
	for(int i = 0; i < 5; ++i)
		totalSum += sums[i];
	if(totalSum <= 0.004f)
		return;
	for(int i = 0; i < 5; ++i)
		outWeights[static_cast<size_t>(i)] = static_cast<uint8_t>(std::lround(ClampF(sums[i], 0.0f, 1.0f) * 255.0f));
	if(bestStrideAssoc != nil && bestStrideAssoc->hierarchy != nil &&
	   bestStrideAssoc->hierarchy->totalLength > 1e-4f && std::isfinite(bestStrideAssoc->currentTime)){
		float norm = std::fmod(bestStrideAssoc->currentTime / bestStrideAssoc->hierarchy->totalLength, 1.0f);
		if(norm < 0.0f) norm += 1.0f;
		outPhase = static_cast<uint8_t>(std::lround(ClampF(norm, 0.0f, 1.0f) * 255.0f));
	}
}

// Applies exact 5-channel locomotion blend weights + phase-locked stride onto a remote player avatar
// so legs match the remote player's exact walk/run/sprint/idle cycle beneath 6DoF upper-body VrBodyIK.
inline bool ApplyLocomotionLegs(CPed *ped,
                                const std::array<uint8_t, 5> &weights,
                                uint8_t phaseByte,
                                int32 &lastAnimId,
                                float dtSec,
                                bool visible = true)
{
	if(ped == nil)
		return false;
	uint32_t sum = 0u;
	int dominantIdx = 3;
	uint8_t dominantW = 0u;
	for(size_t i = 0; i < 5u; ++i){
		sum += weights[i];
		if(weights[i] > dominantW){
			dominantW = weights[i];
			dominantIdx = static_cast<int>(i);
		}
	}
	if(sum == 0u)
		return false;

	RpClump *clump = SafeGetPedClump(ped);
	if(clump == nil)
		return false;
	CVisibilityPlugins::SetClumpAlpha(clump, 255);
	ped->bIsVisible = visible;
	if(!RpAnimBlendClumpIsInitialized(clump))
		return false;
	CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump);
	if(clumpData == nil)
		return false;

	const float clampedDt = std::clamp(dtSec, 0.001f, 0.05f);
	const float normPhase = static_cast<float>(phaseByte) / 255.0f;

	// Remove non-locomotion or zero-weight associations so stale falls/jumps/car anims never stick.
	bool keptSlot[5] = { false, false, false, false, false };
	CAnimBlendLink *link = clumpData->link.next;
	while(link != nil){
		CAnimBlendLink *nextLink = link->next;
		CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
		if(assoc != nil){
			const int32 id = assoc->animId;
			if(id >= 0 && id < 5 && weights[static_cast<size_t>(id)] > 0u &&
			   (assoc->flags & ASSOC_PARTIAL) == 0 && !keptSlot[id]){
				keptSlot[id] = true;
			}else{
				delete assoc;
			}
		}
		link = nextLink;
	}

	const AssocGroupId pedGroup = ClampSafeAnimGroup(static_cast<int32>(ped->m_animGroup));
	for(int i = 0; i < 5; ++i){
		const uint8_t wq = weights[static_cast<size_t>(i)];
		if(wq == 0u)
			continue;
		const AnimationId aid = static_cast<AnimationId>(i);
		const AssocGroupId targetGroup = ResolveSafeAnimGroupForId(pedGroup, aid);
		CAnimBlendAssociation *tmpl = CAnimManager::GetAnimAssociation(targetGroup, aid);
		if(tmpl == nil || tmpl->hierarchy == nil)
			continue;
		CAnimBlendAssociation *assoc = RpAnimBlendClumpGetAssociation(clump, aid);
		if(assoc != nil && assoc->hierarchy != tmpl->hierarchy){
			delete assoc;
			assoc = nil;
		}
		if(assoc == nil)
			assoc = CAnimManager::AddAnimation(clump, targetGroup, aid);
		if(assoc == nil || assoc->hierarchy == nil)
			continue;
		assoc->callbackType = CAnimBlendAssociation::CB_NONE;
		assoc->callback = nil;
		assoc->blendAmount = static_cast<float>(wq) / 255.0f;
		assoc->blendDelta = 0.0f;
		assoc->speed = 1.0f;
		assoc->flags |= (ASSOC_RUNNING | ASSOC_REPEAT);
		assoc->flags &= ~(ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE);
		if((assoc->flags & ASSOC_MOVEMENT) != 0 && assoc->hierarchy->totalLength > 1e-4f){
			assoc->currentTime = ClampF(normPhase * assoc->hierarchy->totalLength, 0.0f, assoc->hierarchy->totalLength);
		}
	}

	lastAnimId = dominantIdx;
	if(ped->m_movingListNode == nil)
		RpAnimBlendClumpUpdateAnimations(clump, clampedDt);
	return true;
}

} // namespace lcvr::net::anim_sync

#endif // LIBERTYVR_NET_PED_ANIM_SYNC_H
