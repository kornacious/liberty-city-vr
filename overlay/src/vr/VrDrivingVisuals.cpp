#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "VrDrivingVisuals.h"
#include "VrTeleportLocomotion.h"
#include "OculusVR.h"
#include "GameRenderCommand.h"
#include "Timer.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace VrDrivingVisuals {
namespace {

struct MeshBuilder {
	std::vector<RwIm3DVertex> verts;
	std::vector<RwImVertexIndex> indices;

	void Reserve(size_t v, size_t i)
	{
		verts.reserve(v);
		indices.reserve(i);
	}

	// Directional + subtle overhead/rim shading so multi-part chrome, leather,
	// rubber grip ribs, and anodized housings read clearly inside VR cabins.
	static void ShadeRGB(const CVector &n, uint8 r, uint8 g, uint8 b,
	                     uint8 &outR, uint8 &outG, uint8 &outB)
	{
		// Soft key from upper-front-left + gentle cabin fill
		const float key = n.x * -0.25f + n.y * 0.35f + n.z * 0.90f;
		const float rim = 1.0f - std::fabs(n.z);
		const float s = std::clamp(0.58f + 0.40f * std::max(0.0f, key) + 0.08f * rim, 0.36f, 1.12f);
		outR = (uint8)std::clamp((int)(r * s), 0, 255);
		outG = (uint8)std::clamp((int)(g * s), 0, 255);
		outB = (uint8)std::clamp((int)(b * s), 0, 255);
	}

	void AddQuad(const CVector &p0, const CVector &p1, const CVector &p2, const CVector &p3,
	             const CVector &normal, uint8 r, uint8 g, uint8 b, uint8 a = 255, bool unlit = false)
	{
		uint8 sr = r, sg = g, sb = b;
		if(!unlit)
			ShadeRGB(normal, r, g, b, sr, sg, sb);
		const RwImVertexIndex base = (RwImVertexIndex)verts.size();
		const CVector pts[4] = { p0, p1, p2, p3 };
		for(int i = 0; i < 4; ++i){
			RwIm3DVertex v{};
			RwIm3DVertexSetPos(&v, pts[i].x, pts[i].y, pts[i].z);
			RwIm3DVertexSetRGBA(&v, sr, sg, sb, a);
			verts.push_back(v);
		}
		indices.push_back(base + 0);
		indices.push_back(base + 1);
		indices.push_back(base + 2);
		indices.push_back(base + 0);
		indices.push_back(base + 2);
		indices.push_back(base + 3);
	}

	void AddBox(const CVector &center, const CVector &right, const CVector &up, const CVector &fwd,
	            float hr, float hu, float hf,
	            uint8 r, uint8 g, uint8 b, uint8 a = 255, bool unlit = false)
	{
		const CVector rv = right * hr;
		const CVector uv = up * hu;
		const CVector fv = fwd * hf;
		const CVector c[8] = {
			center - rv - uv - fv, center + rv - uv - fv,
			center - rv + uv - fv, center + rv + uv - fv,
			center - rv - uv + fv, center + rv - uv + fv,
			center - rv + uv + fv, center + rv + uv + fv
		};
		// 6 individually normal-shaded faces
		AddQuad(c[0], c[1], c[3], c[2], fwd * -1.0f, r, g, b, a, unlit); // -fwd
		AddQuad(c[5], c[4], c[6], c[7], fwd,         r, g, b, a, unlit); // +fwd
		AddQuad(c[0], c[4], c[5], c[1], up * -1.0f,  r, g, b, a, unlit); // -up
		AddQuad(c[2], c[3], c[7], c[6], up,          r, g, b, a, unlit); // +up
		AddQuad(c[1], c[5], c[7], c[3], right,       r, g, b, a, unlit); // +right
		AddQuad(c[4], c[0], c[2], c[6], right * -1.0f, r, g, b, a, unlit); // -right
	}

