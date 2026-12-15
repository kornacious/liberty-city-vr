#include "common.h"
#include "VrCutsceneCamera.h"
#include "VrSettingsStore.h"
#include "android.h"
#include "platform_android.h"
#include "CutsceneMgr.h"
#include "Entity.h"
#include "Ped.h"
#include "PlayerPed.h"
#include "Vehicle.h"
#include "World.h"
#include "ModelInfo.h"
#include "RpAnimBlend.h"
#include "AnimBlendClumpData.h"
#include "Bones.h"

#include "RuntimeLog.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#define ALOG(...)  __android_log_print(ANDROID_LOG_INFO,  "LibertyVR", __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, "LibertyVR", __VA_ARGS__)

namespace {

CEntity *gCutsceneCameraActor = nil;

// Skinned actors expose their posed head through the hanim matrix array.
// Original non-skinned actors use the named-frame path below.
RpHAnimHierarchy*
GetPosedHeadHierarchy(CEntity *entity)
{
	if(entity == nil || entity->m_rwObject == nil ||
	   RwObjectGetType(entity->m_rwObject) != rpCLUMP)
		return nil;
	RpClump *clump = (RpClump*)entity->m_rwObject;
	if(!IsClumpSkinned(clump))
		return nil;
	RpHAnimHierarchy *hierarchy = GetAnimHierarchyFromSkinClump(clump);
	if(hierarchy == nil || RpHAnimIDGetIndex(hierarchy, BONE_head) < 0 ||
	   RpHAnimHierarchyGetMatrixArray(hierarchy) == nil)
		return nil;
	return hierarchy;
}

// Original actors animate named frames instead of skin bones.
RwFrame *
GetAnimatedHeadFrame(CEntity *entity)
{
	if(entity == nil || entity->m_rwObject == nil ||
	   RwObjectGetType(entity->m_rwObject) != rpCLUMP)
		return nil;
	RpClump *clump = (RpClump*)entity->m_rwObject;
	if(IsClumpSkinned(clump) || !RpAnimBlendClumpIsInitialized(clump))
		return nil;
	AnimBlendFrameData *head = RpAnimBlendClumpFindFrame(clump, "Shead");
	return head != nil ? head->frame : nil;
}

bool
HasAnimatedHead(CEntity *entity)
{
	return GetPosedHeadHierarchy(entity) != nil ||
		GetAnimatedHeadFrame(entity) != nil;
}

int
StageCutsceneCameras(CEntity **actors, int maxActors)
{
	int staged = 0;
	const int count = Min(CCutsceneMgr::GetNumCutsceneObjects(),
		(int)NUMCUTSCENEOBJECTS);
	for(int i = 0; i < count && staged < maxActors; i++){
		CEntity *actor = CCutsceneMgr::GetCutsceneObject(i);
		if(HasAnimatedHead(actor))
			actors[staged++] = actor;
	}
	if(staged > 0 || CCutsceneMgr::IsRunning() ||
	   CCutsceneMgr::IsCutsceneProcessing())
		return staged;
	CPlayerPed *player = FindPlayerPed();
	if(player == nil)
		return staged;
	if(HasAnimatedHead(player) && staged < maxActors)
		actors[staged++] = player;
	CVehicle *vehicle = player->bInVehicle ? player->m_pMyVehicle : nil;
	if(vehicle == nil)
		return staged;
	if(vehicle->pDriver != nil && vehicle->pDriver != player &&
	   HasAnimatedHead(vehicle->pDriver) && staged < maxActors)
		actors[staged++] = vehicle->pDriver;
	for(int i = 0; i < (int)ARRAY_SIZE(vehicle->pPassengers) &&
	    staged < maxActors; i++){
		CPed *passenger = vehicle->pPassengers[i];
		if(passenger != nil && passenger != player &&
		   HasAnimatedHead(passenger))
			actors[staged++] = passenger;
	}
	return staged;
}

bool
GetAnimatedActorHead(CEntity *actor, CVector *head, CVector *forward)
{
	if(!VrCutsceneCamera::GetAnimatedPedHeadPose(actor, head, forward))
		return false;
	gCutsceneCameraActor = actor;
	return true;
}

struct CutsceneCameraAnchorProfile {
	bool used;
	int modelIndex;
	char modelName[48];
	float sideCm;
	float forwardCm;
	float heightCm;
};

static const int CUTSCENE_CAMERA_ANCHOR_PROFILE_LIMIT = 128;
CutsceneCameraAnchorProfile gCutsceneCameraAnchorProfiles[
	CUTSCENE_CAMERA_ANCHOR_PROFILE_LIMIT];
int gCutsceneCameraAnchorProfileCount = 0;
bool gCutsceneCameraAnchorProfilesLoaded = false;
bool gCutsceneCameraAnchorDefaultsSeeded = false;
bool gCutsceneCameraAnchorCalibrationActive = false;
int gCutsceneCameraAnchorCalibrationProfile = -1;
int gCutsceneCameraAnchorCalibrationModel = -1;
char gCutsceneCameraAnchorCalibrationName[48];
float gCutsceneCameraAnchorOriginalSideCm = 0.0f;
float gCutsceneCameraAnchorOriginalForwardCm = 0.0f;
float gCutsceneCameraAnchorOriginalHeightCm = 0.0f;

bool
GetCutsceneCameraAnchorPath(char *out, size_t outSize)
{
	if(out == nil || outSize == 0)
		return false;
	const char *root = platform::configurationRoot();
	if(root == nil || root[0] == '\0')
		return false;
	const int written = snprintf(out, outSize,
		"%s/vr_cutscene_camera_anchors.cfg", root);
	return written > 0 && (size_t)written < outSize;
}

void
GetCutsceneCameraModelKey(int modelIndex, char *out, size_t outSize)
{
	if(out == nil || outSize == 0)
		return;
	const char *name = nil;
	if(modelIndex >= 0){
		CBaseModelInfo *model = CModelInfo::GetModelInfo(modelIndex);
		name = model != nil ? model->GetModelName() : nil;
	}
	if(name == nil || name[0] == '\0'){
		snprintf(out, outSize, "MODEL_%d", modelIndex);
		return;
	}
	size_t written = 0;
	for(; *name != '\0' && written+1 < outSize; name++){
		char c = *name;
		if(c >= 'a' && c <= 'z')
			c = (char)(c-'a'+'A');
		if(!((c >= 'A' && c <= 'Z') ||
		     (c >= '0' && c <= '9') || c == '_' || c == '-'))
			c = '_';
		out[written++] = c;
	}
	out[written] = '\0';
	if(written == 0)
		snprintf(out, outSize, "MODEL_%d", modelIndex);
}

int
FindCutsceneCameraAnchorProfile(const char *modelName, int modelIndex, bool create)
{
	for(int i = 0; i < gCutsceneCameraAnchorProfileCount; i++){
		CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[i];
		if(profile.used && strcmp(profile.modelName, modelName) == 0){
			profile.modelIndex = modelIndex;
			return i;
		}
	}
	if(!create || gCutsceneCameraAnchorProfileCount >= CUTSCENE_CAMERA_ANCHOR_PROFILE_LIMIT)
		return -1;
	const int index = gCutsceneCameraAnchorProfileCount++;
	CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[index];
	memset(&profile, 0, sizeof(profile));
	profile.used = true;
	profile.modelIndex = modelIndex;
	snprintf(profile.modelName, sizeof(profile.modelName), "%s", modelName);
	return index;
}

void
SeedCutsceneCameraAnchorDefaults(void)
{
	if(gCutsceneCameraAnchorDefaultsSeeded)
		return;
	gCutsceneCameraAnchorDefaultsSeeded = true;
	struct BuiltInAnchor {
		const char *modelName;
		int modelIndex;
		float sideCm;
		float forwardCm;
		float heightCm;
	};
	static const BuiltInAnchor defaults[] = {
		{ "CSPLAY",  109, -1.278f,  9.788f,  2.942f },
		{ "PLAYER",    0, -3.232f,  6.593f, 16.020f },
		{ "PLAYER2",   0, -1.210f, 11.107f, 18.265f },
		{ "CSPLAY2", 109,  1.684f,  9.417f,  4.843f }
	};
	for(size_t i = 0; i < ARRAY_SIZE(defaults); i++){
		const BuiltInAnchor &value = defaults[i];
		const int index = FindCutsceneCameraAnchorProfile(
			value.modelName, value.modelIndex, true);
		if(index < 0){
			ALOGE("cutscene camera anchor default table is full for %s", value.modelName);
			continue;
		}
		CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[index];
		profile.sideCm = value.sideCm;
		profile.forwardCm = value.forwardCm;
		profile.heightCm = value.heightCm;
	}
}

void
LoadCutsceneCameraAnchorProfiles(void)
{
	if(gCutsceneCameraAnchorProfilesLoaded)
		return;
	SeedCutsceneCameraAnchorDefaults();
	char path[512];
	if(!GetCutsceneCameraAnchorPath(path, sizeof(path)))
		return;
	FILE *file = fopen(path, "rb");
	if(file != nil){
		char line[192];
		while(fgets(line, sizeof(line), file) != nil){
			char modelName[48];
			int modelIndex = -1;
			float sideCm = 0.0f, forwardCm = 0.0f, heightCm = 0.0f;
			if(sscanf(line, "%47s %d %f %f %f", modelName, &modelIndex,
			   &sideCm, &forwardCm, &heightCm) != 5)
				continue;
			const int index = FindCutsceneCameraAnchorProfile(
				modelName, modelIndex, true);
			if(index < 0)
				break;
			CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[index];
			profile.sideCm = std::clamp(sideCm, -50.0f, 50.0f);
			profile.forwardCm = std::clamp(forwardCm, -50.0f, 50.0f);
			profile.heightCm = std::clamp(heightCm, -50.0f, 50.0f);
		}
		fclose(file);
	}
	gCutsceneCameraAnchorProfilesLoaded = true;
	ALOG("cutscene camera anchors loaded: %d profile(s) from %s",
		gCutsceneCameraAnchorProfileCount, path);
}

bool
SaveCutsceneCameraAnchorProfiles(void)
{
	char path[512];
	if(!GetCutsceneCameraAnchorPath(path, sizeof(path))){
		ALOGE("cutscene camera anchor save skipped: game-data path unavailable");
		return false;
	}
	std::string out = "# model modelIndex sideCm forwardCm heightCm\n";
	char line[160];
	for(int i = 0; i < gCutsceneCameraAnchorProfileCount; i++){
		const CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[i];
		if(!profile.used)
			continue;
		snprintf(line, sizeof(line), "%s %d %.3f %.3f %.3f\n", profile.modelName,
			profile.modelIndex, profile.sideCm, profile.forwardCm, profile.heightCm);
		out += line;
	}
	if(!VrSettingsStore::AtomicWriteTextFile(path, out)){
		ALOGE("failed while atomically writing cutscene camera anchor profiles: %s", path);
		return false;
	}
	if(VrSettingsStore::Global().IsInitialized()){
		VrSettingsStore::BatchGuard batch(VrSettingsStore::Global());
		for(int i = 0; i < gCutsceneCameraAnchorProfileCount; i++){
			const CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[i];
			if(!profile.used) continue;
			char val[128];
			snprintf(val, sizeof(val), "%d %.4f %.4f %.4f",
				profile.modelIndex, profile.sideCm, profile.forwardCm, profile.heightCm);
			VrSettingsStore::Global().SetString("CutsceneAnchors", profile.modelName, val);
		}
	}
	ALOG("cutscene camera anchor profiles saved: %d profile(s) to %s",
		gCutsceneCameraAnchorProfileCount, path);
	return true;
}

} // namespace

