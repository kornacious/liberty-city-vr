// Public androidgame::Vr* query/state API, PDA settings bridge, and HUD overlay.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrPersistentModes.h"
#include "World.h"
#include "Vehicle.h"
#include "OculusVR.h"
#include "QuestRadio.h"
#include "QuestPda.h"
#include "QuestGameSettings.h"
#include "QuestNativeSettings.h"
#include "VrComfortPresets.h"
#include "VrComfortVignette.h"
#include "VrStickResponse.h"
#include "QuestProfiler.h"
#include "SimulationReplay.h"
#include "xr_vulkan_session.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "QuestNeoEffects.h"
#include "VehiclePlacement.h"
#include "vulkan/rwvk.h"
#include "Frontend.h"
#include "WorldSession.h"
#include "PointLights.h"
#include "Timecycle.h"
#include "VrCheatMenu.h"
#include "Camera.h"
#include "PlayerPed.h"
#include "Timer.h"

namespace androidgame {

bool
VrCollectNativeSettings(QuestNativeSettings::Page &page)
{
	if(!gSettingsFromFrontend || !gVrMenuVisible) return false;
	NormalizeMenuSelection();
	gNativeSettingsPage = &page;
	DrawSharedSettingsPage();
	page.categories = gVrMenuPage == VR_MENU_PAGE_SETTINGS;
	if(gVrMenuPage == VR_MENU_PAGE_AUDIO) {
		page.radioStation = QuestGameSettings::RadioStation();
		page.customRadioAvailable = QuestGameSettings::CustomRadioAvailable();
	}
	gNativeSettingsPage = nil;
	return true;
}

bool
VrCollectPdaSettingsPage(QuestNativeSettings::Page &page)
{
	if(!gVrMenuVisible) return false;
	NormalizeMenuSelection();
	gNativeSettingsPage = &page;
	DrawSharedSettingsPage();
	page.categories = gVrMenuPage == VR_MENU_PAGE_SETTINGS;
	if(gVrMenuPage == VR_MENU_PAGE_AUDIO) {
		page.radioStation = QuestGameSettings::RadioStation();
		page.customRadioAvailable = QuestGameSettings::CustomRadioAvailable();
	}
	gNativeSettingsPage = nil;
	return true;
}

bool
VrIsMenuVisible(void)
{
	return gVrMenuVisible;
}

bool
VrIsMenuFromFrontend(void)
{
	return gSettingsFromFrontend;
}

bool
VrIsWelcomeFirstRunActive(void)
{
	return gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_ABOUT && gVrWelcomeFirstRun;
}

int
VrGetMenuPage(void)
{
	return gVrMenuPage;
}

void
VrSelectPdaPage(int page)
{
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION &&
	   page != VR_MENU_PAGE_VEHICLE_CALIBRATION)
		OculusVR::SetQuestVehicleCalibrationPreview(false);
	gVrMenuPage = page;
	if(gVrMenuPage == VR_MENU_PAGE_MODEL_ASSETS){
		const char *root = platform::gameDataRoot();
		gVrUpstateAvailable = !WorldSession::IsViewer() && QuestUpstate::Available(root);
		gVrUpstateRequested = gVrUpstateAvailable && QuestUpstate::Requested(root);
		gVrUpstateSaveFailed = false;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS) OpenCheatMenu();
	if(gVrMenuPage == VR_MENU_PAGE_MISSIONS) {
		gVrMissionCategory = -1;
		gVrMissionCategorySelection = 0;
		gVrMissionSelection = 0;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CALIBRATION) {
		gVrCalibrationGroup = -1;
		gVrCalibrationNotice[0] = '\0';
	}
	if(gVrMenuPage == VR_MENU_PAGE_SIMULATION) SimulationReplayMenuAction(-1, 0);
	if(gVrMenuPage == VR_MENU_PAGE_ABOUT) {
		gVrWelcomeFirstRun = false;
		gVrWelcomePending = false;
		gVrAboutDismissArmed = false;
	}
	*CurrentMenuSelection() = 0;
	NormalizeMenuSelection();
}

void
VrDispatchPdaRowAction(int visibleRowIndex, int actionMode)
{
	if(!gVrMenuVisible || visibleRowIndex < 0) return;
	const int itemCount = CurrentMenuItemCount();
	int visibleIdx = 0;
	int targetItem = -1;
	for(int item = 0; item < itemCount; ++item) {
		if(!IsMenuItemVisible(gVrMenuPage, item)) continue;
		if(visibleIdx == visibleRowIndex) {
			targetItem = item;
			break;
		}
		++visibleIdx;
	}
	if(targetItem < 0) return;
	*CurrentMenuSelection() = targetItem;
	gPdaPendingAction = true;
	gPdaPendingMode = actionMode;
}

bool
VrPdaNavigateBack(void)
{
	if(!gVrMenuVisible) return false;
	const int prevPage = gVrMenuPage;
	ReturnFromCurrentMenuPage();
	// In the tabbed LovePad UI, popping a nested sub-screen returns true.
	// Reaching the hidden flat root page means we're ready to return to Home.
	if(!gVrMenuVisible || gVrMenuPage == VR_MENU_PAGE_SETTINGS) {
		gVrMenuVisible = true;
		gVrMenuPage = prevPage;
		NormalizeMenuSelection();
		return false;
	}
	NormalizeMenuSelection();
	return true;
}

bool
VrPdaCyclePage(int direction)
{
	if(!gVrMenuVisible || direction == 0) return false;
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS &&
	   gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR) {
		const bool ok = CycleQuestCheatMenuSelection(direction);
		NormalizeMenuSelection();
		return ok;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE) {
		gVrVehicleSubpage = 1 - gVrVehicleSubpage;
		*CurrentMenuSelection() = 0;
		NormalizeMenuSelection();
		return true;
	}
	return false;
}