	// Tapered rectangular frustum along `up` (e.g. pleated leather dust boot or beveled bezel).
	void AddFrustum(const CVector &bottomCenter, const CVector &right, const CVector &up, const CVector &fwd,
	                float bHr, float bHf, float tHr, float tHf, float height,
	                uint8 r, uint8 g, uint8 b, uint8 a = 255)
	{
		const CVector topCenter = bottomCenter + up * height;
		const CVector bot[4] = {
			bottomCenter - right * bHr - fwd * bHf,
			bottomCenter + right * bHr - fwd * bHf,
			bottomCenter + right * bHr + fwd * bHf,
			bottomCenter - right * bHr + fwd * bHf,
		};
		const CVector top[4] = {
			topCenter - right * tHr - fwd * tHf,
			topCenter + right * tHr - fwd * tHf,
			topCenter + right * tHr + fwd * tHf,
			topCenter - right * tHr + fwd * tHf,
		};
		const CVector sideN[4] = {
			fwd * -1.0f + up * 0.35f,
			right + up * 0.35f,
			fwd + up * 0.35f,
			right * -1.0f + up * 0.35f,
		};
		for(int i = 0; i < 4; ++i){
			const int ni = (i + 1) & 3;
			CVector n = sideN[i];
			n.Normalise();
			AddQuad(bot[i], bot[ni], top[ni], top[i], n, r, g, b, a);
		}
		AddQuad(top[0], top[1], top[2], top[3], up, r, g, b, a);
	}

	// Smooth N-sided cylinder/tapered tube along `axis` with optional end caps.
	void AddCylinder(const CVector &start, const CVector &axis,
	                 const CVector &uAxis, const CVector &vAxis,
	                 float length, float r0, float r1, int segs,
	                 uint8 r, uint8 g, uint8 b, uint8 a = 255,
	                 bool capStart = true, bool capEnd = true, bool unlit = false)
	{
		if(segs < 5) segs = 5;
		const CVector end = start + axis * length;
		const float step = 6.2831853f / (float)segs;
		for(int i = 0; i < segs; ++i){
			const float a0 = step * (float)i;
			const float a1 = step * (float)(i + 1);
			const float c0 = cosf(a0), s0 = sinf(a0);
			const float c1 = cosf(a1), s1 = sinf(a1);
			const CVector d0 = uAxis * c0 + vAxis * s0;
			const CVector d1 = uAxis * c1 + vAxis * s1;
			CVector n = d0 + d1;
			if(n.MagnitudeSqr() > 1e-6f) n.Normalise();
			const CVector p0 = start + d0 * r0;
			const CVector p1 = start + d1 * r0;
			const CVector p2 = end + d1 * r1;
			const CVector p3 = end + d0 * r1;
			AddQuad(p0, p1, p2, p3, n, r, g, b, a, unlit);
		}
		if(capStart && r0 > 1e-4f){
			const RwImVertexIndex centerIdx = (RwImVertexIndex)verts.size();
			uint8 sr = r, sg = g, sb = b;
			if(!unlit) ShadeRGB(axis * -1.0f, r, g, b, sr, sg, sb);
			RwIm3DVertex cv{};
			RwIm3DVertexSetPos(&cv, start.x, start.y, start.z);
			RwIm3DVertexSetRGBA(&cv, sr, sg, sb, a);
			verts.push_back(cv);
			for(int i = 0; i <= segs; ++i){
				const float ang = step * (float)(i % segs);
				const CVector pt = start + (uAxis * cosf(ang) + vAxis * sinf(ang)) * r0;
				RwIm3DVertex v{};
				RwIm3DVertexSetPos(&v, pt.x, pt.y, pt.z);
				RwIm3DVertexSetRGBA(&v, sr, sg, sb, a);
				verts.push_back(v);
			}
			for(int i = 0; i < segs; ++i){
				indices.push_back(centerIdx);
				indices.push_back((RwImVertexIndex)(centerIdx + 1 + i));
				indices.push_back((RwImVertexIndex)(centerIdx + 2 + i));
			}
		}
		if(capEnd && r1 > 1e-4f){
			const RwImVertexIndex centerIdx = (RwImVertexIndex)verts.size();
			uint8 sr = r, sg = g, sb = b;
			if(!unlit) ShadeRGB(axis, r, g, b, sr, sg, sb);
			RwIm3DVertex cv{};
			RwIm3DVertexSetPos(&cv, end.x, end.y, end.z);
			RwIm3DVertexSetRGBA(&cv, sr, sg, sb, a);
			verts.push_back(cv);
			for(int i = 0; i <= segs; ++i){
				const float ang = step * (float)(i % segs);
				const CVector pt = end + (uAxis * cosf(ang) + vAxis * sinf(ang)) * r1;
				RwIm3DVertex v{};
				RwIm3DVertexSetPos(&v, pt.x, pt.y, pt.z);
				RwIm3DVertexSetRGBA(&v, sr, sg, sb, a);
				verts.push_back(v);
			}
			for(int i = 0; i < segs; ++i){
				indices.push_back(centerIdx);
				indices.push_back((RwImVertexIndex)(centerIdx + 2 + i));
				indices.push_back((RwImVertexIndex)(centerIdx + 1 + i));
			}
		}
	}