namespace VrCutsceneCamera {

void ResetActiveActor() { gCutsceneCameraActor = nil; }
CEntity *ActiveActor() { return gCutsceneCameraActor; }
RpHAnimHierarchy *GetEntityPosedHeadHierarchy(CEntity *entity) { return GetPosedHeadHierarchy(entity); }

bool
GetAnimatedPedHeadPose(CEntity *actor, CVector *head, CVector *forward)
{
	if(actor == nil || head == nil || forward == nil)
		return false;
	RwMatrix *bonePose = nil;
	RpHAnimHierarchy *hierarchy = GetPosedHeadHierarchy(actor);
	if(hierarchy != nil){
		const int headIndex = RpHAnimIDGetIndex(hierarchy, BONE_head);
		bonePose = &RpHAnimHierarchyGetMatrixArray(hierarchy)[headIndex];
	}else{
		RwFrame *frame = GetAnimatedHeadFrame(actor);
		if(frame == nil)
			return false;
		bonePose = RwFrameGetLTM(frame);
	}

	*head = CVector(RwMatrixGetPos(bonePose)->x,
		RwMatrixGetPos(bonePose)->y,
		RwMatrixGetPos(bonePose)->z);
	*forward = CVector(RwMatrixGetUp(bonePose)->x,
		RwMatrixGetUp(bonePose)->y,
		RwMatrixGetUp(bonePose)->z);
	forward->z = 0.0f;
	if(forward->MagnitudeSqr() < 0.0001f){
		*forward = actor->GetForward();
		forward->z = 0.0f;
	}
	if(forward->MagnitudeSqr() < 0.0001f)
		*forward = CVector(0.0f, 1.0f, 0.0f);
	forward->Normalise();
	return true;
}

bool
GetCutsceneActorHead(int camera, CVector *head, CVector *forward)
{
	gCutsceneCameraActor = nil;
	if(camera <= 0)
		return false;
	CEntity *actors[NUMCUTSCENEOBJECTS];
	const int staged = StageCutsceneCameras(actors, ARRAY_SIZE(actors));
	if(camera > staged)
		return false;
	CEntity *actor = actors[camera-1];
	return GetAnimatedActorHead(actor, head, forward);
}

void
GetCutsceneCameraAnchorOffset(CEntity *actor, float *sideCm,
	float *forwardCm, float *heightCm)
{
	if(sideCm != nil) *sideCm = 0.0f;
	if(forwardCm != nil) *forwardCm = 0.0f;
	if(heightCm != nil) *heightCm = 0.0f;
	if(actor == nil)
		return;
	const int modelIndex = actor->GetModelIndex();
	if(modelIndex < 0)
		return;
	LoadCutsceneCameraAnchorProfiles();
	char modelName[48];
	GetCutsceneCameraModelKey(modelIndex, modelName, sizeof(modelName));
	int index = FindCutsceneCameraAnchorProfile(modelName, modelIndex, false);
	if(index < 0){
		const bool isLivePlayer = actor == FindPlayerPed();
		const char *fallbackName = isLivePlayer ? "PLAYER" : "CSPLAY";
		for(int i = 0; i < gCutsceneCameraAnchorProfileCount; i++){
			const CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[i];
			if(profile.used && strcmp(profile.modelName, fallbackName) == 0){
				index = i;
				break;
			}
		}
	}
	if(index < 0)
		return;
	const CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[index];
	if(sideCm != nil) *sideCm = profile.sideCm;
	if(forwardCm != nil) *forwardCm = profile.forwardCm;
	if(heightCm != nil) *heightCm = profile.heightCm;
}

} // namespace VrCutsceneCamera

