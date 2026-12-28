#include "common.h"

#include "FileMgr.h"
#include "GameRenderCommand.h"
#include "Timecycle.h"
#include "rtpng.h"
#include "VRHandModel.h"
#include "PlayerAvatarModel.h"
#include "QuestPda.h"
#include "VrStickResponse.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "VrBodyIK.h"
#include "OculusVR.h"
#include "android.h"
#endif

#include <math.h>
#include <string.h>
#include <vector>

// The source hand meshes and poses are from UltimateXR by VRMADA, licensed
// under the MIT License: https://github.com/VRMADA/ultimatexr-unity
namespace VRHandModel
{
namespace
{
enum {
	HAND_COUNT = 2,
	HAND_VARIANT_COUNT = 2, // 0 = Male (BigHand), 1 = Optional Female/Slim (SlimHand)
	POSE_COUNT_V1 = 4,
	POSE_COUNT_V2 = 9,
	MAX_POSE_COUNT = POSE_COUNT_V2,
	MAX_VERTEX_COUNT = 65535,
	MAX_INDEX_COUNT = 1000000
};

struct DiskHeader
{
	char magic[4];
	uint32 version;
	uint32 vertexCount;
	uint32 indexCount;
};

struct DiskVertexV1
{
	float position[POSE_COUNT_V1][3];
	float normal[POSE_COUNT_V1][3];
	float u;
	float v;
};

struct DiskVertexV2
{
	float position[POSE_COUNT_V2][3];
	float normal[POSE_COUNT_V2][3];
	float u;
	float v;
};

struct HandVertex
{
	CVector position[MAX_POSE_COUNT];
	CVector normal[MAX_POSE_COUNT];
	float u;
	float v;
};

struct HandMesh
{
	bool attempted;
	bool loaded;
	int gridSize;
	size_t indexTip=0;
	std::vector<HandVertex> vertices;
	std::vector<RwImVertexIndex> indices;
	std::vector<RwIm3DVertex> renderVertices;

