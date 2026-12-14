#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "VrTeleportLocomotion.h"
#include "android.h"
#include "VrHapticProfiles.h"
#include "PlayerPed.h"
#include "World.h"
#include "Camera.h"
#include "GameRenderCommand.h"
#include "vulkan/rwvk.h"
#include <cmath>

extern CVehicle *FindPlayerVehicle(void);

namespace VrTeleportLocomotion {
namespace {

static bool gAiming = false;
static bool gHasValidTarget = false;
static CVector gArcPoints[kArcSegments + 1];
static int gArcPointCount = 0;
static CVector gLandingPos(0.0f, 0.0f, 0.0f);

static bool IsClearForPlayer(CPlayerPed *player, const CVector &center)
{
	CEntity *savedIgnore = CWorld::pIgnoreEntity;
	CWorld::pIgnoreEntity = player;
	static const float kOffsets[3] = { -0.45f, 0.0f, 0.55f };
	bool blocked = false;
	for(int i = 0; i < 3; ++i){
		CVector p = center;
		p.z += kOffsets[i];
		if(CWorld::TestSphereAgainstWorld(p, 0.34f, player, true, true, false, true, false, false)){
			blocked = true;
			break;
		}
	}
	CWorld::pIgnoreEntity = savedIgnore;
	return !blocked;
}

static void ExecuteTeleport(CPlayerPed *player, const CVector &targetPos)
{
	if(!player)
		return;
	CWorld::Remove(player);
	player->SetPosition(targetPos);
	player->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	player->bIsStanding = true;
	player->bWasStanding = true;
	player->bIsInTheAir = false;
	player->GetMatrix().UpdateRW();
	player->UpdateRwFrame();
	CWorld::Add(player);
	androidgame::TriggerHapticEvent(0, VrHapticProfiles::HAPTIC_UI_CLICK, 0.85f);
}

} // namespace

void Reset(void)
{
	gAiming = false;
	gHasValidTarget = false;
	gArcPointCount = 0;
}

bool Update(bool enabled, bool onFootGameplay, float rawMoveX, float rawMoveY)
{
	CPlayerPed *player = FindPlayerPed();
	if(!enabled || !onFootGameplay || !player || FindPlayerVehicle() != nil || player->DyingOrDead()){
		Reset();
		return false;
	}
	const bool stickForward = rawMoveY > 0.62f && fabsf(rawMoveX) < 0.65f;
	const bool stickNeutral = rawMoveY < 0.25f;

	if(gAiming && stickNeutral){
		if(gHasValidTarget)
			ExecuteTeleport(player, gLandingPos);
		Reset();
		return false;
	}
	if(!gAiming && !stickForward)
		return false;

	gAiming = true;
	gHasValidTarget = false;
	gArcPointCount = 0;

	const androidgame::PadInput &pad = androidgame::GetPadInput();
	const int aimHand = androidgame::VrSouthpawEnabled() ? 1 : 0;
	CVector origin = TheCamera.GetPosition() - CVector(0.0f, 0.0f, 0.20f);
	CVector dir = TheCamera.GetForward();
	if(pad.aimPose[aimHand].valid){
		float r[3], u[3], f[3], o[3];
		if(rw::vulkan::playPoseToFirstPersonWorld(
		   pad.aimPose[aimHand].position, pad.aimPose[aimHand].orientation,
		   r, u, f, o)){
			origin = CVector(o[0], o[1], o[2]);
			dir = CVector(f[0], f[1], f[2]);
		}
	}

	const Vec3 vOrig{ origin.x, origin.y, origin.z };
	const Vec3 vDir{ dir.x, dir.y, dir.z };
	CEntity *savedIgnore = CWorld::pIgnoreEntity;
	CWorld::pIgnoreEntity = player;

	gArcPoints[0] = origin;
	gArcPointCount = 1;
	for(int i = 1; i <= kArcSegments; ++i){
		const float t = kMaxTimeSec * (float)i / (float)kArcSegments;
		const Vec3 nextV = ComputeArcPoint(vOrig, vDir, t);
		const CVector nextP(nextV.x, nextV.y, nextV.z);
		CColPoint hit{};
		CEntity *ent = nil;
		if(CWorld::ProcessLineOfSight(gArcPoints[i - 1], nextP, hit, ent,
		   true, true, false, true, false, false, false)){
			gArcPoints[i] = hit.point;
			gArcPointCount = i + 1;
			const CVector candidate = hit.point + CVector(0.0f, 0.0f, 1.02f);
			const CVector pPos = player->GetPosition();
			if(IsWalkableSurfaceNormal(hit.normal.z) &&
			   IsWithinTeleportRange({ pPos.x, pPos.y, pPos.z },
			                         { candidate.x, candidate.y, candidate.z }) &&
			   IsClearForPlayer(player, candidate)){
				gHasValidTarget = true;
				gLandingPos = candidate;
			}
			break;
		}
		gArcPoints[i] = nextP;
		gArcPointCount = i + 1;
	}
	CWorld::pIgnoreEntity = savedIgnore;
	return true;
}

void Render(void)
{
	if(!gAiming || gArcPointCount < 2)
		return;
	const uint8 cr = gHasValidTarget ? 74 : 235;
	const uint8 cg = gHasValidTarget ? 236 : 86;
	const uint8 cb = gHasValidTarget ? 196 : 74;

	RwIm3DVertex verts[kArcSegments * 4 + 64];
	RwImVertexIndex inds[kArcSegments * 6 + 192];
	int vc = 0, ic = 0;

	// Ribbon segments along parabolic arc
	const CVector camPos = TheCamera.GetPosition();
	for(int i = 0; i < gArcPointCount - 1; ++i){
		const CVector a = gArcPoints[i];
		const CVector b = gArcPoints[i + 1];
		CVector seg = b - a;
		if(seg.MagnitudeSqr() < 1e-6f) continue;
		CVector side = CrossProduct(seg, a - camPos);
		if(side.MagnitudeSqr() < 1e-6f) side = CVector(1.0f, 0.0f, 0.0f);
		side.Normalise();
		side *= 0.016f;
		const int base = vc;
		const CVector p[4] = { a - side, a + side, b + side, b - side };
		for(int k = 0; k < 4; ++k){
			RwIm3DVertexSetPos(&verts[base + k], p[k].x, p[k].y, p[k].z);
			RwIm3DVertexSetRGBA(&verts[base + k], cr, cg, cb, 195);
		}
		inds[ic++] = (RwImVertexIndex)(base + 0);
		inds[ic++] = (RwImVertexIndex)(base + 1);
		inds[ic++] = (RwImVertexIndex)(base + 2);
		inds[ic++] = (RwImVertexIndex)(base + 0);
		inds[ic++] = (RwImVertexIndex)(base + 2);
		inds[ic++] = (RwImVertexIndex)(base + 3);
		vc += 4;
	}

	// Ground landing ring at endpoint
	const CVector ringCenter = gArcPoints[gArcPointCount - 1] + CVector(0.0f, 0.0f, 0.04f);
	const int kSegs = 16;
	const float rIn = 0.26f, rOut = 0.34f;
	const int rBase = vc;
	for(int i = 0; i < kSegs; ++i){
		const float ang = (float)i * 6.2831853f / (float)kSegs;
		const float ca = cosf(ang), sa = sinf(ang);
		RwIm3DVertexSetPos(&verts[rBase + i * 2 + 0],
			ringCenter.x + ca * rIn, ringCenter.y + sa * rIn, ringCenter.z);
		RwIm3DVertexSetRGBA(&verts[rBase + i * 2 + 0], cr, cg, cb, 210);
		RwIm3DVertexSetPos(&verts[rBase + i * 2 + 1],
			ringCenter.x + ca * rOut, ringCenter.y + sa * rOut, ringCenter.z);
		RwIm3DVertexSetRGBA(&verts[rBase + i * 2 + 1], cr, cg, cb, 210);
	}
	for(int i = 0; i < kSegs; ++i){
		const int n = (i + 1) % kSegs;
		inds[ic++] = (RwImVertexIndex)(rBase + i * 2 + 0);
		inds[ic++] = (RwImVertexIndex)(rBase + i * 2 + 1);
		inds[ic++] = (RwImVertexIndex)(rBase + n * 2 + 1);
		inds[ic++] = (RwImVertexIndex)(rBase + i * 2 + 0);
		inds[ic++] = (RwImVertexIndex)(rBase + n * 2 + 1);
		inds[ic++] = (RwImVertexIndex)(rBase + n * 2 + 0);
	}
	vc += kSegs * 2;

	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEFOGENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);
	if(GameRender::BeginImmediate3D(verts, vc, nil,
	   rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA, GameRender::IMMEDIATE3D_DRAW_VR_HAND)){
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, inds, ic);
		GameRender::EndImmediate3D();
	}
}

} // namespace VrTeleportLocomotion

#endif