void *
androidgame::VrCutsceneCameraActor(void)
{
	return gCutsceneCameraActor;
}

int
androidgame::VrCutsceneCameraCount(void)
{
	CEntity *actors[NUMCUTSCENEOBJECTS];
	return StageCutsceneCameras(actors, ARRAY_SIZE(actors))+1;
}

bool
androidgame::VrCutsceneCameraAnchorCalibrationActive(void)
{
	return gCutsceneCameraAnchorCalibrationActive;
}

bool
androidgame::VrStartCutsceneCameraAnchorCalibration(void)
{
	if(gCutsceneCameraAnchorCalibrationActive)
		return true;
	CEntity *actor = gCutsceneCameraActor;
	if(actor == nil){
		ALOG("cutscene camera calibration unavailable: camera is not using an animated actor head");
		return false;
	}
	LoadCutsceneCameraAnchorProfiles();
	if(!gCutsceneCameraAnchorProfilesLoaded){
		ALOG("cutscene camera calibration unavailable: Quest storage is not ready");
		return false;
	}
	const int modelIndex = actor->GetModelIndex();
	char modelName[48];
	GetCutsceneCameraModelKey(modelIndex, modelName, sizeof(modelName));
	const int index = FindCutsceneCameraAnchorProfile(modelName, modelIndex, true);
	if(index < 0){
		ALOGE("cutscene camera calibration profile table is full");
		return false;
	}
	CutsceneCameraAnchorProfile &profile = gCutsceneCameraAnchorProfiles[index];
	gCutsceneCameraAnchorCalibrationProfile = index;
	gCutsceneCameraAnchorCalibrationModel = modelIndex;
	snprintf(gCutsceneCameraAnchorCalibrationName,
		sizeof(gCutsceneCameraAnchorCalibrationName), "%s", modelName);
	gCutsceneCameraAnchorOriginalSideCm = profile.sideCm;
	gCutsceneCameraAnchorOriginalForwardCm = profile.forwardCm;
	gCutsceneCameraAnchorOriginalHeightCm = profile.heightCm;
	gCutsceneCameraAnchorCalibrationActive = true;
	return true;
}