bool
VrPdaCanCyclePage(int *curPageOut, int *totalPagesOut)
{
	if(!gVrMenuVisible) return false;
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS &&
	   gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR) {
		const int total = SpawnVehiclePageCount();
		if(curPageOut) *curPageOut = gVrSpawnVehiclePage + 1;
		if(totalPagesOut) *totalPagesOut = total;
		return total > 1;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE) {
		if(curPageOut) *curPageOut = gVrVehicleSubpage + 1;
		if(totalPagesOut) *totalPagesOut = 2;
		return true;
	}
	return false;
}

void
VrOpenPdaMenu(void)
{
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) return;
	if(!gVrMenuVisible) {
		gVrMenuVisible = true;
		OculusVR::InvalidateQuestWeaponLaserOverrides();
		if(gVrMenuPage == VR_MENU_PAGE_SETTINGS)
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		*CurrentMenuSelection() = 0;
		NormalizeMenuSelection();
	}
}

void
VrClosePdaMenu(void)
{
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION)
		OculusVR::SetQuestVehicleCalibrationPreview(false);
	QuestRadio::CloseEditor();
	gVrMenuVisible = false;
	gPdaPendingAction = false;
	gPdaPendingMode = 0;
}

const unsigned char *
VrDebugPixels(int *width, int *height)
{
	// Frontend settings use the native game surface, never an OpenXR quad.
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) {
		*width = *height = 0;
		return nil;
	}
	const bool legacyQuadMenu = gVrMenuVisible && !QuestPda::IsActive();
	gProfilerDisplayMode = QuestProfilerGetDisplayMode();
	const bool minimalProfiler = gProfilerDisplayMode == 2;
	const bool profilerVisible = gProfilerDisplayMode != 0;
	const bool anchorCalibration =
		androidgame::VrCutsceneCameraAnchorCalibrationActive();
	const bool anchorNotice = !legacyQuadMenu && !anchorCalibration &&
		gCutsceneAnchorNotice[0] != '\0' &&
		MonotonicMilliseconds() < gCutsceneAnchorNoticeUntilMs;
	if(anchorCalibration || anchorNotice){
		*width = VR_MENU_WIDTH;
		*height = VR_MENU_HEIGHT;
		if(anchorCalibration)
			DrawCutsceneCameraAnchorCalibrationPage();
		else
			DrawCutsceneCameraAnchorNotice();
		return gVrMenuPixels;
	}
	*width = legacyQuadMenu ? VR_MENU_WIDTH : VR_DEBUG_WIDTH;
	*height = legacyQuadMenu ? VR_MENU_HEIGHT :
		(gProfilerDisplayMode == 3 ? VR_DETAILS_HEIGHT :
		 minimalProfiler ? VR_MINIMAL_HEIGHT :
		 profilerVisible ? VR_DEBUG_HEIGHT : VR_FPS_HEIGHT);
	if(!gDebugVisible && !legacyQuadMenu && !profilerVisible)
		return nil;

	if(legacyQuadMenu){
		DrawSharedSettingsPage();
		return gVrMenuPixels;
	}

	for(int pixel = 0; pixel < VR_DEBUG_WIDTH*(*height); pixel++){
		gDebugPixels[pixel*4+0] = 5; gDebugPixels[pixel*4+1] = 4;
		gDebugPixels[pixel*4+2] = 12; gDebugPixels[pixel*4+3] = 225;
	}

	char value[128];
	if(!profilerVisible){
		sprintf(value, "OPENXR FPS:%d", gDebugFps);
		DrawDebugText(value, VR_DEBUG_WIDTH/2, 10, 3,
			255, 230, 64);
		return gDebugPixels;
	}

	if(minimalProfiler){
		snprintf(value, sizeof(value), "FPS:%.1f",
			gDebugSmoothedFrameMs > 0.0f ? 1000.0f/gDebugSmoothedFrameMs : 0.0f);
		DrawDebugText(value, VR_DEBUG_WIDTH/2, 8, 3, 100, 230, 120);
		snprintf(value, sizeof(value), "FRAME:%.2f MS", gDebugSmoothedFrameMs);
		DrawDebugText(value, VR_DEBUG_WIDTH/2, 36, 3, 100, 230, 120);
		return gDebugPixels;
	}

	if(gProfilerDisplayMode == 3){
		for(int eye=0;eye<2;++eye){
			const int left=eye?320:96;
			DrawDebugText(eye?"RIGHT MAP":"LEFT MAP",left+48,4,2,140,215,255);
			int size=0;
			const unsigned char *map=QuestProfilerOcclusionMap(eye,&size);
			if(!map||size!=48){DrawDebugText("N/A",left+48,54,2,140,215,255);continue;}
			for(int row=0;row<size;++row)for(int col=0;col<size;++col){
				const unsigned char depth=map[row*size+col];
				for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx)
					PutDebugPixel(left+col*2+dx,22+row*2+dy,
						depth?depth/4:0,depth,depth?128+depth/2:0,255);
			}
		}
		DrawDebugText("BLACK: NO DEPTH / BRIGHT: NEARER",VR_DEBUG_WIDTH/2,123,1,140,215,255);
		const char *line = QuestProfilerRenderingDetails();
		int y = 140;
		while(*line && y+14 < *height){
			const char *end = strchr(line, '\n');
			if(!end) end = line+strlen(line);
			char row[128];
			// Wrap to the 512-pixel surface at the normal readable scale.
			const size_t length = Min((size_t)(end-line), (size_t)41);
			memcpy(row,line,length); row[length]=0;
			DrawDebugText(row,VR_DEBUG_WIDTH/2,y,2,140,215,255);
			y += 16;
			line += length;
			if(*line == '\n') ++line;
		}
		return gDebugPixels;
	}

	const QuestProfilerSnapshot perf = QuestProfilerGetSnapshot();
	sprintf(value, "FPS:%.1f FRAME:%.2f BUDGET:%.2f",
		perf.appFps > 0.0f ? perf.appFps : (float)gDebugFps,
		perf.cpuAppMs, perf.frameBudgetMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 1, 2,
		perf.cpuAppMs > perf.frameBudgetMs ? 255 : 100,
		perf.cpuAppMs > perf.frameBudgetMs ? 90 : 230, 120);
	sprintf(value, "CPU APP:%.2f MAX:%.2f STEP:%.2f",
		perf.cpuAppMs, perf.cpuAppMaxMs, perf.cpuStepMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 16, 2,
		perf.cpuAppMs > perf.frameBudgetMs ? 255 : 100,
		perf.cpuAppMs > perf.frameBudgetMs ? 90 : 230, 120);
	sprintf(value, "GAME:%.2f/%.2f RES:%.2f/%.2f STR:%.2f",
		perf.cpuGameMs, perf.cpuGameMaxMs,
		perf.cpuSimOtherMs, perf.cpuSimOtherMaxMs,
		perf.cpuStreamingMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 31, 2,
		perf.cpuGameMs > perf.frameBudgetMs ? 255 : 100,
		perf.cpuGameMs > perf.frameBudgetMs ? 90 : 230, 120);
	sprintf(value, "SCR:%.2f PRE:%.2f WRLD:%.2f POST:%.2f",
		perf.cpuScriptMs, perf.cpuPreWorldMiscMs,
		perf.cpuWorldProcessMs, perf.cpuPostWorldCameraFxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 46, 2,
		120, 210, 255);
	sprintf(value, "PED A/C/P/COL/S/X:%.2f/%.2f/%.2f/%.2f/%.2f/%.2f",
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_ANIMATION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_COLLISION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_SHIFT],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_TRANSFORM]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 61, 2,
		120, 210, 255);
	sprintf(value, "VEH A/C/P/COL/S/X:%.2f/%.2f/%.2f/%.2f/%.2f/%.2f",
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_ANIMATION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_COLLISION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_SHIFT],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_TRANSFORM]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 76, 2,
		120, 210, 255);
	sprintf(value, "MGR P:%.2f C:%.2f RENDER:%.2f UI:%.2f",
		perf.cpuPopulationMs, perf.cpuCarMs,
		perf.cpuWorldRenderMs, perf.cpuUiMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 91, 2,
		120, 210, 255);
	const float limitingGpuMs = perf.gpuFrameRuntime && perf.gpuVulkanValid ?
		Max(perf.gpuFrameMs, perf.gpuVulkanMs) : perf.gpuFrameMs;
	if(perf.gpuFrameRuntime && perf.gpuVulkanValid)
		sprintf(value, "GPU META:%.2f VK:%.2f LIMIT:%.2f",
			perf.gpuFrameMs, perf.gpuVulkanMs, limitingGpuMs);
	else if(perf.gpuFrameValid)
		sprintf(value, "GPU:%.2f [%s]", perf.gpuFrameMs,
			perf.gpuFrameRuntime ? "META" : "VK");
	else
		sprintf(value, "GPU:N/A VK:N/A");
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 106, 2,
		perf.gpuFrameValid && limitingGpuMs > perf.frameBudgetMs ? 255 : 100,
		perf.gpuFrameValid && limitingGpuMs > perf.frameBudgetMs ? 90 : 210, 255);

	// The local APP bracket includes beginFrame's previous-GPU fence wait.
	// Do not call that a CPU bottleneck when META is unavailable; CPU STEP is
	// the wait-free game/recording workload in that fallback case.
	const float cpuMs = perf.cpuAppRuntime ?
		perf.cpuAppMs : perf.cpuStepMs;
	const char *bottleneck = "UNKNOWN";
	if(perf.gpuFrameValid){
		if(cpuMs < perf.frameBudgetMs*0.8f &&
		   limitingGpuMs < perf.frameBudgetMs*0.8f)
			bottleneck = "HEADROOM";
		else if(cpuMs > limitingGpuMs+0.5f)
			bottleneck = "CPU";
		else if(limitingGpuMs > cpuMs+0.5f)
			bottleneck = "GPU";
		else
			bottleneck = "BALANCED";
	}
	sprintf(value, "PART U:%.2f R:%.2f N:%d H:%d",
		perf.cpuParticleUpdateMs, perf.cpuParticleRenderMs,
		perf.particleActive, perf.heliDustActive);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 121, 2,
		180, 190, 200);
	sprintf(value, "STREAM Q:%d P:%d MEM:%llu/%lluM",
		perf.streamingRequested, perf.streamingPriority,
		(unsigned long long)(perf.streamingMemoryUsed/(1024*1024)),
		(unsigned long long)(perf.streamingMemoryAvailable/(1024*1024)));
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 136, 2,
		120, 210, 255);
	sprintf(value, "PED:%d/%.1f CAP:%d POOL:%d/%d",
		perf.ambientPeds, perf.targetAmbientPeds,
		perf.ambientPedCap, perf.pedPoolUsed, perf.pedPoolSize);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 151, 2,
		120, 210, 255);
	sprintf(value, "POOL V:%d/%d O:%d/%d E:%d/%d",
		perf.vehiclePoolUsed, perf.vehiclePoolSize,
		perf.objectPoolUsed, perf.objectPoolSize,
		perf.entryInfoPoolUsed, perf.entryInfoPoolSize);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 166, 2,
		120, 210, 255);
	sprintf(value, "CFG:%d/%d WANT:%.1f SERV:%.1f",
		perf.pedTrafficPercent, perf.carTrafficPercent,
		perf.trafficDesired, perf.trafficServed);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 181, 2,
		255, 220, 100);
	sprintf(value, "AMB:%d COP:%d PROXY:%d PEND:%d",
		perf.trafficAmbient, perf.trafficPursuit,
		perf.trafficProxies, perf.trafficPending);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 196, 2,
		255, 220, 100);
	sprintf(value, "DEB:%d STL:%d BLK:%d DIR:%.2f/%.2f",
		perf.trafficDebris, perf.trafficStalled,
		perf.trafficPoolReserveBlocks,
		perf.trafficDirectorMs, perf.trafficDirectorMaxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 211, 2,
		255, 180, 100);
	sprintf(value, "SPAWN:%d OK:%d DENY:%d TOP:%s:%d",
		perf.spawnAttemptsPerSecond, perf.spawnSuccessPerSecond,
		perf.spawnDeniedPerSecond,
		SpawnDenyReasonName(perf.spawnTopDenyReason),
		perf.spawnTopDenyCount);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 226, 2,
		perf.spawnDeniedPerSecond > perf.spawnSuccessPerSecond ? 255 : 220,
		perf.spawnDeniedPerSecond > perf.spawnSuccessPerSecond ? 90 : 180,
		120);
	sprintf(value, "JOB D:%d S:%d H:%d M:%d",
		perf.trafficJobDispatchesPerSecond,
		perf.trafficJobSkipsPerSecond,
		perf.trafficJobHitsPerSecond, perf.trafficJobMissesPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 241, 2,
		perf.trafficJobHitsPerSecond > perf.trafficJobMissesPerSecond ? 100 : 255,
		perf.trafficJobHitsPerSecond > perf.trafficJobMissesPerSecond ? 230 : 120,
		160);
	sprintf(value, "JOB W:%.2f/%.2f B:%.2f/%.2f",
		perf.trafficJobMs, perf.trafficJobMaxMs,
		perf.trafficJobBuildMs, perf.trafficJobBuildMaxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 256, 2,
		140, 215, 255);
	sprintf(value, "FLAT S/B/R:%d/%d/%d F:%d I:%d SAVE:%d",
		perf.collisionFlatScopesPerSecond,
		perf.collisionFlatBuildsPerSecond,
		perf.collisionFlatReusesPerSecond,
		perf.collisionFlatStalePerSecond+
			perf.collisionFlatOverflowsPerSecond,
		perf.collisionFlatItemsPerSecond,
		perf.collisionFlatSavedNodeVisitsPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 271, 2,
		perf.collisionFlatStalePerSecond == 0 &&
			perf.collisionFlatOverflowsPerSecond == 0 ? 100 : 255,
		perf.collisionFlatStalePerSecond == 0 &&
			perf.collisionFlatOverflowsPerSecond == 0 ? 230 : 120,
		160);
	sprintf(value, "R SKY:%.2f RD:%.2f WRLD:%.2f WTR:%.2f",
		perf.cpuRenderSkyMs, perf.cpuRenderRoadsMs,
		perf.cpuRenderWorldMs, perf.cpuRenderWaterMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 286, 2,
		140, 215, 255);
	sprintf(value, "R REF:%.2f FAD:%.2f WTH:%.2f FX:%.2f",
		perf.cpuRenderReflectionsMs, perf.cpuRenderFadingMs,
		perf.cpuRenderWeatherMs, perf.cpuRenderEffectsMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 301, 2,
		140, 215, 255);
	sprintf(value, "R OTHER:%.2f/%.2f TOTAL:%.2f/%.2f",
		perf.cpuRenderOtherMs, perf.cpuRenderOtherMaxMs,
		perf.cpuWorldRenderMs, perf.cpuWorldRenderMaxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 316, 2,
		140, 215, 255);
	sprintf(value, "STATIC:%d RD:%d OCC:%d D:%d/%d/%d",
		perf.visibleBuildings, perf.visibleRoads,
		perf.activeOccluders,
		perf.renderEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
		perf.renderEntityCalls[QUEST_RENDER_ENTITY_PED],
		perf.renderEntityCalls[QUEST_RENDER_ENTITY_STATIC]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 331, 2,
		140, 215, 255);
	sprintf(value, "RFAD V:%.2f/%d P:%.2f/%d S:%.2f/%d",
		perf.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_VEHICLE],
		perf.renderFadingEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
		perf.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_PED],
		perf.renderFadingEntityCalls[QUEST_RENDER_ENTITY_PED],
		perf.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_STATIC],
		perf.renderFadingEntityCalls[QUEST_RENDER_ENTITY_STATIC]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 346, 2,
		140, 215, 255);
	sprintf(value, "RV %.2f/%.2f/%.2f/%.2f V:%d/%d S:%d O:%d",
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_LIGHTING],
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_OCCUPANTS],
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_BODY_SUBMIT],
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_ALPHA_ATOMICS],
		perf.vehicleVisualHighPerSecond,
		perf.vehicleVisualVloPerSecond,
		perf.vehicleVisualAtomicsSkippedPerSecond,
		perf.vehicleVisualOccupantsSkippedPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 361, 2,
		140, 215, 255);
	gQuestCpuPerformanceMode = Min(Max(xrvk::getPerformanceMode(),
		(int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_COUNT-1);
	if(!xrvk::isPerformanceModeSupported())
		sprintf(value, "CPU PERF:%s UNSUPPORTED",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode));
	else if(xrvk::isPerformanceBoostBlocked())
		sprintf(value, "CPU PERF:%s THERMAL BLOCKED",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode));
	else if(xrvk::getActivePerformanceMode() < 0)
		sprintf(value, "CPU PERF REQ:%s ACTIVE:PENDING",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode));
	else
		sprintf(value, "CPU PERF REQ:%s ACTIVE:%s",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode),
			QuestCpuPerformanceModeName(
				xrvk::getActivePerformanceMode()));
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 376, 2,
		180, 205, 120);
	sprintf(value, "PHY M:%d F/RD/RL/P:%d/%d/%d/%d COL:%.2f",
		perf.physicsDirectorMode, perf.physicsFull,
		perf.physicsReduced, perf.physicsRail, perf.physicsProxy,
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_COLLISION]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 391, 2,
		120, 230, 185);
	sprintf(value, "PHY C/S/K:%d/%d/%d N/P:%d/%d",
		perf.physicsCheckCollisionPerSecond,
		perf.physicsCheckSimplePerSecond,
		perf.physicsSimpleSkippedPerSecond,
		perf.physicsSectorNodesPerSecond,
		perf.physicsPairsAfterFilteringPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 406, 2,
		120, 230, 185);
	sprintf(value, "PHY CM/W/T:%d/%d/%d ST/R:%d/%d",
		perf.physicsProcessColModelsPerSecond,
		perf.physicsWheelLineTestsPerSecond,
		perf.physicsTriangleTestsPerSecond,
		perf.physicsExtraSubstepsPerSecond,
		perf.physicsRetryPassesPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 421, 2,
		120, 230, 185);
    GpuPassProfile::Result geometrySample;
    if(rw::vulkan::getGpuPassProfile(&geometrySample) && geometrySample.status==GpuPassProfile::Complete && geometrySample.geometry){
        uint64 draws=0,triangles=0,alpha=0;
        for(unsigned pass=0;pass<DrawProfile::PassCount;++pass){
            const auto *counts=geometrySample.geometry->passes[pass];
            draws+=counts[DrawProfile::Draws];
            triangles+=counts[DrawProfile::Triangles];
            alpha+=counts[DrawProfile::Alpha];
        }
        snprintf(value,sizeof(value),"GPU DRAWS:%llu TRI:%.1fK",(unsigned long long)draws,(double)triangles/1000.0);
        DrawDebugText(value,VR_DEBUG_WIDTH/2,436,2,140,215,255);
        snprintf(value,sizeof(value),"GPU ALPHA:%llu SAMPLE:1/%u",(unsigned long long)alpha,GpuPassProfile::SampleInterval);
    }else{
        DrawDebugText("GPU GEOMETRY:N/A",VR_DEBUG_WIDTH/2,436,2,140,215,255);
        snprintf(value,sizeof(value),"WAITING FOR A COMPLETE GPU SAMPLE");
    }
    DrawDebugText(value,VR_DEBUG_WIDTH/2,451,2,140,215,255);
    DrawDebugText("DEBUG VIEWS CHANGE RENDER COST",VR_DEBUG_WIDTH/2,466,2,240,178,48);
	(void)bottleneck;
	/* LIMIT remains available in the CSV through CPU/GPU/budget columns; the
	 * compact screen spends its last lines on actionable traffic diagnostics. */
	return gDebugPixels;
}

