#pragma once

class CPed;
class CVector;

namespace VrRemoteBodyIK { struct RemoteVrRigInput; }

// Quest player-body IK. This module is presentation-only: it consumes the
// already-final tracked visual hand poses and rewrites player skin bones after
// native animation. It never owns or modifies weapon transforms, aim rays,
// support grips, holsters, firing, or interaction anchors.
namespace VrBodyIK
{
void RegisterRemoteRig(CPed *ped, const VrRemoteBodyIK::RemoteVrRigInput &rig);
void UnregisterRemoteRig(CPed *ped);
void ClearRemoteRigs(void);
bool Enabled(void);
bool VehicleEnabled(void);
// True while the native enter/exit/carjack animation owns the player's upper body.
void SetVehicleTransition(bool active);
bool VehicleTransitionActive(void);
bool WeaponOwnershipActive(void);
// Preserve prison outfit hands and native skinned vehicle transition hands.
bool UsesOutfitHands(void);
void Apply(CPed *ped);
void Reset(void);
void ResetVehicleTransition(void);
bool GetRigidWeaponHandBasis(int hand, CVector *position, CVector *right,
	CVector *up, CVector *forward);
bool GetSolvedHandWorldBasis(int hand, CVector *position, CVector *right,
	CVector *up, CVector *forward);
bool GetSolvedForearmDirection(int hand, CVector *direction);
bool GetVehicleNeckWorld(CPed *ped, CVector *position);
// Original Xbox native pose, sampled before presentation IK/head hiding.
bool GetCameraHeadPose(CPed *ped, CVector *position, CVector *right,
	CVector *up, CVector *forward, bool postPhysics);
// Per-model standing eye height (relative to ped root) for Classic PC rigid models.
float GetClassicStandingEyeHeight(CPed *ped);
// Unscaled skinned pose captured right before CPed::PreRender collapses the head,
// used only when rendering the player's own head for the LovePad Camera selfie pass.
bool HasSelfieSkinnedPose(CPed *ped);
bool BeginSelfieSkinnedPose(CPed *ped);
void EndSelfieSkinnedPose(CPed *ped);
}