void
androidgame::VrAdjustCutsceneCameraAnchor(float sideCm, float forwardCm, float heightCm)
{
	if(!gCutsceneCameraAnchorCalibrationActive ||
	   gCutsceneCameraAnchorCalibrationProfile < 0 ||
	   gCutsceneCameraAnchorCalibrationProfile >= gCutsceneCameraAnchorProfileCount)
		return;
	CutsceneCameraAnchorProfile &profile =
		gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile];
	profile.sideCm = std::clamp(profile.sideCm+sideCm, -50.0f, 50.0f);
	profile.forwardCm = std::clamp(profile.forwardCm+forwardCm, -50.0f, 50.0f);
	profile.heightCm = std::clamp(profile.heightCm+heightCm, -50.0f, 50.0f);
}

bool
androidgame::VrSaveCutsceneCameraAnchorCalibration(void)
{
	if(!gCutsceneCameraAnchorCalibrationActive)
		return false;
	if(!SaveCutsceneCameraAnchorProfiles())
		return false;
	gCutsceneCameraAnchorCalibrationActive = false;
	return true;
}

void
androidgame::VrCancelCutsceneCameraAnchorCalibration(void)
{
	if(!gCutsceneCameraAnchorCalibrationActive)
		return;
	if(gCutsceneCameraAnchorCalibrationProfile >= 0 &&
	   gCutsceneCameraAnchorCalibrationProfile < gCutsceneCameraAnchorProfileCount){
		CutsceneCameraAnchorProfile &profile =
			gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile];
		profile.sideCm = gCutsceneCameraAnchorOriginalSideCm;
		profile.forwardCm = gCutsceneCameraAnchorOriginalForwardCm;
		profile.heightCm = gCutsceneCameraAnchorOriginalHeightCm;
	}
	gCutsceneCameraAnchorCalibrationActive = false;
}