	HandMesh(void) : attempted(false), loaded(false), gridSize(2) {}
};

HandMesh gHands[HAND_VARIANT_COUNT][HAND_COUNT];
RwTexture *gClaudeAlbedo;
bool gClaudeAlbedoAttempted;
RwTexture *gNeutralAlbedo;
bool gNeutralAlbedoAttempted;

static_assert(sizeof(DiskHeader) == 16, "Unexpected UXRH header layout");
static_assert(sizeof(DiskVertexV1) == sizeof(float)*26, "Unexpected UXRH v1 vertex layout");
static_assert(sizeof(DiskVertexV2) == sizeof(float)*56, "Unexpected UXRH v2 vertex layout");

float
Clamp01(float value)
{
	if(value < 0.0f) return 0.0f;
	if(value > 1.0f) return 1.0f;
	return value;
}

bool
ReadExact(int file, void *destination, size_t size)
{
	uint8 *bytes = (uint8*)destination;
	size_t offset = 0;
	while(offset < size){
		const size_t read = CFileMgr::Read(file, (char*)bytes+offset,
			(ssize_t)(size-offset));
		if(read == 0)
			return false;
		offset += read;
	}
	return true;
}

bool
LoadHandVariant(int variant, int hand)
{
	if(variant < 0 || variant >= HAND_VARIANT_COUNT || hand < 0 || hand >= HAND_COUNT)
		return false;
	HandMesh &mesh = gHands[variant][hand];
	if(mesh.attempted)
		return mesh.loaded;
	mesh.attempted = true;

	const char *path = nullptr;
	if(variant == 1){
		path = hand == 0 ?
			"models\\vrhands\\SlimHandLeft.uxrh" :
			"models\\vrhands\\SlimHandRight.uxrh";
	}else{
		path = hand == 0 ?
			"models\\vrhands\\BigHandLeft.uxrh" :
			"models\\vrhands\\BigHandRight.uxrh";
	}
	const int file = CFileMgr::OpenFile(path, "rb");
	if(file == 0)
		return false;

	DiskHeader header;
	bool ok = ReadExact(file, &header, sizeof(header));
	if(!ok || memcmp(header.magic, "UXRH", 4) != 0 ||
	   (header.version != 1 && header.version != 2) ||
	   header.vertexCount == 0 || header.vertexCount > MAX_VERTEX_COUNT ||
	   header.indexCount == 0 || header.indexCount > MAX_INDEX_COUNT ||
	   header.indexCount % 3 != 0){
		CFileMgr::CloseFile(file);
		return false;
	}

	const int poseCount = header.version == 2 ? POSE_COUNT_V2 : POSE_COUNT_V1;
	mesh.gridSize = header.version == 2 ? 3 : 2;
	mesh.vertices.resize(header.vertexCount);
	mesh.indices.resize(header.indexCount);
	mesh.renderVertices.resize(header.vertexCount);
	for(uint32 i = 0; i < header.vertexCount && ok; i++){
		if(header.version == 2){
			DiskVertexV2 vertex;
			ok = ReadExact(file, &vertex, sizeof(vertex));
			if(!ok)
				break;
			for(int pose = 0; pose < poseCount; pose++){
				mesh.vertices[i].position[pose] = CVector(
					vertex.position[pose][0], vertex.position[pose][1], vertex.position[pose][2]);
				mesh.vertices[i].normal[pose] = CVector(
					vertex.normal[pose][0], vertex.normal[pose][1], vertex.normal[pose][2]);
			}
			mesh.vertices[i].u = vertex.u;
			mesh.vertices[i].v = vertex.v;
		}else{
			DiskVertexV1 vertex;
			ok = ReadExact(file, &vertex, sizeof(vertex));
			if(!ok)
				break;
			for(int pose = 0; pose < poseCount; pose++){
				mesh.vertices[i].position[pose] = CVector(
					vertex.position[pose][0], vertex.position[pose][1], vertex.position[pose][2]);
				mesh.vertices[i].normal[pose] = CVector(
					vertex.normal[pose][0], vertex.normal[pose][1], vertex.normal[pose][2]);
			}
			mesh.vertices[i].u = vertex.u;
			mesh.vertices[i].v = vertex.v;
		}
	}
	if(ok)
		ok = ReadExact(file, &mesh.indices[0], mesh.indices.size()*sizeof(mesh.indices[0]));
	CFileMgr::CloseFile(file);
	if(ok){
		for(size_t i = 0; i < mesh.indices.size(); i++){
			if(mesh.indices[i] >= mesh.vertices.size()){
				ok = false;
				break;
			}
		}
	}
	if(!ok){
		mesh.vertices.clear();
		mesh.indices.clear();
		mesh.renderVertices.clear();
		return false;
	}
	mesh.loaded = true;
	// The grip=1, trigger=0 pose closes the other fingers while leaving the
	// index extended (pose 1 in v1, pose 6 in v2's 3x3 grid). Its most distal
	// surface vertex is the touch point, shared by every animated pose.
	const int pointPose = mesh.gridSize == 3 ? 6 : 1;
	mesh.indexTip=0;
	for(size_t i=1; i<mesh.vertices.size(); ++i)
		if(mesh.vertices[i].position[pointPose].x>mesh.vertices[mesh.indexTip].position[pointPose].x)
			mesh.indexTip=i;
	return true;
}

bool
ResolveHandMesh(int hand, PlayerAvatar::HandMeshClass meshClass,
                HandMesh *&outMesh, bool &outUsingDedicatedSlim)
{
	outMesh = nullptr;
	outUsingDedicatedSlim = false;
	if(meshClass == PlayerAvatar::HandMeshClass::Female && LoadHandVariant(1, hand)){
		outMesh = &gHands[1][hand];
		outUsingDedicatedSlim = true;
		return true;
	}
	if(LoadHandVariant(0, hand)){
		outMesh = &gHands[0][hand];
		return true;
	}
	return false;
}

RwTexture *
CreateTextureFromRwImage(RwImage *image)
{
	if(image == nil)
		return nil;
	int32 width, height, depth, format;
	RwImageFindRasterFormat(image, rwRASTERTYPETEXTURE,
		&width, &height, &depth, &format);
	RwRaster *raster = RwRasterCreate(width, height, depth, format);
	if(raster == nil || RwRasterSetFromImage(raster, image) == nil){
		if(raster) RwRasterDestroy(raster);
		RwImageDestroy(image);
		return nil;
	}
	RwImageDestroy(image);
	RwTexture *tex = RwTextureCreate(raster);
	if(tex == nil){
		RwRasterDestroy(raster);
		return nil;
	}
	RwTextureSetFilterMode(tex, rwFILTERLINEAR);
	return tex;
}

bool
LoadClaudeAlbedo(void)
{
	if(gClaudeAlbedoAttempted)
		return gClaudeAlbedo != nil;
	gClaudeAlbedoAttempted = true;
	RwImage *image = RtPNGImageRead("models\\vrhands\\ClaudeHandsAlbedo.png");
	if(image == nil)
		image = RtPNGImageRead("models\\vrhands\\BigHandsAlbedo.png");
	gClaudeAlbedo = CreateTextureFromRwImage(image);
	return gClaudeAlbedo != nil;
}

// Neutral luminance-balanced base albedo derived once from BigHandsAlbedo.png so runtime
// per-vertex skin-tone & tactical-glove tints reproduce cleanly without pinkish cast.
bool
LoadNeutralAlbedo(void)
{
	if(gNeutralAlbedoAttempted)
		return gNeutralAlbedo != nil;
	gNeutralAlbedoAttempted = true;
	RwImage *image = RtPNGImageRead("models\\vrhands\\BigHandsAlbedo.png");
	if(image == nil)
		image = RtPNGImageRead("models\\vrhands\\ClaudeHandsAlbedo.png");
	if(image == nil)
		return false;

	const int32 w = RwImageGetWidth(image);
	const int32 h = RwImageGetHeight(image);
	const int32 depth = RwImageGetDepth(image);
	const int32 stride = RwImageGetStride(image);
	uint8 *pixels = RwImageGetPixels(image);
	if(pixels != nil && (depth == 24 || depth == 32)){
		const int32 bpp = depth / 8;
		for(int32 y = 0; y < h; ++y){
			uint8 *row = pixels + y * stride;
			for(int32 x = 0; x < w; ++x){
				uint8 *px = row + x * bpp;
				const float lum = 0.299f * float(px[0]) + 0.587f * float(px[1]) + 0.114f * float(px[2]);
				int val = int(lum * 1.18f + 0.5f);
				if(val > 255) val = 255;
				if(val < 0) val = 0;
				const uint8 u = uint8(val);
				px[0] = u;
				px[1] = u;
				px[2] = u;
			}
		}
	}
	gNeutralAlbedo = CreateTextureFromRwImage(image);
	return gNeutralAlbedo != nil;
}

RwTexture *
ResolveAlbedo(bool useClaudeAlbedo)
{
	if(useClaudeAlbedo){
		if(LoadClaudeAlbedo())
			return gClaudeAlbedo;
		if(LoadNeutralAlbedo())
			return gNeutralAlbedo;
		return nil;
	}
	if(LoadNeutralAlbedo())
		return gNeutralAlbedo;
	if(LoadClaudeAlbedo())
		return gClaudeAlbedo;
	return nil;
}

CVector
InterpolatePose(const CVector pose[MAX_POSE_COUNT], int gridSize, float grip, float trigger)
{
	if(gridSize == 3){
		const float gs = grip * 2.0f;
		const float ts = trigger * 2.0f;
		const int gi = gs < 1.0f ? 0 : 1;
		const int ti = ts < 1.0f ? 0 : 1;
		const float gu = gs - (float)gi;
		const float tu = ts - (float)ti;
		const int i00 = gi * 3 + ti;
		const int i10 = (gi + 1) * 3 + ti;
		const int i01 = gi * 3 + (ti + 1);
		const int i11 = (gi + 1) * 3 + (ti + 1);
		const float w00 = (1.0f - gu) * (1.0f - tu);
		const float w10 = gu * (1.0f - tu);
		const float w01 = (1.0f - gu) * tu;
		const float w11 = gu * tu;
		return pose[i00]*w00 + pose[i10]*w10 + pose[i01]*w01 + pose[i11]*w11;
	}
	const float openWeight = (1.0f-grip)*(1.0f-trigger);
	const float gripWeight = grip*(1.0f-trigger);
	const float triggerWeight = (1.0f-grip)*trigger;
	const float bothWeight = grip*trigger;
	return pose[0]*openWeight + pose[1]*gripWeight +
		pose[2]*triggerWeight + pose[3]*bothWeight;
}

uint8
ShadeChannel(float shade)
{
	int value = (int)(shade*255.0f + 0.5f);
	if(value < 0) value = 0;
	if(value > 255) value = 255;
	return (uint8)value;
}

void
ApplyPdaHandRotation(int hand, CVector &right, CVector &up, CVector &forward)
{
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
	float pDeg = 0.0f, yDeg = 0.0f, rDeg = 0.0f;
	if(QuestPda::IsHeldInHand(hand))
		QuestPda::GetHoldHandRotationDeg(hand, pDeg, yDeg, rDeg);
	else if(QuestPda::IsPointingHand(hand))
		QuestPda::GetPointHandRotationDeg(hand, pDeg, yDeg, rDeg);
	else
		return;
	if(pDeg == 0.0f && yDeg == 0.0f && rDeg == 0.0f)
		return;
	const float kRad = 3.14159265f / 180.0f;
	if(pDeg != 0.0f){
		const float c = cosf(pDeg * kRad), s = sinf(pDeg * kRad);
		const CVector newUp = up * c - forward * s;
		const CVector newFwd = forward * c + up * s;
		up = newUp; forward = newFwd;
	}
	if(yDeg != 0.0f){
		const float c = cosf(yDeg * kRad), s = sinf(yDeg * kRad);
		const CVector newRight = right * c + forward * s;
		const CVector newFwd = forward * c - right * s;
		right = newRight; forward = newFwd;
	}
	if(rDeg != 0.0f){
		const float c = cosf(rDeg * kRad), s = sinf(rDeg * kRad);
		const CVector newRight = right * c + up * s;
		const CVector newUp = up * c - right * s;
		right = newRight; up = newUp;
	}
	right.Normalise();
	up.Normalise();
	forward.Normalise();
#else
	(void)hand; (void)right; (void)up; (void)forward;
#endif
}
}

void
Shutdown(void)
{
	if(gClaudeAlbedo){
		RwTextureDestroy(gClaudeAlbedo);
		gClaudeAlbedo = nil;
	}
	gClaudeAlbedoAttempted = false;
	if(gNeutralAlbedo){
		RwTextureDestroy(gNeutralAlbedo);
		gNeutralAlbedo = nil;
	}
	gNeutralAlbedoAttempted = false;
	for(int v = 0; v < HAND_VARIANT_COUNT; ++v){
		for(int hand = 0; hand < HAND_COUNT; hand++){
			HandMesh &mesh = gHands[v][hand];
			mesh.attempted = false;
			mesh.loaded = false;
			std::vector<HandVertex>().swap(mesh.vertices);
			std::vector<RwImVertexIndex>().swap(mesh.indices);
			std::vector<RwIm3DVertex>().swap(mesh.renderVertices);
		}
	}
}

bool
IndexTip(int hand, const CVector &position, const CVector &rightIn,
    const CVector &upIn, const CVector &forwardIn, float grip, float trigger, CVector *tip)
{
    if(!tip || hand<0 || hand>=HAND_COUNT) return false;
    CVector right = rightIn, up = upIn, forward = forwardIn;
    ApplyPdaHandRotation(hand, right, up, forward);
    grip=Clamp01(grip); trigger=Clamp01(trigger);
    const PlayerAvatar::VrHandAppearance app = PlayerAvatarModel::GetActiveLocalHandAppearance();
    HandMesh *meshPtr = nullptr;
    bool usingDedicatedSlim = false;
    if(ResolveHandMesh(hand, app.meshClass, meshPtr, usingDedicatedSlim) &&
       ResolveAlbedo(app.useClaudeAlbedo) != nil) {
        const HandMesh &mesh = *meshPtr;
        CVector local=InterpolatePose(mesh.vertices[mesh.indexTip].position,mesh.gridSize,grip,trigger);
        if(!usingDedicatedSlim){
            local.x *= app.scaleX;
            local.y *= app.scaleY;
            local.z *= app.scaleZ;
        }
        *tip=position+forward*(local.x-.055f)+right*local.z-up*local.y;
    } else {
        // Same two index segments as the procedural fallback in main.cpp.
        const float a=.10f+trigger*1.05f,b=.18f+trigger*2.00f;
        *tip=position+forward*.090f-up*.005f+right*.030f+
            (forward*cosf(a)-up*sinf(a))*.045f+(forward*cosf(b)-up*sinf(b))*.033f;
    }
    return true;
}

bool
Render(int hand, const CVector &position, const CVector &rightIn,
	const CVector &upIn, const CVector &forwardIn, float grip, float trigger,
	bool triggerTouch, bool thumbTouch, bool hasCapacitiveTouch)
{
	if(hand < 0 || hand >= HAND_COUNT)
		return false;
	const PlayerAvatar::VrHandAppearance app = PlayerAvatarModel::GetActiveLocalHandAppearance();
	HandMesh *meshPtr = nullptr;
	bool usingDedicatedSlim = false;
	RwTexture *albedo = ResolveAlbedo(app.useClaudeAlbedo);
	if(!ResolveHandMesh(hand, app.meshClass, meshPtr, usingDedicatedSlim) || albedo == nil)
		return false;
	CVector right = rightIn, up = upIn, forward = forwardIn;
	ApplyPdaHandRotation(hand, right, up, forward);
	HandMesh &mesh = *meshPtr;
	const float sx = usingDedicatedSlim ? 1.0f : app.scaleX;
	const float sy = usingDedicatedSlim ? 1.0f : app.scaleY;
	const float sz = usingDedicatedSlim ? 1.0f : app.scaleZ;
	grip = Clamp01(grip);
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
	if(!hasCapacitiveTouch){
		const androidgame::PadInput &pad = androidgame::GetPadInput();
		if(pad.hasCapacitiveTouch){
			hasCapacitiveTouch = true;
			triggerTouch = (hand == 0) ? pad.leftTriggerTouch : pad.rightTriggerTouch;
			thumbTouch = (hand == 0) ? pad.leftThumbTouch : pad.rightThumbTouch;
		}
	}
	const bool pointingUi = QuestPda::IsPointingHand(hand);
	const bool holdingMag = OculusVR::IsManualReloadHandActive(hand);
	const bool grippingWheel = OculusVR::IsImmersiveSteeringHandleGrabbed(hand);
	const bool grabbingCabin = OculusVR::IsGrabbingVehicleCabinControl(hand);
	const bool holdingWeapon = OculusVR::IsTrackedWeaponHeld(hand);
	if(pointingUi && !holdingWeapon){
		// Outstretched index finger for PDA/radio touch & laser interaction.
		grip = grip > 0.78f ? grip : 0.78f;
		trigger = 0.0f;
	}else if(holdingMag){
		// Magazine / shell pinch grip.
		grip = grip > 0.72f ? grip : 0.72f;
		trigger = trigger > 0.62f ? trigger : 0.62f;
	}else if(grippingWheel || grabbingCabin){
		// Closed steering-wheel / cabin-lever wrap.
		grip = grip > 0.86f ? grip : 0.86f;
		trigger = trigger > 0.70f ? trigger : 0.70f;
	}else{
		trigger = VrStickResponse::ComputeTriggerPoseWeight(trigger, triggerTouch, hasCapacitiveTouch);
	}
#else
	trigger = VrStickResponse::ComputeTriggerPoseWeight(trigger, triggerTouch, hasCapacitiveTouch);
#endif
	const float thumbsUp = VrStickResponse::ComputeThumbsUpWeight(grip, thumbTouch, hasCapacitiveTouch);

	CVector lightDirection(-0.35f, -0.25f, 0.90f);
	const int32 sunIdx = CTimeCycle::m_CurrentStoredValue & 15;
	const CVector &sunDir = CTimeCycle::m_VectorToSun[sunIdx];
	if(sunDir.MagnitudeSqr() > 0.001f){
		lightDirection = sunDir + CVector(0.0f, 0.0f, 0.65f);
	}
	lightDirection.Normalise();

	// Blend world timecycle color with a readable floor so the hands match
	// Claude's jacket and weapons across day, night, and rain without glowing.
	const float tcAmbR = 0.56f + 0.44f*Clamp01(CTimeCycle::GetAmbientRed()*1.35f + 0.18f);
	const float tcAmbG = 0.56f + 0.44f*Clamp01(CTimeCycle::GetAmbientGreen()*1.35f + 0.18f);
	const float tcAmbB = 0.56f + 0.44f*Clamp01(CTimeCycle::GetAmbientBlue()*1.35f + 0.18f);
	const float tcDirR = 0.50f + 0.50f*Clamp01(CTimeCycle::GetDirectionalRed()*1.25f + 0.20f);
	const float tcDirG = 0.50f + 0.50f*Clamp01(CTimeCycle::GetDirectionalGreen()*1.25f + 0.20f);
	const float tcDirB = 0.50f + 0.50f*Clamp01(CTimeCycle::GetDirectionalBlue()*1.25f + 0.20f);

	// Build a minimal-twist forearm-aligned basis anchored at the wrist pivot so
	// the darkened wrist stub stays welded inside Claude's sleeve and bends
	// smoothly across the wrist crease instead of poking out when rotated.
	const CVector wristPivot = position - forward * 0.055f;
	CVector armForward = forward, armRight = right, armUp = up;
	bool hasForearm = false;
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
	CVector solvedForearm;
	if(VrBodyIK::GetSolvedForearmDirection(hand, &solvedForearm)){
		const float cosAngle = DotProduct(forward, solvedForearm);
		if(cosAngle > -0.85f){
			armForward = solvedForearm;
			const CVector axis = CrossProduct(forward, armForward);
			const float sinLenSq = axis.MagnitudeSqr();
			if(sinLenSq > 1.0e-6f){
				const float sinLen = sqrtf(sinLenSq);
				const CVector k = axis * (1.0f / sinLen);
				const float c = cosAngle;
				const float oneMinusC = 1.0f - c;
				auto swing = [&](const CVector &v) {
					return v * c + CrossProduct(k, v) * sinLen + k * (DotProduct(k, v) * oneMinusC);
				};
				armRight = swing(right);
				armUp = swing(up);
				armRight -= armForward * DotProduct(armRight, armForward);
				armUp -= armForward * DotProduct(armUp, armForward);
				if(armRight.MagnitudeSqr() > 1.0e-6f && armUp.MagnitudeSqr() > 1.0e-6f){
					armRight.Normalise();
					armUp.Normalise();
					hasForearm = true;
				}
			}
		}
	}
#endif

	for(size_t i = 0; i < mesh.vertices.size(); i++){
		const HandVertex &source = mesh.vertices[i];
		CVector localPosition = InterpolatePose(source.position, mesh.gridSize, grip, trigger);
		// Subtle anatomical thumbs-up extension when gripping with thumb lifted
		// off capacitive sensors (thumb resides on the medial +Z/-Z side of palm).
		if(thumbsUp > 0.01f){
			const float thumbSign = (hand == 0) ? 1.0f : -1.0f;
			const float medial = localPosition.z * thumbSign;
			if(medial > 0.018f && localPosition.x > 0.015f && localPosition.x < 0.095f){
				const float w = Clamp01((medial - 0.018f) / 0.025f) * thumbsUp;
				localPosition.y -= 0.018f * w;
				localPosition.z += thumbSign * 0.006f * w;
			}
		}
		CVector localNormal = InterpolatePose(source.normal, mesh.gridSize, grip, trigger);
		if(localNormal.MagnitudeSqr() > 0.000001f)
			localNormal.Normalise();

		localPosition.x *= sx;
		localPosition.y *= sy;
		localPosition.z *= sz;

		// Local +X runs along the fingers, +Y along the palm normal and +Z across
		// the palm. Anchor the wrist pivot 5.5 cm behind the controller origin.
		const CVector handOffset = forward * localPosition.x +
			right * localPosition.z - up * localPosition.y;
		CVector worldPosition;
		CVector worldNormal;
		if(hasForearm && localPosition.x < 0.020f){
			const float wt = Clamp01((localPosition.x + 0.014f) / 0.034f);
			const float w = wt * wt * (3.0f - 2.0f * wt);
			const CVector armOffset = armForward * localPosition.x +
				armRight * localPosition.z - armUp * localPosition.y;
			worldPosition = wristPivot + armOffset * (1.0f - w) + handOffset * w;
			const CVector handNrm = forward * localNormal.x +
				right * localNormal.z - up * localNormal.y;
			const CVector armNrm = armForward * localNormal.x +
				armRight * localNormal.z - armUp * localNormal.y;
			worldNormal = armNrm * (1.0f - w) + handNrm * w;
		}else{
			worldPosition = wristPivot + handOffset;
			worldNormal = forward * localNormal.x +
				right * localNormal.z - up * localNormal.y;
		}
		if(worldNormal.MagnitudeSqr() > 0.000001f)
			worldNormal.Normalise();
		const float diffuse = DotProduct(worldNormal, lightDirection);
		const float posDiffuse = diffuse > 0.0f ? diffuse : 0.0f;
		const float backFill = diffuse < 0.0f ? (-diffuse * 0.12f) : 0.0f;
		const float baseShade = app.gloved
			? (0.58f + 0.42f*posDiffuse + backFill * 0.7f)
			: (0.70f + 0.30f*posDiffuse + backFill);

		// Soft shadow where the wrist tucks into the active outfit's sleeve cuff.
		const float cuffT = Clamp01((localPosition.x - 0.002f) / 0.024f);
		const float cuffSmooth = cuffT * cuffT * (3.0f - 2.0f * cuffT);
		const float cuffMin = Clamp01(app.cuffShadeMin);
		const float cuffShade = cuffMin + (1.0f - cuffMin) * cuffSmooth;

		const float shadeR = baseShade * cuffShade * app.tintR * (0.72f*tcAmbR + 0.28f*tcDirR);
		const float shadeG = baseShade * cuffShade * app.tintG * (0.72f*tcAmbG + 0.28f*tcDirG);
		const float shadeB = baseShade * cuffShade * app.tintB * (0.72f*tcAmbB + 0.28f*tcDirB);

		RwIm3DVertex &destination = mesh.renderVertices[i];
		RwIm3DVertexSetPos(&destination, worldPosition.x, worldPosition.y, worldPosition.z);
		RwIm3DVertexSetU(&destination, source.u);
		RwIm3DVertexSetV(&destination, source.v);
		RwIm3DVertexSetRGBA(&destination,
			ShadeChannel(shadeR), ShadeChannel(shadeG), ShadeChannel(shadeB), 255);
	}

	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, RwTextureGetRaster(albedo));
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERLINEAR);
	RwRenderStateSet(rwRENDERSTATETEXTUREADDRESS, (void*)rwTEXTUREADDRESSCLAMP);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);
	bool rendered = false;
	if(GameRender::BeginImmediate3D(&mesh.renderVertices[0], (uint32)mesh.renderVertices.size(), nil,
	   rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA|rwIM3D_VERTEXUV,
	   GameRender::IMMEDIATE3D_DRAW_VR_HAND_MESH)){
		rendered = GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST,
			&mesh.indices[0], (int32)mesh.indices.size());
		GameRender::EndImmediate3D();
	}
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	return rendered;
}
}