bool
VrMenuConsumesInput(void)
{
	// Keep the service chord from leaking through as Pause when the menu is
	// opened or closed. Gameplay resumes only after Menu has been released.
	// When the in-game 3D LovePad 2001 is open, gameplay stays active and only
	// hands actively interacting with the PDA are suppressed.
	const bool modalMenu = gVrMenuVisible && (!QuestPda::IsActive() || QuestPda::IsLockModeActive());
	return modalMenu || gSettingsReleaseGate || gVrMenuShortcutDown ||
		gVrCheatShortcutDown || gVrReplayShortcutDown ||
		gVrAboutReleaseGate ||
		gCutsceneAnchorConsumeUntilRelease ||
		androidgame::VrCutsceneCameraAnchorCalibrationActive();
}

bool
VrColorFilterEnabled(void)
{
	LoadVrSettings();
	return gViceCityColorEnabled;
}

bool
VrViceCityColorEnabled(void)
{
	return VrColorFilterEnabled();
}

bool
VrBodyIKEnabled(void)
{
	LoadVrSettings();
	LoadPersistentBodyIKSettings();
	return gBodyIKEnabled != 0;
}

bool
VrVehicleBodyIKEnabled(void)
{
	LoadVrSettings();
	LoadPersistentBodyIKSettings();
	return gVehicleBodyIKEnabled != 0;
}