	void Flush(bool alpha)
	{
		if(verts.empty() || indices.empty())
			return;
		RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
		RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
		RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)(alpha ? FALSE : TRUE));
		RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)(alpha ? TRUE : FALSE));
		RwRenderStateSet(rwRENDERSTATEFOGENABLE, (void*)FALSE);
		RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);
		if(GameRender::BeginImmediate3D(verts.data(), (int)verts.size(), nil,
		   rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA, GameRender::IMMEDIATE3D_DRAW_VR_HAND)){
			GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, indices.data(), (int)indices.size());
			GameRender::EndImmediate3D();
		}
	}
};

// 1. Detailed center-console mechanical handbrake lever with pleated leather boot,
//    console trim bezel, mounting bolts, brushed steel shaft, ribbed rubber grip,
//    and chrome thumb release button.
static void
BuildHandbrakeModel(MeshBuilder &opaque, MeshBuilder &glow,
                    const OculusVR::QuestCabinVisuals &vis, float pulse)
{
	const CVector &r = vis.right;
	const CVector &f = vis.forward;
	const CVector &u = vis.up;
	const CVector base = vis.handbrakePos - u * 0.032f - f * 0.025f;

	// Console trim bezel plate + inner recessed slot
	opaque.AddBox(base, r, u, f, 0.036f, 0.008f, 0.092f, 28, 31, 36);
	opaque.AddBox(base + u * 0.007f, r, u, f, 0.028f, 0.004f, 0.078f, 16, 18, 22);
	// 4 corner metallic mounting bolts
	for(int sx = -1; sx <= 1; sx += 2){
		for(int sy = -1; sy <= 1; sy += 2){
			opaque.AddBox(base + r * (0.029f * sx) + f * (0.078f * sy) + u * 0.009f,
			              r, u, f, 0.0035f, 0.002f, 0.0035f, 152, 158, 166);
		}
	}
	// Multi-tier pleated leather/rubber dust boot
	opaque.AddFrustum(base + u * 0.008f, r, u, f, 0.025f, 0.068f, 0.020f, 0.054f, 0.014f, 34, 34, 38);
	opaque.AddFrustum(base + u * 0.021f, r, u, f, 0.021f, 0.056f, 0.016f, 0.040f, 0.013f, 28, 29, 33);
	opaque.AddFrustum(base + u * 0.033f, r, u, f, 0.017f, 0.042f, 0.013f, 0.028f, 0.011f, 36, 36, 40);

	// Articulated lever pivots upward 10..48 deg as handbrakePull goes 0..1
	const float pull = std::clamp(vis.handbrakePull, 0.0f, 1.0f);
	const float angle = 0.18f + pull * 0.66f;
	const float ca = cosf(angle), sa = sinf(angle);
	CVector leverFwd = f * ca + u * sa;
	CVector leverUp = u * ca - f * sa;
	leverFwd.Normalise();
	leverUp.Normalise();
	const CVector pivot = base + u * 0.032f - f * 0.032f;

	// Brushed steel lower arm emerging from boot
	opaque.AddBox(pivot + leverFwd * 0.048f, r, leverUp, leverFwd,
	              0.006f, 0.010f, 0.048f, 162, 168, 176);
	// Chrome collar ring at base of grip sleeve
	opaque.AddCylinder(pivot + leverFwd * 0.088f, leverFwd, r, leverUp,
	                   0.010f, 0.0155f, 0.0165f, 10, 184, 190, 198);
	// Contoured ergonomic rubber grip cylinder
	const uint8 gR = vis.handbrakeGrabbed ? 66 : 42;
	const uint8 gG = vis.handbrakeGrabbed ? 72 : 45;
	const uint8 gB = vis.handbrakeGrabbed ? 80 : 50;
	opaque.AddCylinder(pivot + leverFwd * 0.098f, leverFwd, r, leverUp,
	                   0.105f, 0.0155f, 0.0145f, 10, gR, gG, gB);
	// 3 tactile finger grip rings along sleeve
	for(int k = 0; k < 3; ++k){
		const float off = 0.118f + 0.026f * (float)k;
		opaque.AddCylinder(pivot + leverFwd * off, leverFwd, r, leverUp,
		                   0.008f, 0.0168f, 0.0168f, 10, 26, 28, 32, 255, false, false);
	}
	// End bezel cap + chrome thumb-release push-button (recesses slightly on pull)
	opaque.AddCylinder(pivot + leverFwd * 0.203f, leverFwd, r, leverUp,
	                   0.007f, 0.0145f, 0.0125f, 10, 74, 78, 86);
	const float btnTravel = 0.005f * pull;
	const uint8 tipR = pull > 0.45f ? 235 : 210;
	const uint8 tipG = pull > 0.45f ? 78 : 214;
	const uint8 tipB = pull > 0.45f ? 58 : 220;
	opaque.AddCylinder(pivot + leverFwd * (0.209f - btnTravel), leverFwd, r, leverUp,
	                   0.011f, 0.0085f, 0.0075f, 10, tipR, tipG, tipB);

	// Slim ergonomic proximity/grab halo hugging the grip cylinder
	if(vis.handbrakeNear || vis.handbrakeGrabbed){
		const uint8 a = vis.handbrakeGrabbed ? 110 : (uint8)(48 + (int)(48.0f * pulse));
		glow.AddCylinder(pivot + leverFwd * 0.095f, leverFwd, r, leverUp,
		                 0.116f, 0.020f, 0.019f, 10,
		                 vis.handbrakeGrabbed ? 84 : 255,
		                 vis.handbrakeGrabbed ? 235 : 196,
		                 vis.handbrakeGrabbed ? 138 : 68, a, true, true, true);
	}
}

