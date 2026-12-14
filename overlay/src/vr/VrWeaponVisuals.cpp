#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "VrWeaponVisuals.h"
#include "VrWeaponReload.h"
#include "OculusVR.h"
#include "WeaponType.h"
#include "GameRenderCommand.h"
#include "Timer.h"
#include <algorithm>
#include <cmath>

namespace VrWeaponVisuals {
namespace {

static void
AppendShadedBox(RwIm3DVertex *vertices, int &vertexCount,
                RwImVertexIndex *indices, int &indexCount,
                const CVector &center, const CVector &right,
                const CVector &up, const CVector &forward,
                float halfRight, float halfUp, float halfForward,
                uint8 r, uint8 g, uint8 b, uint8 a = 255)
{
	static const int kFaces[6][4] = {
		{ 0, 1, 2, 3 }, { 4, 6, 5, 7 }, { 0, 4, 5, 1 },
		{ 2, 3, 7, 6 }, { 1, 5, 7, 3 }, { 0, 2, 6, 4 }
	};
	static const float kShade[8] = {
		0.80f, 0.88f, 0.96f, 1.00f, 0.72f, 0.80f, 0.88f, 0.94f
	};
	const int base = vertexCount;
	const CVector rVec = right * halfRight;
	const CVector uVec = up * halfUp;
	const CVector fVec = forward * halfForward;
	const CVector corners[8] = {
		center - rVec - uVec - fVec,
		center + rVec - uVec - fVec,
		center - rVec + uVec - fVec,
		center + rVec + uVec - fVec,
		center - rVec - uVec + fVec,
		center + rVec - uVec + fVec,
		center - rVec + uVec + fVec,
		center + rVec + uVec + fVec
	};
	for(int i = 0; i < 8; ++i){
		const float s = kShade[i];
		RwIm3DVertexSetPos(&vertices[base + i], corners[i].x, corners[i].y, corners[i].z);
		RwIm3DVertexSetRGBA(&vertices[base + i],
			(uint8)std::clamp((int)(r * s), 0, 255),
			(uint8)std::clamp((int)(g * s), 0, 255),
			(uint8)std::clamp((int)(b * s), 0, 255), a);
	}
	for(int f = 0; f < 6; ++f){
		indices[indexCount++] = (RwImVertexIndex)(base + kFaces[f][0]);
		indices[indexCount++] = (RwImVertexIndex)(base + kFaces[f][1]);
		indices[indexCount++] = (RwImVertexIndex)(base + kFaces[f][2]);
		indices[indexCount++] = (RwImVertexIndex)(base + kFaces[f][0]);
		indices[indexCount++] = (RwImVertexIndex)(base + kFaces[f][2]);
		indices[indexCount++] = (RwImVertexIndex)(base + kFaces[f][3]);
	}
	vertexCount += 8;
}

static void
SubmitBoxes(RwIm3DVertex *vertices, int vertexCount,
            RwImVertexIndex *indices, int indexCount, bool alphaBlend)
{
	if(vertexCount <= 0 || indexCount <= 0)
		return;
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)(alphaBlend ? FALSE : TRUE));
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)(alphaBlend ? TRUE : FALSE));
	RwRenderStateSet(rwRENDERSTATEFOGENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);
	if(GameRender::BeginImmediate3D(vertices, vertexCount, nil,
	   rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA, GameRender::IMMEDIATE3D_DRAW_VR_HAND)){
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, indices, indexCount);
		GameRender::EndImmediate3D();
	}
}

} // namespace