int
VrCutsceneCamera(void)
{
	return gCutsceneCamera;
}

int
VrCutsceneMode(void)
{
	LoadVrSettings();
	return gCutsceneMode;
}

int
VrFoliageSoftness(void)
{
	LoadVrSettings();
	return gFoliageSoftness;
}

bool
VrRenderDiagnostics(void)
{
	LoadVrSettings();
	return gRenderDiagnostics != 0;
}

bool
VrOpaqueOrderExperiment(void)
{
	LoadVrSettings();
	return gOpaqueOrderExperiment != 0;
}

bool
VrLodFadeTransitions(void)
{
	LoadVrSettings();
	return gLodFadeTransitions != 0;
}

bool
VrFxaaIntegerStencil(void)
{
	LoadVrSettings();
	return gFxaaIntegerStencil != 0;
}

bool
VrWorldOcclusion(void)
{
	LoadVrSettings();
	return gWorldOcclusion != 0;
}

bool
VrWorldBackface(void)
{
	LoadVrSettings();
	return gWorldBackface != 0;
}

bool
VrStaticInstances(void)
{
	LoadVrSettings();
	return gStaticInstances != 0;
}

bool
VrOpaqueMeshBatch(void)
{
	LoadVrSettings();
	return gOpaqueMeshBatch != 0;
}