// 2. Detailed 90s Police / Emergency overhead siren & lightbar switchbox console:
//    dual roof mounting brackets, beveled anodized housing, angled control face,
//    3 mechanical toggle/rocker switches, alternating red/blue status lenses,
//    and green power indicator LED.
static void
BuildSirenConsoleModel(MeshBuilder &opaque, MeshBuilder &glow,
                       const OculusVR::QuestCabinVisuals &vis, float pulse)
{
	const CVector &r = vis.right;
	const CVector &f = vis.forward;
	const CVector &u = vis.up;
	const CVector &p = vis.sirenPos;

	// Dual overhead roof-header mounting brackets
	for(int sx = -1; sx <= 1; sx += 2){
		opaque.AddBox(p + r * (0.056f * sx) + u * 0.024f, r, u, f,
		              0.008f, 0.014f, 0.018f, 44, 48, 54);
		opaque.AddBox(p + r * (0.056f * sx) + u * 0.036f, r, u, f,
		              0.014f, 0.003f, 0.024f, 64, 68, 76);
	}
	// Main dark charcoal anodized aluminum housing + beveled top/bottom trim
	opaque.AddBox(p, r, u, f, 0.072f, 0.016f, 0.036f, 34, 38, 44);
	opaque.AddBox(p + u * 0.016f, r, u, f, 0.066f, 0.004f, 0.031f, 48, 52, 60);
	// Recessed silver faceplate facing downward/aft toward the driver
	opaque.AddBox(p - u * 0.015f - f * 0.004f, r, u, f, 0.064f, 0.003f, 0.028f, 56, 60, 68);
	// Side grille vent ribs
	for(int k = -1; k <= 1; ++k){
		opaque.AddBox(p - r * 0.072f + f * (0.010f * k), r, u, f,
		              0.002f, 0.008f, 0.0025f, 18, 20, 24);
		opaque.AddBox(p + r * 0.072f + f * (0.010f * k), r, u, f,
		              0.002f, 0.008f, 0.0025f, 18, 20, 24);
	}

	// Twin red & blue emergency status lenses with chrome bezels
	const bool phase = ((CTimer::GetTimeInMillisecondsNonClipped() / 200u) & 1u) != 0u;
	const bool redLit = vis.sirenOn && phase;
	const bool blueLit = vis.sirenOn && !phase;
	// Red lens (left)
	opaque.AddBox(p - r * 0.036f - u * 0.018f + f * 0.008f, r, u, f,
	              0.015f, 0.003f, 0.009f, 155, 160, 168);
	opaque.AddBox(p - r * 0.036f - u * 0.021f + f * 0.008f, r, u, f,
	              0.012f, 0.003f, 0.0065f,
	              redLit ? 255 : 112, redLit ? 56 : 26, redLit ? 46 : 26, 255, redLit);
	// Blue lens (right)
	opaque.AddBox(p + r * 0.036f - u * 0.018f + f * 0.008f, r, u, f,
	              0.015f, 0.003f, 0.009f, 155, 160, 168);
	opaque.AddBox(p + r * 0.036f - u * 0.021f + f * 0.008f, r, u, f,
	              0.012f, 0.003f, 0.0065f,
	              blueLit ? 46 : 26, blueLit ? 124 : 42, blueLit ? 255 : 118, 255, blueLit);

	// 3 tactile rocker/bat-handle switches across the lower face
	const float swX[3] = { -0.032f, 0.0f, 0.032f };
	for(int i = 0; i < 3; ++i){
		const CVector swBase = p + r * swX[i] - u * 0.018f - f * 0.011f;
		// Threaded hex collar
		opaque.AddCylinder(swBase, u * -1.0f, r, f, 0.005f, 0.0055f, 0.0045f, 6, 168, 174, 182);
		// Center switch is the master siren toggle: visibly tilts forward when ON
		const float tilt = (i == 1) ? (vis.sirenOn ? 0.45f : -0.45f) : (vis.sirenOn ? 0.25f : -0.25f);
		CVector batAxis = u * -cosf(tilt) + f * sinf(tilt);
		batAxis.Normalise();
		CVector batV = CrossProduct(r, batAxis);
		if(batV.MagnitudeSqr() > 1e-6f) batV.Normalise();
		opaque.AddCylinder(swBase - u * 0.003f, batAxis, r, batV,
		                   i == 1 ? 0.018f : 0.013f, 0.0022f, 0.0038f, 6,
		                   i == 1 ? 220 : 186, i == 1 ? 224 : 190, i == 1 ? 230 : 198);
	}
	// Small green power LED in top center
	opaque.AddBox(p - u * 0.019f + f * 0.008f, r, u, f,
	              0.004f, 0.0025f, 0.004f,
	              vis.sirenOn ? 72 : 30, vis.sirenOn ? 245 : 96, vis.sirenOn ? 110 : 42,
	              255, vis.sirenOn);

	// Subtle siren lens bloom + proximity highlight
	if(vis.sirenOn){
		const CVector litPos = p + r * (redLit ? -0.036f : 0.036f) - u * 0.024f + f * 0.008f;
		glow.AddBox(litPos, r, u, f, 0.019f, 0.006f, 0.012f,
		            redLit ? 255 : 52, redLit ? 68 : 138, redLit ? 54 : 255, 110, true);
	}
	if(vis.sirenNear){
		glow.AddBox(p - u * 0.018f, r, u, f, 0.070f, 0.018f, 0.034f,
		            255, 206, 76, (uint8)(46 + (int)(44.0f * pulse)), true);
	}
}

