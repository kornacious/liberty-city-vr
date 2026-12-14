#pragma once
#ifndef LIBERTYVR_VR_WORLD_INTERACTION_RUNTIME_H
#define LIBERTYVR_VR_WORLD_INTERACTION_RUNTIME_H

class CVector;

namespace VrWorldInteractionRuntime {

// Runs tactile hand-grab pickup collection, open-hand NPC shoving, and active
// ragdoll limb/torso grab-drag-throw on foot.
void Update(const CVector handPos[2], const CVector handVel[2],
            const float grips[2], const bool poseValid[2],
            unsigned int busyHandsMask);

void Reset(void);

} // namespace VrWorldInteractionRuntime

#endif