bool
VrMaskedAlphaPassSkip(void)
{
	LoadVrSettings();
	return gMaskedAlphaPassSkip != 0;
}

int
VrWorldLodMode(void)
{
	LoadVrSettings();
	return gWorldLodMode;
}

bool
VrOpaqueWorldAlphaFastPath(void)
{
	LoadVrSettings();
	return gOpaqueWorldAlphaFastPath != 0;
}

bool
VrPs2AlphaTest(void)
{
	LoadVrSettings();
	return gPs2AlphaTest != 0;
}

bool
VrGenerateMipmaps(void)
{
	LoadVrSettings();
	return gGenerateMipmaps != 0;
}

// Hands the backend this frame's dynamic lights, nearest first. Read before
// Step runs, so the list is the one the previous frame completed --
// InitPerFrame clears it early in Idle and the entities refill it during
// simulation and PreRender. One frame of latency on a light pool is
// invisible; reading a half-built list is not.
void
VrPushDynamicLights(void)
{
	LoadVrSettings();
	QuestNeoEffects::Update(gNeoEffects!=0,gNeoDroplets!=0);
	rw::vulkan::setCarReflectionsEnabled(gCarReflections);
	rw::vulkan::setCarReflectionParams(gCarReflectionIntensity/100.0f,
		gCarReflectionSsr/100.0f,
		gCarReflectionSsrDistance == 0 ?
			100000.0f : (float)gCarReflectionSsrDistance);
	rw::vulkan::setModernWaterEnabled(gModernWater);
	rw::vulkan::setWaterParams(gWaterWaves/100.0f, gWaterSpeed/100.0f,
		gWaterDistortion/100.0f, gWaterReflection/100.0f,
		gWaterSheen/100.0f, gWaterGlint/100.0f, gWaterSparks/100.0f);
	rw::vulkan::setWetRoadStrength(gWetRoadPuddles ? CWeather::WetRoads : 0.0f);
	rw::vulkan::setSunShadowsEnabled(gSunShadows != 0);
	rw::vulkan::setSharpeningStrength(gRcasSharpening/100.0f);
	rw::vulkan::setMaxAnisotropy((float)gMaxAnisotropy);
	// Game time, so the ripples freeze with the pause menu. Wrapped as
	// milliseconds, before the float: past four hours of play a 32-bit
	// millisecond count no longer fits a float mantissa exactly, and
	// wrapping after the conversion would have left the ripples
	// stepping in whole frames.
	rw::vulkan::setEffectsTime(
		(float)(CTimer::GetTimeInMilliseconds() % 3600000u)*0.001f);
	const CVector &sunDirection = CTimeCycle::GetSunDirection();
	rw::vulkan::setWaterSun(&sunDirection.x,
		CTimeCycle::GetSunCoreRed()/255.0f,
		CTimeCycle::GetSunCoreGreen()/255.0f,
		CTimeCycle::GetSunCoreBlue()/255.0f);
	// The vehicle the player sits in, if any: its bonnet is the least
	// rewarding case a screen-space lookup has -- it mostly finds the car
	// itself -- so the backend keeps that one car on the panorama layer.
	const bool carSsrActive = gCarReflections &&
		gCarReflectionIntensity > 0 && gCarReflectionSsr > 0;
	CVehicle *playerVehicle = carSsrActive ? FindPlayerVehicle() : nil;
	if(playerVehicle != nil){
		const CVector vehiclePosition = playerVehicle->GetPosition();
		rw::vulkan::setPlayerVehicle(&vehiclePosition.x,
			playerVehicle->GetColModel()->boundingSphere.radius, true);
	}else
		rw::vulkan::setPlayerVehicle(nil, 0.0f, false);
	if(!gDynamicLights){
		rw::vulkan::setPointLights(nil, 0, 0.0f);
		return;
	}

	struct Candidate { float distance; int index; };
	Candidate candidates[NUMPOINTLIGHTS];
	int candidateCount = 0;
	const CVector camPos = TheCamera.GetPosition();
	for(int i = 0; i < CPointLights::NumLights; i++){
		const CRegisteredPointLight &light = CPointLights::aLights[i];
		// Fog-only entries feed CPointLights::RenderFogEffect, and DARKEN
		// scales the ambient down instead of adding anything; neither is a
		// light source the shaders could apply.
		if(light.type != CPointLights::LIGHT_POINT &&
		   light.type != CPointLights::LIGHT_DIRECTIONAL)
			continue;
		// Street lamps that are off still register a black light for their
		// static shadow; skip those and anything degenerate.
		if(light.radius <= 0.0f ||
		   (light.red <= 0.0f && light.green <= 0.0f && light.blue <= 0.0f))
			continue;
		Candidate candidate;
		candidate.distance =
			(light.coors - camPos).Magnitude() - light.radius;
		candidate.index = i;
		candidates[candidateCount++] = candidate;
	}

	// Selection hysteresis. With a small MAX LIGHTS the runner-up scores sit
	// close together, and while driving the winners traded places every few
	// frames -- the cabin pulsed between the tail light's red and the street
	// lamps' white. A light keeps its seat until a challenger beats it by a
	// clear margin; matching is by position, loose enough to follow the
	// player's own lights down the road.
	static CVector heldPicks[rw::vulkan::MAX_POINT_LIGHTS];
	static int heldPickCount;
	for(int i = 0; i < candidateCount; i++){
		const CVector &coors =
			CPointLights::aLights[candidates[i].index].coors;
		for(int j = 0; j < heldPickCount; j++)
			if((coors - heldPicks[j]).MagnitudeSqr() < 9.0f){
				candidates[i].distance -= 5.0f;
				break;
			}
	}

	// The backend takes up to sixteen of up to thirty-two; the ones whose spheres
	// reach closest to the camera matter most.
	for(int i = 1; i < candidateCount; i++){
		const Candidate candidate = candidates[i];
		int j = i-1;
		for(; j >= 0 && candidates[j].distance > candidate.distance; j--)
			candidates[j+1] = candidates[j];
		candidates[j+1] = candidate;
	}

	rw::vulkan::PointLight lights[rw::vulkan::MAX_POINT_LIGHTS];
	const int count = Min(candidateCount,
		Min(gDynamicLightMax, (int)rw::vulkan::MAX_POINT_LIGHTS));
	const float intensity = gDynamicLightIntensity/100.0f;
	// A light that joins the nearest-N set deep inside its own radius would
	// pop in at full strength -- driving down a lamp-lined street it reads
	// as blinking. Fading the tail of the selection against the first light
	// that did NOT make the cut keeps membership changes silent: by the
	// time a light crosses the boundary its weight is already zero.
	const float boundary = candidateCount > count ?
		candidates[count].distance : 1e9f;
	for(int i = 0; i < count; i++){
		const CRegisteredPointLight &src =
			CPointLights::aLights[candidates[i].index];
		const float fade =
			Min(1.0f, (boundary - candidates[i].distance)/6.0f);
		rw::vulkan::PointLight &dst = lights[i];
		dst.position[0] = src.coors.x;
		dst.position[1] = src.coors.y;
		dst.position[2] = src.coors.z;
		dst.radius = src.radius;
		dst.colour[0] = src.red*intensity*fade;
		dst.colour[1] = src.green*intensity*fade;
		dst.colour[2] = src.blue*intensity*fade;
		dst.spot = src.type == CPointLights::LIGHT_DIRECTIONAL;
		dst.direction[0] = src.dir.x;
		dst.direction[1] = src.dir.y;
		dst.direction[2] = src.dir.z;
	}
	heldPickCount = count;
	for(int i = 0; i < count; i++)
		heldPicks[i] = CPointLights::aLights[candidates[i].index].coors;

	// The glow scale is on top of the light colours, which already carry the
	// intensity; 0.14 is the tuned baseline the shader used to hard-code.
	rw::vulkan::setPointLights(lights, count, gDynamicLights >= 2 ?
		0.14f*(gDynamicLightGlowIntensity/100.0f) : 0.0f);
}