// 3. Detailed interior driver door latch assembly:
//    recessed matte bezel cup, chrome mounting collar, articulating pull paddle,
//    and mechanical lock tab with red unlocked indicator.
static void
BuildInteriorDoorModel(MeshBuilder &opaque, MeshBuilder &glow,
                       const OculusVR::QuestCabinVisuals &vis, float pulse)
{
	const float inSign = vis.interiorDoorRightSide ? -1.0f : 1.0f;
	const CVector r = vis.intDoorRight * inSign;
	const CVector &f = vis.intDoorForward;
	const CVector &u = vis.intDoorUp;
	const CVector &p = vis.interiorDoorPos;

	// Outer bezel frame + recessed dark pocket backing flush against inner door card
	opaque.AddBox(p - r * 0.008f, r, u, f, 0.006f, 0.026f, 0.068f, 34, 38, 44);
	opaque.AddBox(p - r * 0.003f, r, u, f, 0.004f, 0.019f, 0.056f, 18, 20, 24);
	// Front hinge housing barrel
	opaque.AddCylinder(p + f * 0.044f - u * 0.016f + r * 0.003f, u, r, f,
	                   0.032f, 0.007f, 0.007f, 8, 146, 152, 160);

	// Articulating chrome pull paddle (swings inward +right as you pull to open!)
	const float pullAng = 0.06f + std::clamp(vis.interiorDoorPull, 0.0f, 1.0f) * 0.42f;
	const float ca = cosf(pullAng), sa = sinf(pullAng);
	CVector paddleBack = f * -ca + r * sa;
	CVector paddleOut = r * ca + f * sa;
	paddleBack.Normalise();
	paddleOut.Normalise();
	const CVector hinge = p + f * 0.044f + r * 0.005f;
	const uint8 mR = vis.interiorDoorArmed ? 228 : 196;
	const uint8 mG = vis.interiorDoorArmed ? 245 : 202;
	const uint8 mB = vis.interiorDoorArmed ? 232 : 210;
	// Main paddle arm
	opaque.AddBox(hinge + paddleBack * 0.044f, paddleOut, u, paddleBack,
	              0.0045f, 0.011f, 0.044f, mR, mG, mB);
	// Flared finger-hook lip at rear end of paddle
	opaque.AddBox(hinge + paddleBack * 0.086f + paddleOut * 0.006f, paddleOut, u, paddleBack,
	              0.009f, 0.012f, 0.007f, 214, 220, 228);

	// Door lock slider tab + red unlocked mark above/ahead of the latch
	opaque.AddBox(p + f * 0.052f + u * 0.014f + r * 0.002f, r, u, f,
	              0.005f, 0.006f, 0.012f, 44, 48, 54);
	opaque.AddBox(p + f * 0.043f + u * 0.014f + r * 0.004f, r, u, f,
	              0.002f, 0.004f, 0.004f, 224, 64, 52, 255, true);

	if(vis.interiorDoorNear || vis.interiorDoorArmed){
		const uint8 a = vis.interiorDoorArmed ? 125 : (uint8)(52 + (int)(48.0f * pulse));
		glow.AddBox(hinge + paddleBack * 0.046f + paddleOut * 0.004f, paddleOut, u, paddleBack,
		            0.011f, 0.016f, 0.052f,
		            vis.interiorDoorArmed ? 84 : 104,
		            vis.interiorDoorArmed ? 240 : 216,
		            vis.interiorDoorArmed ? 142 : 255, a, true);
	}
}

