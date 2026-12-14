#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "VrDrivingVisuals.h"
#include "VrTeleportLocomotion.h"
#include "OculusVR.h"
#include "GameRenderCommand.h"
#include "Timer.h"
#include <algorithm>
#include <cmath>

namespace VrDrivingVisuals {
namespace {

static void
AppendBox(RwIm3DVertex *vertices, int &vc, RwImVertexIndex *indices, int &ic,
          const CVector &center, const CVector &right,
          const CVector &up, const CVector &fwd,
          float hr, float hu, float hf,
          uint8 r, uint8 g, uint8 b, uint8 a = 255)
{
	static const int kFaces[6][4] = {
		{ 0, 1, 2, 3 }, { 4, 6, 5, 7 }, { 0, 4, 5, 1 },
		{ 2, 3, 7, 6 }, { 1, 5, 7, 3 }, { 0, 2, 6, 4 }
	};
	static const float kShade[8] = {
		0.80f, 0.88f, 0.96f, 1.00f, 0.72f, 0.80f, 0.88f, 0.94f
	};
	const int base = vc;
	const CVector rv = right * hr;
	const CVector uv = up * hu;
	const CVector fv = fwd * hf;
	const CVector c[8] = {
		center - rv - uv - fv, center + rv - uv - fv,
		center - rv + uv - fv, center + rv + uv - fv,
		center - rv - uv + fv, center + rv - uv + fv,
		center - rv + uv + fv, center + rv + uv + fv
	};
	for(int i = 0; i < 8; ++i){
		const float s = kShade[i];
		RwIm3DVertexSetPos(&vertices[base + i], c[i].x, c[i].y, c[i].z);
		RwIm3DVertexSetRGBA(&vertices[base + i],
			(uint8)std::clamp((int)(r * s), 0, 255),
			(uint8)std::clamp((int)(g * s), 0, 255),
			(uint8)std::clamp((int)(b * s), 0, 255), a);
	}
	for(int f = 0; f < 6; ++f){
		indices[ic++] = (RwImVertexIndex)(base + kFaces[f][0]);
		indices[ic++] = (RwImVertexIndex)(base + kFaces[f][1]);
		indices[ic++] = (RwImVertexIndex)(base + kFaces[f][2]);
		indices[ic++] = (RwImVertexIndex)(base + kFaces[f][0]);
		indices[ic++] = (RwImVertexIndex)(base + kFaces[f][2]);
		indices[ic++] = (RwImVertexIndex)(base + kFaces[f][3]);
	}
	vc += 8;
}

static void
Flush(RwIm3DVertex *vertices, int vc, RwImVertexIndex *indices, int ic, bool alpha)
{
	if(vc <= 0 || ic <= 0)
		return;
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)(alpha ? FALSE : TRUE));
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)(alpha ? TRUE : FALSE));
	RwRenderStateSet(rwRENDERSTATEFOGENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);
	if(GameRender::BeginImmediate3D(vertices, vc, nil,
	   rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA, GameRender::IMMEDIATE3D_DRAW_VR_HAND)){
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, indices, ic);
		GameRender::EndImmediate3D();
	}
}

} // namespace