bool
VrFxaaEnabled(void)
{
	LoadVrSettings();
	return gSpatialAaMode != 0;
}

int
VrSpatialAaMode(void)
{
	LoadVrSettings();
	return gSpatialAaMode;
}

bool
VrWristPanelEnabled(int panel)
{
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return false;
	return gWristPanelOn[panel];
}

bool
VrWristPanelUnderside(int panel)
{
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return false;
	return gWristPanelUnderside[panel];
}

bool
VrWristPanelGazeReveal(void)
{
	LoadVrSettings();
	// A panel being placed has to stay up while its numbers are read off
	// the menu, which is not where the arm is.
	if(gVrMenuVisible)
		return false;
	return gWristPanelGaze;
}

float
VrWristPanelGazeRange(void)
{
	LoadVrSettings();
	return (float)gWristPanelGazeRangeCm*0.01f;
}

int
VrWristPanelHand(int panel)
{
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return 0;
	return gWristPanelHand[panel];
}

void
VrGetWristPanelCalibration(int panel, float *alongCm, float *acrossCm,
                           float *liftCm, float *pitchDeg, float *yawDeg,
                           float *rollDeg, float *scale)
{
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		panel = WRIST_PANEL_MAP;
	const int side = gWristPanelUnderside[panel] ?
		WRIST_SIDE_INNER : WRIST_SIDE_OUTER;
	const int slot = WRIST_SLOT(ResolvedWristContext(panel), side);
	if(alongCm) *alongCm = (float)gWristAlong[panel][slot]*0.1f;
	if(acrossCm) *acrossCm = (float)gWristAcross[panel][slot]*0.1f;
	if(liftCm) *liftCm = (float)gWristLift[panel][slot]*0.1f;
	if(pitchDeg) *pitchDeg = (float)gWristPitch[panel][slot]*0.1f;
	if(yawDeg) *yawDeg = (float)gWristYaw[panel][slot]*0.1f;
	if(rollDeg) *rollDeg = (float)gWristRoll[panel][slot]*0.1f;
	if(scale) *scale = (float)gWristSize[panel][slot]/100.0f;
	CVehicle *vehicle=FindPlayerVehicle();
	if(vehicle && (vehicle->IsCar() || vehicle->IsBoat())){
		const int model=vehicle->GetModelIndex();
		const int set=ModelSets::GetVehiclePlacementSet(model);
		const std::string p=VehiclePlacement::panelName(panel);
		const VehiclePlacement::Store &s=VehiclePlacement::runtime();
		const float group=s.value(set,model,"DashSize",100.f)*.01f;
		if(acrossCm)*acrossCm=s.value(set,model,p+"X",*acrossCm)*group;
		if(alongCm)*alongCm=s.value(set,model,p+"Y",*alongCm)*group;
		if(liftCm)*liftCm=s.value(set,model,p+"Z",*liftCm)*group;
		if(pitchDeg)*pitchDeg=s.value(set,model,p+"Pitch",0);
		if(yawDeg)*yawDeg=s.value(set,model,p+"Yaw",0);
		if(rollDeg)*rollDeg=s.value(set,model,p+"Roll",0);
		if(scale)*scale=s.value(set,model,p+"Size",*scale*100.f)*.01f*group;
	}
}