void
androidgame::VrGetCutsceneCameraAnchorCalibrationStatus(char *modelName,
	int modelNameSize, float *sideCm, float *forwardCm, float *heightCm,
	int *modelIndex)
{
	if(modelName != nil && modelNameSize > 0)
		snprintf(modelName, modelNameSize, "%s",
			gCutsceneCameraAnchorCalibrationActive ?
			gCutsceneCameraAnchorCalibrationName : "NONE");
	if(sideCm != nil) *sideCm = 0.0f;
	if(forwardCm != nil) *forwardCm = 0.0f;
	if(heightCm != nil) *heightCm = 0.0f;
	if(modelIndex != nil) *modelIndex = -1;
	if(!gCutsceneCameraAnchorCalibrationActive ||
	   gCutsceneCameraAnchorCalibrationProfile < 0 ||
	   gCutsceneCameraAnchorCalibrationProfile >= gCutsceneCameraAnchorProfileCount)
		return;
	const CutsceneCameraAnchorProfile &profile =
		gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile];
	if(sideCm != nil) *sideCm = profile.sideCm;
	if(forwardCm != nil) *forwardCm = profile.forwardCm;
	if(heightCm != nil) *heightCm = profile.heightCm;
	if(modelIndex != nil) *modelIndex = gCutsceneCameraAnchorCalibrationModel;
}