void
Render(void)
{
	VrTeleportLocomotion::Render();
	OculusVR::QuestCabinVisuals vis{};
	if(!OculusVR::GetQuestCabinVisuals(&vis))
		return;

	RwIm3DVertex opaqueV[96];
	RwImVertexIndex opaqueI[432];
	int ovc = 0, oic = 0;

	RwIm3DVertex glowV[32];
	RwImVertexIndex glowI[144];
	int gvc = 0, gic = 0;

	const float pulse = 0.55f + 0.45f * sinf((float)CTimer::GetTimeInMillisecondsNonClipped() * 0.010f);

	// 1. Articulated center-console handbrake lever
	if(vis.handbrakeVisible){
		const CVector &r = vis.right;
		const CVector &f = vis.forward;
		const CVector &u = vis.up;
		// Console boot base
		AppendBox(opaqueV, ovc, opaqueI, oic,
			vis.handbrakePos - u * 0.028f - f * 0.025f, r, u, f,
			0.026f, 0.020f, 0.075f, 34, 38, 44);
		// Lever pivots upward 0..38 deg as handbrakePull goes 0..1
		const float angle = 0.14f + std::clamp(vis.handbrakePull, 0.0f, 1.0f) * 0.66f;
		const float ca = cosf(angle), sa = sinf(angle);
		CVector leverFwd = f * ca + u * sa;
		CVector leverUp = u * ca - f * sa;
		leverFwd.Normalise();
		leverUp.Normalise();
		const CVector pivot = vis.handbrakePos - f * 0.055f - u * 0.010f;
		// Steel shaft + textured grip
		AppendBox(opaqueV, ovc, opaqueI, oic,
			pivot + leverFwd * 0.085f, r, leverUp, leverFwd,
			0.014f, 0.015f, 0.085f,
			vis.handbrakeGrabbed ? 78 : 54,
			vis.handbrakeGrabbed ? 86 : 58,
			vis.handbrakeGrabbed ? 96 : 64);
		// Chrome release button at tip
		const uint8 tipR = vis.handbrakePull > 0.5f ? 228 : 196;
		const uint8 tipG = vis.handbrakePull > 0.5f ? 84 : 200;
		const uint8 tipB = vis.handbrakePull > 0.5f ? 62 : 206;
		AppendBox(opaqueV, ovc, opaqueI, oic,
			pivot + leverFwd * 0.175f, r, leverUp, leverFwd,
			0.010f, 0.010f, 0.008f, tipR, tipG, tipB);
		if(vis.handbrakeNear || vis.handbrakeGrabbed){
			const uint8 a = vis.handbrakeGrabbed ? 155 : (uint8)(75 + (int)(65.0f * pulse));
			AppendBox(glowV, gvc, glowI, gic,
				pivot + leverFwd * 0.10f, r, leverUp, leverFwd,
				0.024f, 0.024f, 0.095f,
				vis.handbrakeGrabbed ? 96 : 255,
				vis.handbrakeGrabbed ? 228 : 192,
				vis.handbrakeGrabbed ? 150 : 64, a);
		}
	}

	// 2. Emergency vehicle overhead siren/lightbar console switch
	if(vis.sirenVisible){
		const CVector &r = vis.right;
		const CVector &f = vis.forward;
		const CVector &u = vis.up;
		AppendBox(opaqueV, ovc, opaqueI, oic,
			vis.sirenPos, r, u, f,
			0.055f, 0.014f, 0.032f, 32, 36, 42);
		const bool phase = ((CTimer::GetTimeInMillisecondsNonClipped() / 220u) & 1u) != 0u;
		const uint8 ledR = vis.sirenOn ? (phase ? 255 : 46) : 118;
		const uint8 ledG = vis.sirenOn ? 54 : 38;
		const uint8 ledB = vis.sirenOn ? (phase ? 46 : 255) : 42;
		AppendBox(opaqueV, ovc, opaqueI, oic,
			vis.sirenPos - u * 0.016f, r, u, f,
			0.024f, 0.009f, 0.016f, ledR, ledG, ledB);
		if(vis.sirenNear){
			AppendBox(glowV, gvc, glowI, gic,
				vis.sirenPos - u * 0.014f, r, u, f,
				0.042f, 0.020f, 0.028f, 255, 204, 72,
				(uint8)(80 + (int)(70.0f * pulse)));
		}
	}

	// 3. Interior driver door latch handle
	if(vis.interiorDoorVisible){
		const CVector &r = vis.right;
		const CVector &f = vis.forward;
		const CVector &u = vis.up;
		AppendBox(opaqueV, ovc, opaqueI, oic,
			vis.interiorDoorPos, r, u, f,
			0.010f, 0.014f, 0.048f, 168, 174, 182);
		if(vis.interiorDoorNear){
			AppendBox(glowV, gvc, glowI, gic,
				vis.interiorDoorPos, r, u, f,
				0.022f, 0.026f, 0.062f, 104, 214, 255,
				(uint8)(85 + (int)(70.0f * pulse)));
		}
	}

	// 4. Exterior door handle proximity cue when on foot next to a vehicle
	if(vis.exteriorDoorVisible && vis.exteriorDoorNear){
		AppendBox(glowV, gvc, glowI, gic,
			vis.exteriorDoorPos, vis.extRight, vis.extUp, vis.extForward,
			0.018f, 0.024f, 0.068f, 104, 224, 255,
			(uint8)(95 + (int)(75.0f * pulse)));
	}

	Flush(opaqueV, ovc, opaqueI, oic, false);
	Flush(glowV, gvc, glowI, gic, true);
}

} // namespace VrDrivingVisuals

#endif