bool
VrWristPanelsInVehicle(void)
{
	LoadVrSettings();
	return gWristPanelsInVehicle;
}

void
VrWristAmmoColour(unsigned char *red, unsigned char *green,
                  unsigned char *blue)
{
	LoadVrSettings();
	if(red) *red = (unsigned char)gAmmoColour[0];
	if(green) *green = (unsigned char)gAmmoColour[1];
	if(blue) *blue = (unsigned char)gAmmoColour[2];
}

bool
VrDistanceFogEnabled(void)
{
	LoadVrSettings();
	return gDistanceFog;
}

bool
VrHudWeaponPanelEnabled(void)
{
	LoadVrSettings();
	return gHudWeaponPanel;
}

bool
VrHudClockEnabled(void)
{
	LoadVrSettings();
	return gHudClock;
}

bool
VrHudNotificationEnabled(HudNotification notification)
{
	LoadVrSettings();
	return gHudNotifications[static_cast<int>(notification)].enabled;
}

bool
VrGameplayHudEnabled(void)
{
	LoadVrSettings();
	return gGameplayHudEnabled;
}

void
VrGetGameplayHudSettings(int *widthPercent, int *scalePercent,
                         int *offsetXCm, int *offsetYCm)
{
	LoadVrSettings();
	if(widthPercent) *widthPercent = gHudWidthPercent;
	if(scalePercent) *scalePercent = gHudScalePercent;
	if(offsetXCm) *offsetXCm = gHudOffsetXCm;
	if(offsetYCm) *offsetYCm = gHudOffsetYCm;
}

bool
VrHeadBobbingEnabled(void)
{
	LoadVrSettings();
	return gQuestHeadBobbing != 0;
}



bool
VrUsesHeadRelativeMovement(void)
{
	LoadVrSettings();
	return gQuestMovementOrientation != QUEST_MOVEMENT_ORIENTATION_BODY;
}

bool
VrUsesHeadDirectedMovement(void)
{
	LoadVrSettings();
	return gQuestMovementOrientation ==
		QUEST_MOVEMENT_ORIENTATION_HEAD;
}

bool
VrUsesExperimentalHeadTurning(void)
{
	LoadVrSettings();
	return gQuestMovementOrientation ==
		QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL;
}

float
VrHeadTurnScale(void)
{
	LoadVrSettings();
	return (float)gQuestHeadSteeringSensitivityPercent/100.0f;
}

bool
VrUsesSnapTurn(void)
{
	LoadVrSettings();
	return gQuestTurnMode == QUEST_TURN_SNAP;
}