void
RenderReloadItems(void)
{
	for(int weaponHand = 0; weaponHand < 2; ++weaponHand){
		// 1. Sculpted magazine / shell / warhead prop (pouch or held in off-hand)
		CMatrix matrix;
		int weaponType = WEAPONTYPE_UNARMED;
		bool held = false;
		if(OculusVR::GetManualReloadMagazineMatrix(weaponHand, &matrix, &weaponType, &held)){
			const VrWeaponReload::MagazineVisualSpec spec =
				VrWeaponReload::GetMagazineVisualSpec(weaponType, held);
			RwIm3DVertex vertices[40];
			RwImVertexIndex indices[180];
			int vc = 0, ic = 0;

			const CVector pos = matrix.GetPosition();
			const CVector right = matrix.GetRight();
			const CVector up = matrix.GetUp();
			const CVector fwd = matrix.GetForward();

			if(spec.shape == VrWeaponReload::SHAPE_CURVED_MAG){
				// Upper receiver segment
				const float segH = spec.halfUp * 0.54f;
				AppendShadedBox(vertices, vc, indices, ic,
					pos + up * (segH * 0.85f), right, up, fwd,
					spec.halfRight, segH, spec.halfForward,
					spec.bodyRgb[0], spec.bodyRgb[1], spec.bodyRgb[2]);
				// Lower curved banana segment pitched forward
				CVector lowerUp = up * 0.91f - fwd * 0.41f;
				lowerUp.Normalise();
				CVector lowerFwd = fwd * 0.91f + up * 0.41f;
				lowerFwd.Normalise();
				AppendShadedBox(vertices, vc, indices, ic,
					pos - up * (segH * 0.82f) + fwd * (spec.halfForward * 0.55f),
					right, lowerUp, lowerFwd,
					spec.halfRight * 0.96f, segH * 1.02f, spec.halfForward * 0.96f,
					spec.bodyRgb[0], spec.bodyRgb[1], spec.bodyRgb[2]);
				// Floorplate lip
				AppendShadedBox(vertices, vc, indices, ic,
					pos - up * (spec.halfUp * 0.96f) + fwd * (spec.halfForward * 0.92f),
					right, lowerUp, lowerFwd,
					spec.halfRight * 1.12f, 0.006f, spec.halfForward * 1.12f,
					spec.baseRgb[0], spec.baseRgb[1], spec.baseRgb[2]);
				// Top brass cartridge lip
				AppendShadedBox(vertices, vc, indices, ic,
					pos + up * (spec.halfUp * 0.98f), right, up, fwd,
					spec.halfRight * 0.82f, 0.005f, spec.halfForward * 0.86f,
					spec.accentRgb[0], spec.accentRgb[1], spec.accentRgb[2]);
			}else if(spec.shape == VrWeaponReload::SHAPE_SHOTGUN_SHELL){
				// Red plastic hull
				AppendShadedBox(vertices, vc, indices, ic,
					pos + up * (spec.halfUp * 0.22f), right, up, fwd,
					spec.halfRight, spec.halfUp * 0.78f, spec.halfForward,
					spec.bodyRgb[0], spec.bodyRgb[1], spec.bodyRgb[2]);
				// Brass head & rim
				AppendShadedBox(vertices, vc, indices, ic,
					pos - up * (spec.halfUp * 0.68f), right, up, fwd,
					spec.halfRight * 1.06f, spec.halfUp * 0.34f, spec.halfForward * 1.06f,
					spec.accentRgb[0], spec.accentRgb[1], spec.accentRgb[2]);
				AppendShadedBox(vertices, vc, indices, ic,
					pos - up * (spec.halfUp * 0.98f), right, up, fwd,
					spec.halfRight * 1.22f, 0.003f, spec.halfForward * 1.22f,
					spec.baseRgb[0], spec.baseRgb[1], spec.baseRgb[2]);
			}else if(spec.shape == VrWeaponReload::SHAPE_ROCKET_WARHEAD){
				// Booster tail shaft
				AppendShadedBox(vertices, vc, indices, ic,
					pos - up * (spec.halfUp * 0.48f), right, up, fwd,
					spec.halfRight * 0.56f, spec.halfUp * 0.52f, spec.halfForward * 0.56f,
					spec.baseRgb[0], spec.baseRgb[1], spec.baseRgb[2]);
				// Main olive warhead body
				AppendShadedBox(vertices, vc, indices, ic,
					pos + up * (spec.halfUp * 0.26f), right, up, fwd,
					spec.halfRight, spec.halfUp * 0.42f, spec.halfForward,
					spec.bodyRgb[0], spec.bodyRgb[1], spec.bodyRgb[2]);
				// Identification band
				AppendShadedBox(vertices, vc, indices, ic,
					pos + up * (spec.halfUp * 0.52f), right, up, fwd,
					spec.halfRight * 1.04f, 0.010f, spec.halfForward * 1.04f,
					spec.accentRgb[0], spec.accentRgb[1], spec.accentRgb[2]);
				// Tapered nose cap
				AppendShadedBox(vertices, vc, indices, ic,
					pos + up * (spec.halfUp * 0.82f), right, up, fwd,
					spec.halfRight * 0.52f, spec.halfUp * 0.22f, spec.halfForward * 0.52f,
					spec.bodyRgb[0], spec.bodyRgb[1], spec.bodyRgb[2]);
			}else{
				// Straight box magazine (Colt45, Uzi, M16, Sniper)
				AppendShadedBox(vertices, vc, indices, ic,
					pos, right, up, fwd,
					spec.halfRight, spec.halfUp, spec.halfForward,
					spec.bodyRgb[0], spec.bodyRgb[1], spec.bodyRgb[2]);
				// Flared baseplate
				AppendShadedBox(vertices, vc, indices, ic,
					pos - up * (spec.halfUp + 0.004f), right, up, fwd,
					spec.halfRight * 1.15f, 0.005f, spec.halfForward * 1.15f,
					spec.baseRgb[0], spec.baseRgb[1], spec.baseRgb[2]);
				// Brass cartridge feed lip
				AppendShadedBox(vertices, vc, indices, ic,
					pos + up * (spec.halfUp + 0.004f), right, up, fwd,
					spec.halfRight * 0.86f, 0.0045f, spec.halfForward * 0.88f,
					spec.accentRgb[0], spec.accentRgb[1], spec.accentRgb[2]);
			}
			SubmitBoxes(vertices, vc, indices, ic, false);
		}

		// 2. Stage-2 Action Handle Highlight (charging handle / shotgun pump / sniper bolt)
		CVector actionPos;
		bool actionGrabbed = false;
		if(OculusVR::GetManualReloadActionHandlePosition(weaponHand, &actionPos, &actionGrabbed)){
			const float pulse = 0.55f + 0.45f * sinf((float)CTimer::GetTimeInMillisecondsNonClipped() * 0.012f);
			const uint8 alpha = actionGrabbed ? 210 : (uint8)(110 + (int)(95.0f * pulse));
			const uint8 cr = actionGrabbed ? 80 : 255;
			const uint8 cg = actionGrabbed ? 235 : 196;
			const uint8 cb = actionGrabbed ? 140 : 48;
			RwIm3DVertex vertices[8];
			RwImVertexIndex indices[36];
			int vc = 0, ic = 0;
			AppendShadedBox(vertices, vc, indices, ic,
				actionPos, CVector(1.0f, 0.0f, 0.0f), CVector(0.0f, 1.0f, 0.0f), CVector(0.0f, 0.0f, 1.0f),
				0.024f, 0.024f, 0.024f, cr, cg, cb, alpha);
			SubmitBoxes(vertices, vc, indices, ic, true);
		}
	}
}

} // namespace VrWeaponVisuals

namespace OculusVR {
void RenderManualReloadVisuals()
{
	VrWeaponVisuals::RenderReloadItems();
}
} // namespace OculusVR

#endif
