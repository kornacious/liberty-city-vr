#pragma once
#ifndef LIBERTYVR_VR_CUTSCENE_CAMERA_H
#define LIBERTYVR_VR_CUTSCENE_CAMERA_H

#include "common.h"

class CEntity;
class CVector;

namespace VrCutsceneCamera {

void ResetActiveActor();
CEntity *ActiveActor();
RpHAnimHierarchy *GetEntityPosedHeadHierarchy(CEntity *entity);
bool GetAnimatedPedHeadPose(CEntity *actor, CVector *head, CVector *forward);
bool GetCutsceneActorHead(int camera, CVector *head, CVector *forward);
void GetCutsceneCameraAnchorOffset(CEntity *actor, float *sideCm, float *forwardCm, float *heightCm);

} // namespace VrCutsceneCamera

#endif // LIBERTYVR_VR_CUTSCENE_CAMERA_H