// 4. Detailed exterior flush car door handle cue (shown on foot when reaching for a car):
//    flush matte backing escutcheon, key cylinder barrel, front/rear standoffs, and
//    brushed-chrome pull bar that visibly swings out when gripped & pulled.
static void
BuildExteriorDoorModel(MeshBuilder &opaque, MeshBuilder &glow,
                       const OculusVR::QuestCabinVisuals &vis, float pulse)
{
	const float sideSign = vis.exteriorDoorRightSide ? 1.0f : -1.0f;
	const CVector outDir = vis.extRight * sideSign;
	const CVector &f = vis.extForward;
	const CVector &u = vis.extUp;
	const CVector &p = vis.exteriorDoorPos;

	// Flush escutcheon backing plate sitting right on the door panel skin
	opaque.AddBox(p - outDir * 0.004f, outDir, u, f, 0.004f, 0.020f, 0.074f, 30, 34, 40);
	// Key cylinder bezel at rear end of escutcheon
	opaque.AddCylinder(p - f * 0.056f - outDir * 0.002f, outDir, f, u,
	                   0.008f, 0.009f, 0.008f, 8, 178, 184, 192);
	opaque.AddBox(p - f * 0.056f + outDir * 0.007f, outDir, u, f,
	              0.001f, 0.005f, 0.0015f, 18, 20, 24);

	// Front & rear handle posts + articulating chrome pull bar
	const float pullAng = std::clamp(vis.exteriorDoorPull, 0.0f, 1.0f) * 0.34f;
	const float ca = cosf(pullAng), sa = sinf(pullAng);
	CVector barBack = f * -ca + outDir * sa;
	CVector barOut = outDir * ca + f * sa;
	barBack.Normalise();
	barOut.Normalise();
	const CVector frontPivot = p + f * 0.054f;

	// Front standoff + rear latch plunger
	opaque.AddBox(frontPivot + outDir * 0.008f, outDir, u, f, 0.010f, 0.010f, 0.010f, 168, 174, 184);
	opaque.AddBox(frontPivot + barBack * 0.088f + barOut * 0.007f, barOut, u, barBack,
	              0.010f, 0.009f, 0.009f, 156, 162, 172);
	// Contoured chrome pull bar spanning between the posts
	const uint8 cR = vis.exteriorDoorArmed ? 215 : 204;
	const uint8 cG = vis.exteriorDoorArmed ? 248 : 212;
	const uint8 cB = vis.exteriorDoorArmed ? 224 : 222;
	opaque.AddBox(frontPivot + barBack * 0.044f + barOut * 0.019f, barOut, u, barBack,
	              0.006f, 0.0095f, 0.050f, cR, cG, cB);

	// Clean interactive highlight outline (cyan = grab, bright green = pull outward!)
	const uint8 a = vis.exteriorDoorArmed ? 140 : (uint8)(62 + (int)(56.0f * pulse));
	glow.AddBox(frontPivot + barBack * 0.044f + barOut * 0.018f, barOut, u, barBack,
	            0.013f, 0.016f, 0.062f,
	            vis.exteriorDoorArmed ? 84 : 104,
	            vis.exteriorDoorArmed ? 242 : 224,
	            vis.exteriorDoorArmed ? 140 : 255, a, true);
}

} // namespace

void
Render(void)
{
	VrTeleportLocomotion::Render();
	OculusVR::QuestCabinVisuals vis{};
	if(!OculusVR::GetQuestCabinVisuals(&vis))
		return;

	MeshBuilder opaque, glow;
	opaque.Reserve(512, 1600);
	glow.Reserve(160, 480);

	const float pulse = 0.55f + 0.45f * sinf((float)CTimer::GetTimeInMillisecondsNonClipped() * 0.010f);

	if(vis.handbrakeVisible)
		BuildHandbrakeModel(opaque, glow, vis, pulse);
	if(vis.sirenVisible)
		BuildSirenConsoleModel(opaque, glow, vis, pulse);
	if(vis.interiorDoorVisible)
		BuildInteriorDoorModel(opaque, glow, vis, pulse);
	if(vis.exteriorDoorVisible && vis.exteriorDoorNear)
		BuildExteriorDoorModel(opaque, glow, vis, pulse);

	opaque.Flush(false);
	glow.Flush(true);
}

} // namespace VrDrivingVisuals

#endif
