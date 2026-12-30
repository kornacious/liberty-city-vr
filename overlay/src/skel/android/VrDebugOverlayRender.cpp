// VR debug HUD and full-screen bitmap menu compositor.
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
#include "NetGameSession.h"
#include "PointLights.h"
#include "Timecycle.h"
#include "VrCheatMenu.h"
#include "Camera.h"
#include "PlayerPed.h"
#include "Timer.h"

namespace androidgame {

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
	if(!gDebugVisible && !legacyQuadMenu && !profilerVisible){
		char mpLine1[96]{};
		char mpLine2[96]{};
		if(NetGameSession::FormatPersistentVrHudStrip(mpLine1, sizeof(mpLine1), mpLine2, sizeof(mpLine2))){
			*width = VR_DEBUG_WIDTH;
			*height = VR_MINIMAL_HEIGHT;
			for(int y = 0; y < VR_MINIMAL_HEIGHT; ++y){
				const bool topBar = (y < 3);
				for(int x = 0; x < VR_DEBUG_WIDTH; ++x){
					const int idx = (y * VR_DEBUG_WIDTH + x) * 4;
					if(topBar){
						gDebugPixels[idx + 0] = 245;
						gDebugPixels[idx + 1] = 195;
						gDebugPixels[idx + 2] = 65;
						gDebugPixels[idx + 3] = 235;
					}else{
						gDebugPixels[idx + 0] = 8;
						gDebugPixels[idx + 1] = 12;
						gDebugPixels[idx + 2] = 20;
						gDebugPixels[idx + 3] = 205;
					}
				}
			}
			DrawDebugText(mpLine1, VR_DEBUG_WIDTH / 2, 10, 2, 255, 224, 96);
			if(mpLine2[0] != '\0')
				DrawDebugText(mpLine2, VR_DEBUG_WIDTH / 2, 36, 2, 160, 232, 255);
			return gDebugPixels;
		}
		return nil;
	}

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


} // namespace androidgame