float
VrSmoothTurnScale(void)
{
	LoadVrSettings();
	return (float)gQuestTurnSensitivityPercent/100.0f;
}

int
VrSnapTurnAngleDegrees(void)
{
	LoadVrSettings();
	return gQuestSnapTurnAngleDegrees;
}

float
VrStickDeadzone(void)
{
	LoadVrSettings();
	return VrStickResponse::ClampDeadzone(gStickDeadzonePercent * 0.01f);
}

float
VrStickResponseCurve(void)
{
	LoadVrSettings();
	return VrStickResponse::ClampCurveExponent(gStickResponseCurvePercent * 0.01f);
}

bool
VrSouthpawEnabled(void)
{
	LoadVrSettings();
	return gSouthpawMode != 0;
}

float
VrHapticStrengthScale(void)
{
	LoadVrSettings();
	return clamp(gHapticStrengthPercent, 0, 200) * 0.01f;
}

bool
VrDrivingGripToggleEnabled(void)
{
	LoadVrSettings();
	return gDrivingGripToggle != 0;
}

bool
VrForegripToggleEnabled(void)
{
	LoadVrSettings();
	return gForegripToggle != 0;
}

bool
VrVehicleRemappingEnabled(void)
{
	LoadVrSettings();
	return gVehicleRemapping != 0;
}

void
ApplyVrComfortPreset(int presetId)
{
	LoadVrSettings();
	const VrComfortPresets::ComfortPresetId clamped = VrComfortPresets::ClampPreset(presetId);
	const VrComfortPresets::ComfortPresetValues p = VrComfortPresets::GetComfortPreset(clamped);
	gVrComfortPreset = int(clamped);
	gSeatedMode = p.seatedMode ? 1 : 0;
	gQuestTurnMode = p.snapTurn ? QUEST_TURN_SNAP : QUEST_TURN_SMOOTH;
	if(p.snapTurnDegrees >= 15 && p.snapTurnDegrees <= 90)
		gQuestSnapTurnAngleDegrees = p.snapTurnDegrees;
	if(p.smoothTurnSpeed > 0)
		gQuestTurnSensitivityPercent = clamp(p.smoothTurnSpeed * 2, 25, 300);
	gComfortVignette = p.vignetteEnabled ? 1 : 0;
	gComfortVignetteStrength = VrComfortVignette::ClampStrengthPercent(p.vignetteStrengthPercent);
	OculusVR::SetQuestPhysicalDrivingEnabled(p.physicalDriving);
	gQuestMovementOrientation = p.bodyRelativeMovement ?
		QUEST_MOVEMENT_ORIENTATION_BODY : QUEST_MOVEMENT_ORIENTATION_HEAD;
	LoadPersistentCutsceneModeSettings();
	gCutsceneMode = p.immersiveCutscenes ? 1 : 0;
	SavePersistentCutsceneModeSettings();
	SaveVrInteger("ComfortPreset", gVrComfortPreset);
	SaveVrInteger("SeatedMode", gSeatedMode);
	SaveVrInteger("TurnMode", gQuestTurnMode);
	SaveVrInteger("SnapTurnAngleDegrees", gQuestSnapTurnAngleDegrees);
	SaveVrInteger("TurnSensitivityPercent", gQuestTurnSensitivityPercent);
	SaveVrInteger("ComfortVignette", gComfortVignette);
	SaveVrInteger("ComfortVignetteStrength", gComfortVignetteStrength);
	SaveVrInteger("MovementOrientation", gQuestMovementOrientation);
	SaveVrInteger("CutsceneMode", gCutsceneMode);
}

bool
VrComfortVignetteEnabled(void)
{
	LoadVrSettings();
	return gComfortVignette != 0;
}

int
VrComfortVignetteStrengthPercent(void)
{
	LoadVrSettings();
	return VrComfortVignette::ClampStrengthPercent(gComfortVignetteStrength);
}

bool
VrSeatedModeEnabled(void)
{
	LoadVrSettings();
	return gSeatedMode != 0;
}

float
VrSeatedHeightOffsetMeters(void)
{
	LoadVrSettings();
	return clamp(gSeatedHeightOffsetCm, -40, 60) * 0.01f;
}

bool
VrPhysicalCrouchEnabled(void)
{
	LoadVrSettings();
	return gPhysicalCrouch != 0;
}

bool
VrVirtualStockEnabled(void)
{
	LoadVrSettings();
	return gVirtualStock != 0;
}

bool
VrAimSmoothingEnabled(void)
{
	LoadVrSettings();
	return gAimSmoothing != 0;
}

int
VrPadBinding(int source)
{
	LoadVrSettings();
	if(source < 0 || source >= VR_PAD_SOURCE_COUNT)
		return VR_PAD_TARGET_NONE;
	const auto ctrl = gVrProfileStore.EffectiveController();
	return gVrProfileStore.ActiveProfile(ctrl).bindings[source];
}

int
VrPadBindingDefault(int source)
{
	LoadVrSettings();
	if(source < 0 || source >= VR_PAD_SOURCE_COUNT)
		return VR_PAD_TARGET_NONE;
	const auto ctrl = gVrProfileStore.EffectiveController();
	return gVrProfileStore.DefaultProfile(ctrl).bindings[source];
}

float
VrScopeZoomFactor(void)
{
	// A physical optic magnifies only its lens. The 2D mode retains the
	// legacy main-view zoom; the physical mode requests an offscreen pass.
	rw::vulkan::setPhysicalScopeWanted(
		OculusVR::IsTrackedScopeActive() &&
		OculusVR::GetQuestScopeAimMode() == 2 &&
		OculusVR::GetTrackedScopeWeaponType() == WEAPONTYPE_SNIPERRIFLE);
	if(!OculusVR::IsTrackedScopeOverlayActive())
		return 1.0f;
	if(OculusVR::GetTrackedScopeWeaponType() == WEAPONTYPE_SNIPERRIFLE)
		return 2.5f;
	return 1.0f;
}


} // namespace androidgame
