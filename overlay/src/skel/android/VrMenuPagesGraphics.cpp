// VR menu page renderers: Settings, Audio/Language, Simulation, Optimizations, Visualization, Graphics, Weapons, Lighting, Water, Traffic, Ragdoll, Deformation, Model Assets, Tri-Pack.
#include "common.h"
#include "VrDebugInternal.h"
#include "QuestProfiler.h"
#include "PhysicsDirector.h"
#include "VehicleVisualDirector.h"
#include "OculusVR.h"
#include "QuestGameSettings.h"
#include "SimulationReplay.h"
#include "VehicleDeformation.h"
#include "xr_vulkan_session.h"
#include "Population.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "vulkan/rwvk.h"
#include "vulkan/DebugVisualization.h"
#include "Pools.h"
#include "Frontend.h"
#include "Renderer.h"
#include "WorldSession.h"
#include "Shadows.h"
#include "VrRagdoll.h"
#include "VrCullViz.h"
#include "VrWorldLod.h"

namespace androidgame {

void
DrawQuestSettingsPage(void)
{
	gQuestCpuPerformanceMode = Min(Max(xrvk::getPerformanceMode(),
		(int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_COUNT-1);
	BeginFullVrMenuPage("SETTINGS");
	for(int item = 0; item < VR_MAIN_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_SETTINGS, item)) continue;
#endif
		DrawFullVrMenuRow(QuestSettingsCategories[item].label, 152+item*36, 2,
			item == gVrMenuSelection, true);
	}

	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B CLOSE",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestGameSettingsPage(bool audio)
{
	BeginFullVrMenuPage(audio ? "AUDIO AND RADIO" : "LANGUAGE AND SUBTITLES");
	const int count = audio ? QuestGameSettings::AudioCount : QuestGameSettings::LanguageCount;
	for(int row = 0; row < count; ++row) {
		if(!IsMenuItemVisible(gVrMenuPage, row)) continue;
		char text[112];
		if(audio) QuestGameSettings::AudioText(row, text, sizeof(text));
		else QuestGameSettings::LanguageText(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 172+row*48, 2, row == *CurrentMenuSelection(), true);
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(gNativeSettingsPage && audio && (row == QuestGameSettings::Music || row == QuestGameSettings::Effects))
			gNativeSettingsPage->rows.back().sliderProgress = (row == QuestGameSettings::Music ?
				FrontEndMenuManager.m_PrefsMusicVolume : FrontEndMenuManager.m_PrefsSfxVolume)/127.0f;
#endif
	}
	if(!audio) {
		DrawVrMenuText("ONLY INSTALLED GAME LANGUAGES ARE SELECTABLE", VR_MENU_WIDTH/2, 610, 2, 245, 205, 90);
		DrawVrMenuText("VR SETTINGS LABELS USE ENGLISH", VR_MENU_WIDTH/2, 650, 2, 245, 205, 90);
	}
	DrawVrMenuText("LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK", VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestSimulationPage(void)
{
	BeginFullVrMenuPage("SIMULATION REPLAY", "AUTOMOBILE INPUT REPLAY - LIVE WORLD");
	if(gNativeSettingsPage) gNativeSettingsPage->showStatusNotes = true;
	char row[160];
	for(int i=0;i<SimulationReplayMenuRows;++i){
		SimulationReplayMenuRow(i,row,sizeof(row));
		DrawFullVrMenuRow(row,170+i*24,2,i==*CurrentMenuSelection(),true);
	}
	DrawVrMenuText(SimulationReplayStatus(), VR_MENU_WIDTH/2, 580, 2, 255, 222, 145);
	SimulationReplayMinimumText(row,sizeof(row));
	DrawVrMenuText(row, VR_MENU_WIDTH/2, 622, 2, 210, 190, 145);
	DrawVrMenuText("EACH PLAYBACK RESETS THE CAR AND SAVES A SEPARATE PROFILE.", VR_MENU_WIDTH/2, 654, 2, 210, 190, 145);
	DrawVrMenuText("LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B CLOSE", VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestPerformancePage(void)
{
	gQuestCpuPerformanceMode = Min(Max(xrvk::getPerformanceMode(),
		(int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_COUNT-1);
	BeginFullVrMenuPage("PERFORMANCE & XR", "DEVICE CLOCKS, FOVEATION AND OPENXR RUNTIME");
	char rows[VR_PERF_ITEM_COUNT][112];
	snprintf(rows[VR_PERF_CPU_PERFORMANCE], sizeof(rows[0]),
		"CPU PERFORMANCE < %s > ACTIVE %s",
		QuestCpuPerformanceModeName(gQuestCpuPerformanceMode),
		xrvk::getActivePerformanceMode() >= 0 ?
			QuestCpuPerformanceModeName(xrvk::getActivePerformanceMode()) :
			"PENDING");
	snprintf(rows[VR_PERF_GPU_PERFORMANCE], sizeof(rows[0]),
		"GPU PERFORMANCE < %s > ACTIVE %s",
		QuestCpuPerformanceModeName(gQuestGpuPerformanceMode),
		xrvk::getActiveGpuPerformanceMode() >= 0 ?
			QuestCpuPerformanceModeName(xrvk::getActiveGpuPerformanceMode()) :
			"PENDING");
	const char *fovNames[xrvk::FOVEATION_LEVEL_COUNT] = {
		"OFF", "LOW", "MEDIUM", "HIGH", "DYNAMIC"
	};
	const int fovIdx = clamp(gFoveationLevel, 0, xrvk::FOVEATION_LEVEL_COUNT - 1);
	snprintf(rows[VR_PERF_FOVEATION],sizeof(rows[0]),"FOVEATED RENDERING  < %s >",
		xrvk::isFoveationSupported() ? fovNames[fovIdx] : "UNAVAILABLE");
	snprintf(rows[VR_PERF_EYE_TRACKED_FOVEATION],sizeof(rows[0]),"EYE-TRACKED FOVEATION  < %s >",
		xrvk::isEyeTrackedFoveationSupported() ? (gEyeTrackedFoveation ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_PERF_DYNAMIC_RESOLUTION],sizeof(rows[0]),"DYNAMIC RESOLUTION (DRS)  < %s (%d%%) >",
		gDynamicResolution ? "ON" : "OFF", (int)(xrvk::getDynamicResolutionScale() * 100.0f + 0.5f));
	snprintf(rows[VR_PERF_SPACE_WARP],sizeof(rows[0]),"OPENXR SPACEWARP  < %s >",
		xrvk::isSpaceWarpSupported() ? (gSpaceWarp ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_PERF_VISIBILITY_MASK],sizeof(rows[0]),"HIDDEN-AREA LENS MASK  < %s >",
		xrvk::isVisibilityMaskSupported() ? (gVisibilityMask ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_PERF_DEPTH_LAYER],sizeof(rows[0]),"POSITIONAL DEPTH LAYER  < %s - RESTART >",
		gDepthLayerSubmit ? "ON" : "OFF");
	snprintf(rows[VR_PERF_LATE_LATCH],sizeof(rows[0]),"POSE LATE LATCHING  < %s >",
		gLateLatch ? "ON" : "OFF");
	snprintf(rows[VR_PERF_PDA_COMPOSITOR_LAYER],sizeof(rows[0]),"CRISP PDA COMPOSITOR LAYER  < %s >",
		xrvk::isPdaCompositorLayerSupported() ? (gPdaCompositorLayer ? "ON" : "OFF") : "UNAVAILABLE");
	strcpy(rows[VR_PERF_BACK],"BACK TO GRAPHICS");
	for(int item=0;item<VR_PERF_ITEM_COUNT;++item){
		DrawFullVrMenuRow(rows[item],166+item*38,2,item==gVrPerformanceSelection,true,false,
			item!=VR_PERF_BACK && item!=VR_PERF_CPU_PERFORMANCE && item!=VR_PERF_GPU_PERFORMANCE, false);
	}
	DrawVrMenuText(gVrPerformanceSelection==VR_PERF_FOVEATION?"HARDWARE FOVEATION (FDM ON QUEST / VRS ON PCVR) - LIVE":
		gVrPerformanceSelection==VR_PERF_EYE_TRACKED_FOVEATION?"GAZE-STEERED FOVEATION ON EYE-TRACKED HEADSETS":
		gVrPerformanceSelection==VR_PERF_SPACE_WARP?"OPENXR MOTION-VECTOR FRAME SYNTHESIS - EXPERIMENTAL":
		gVrPerformanceSelection==VR_PERF_VISIBILITY_MASK?"EARLY-Z REJECTION FOR INVISIBLE LENS CORNERS":
		gVrPerformanceSelection==VR_PERF_DEPTH_LAYER?"SUBMIT STEREO DEPTH FOR POSITIONAL TIMEWARP (NO APPSW)":
		gVrPerformanceSelection==VR_PERF_LATE_LATCH?"RE-LOCATE HEAD POSE BEFORE GPU SUBMIT FOR LOWER LATENCY":
		gVrPerformanceSelection==VR_PERF_DYNAMIC_RESOLUTION?"SMOOTH FRAME-TO-FRAME IMAGERECT SCALING UNDER GPU LOAD":
		gVrPerformanceSelection==VR_PERF_PDA_COMPOSITOR_LAYER?"RENDER LOVEPAD TEXT ON DEDICATED OPENXR QUAD LAYER":
		"OPENXR RUNTIME AND HARDWARE PERFORMANCE CONTROLS",VR_MENU_WIDTH/2,668,2,240,178,48);
}

void
DrawQuestOptimizationsPage(void)
{
	BeginFullVrMenuPage("RENDERER OPTIMIZATIONS", "LOD, CULLING AND MESH BATCHING");
	char rows[VR_OPT_ITEM_COUNT][112];
	const char *mode=gWorldLodMode==WorldLodPolicy::Off?"OFF - HIGH DETAIL":
		gWorldLodMode==WorldLodPolicy::Aggressive?"AGGRESSIVE - EARLY / HIDE":gWorldLodMode==WorldLodPolicy::Performance?"PERFORMANCE - 1X SWITCH":"ON - CURRENT 2.2X MIN";
	snprintf(rows[VR_OPT_WORLD_LOD],sizeof(rows[0]),"WORLD MODEL LOD  < %s >",mode);
	snprintf(rows[VR_OPT_LOD_FADE],sizeof(rows[0]),"LOD FADE TRANSITION  < %s >",gLodFadeTransitions?"ON":"OFF");
	snprintf(rows[VR_OPT_OCCLUSION],sizeof(rows[0]),"CPU OCCLUSION CULLING  < %s >",CRenderer::GetVrOcclusionCullingModeName());
	snprintf(rows[VR_OPT_WORLD_OCCLUSION],sizeof(rows[0]),"GPU WORLD OCCLUSION  < %s >",gWorldOcclusion?"ON":"OFF");
	snprintf(rows[VR_OPT_WORLD_BACKFACE],sizeof(rows[0]),"WORLD BACKFACE CULL  < %s >",gWorldBackface?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_MESH_CULL],sizeof(rows[0]),"STATIC MESH FRUSTUM CULL  < %s >",gStaticMeshCull?"ON":"OFF");
	snprintf(rows[VR_OPT_FXAA_INTEGER],sizeof(rows[0]),"FXAA INTEGER SAMPLING  < %s >",gFxaaIntegerStencil?"ON":"OFF");
	snprintf(rows[VR_OPT_OPAQUE_WORLD],sizeof(rows[0]),"OPAQUE WORLD FAST PATH  < %s >",gOpaqueWorldAlphaFastPath?"ON":"OFF");
	snprintf(rows[VR_OPT_MASKED_ALPHA_SKIP],sizeof(rows[0]),"MASKED ALPHA PASS SKIP  < %s >",gMaskedAlphaPassSkip?"ON":"OFF");
	snprintf(rows[VR_OPT_CLASSIC_FOLIAGE_CUTOUT],sizeof(rows[0]),"CLASSIC FOLIAGE CUTOUT  < %s >",gClassicFoliageCutout?"ON":"OFF");
	snprintf(rows[VR_OPT_OPAQUE_MESH_BATCH],sizeof(rows[0]),"OPAQUE MESH BATCH  < %s >",gOpaqueMeshBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_INSTANCES],sizeof(rows[0]),"STATIC INSTANCING  < %s >",gStaticInstances?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_SUBMISSION_CACHE],sizeof(rows[0]),"STATIC SUBMISSION CACHE  < %s >",gStaticSubmissionCache?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_ARRAY_BATCH],sizeof(rows[0]),"STATIC TEXTURE ARRAY BATCHING  < %s >",gStaticArrayBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_CROSS_ARRAY_BATCH],sizeof(rows[0]),"CROSS-OBJECT ARRAY BATCHING  < %s >",gCrossArrayBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_OPAQUE_ORDER],sizeof(rows[0]),"OPAQUE ORDER EXPERIMENT  < %s >",gOpaqueOrderExperiment?"ON":"OFF");
	strcpy(rows[VR_OPT_BACK],"BACK TO GRAPHICS");
	for(int item=0;item<VR_OPT_ITEM_COUNT;++item){
		DrawFullVrMenuRow(rows[item],166+item*26,2,item==gVrOptimizationSelection,true,false,
			item!=VR_OPT_BACK, false);
	}
	DrawVrMenuText(gVrOptimizationSelection==VR_OPT_OCCLUSION && gOcclusionCullingMode >= VR_OCCLUSION_CULLING_AUTHORED?"AUTHORED CULLING IS EXPERIMENTAL: USE STEREO SAFE IF EYES DISAGREE":
		gVrOptimizationSelection==VR_OPT_FXAA_INTEGER?"NATIVE 1:1 ONLY; OFF FILTERED / ON INTEGER STENCIL":
		gVrOptimizationSelection==VR_OPT_LOD_FADE?"LOD DISTANCE FADES; ASSET-LOADING FADES ARE SEPARATE":
		gVrOptimizationSelection==VR_OPT_CLASSIC_FOLIAGE_CUTOUT?"SELECTED CLASSIC FOLIAGE; SHARPER ALPHA EDGES":
		gVrOptimizationSelection==VR_OPT_WORLD_OCCLUSION?"GPU HI-Z OCCLUSION - BOTH EYES, CULLS ALL ENTITIES":
		gVrOptimizationSelection==VR_OPT_WORLD_BACKFACE?"CLOSED OPAQUE MESHES; COMPATIBLE WITH GPU HI-Z":
		gVrOptimizationSelection==VR_OPT_STATIC_SUBMISSION_CACHE?"REQUIRES STATIC INSTANCING":
		gVrOptimizationSelection==VR_OPT_STATIC_MESH_CULL?"KEEP MESHES VISIBLE IN EITHER EYE":
		gVrOptimizationSelection==VR_OPT_STATIC_ARRAY_BATCH?"MERGE ADJACENT OPAQUE WORLD MATERIALS":
		gVrOptimizationSelection==VR_OPT_CROSS_ARRAY_BATCH?"REQUIRES STATIC INSTANCING AND TEXTURE ARRAY BATCHING":
		gWorldLodMode==WorldLodPolicy::Off?"OFF HIDES SCENERY THAT HAS NO HIGH-DETAIL MODEL":
		gWorldLodMode==WorldLodPolicy::Aggressive?"EARLIER SWITCHING; UNPAIRED DETAIL HIDDEN":
		gWorldLodMode==WorldLodPolicy::Performance?"EARLIER WORLD LOD SWITCHING; DISTANT COVERAGE KEPT":
		"ON PRESERVES THE CURRENT WORLD LOD DISTANCES",VR_MENU_WIDTH/2,668,2,240,178,48);
}

void
DrawQuestDiagnosticsPage(void)
{
	BeginFullVrMenuPage("DIAGNOSTICS & DEBUG", "PROFILER, LOGS AND DEVELOPER TOOLS");
	char rows[VR_DIAG_ITEM_COUNT][112];
	snprintf(rows[VR_DIAG_PROFILER], sizeof(rows[0]),
		"SHOW FPS AND RENDERING STATS  < %s >",
		gProfilerDisplayMode == 3 ? "DETAILED" :
		gProfilerDisplayMode == 2 ? "MINIMAL" :
		gProfilerDisplayMode == 1 ? "ON" : "OFF");
	snprintf(rows[VR_DIAG_ACTIVE_PROFILING], sizeof(rows[0]),
		"ACTIVE PERFORMANCE PROFILING  < %s >",
		QuestProfilerIsRecording() ? "ON" : "OFF");
	snprintf(rows[VR_DIAG_RENDERER_LOG], sizeof(rows[0]),
		"* RENDERER LOG  < %s >",
		gRenderDiagnostics ? "ON" : "OFF");
	strcpy(rows[VR_DIAG_VISUALIZATION], "VISUALIZATION DEBUG  < OPEN >");
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(VrCullViz::IsActive())
		snprintf(rows[VR_DIAG_CULL_VIZ], sizeof(rows[0]),
			"CULLING VISUALIZER  < FROZEN - SELECT TO RESUME >");
	else
		snprintf(rows[VR_DIAG_CULL_VIZ], sizeof(rows[0]),
			"CULLING VISUALIZER  < FREEZE AND PAINT >");
	snprintf(rows[VR_DIAG_QUICK_START], sizeof(rows[0]),
		"QUICK TEST START  < %s - NEXT LAUNCH >",
		gQuestQuickTestStart ? "ON" : "OFF");
#endif
	strcpy(rows[VR_DIAG_SIMULATION], "SIMULATION REPLAY  < OPEN >");
	strcpy(rows[VR_DIAG_BACK], "BACK TO GRAPHICS");
	int visibleRow = 0;
	for(int item = 0; item < VR_DIAG_ITEM_COUNT; ++item){
		if(item == VR_DIAG_SIMULATION && !IsSimulationReplayAvailable()) continue;
		DrawFullVrMenuRow(rows[item], 170+visibleRow++*36, 2, item == gVrDiagnosticsSelection, true, false,
			item == VR_DIAG_PROFILER || item == VR_DIAG_RENDERER_LOG,
			item == VR_DIAG_VISUALIZATION || item == VR_DIAG_SIMULATION);
	}
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(VrCullViz::IsActive()){
		DrawVrMenuText(VrCullViz::StatusLine(),
			VR_MENU_WIDTH/2, 644, 2, 210, 190, 145);
		DrawVrMenuText("BLUE DRAWN   RED OFF-FRUSTUM   ORANGE OCCLUDED   YELLOW DISTANCE",
			VR_MENU_WIDTH/2, 668, 2, 210, 190, 145);
	}
#endif
	DrawVrMenuText("LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestVisualizationPage(void)
{
    using namespace rw::vulkan::DebugVisualization;
    const auto &s=Get();
    const char *meshNames[]={"MESHES ONLY","WIREFRAME ONLY (XRAY)","MESHES + WIREFRAME","WIREFRAME - HIDDEN EDGES REMOVED"};
    const char *shadingNames[]={"NORMAL LIT","UNLIT ALBEDO","SOLID GREY","FACE NORMALS (VIEW SPACE)",
        "VERTEX COLOR","UV CHECKER","VERTEX LIGHTING","LINEAR DEPTH","MESH OVERDRAW (XRAY)","OVERDRAW - DEPTH TESTED"};
    const char *layerNames[]={"SKY / CLOUDS","BUILDINGS","ROADS / TERRAIN","PEDESTRIANS","VEHICLES",
        "OBJECTS / PROPS","WATER","PARTICLES / EFFECTS","SHADOWS"};
    BeginFullVrMenuPage("VISUALIZATION DEBUG","LIVE VIEWS - SESSION ONLY - SIMULATION CONTINUES");
    char rows[VR_VIZ_ITEM_COUNT][112];
    snprintf(rows[VR_VIZ_MESH],sizeof(rows[0]),"GEOMETRY < %s >",meshNames[s.mesh]);
    snprintf(rows[VR_VIZ_SHADING],sizeof(rows[0]),"SHADING < %s >",shadingNames[s.shading]);
    snprintf(rows[VR_VIZ_BOUNDS],sizeof(rows[0]),"COLLISION BOUNDS (CYAN) < %s >",s.bounds?"ON":"OFF");
    snprintf(rows[VR_VIZ_COLLISION],sizeof(rows[0]),"PHYSICS COLLISION SHAPES < %s >",s.collision?"ON":"OFF");
    snprintf(rows[VR_VIZ_VELOCITY],sizeof(rows[0]),"VELOCITY - ONE SECOND (YELLOW) < %s >",s.velocity?"ON":"OFF");
    snprintf(rows[VR_VIZ_RANGE],sizeof(rows[0]),"OVERLAY / DEPTH RANGE < %d M >",s.range);
    for(int i=0;i<LayerCount;++i) snprintf(rows[VR_VIZ_FIRST_LAYER+i],sizeof(rows[0]),"SHOW %s < %s >",layerNames[i],s.visible[i]?"ON":"OFF");
    strcpy(rows[VR_VIZ_RESET],"RESET ALL VISUALIZATION DEBUG");
    strcpy(rows[VR_VIZ_BACK],"BACK TO DIAGNOSTICS");
    for(int i=0;i<VR_VIZ_ITEM_COUNT;++i)
        DrawFullVrMenuRow(rows[i],170+i*25,2,i==gVrVisualizationSelection);
    DrawVrMenuText(IsOverdraw()?"OVERDRAW: DARK TO ORANGE/WHITE = MORE SUBMITTED MESH LAYERS":
        "OVERLAYS: VISIBLE ENTITIES WITHIN RANGE - LIMIT 256",VR_MENU_WIDTH/2,625,2,240,178,48);
    DrawVrMenuText(s.shading==DepthOverdraw?"DEPTH TEST ON; DRAW-ORDER PASSES; WIREFRAME OVERRIDDEN":
        s.shading==Overdraw?"DEPTH TEST OFF; CPU CULLING KEPT; WIREFRAME OVERRIDDEN":
        "TERRAIN EMBEDDED IN BUILDING MESHES FOLLOWS BUILDINGS",VR_MENU_WIDTH/2,650,2,240,178,48);
}

void
DrawQuestGraphicsPage(void)
{
	BeginFullVrMenuPage("GRAPHICS", "DISPLAY, QUALITY AND SUBMENUS");
	xrvk::RenderScaleStatus scaleStatus = {};
	const bool scaleStatusValid = xrvk::getRenderScaleStatus(&scaleStatus);
	char rows[VR_GRAPHICS_ITEM_COUNT][112];
	if(scaleStatusValid)
		snprintf(rows[VR_GRAPHICS_RENDER_SCALE], sizeof(rows[0]),
			"OUTPUT REQUEST < %d%% >  ACTIVE %.0f%% - RESTART",
			gQuestRenderScalePercent, scaleStatus.effectivePercent);
	else
		snprintf(rows[VR_GRAPHICS_RENDER_SCALE], sizeof(rows[0]),
			"OUTPUT REQUEST  < %d%% - RESTART >",
			gQuestRenderScalePercent);
	snprintf(rows[VR_GRAPHICS_REFRESH_RATE], sizeof(rows[0]),
		"REFRESH RATE  < %d HZ >", gQuestRefreshRateHz);
	snprintf(rows[VR_GRAPHICS_MSAA], sizeof(rows[0]),
		"* STEREO MSAA  < %s - RESTART >",
		gQuestMsaaSamples >= 4 ? "4X" :
		gQuestMsaaSamples >= 2 ? "2X" : "OFF");
	snprintf(rows[VR_GRAPHICS_FXAA], sizeof(rows[0]),
		"SPATIAL AA  < %s >", gSpatialAaMode ? "ON" : "OFF");
	if(gRcasSharpening == 0)
		snprintf(rows[VR_GRAPHICS_RCAS_SHARPENING], sizeof(rows[0]),
			"RCAS SHARPENING  < OFF >");
	else
		snprintf(rows[VR_GRAPHICS_RCAS_SHARPENING], sizeof(rows[0]),
			"RCAS SHARPENING  < %d%% >", gRcasSharpening);
	const char *sharpNames[xrvk::COMPOSITOR_SHARPENING_COUNT] = { "OFF", "NORMAL", "QUALITY" };
	const int sharpIdx = clamp(gCompositorSharpening, 0, xrvk::COMPOSITOR_SHARPENING_COUNT - 1);
	snprintf(rows[VR_GRAPHICS_COMPOSITOR_SHARPENING], sizeof(rows[0]),
		"COMPOSITOR SHARPENING  < %s >",
		xrvk::isCompositorSharpeningSupported() ? sharpNames[sharpIdx] : "UNAVAILABLE");
	snprintf(rows[VR_GRAPHICS_MAX_ANISOTROPY], sizeof(rows[0]),
		"ANISOTROPIC FILTER  < %dX >", gMaxAnisotropy);
	snprintf(rows[VR_GRAPHICS_MIPMAPS], sizeof(rows[0]),
		"* GENERATE MIPMAPS  < %s >",
		gGenerateMipmaps ? "ON (RESTART)" : "OFF");
	snprintf(rows[VR_GRAPHICS_DRAW_DISTANCE], sizeof(rows[0]),
		"DRAW DISTANCE  < %.2fX >", CMenuManager::m_PrefsLOD);
	snprintf(rows[VR_GRAPHICS_PS2_ALPHA], sizeof(rows[0]),
		"* PS2 ALPHA (FENCE FIX)  < %s >",
		gPs2AlphaTest ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_FOLIAGE], sizeof(rows[0]),
		"* FOLIAGE SOFTNESS  < %s >",
		gFoliageSoftness == 3 ? "1.5 LEVELS" :
		gFoliageSoftness == 2 ? "1.0 LEVEL" :
		gFoliageSoftness == 1 ? "0.5 LEVEL" : "OFF");
	snprintf(rows[VR_GRAPHICS_CURVED_THEATER], sizeof(rows[0]),
		"THEATER SCREEN SHAPE  < %s >",
		xrvk::isCurvedTheaterSupported() ? (gCurvedTheater ? "CURVED" : "FLAT") : "FLAT");
	snprintf(rows[VR_GRAPHICS_LIGHTING], sizeof(rows[0]),
		"LIGHTING & EFFECTS  < OPEN >");
	snprintf(rows[VR_GRAPHICS_WATER], sizeof(rows[0]),
		"MODERN WATER  < OPEN - %s >", gModernWater ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_PERFORMANCE], sizeof(rows[0]),
		"PERFORMANCE & XR  < OPEN >");
	snprintf(rows[VR_GRAPHICS_OPTIMIZATIONS], sizeof(rows[0]),
		"RENDERER OPTIMIZATIONS  < OPEN >");
	snprintf(rows[VR_GRAPHICS_DIAGNOSTICS], sizeof(rows[0]),
		"DIAGNOSTICS & DEBUG  < OPEN >");
	strcpy(rows[VR_GRAPHICS_BACK], "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_GRAPHICS_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_GRAPHICS, item)) continue;
#endif
		DrawFullVrMenuRow(rows[item], 170+visibleRow++*24, 2,
			item == gVrGraphicsSelection, true, false,
			item == VR_GRAPHICS_MIPMAPS ||
				item == VR_GRAPHICS_PS2_ALPHA ||
				item == VR_GRAPHICS_MSAA ||
				item == VR_GRAPHICS_FOLIAGE,
			item == VR_GRAPHICS_LIGHTING ||
				item == VR_GRAPHICS_WATER ||
				item == VR_GRAPHICS_PERFORMANCE ||
				item == VR_GRAPHICS_OPTIMIZATIONS ||
				item == VR_GRAPHICS_DIAGNOSTICS);
	}
	if(scaleStatusValid){
		char activeScale[192];
		snprintf(activeScale, sizeof(activeScale),
			"OUTPUT ACTIVE %.0f%%  %u X %u  BASE %u X %u%s%s",
			scaleStatus.effectivePercent,
			scaleStatus.actualWidth, scaleStatus.actualHeight,
			scaleStatus.recommendedWidth, scaleStatus.recommendedHeight,
			scaleStatus.fallbackReason !=
				xrvk::RENDER_SCALE_FALLBACK_NONE ? "  FALLBACK: " : "",
			scaleStatus.fallbackReason !=
				xrvk::RENDER_SCALE_FALLBACK_NONE ?
				xrvk::getRenderScaleFallbackReasonName(
					scaleStatus.fallbackReason) : "");
		const bool fallback = scaleStatus.fallbackReason !=
			xrvk::RENDER_SCALE_FALLBACK_NONE;
		DrawVrMenuText(activeScale, VR_MENU_WIDTH/2, 674, 2,
			fallback ? 255 : 240, fallback ? 95 : 178,
			fallback ? 85 : 48);
		DrawVrMenuText("NATIVE SCENE  SPATIAL AA SINGLE-FRAME",
			VR_MENU_WIDTH/2, 692, 2, 210, 190, 145);
		if(scaleStatus.previousFallbackReason !=
		   xrvk::RENDER_SCALE_FALLBACK_NONE){
			char recoveredScale[192];
			snprintf(recoveredScale, sizeof(recoveredScale),
				"LAST FALLBACK %d%% TO %d%%: %s",
				scaleStatus.previousFallbackRequestedPercent,
				scaleStatus.previousFallbackPercent,
				xrvk::getRenderScaleFallbackReasonName(
					scaleStatus.previousFallbackReason));
			DrawVrMenuText(recoveredScale, VR_MENU_WIDTH/2, 710, 2,
				255, 105, 85);
		}
	}
	if(gQuestRenderScalePercent >= 150)
		DrawVrMenuText("150/175% IS EXPERIMENTAL: HIGH GPU AND MEMORY LOAD",
			VR_MENU_WIDTH/2, 746, 2, 255, 120, 95);
	else if(gQuestRenderScalePercent > 100)
		DrawVrMenuText("HIGHER SCALE SHARPENS THE IMAGE BUT INCREASES GPU LOAD",
			VR_MENU_WIDTH/2, 746, 2, 255, 175, 95);
}

void
DrawQuestWeaponsPage(void)
{
	BeginFullVrMenuPage("WEAPONS", "PHYSICAL HANDS, GRIPS AND CALIBRATION");
	char rows[VR_WEAPONS_ITEM_COUNT][112];
	for(int item = VR_WEAPONS_HANDS; item <= VR_WEAPONS_GRIP_LOCK; item++){
		const int setting = QuestWeaponSettingForWeaponItem(item);
		if(item == VR_WEAPONS_SCOPE_AIM){
			snprintf(rows[item], sizeof(rows[item]), "%s  < %s >",
				OculusVR::GetQuestWeaponSettingName(setting),
				OculusVR::GetQuestScopeAimModeName());
		}else if(item == VR_WEAPONS_PISTOL_FIRE){
			snprintf(rows[item], sizeof(rows[item]), "%s  < %s >",
				OculusVR::GetQuestWeaponSettingName(setting),
				OculusVR::IsQuestPistolHoldToRepeatEnabled() ?
					"HOLD TO REPEAT" : "SINGLE SHOT");
		}else{
			snprintf(rows[item], sizeof(rows[item]), "%s  < %s >",
				OculusVR::GetQuestWeaponSettingName(setting),
				OculusVR::GetQuestWeaponSetting(setting) ? "ON" : "OFF");
		}
	}
	const int dualType = OculusVR::GetQuestCalibrationWeaponType(1);
	snprintf(rows[VR_WEAPONS_DUAL_WIELD], sizeof(rows[0]), "DUAL WIELD %s  < %s >",
		OculusVR::IsQuestDualWieldEligible(dualType) ? GetVrWeaponName(dualType) : "",
		OculusVR::IsQuestDualWieldEligible(dualType) ?
			(OculusVR::IsQuestDualWieldEnabled(dualType) ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_WEAPONS_VIRTUAL_STOCK], sizeof(rows[0]),
		"VIRTUAL SHOULDER STOCK  < %s >", gVirtualStock ? "ON" : "OFF");
	snprintf(rows[VR_WEAPONS_AIM_SMOOTHING], sizeof(rows[0]),
		"TWO-HAND AIM SMOOTHING  < %s >", gAimSmoothing ? "ON" : "OFF");
	snprintf(rows[VR_WEAPONS_HAND_STYLE], sizeof(rows[0]),
		"VR HAND STYLE  < %s >",
		WorldSession::vrHandStyle != 0 ? "PED OUTFIT HANDS" : "AUTO-MATCHED VR");
	strcpy(rows[VR_WEAPONS_CALIBRATION], "WEAPON CALIBRATION  < OPEN >");
	strcpy(rows[VR_WEAPONS_BACK], "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_WEAPONS_ITEM_COUNT; item++){
		if(item == VR_WEAPONS_DUAL_WIELD) continue;
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_WEAPONS, item)) continue;
#endif
		DrawFullVrMenuRow(rows[item], 156+visibleRow++*37, 3,
			item == gVrWeaponsSelection);
	}
}

void
DrawQuestLightingPage(void)
{
	BeginFullVrMenuPage("LIGHTING & EFFECTS",
		"LIGHTS, SHADOWS, REFLECTIONS AND POST-FX");
	char rows[VR_LIGHTING_ITEM_COUNT][112];
	snprintf(rows[VR_LIGHTING_MODE], sizeof(rows[0]),
		"DYNAMIC LIGHTS  < %s >",
		gDynamicLights >= 2 ? "ON + AIR GLOW" :
		gDynamicLights == 1 ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_INTENSITY], sizeof(rows[0]),
		"LIGHT INTENSITY  < %d%% >", gDynamicLightIntensity);
	snprintf(rows[VR_LIGHTING_GLOW_INTENSITY], sizeof(rows[0]),
		"AIR GLOW INTENSITY  < %d%% >", gDynamicLightGlowIntensity);
	snprintf(rows[VR_LIGHTING_MAX_LIGHTS], sizeof(rows[0]),
		"MAX LIGHTS  < %d >", gDynamicLightMax);
	snprintf(rows[VR_LIGHTING_WORLD_SHADOWS], sizeof(rows[0]),
		"WORLD SHADOWS  < %s >",
		CShadows::IsRenderEnabled() ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_SUN_SHADOWS], sizeof(rows[0]),
		"REAL-TIME SHADOWS  < %s >", gSunShadows ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_BUILDING_SHADOWS], sizeof(rows[0]),
		"BUILDING SHADOWS  < %s >",
		!gSunShadows ? "OFF (SHADOWS OFF)" :
		gBuildingShadows ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_CAR_REFLECTIONS], sizeof(rows[0]),
		"CAR REFLECTIONS  < %s >",
		gCarReflections ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_REFLECTION_INTENSITY], sizeof(rows[0]),
		"REFLECTION INTENSITY  < %d%% >", gCarReflectionIntensity);
	snprintf(rows[VR_LIGHTING_REFLECTION_SSR], sizeof(rows[0]),
		"SSR STRENGTH  < %d%% >", gCarReflectionSsr);
	if(gCarReflectionSsrDistance == 0)
		snprintf(rows[VR_LIGHTING_SSR_DISTANCE], sizeof(rows[0]),
			"SSR DISTANCE  < UNLIMITED >");
	else
		snprintf(rows[VR_LIGHTING_SSR_DISTANCE], sizeof(rows[0]),
			"SSR DISTANCE  < %dM >", gCarReflectionSsrDistance);
	snprintf(rows[VR_LIGHTING_SSR_SCALE], sizeof(rows[0]),
		"SSR RESOLUTION  < %s - RESTART >",
		gCarReflectionScale == 1 ? "FULL" :
		gCarReflectionScale == 2 ? "HALF" :
		gCarReflectionScale == 4 ? "QUARTER" : "EIGHTH");
	snprintf(rows[VR_LIGHTING_WET_ROADS], sizeof(rows[0]),
		"WET ROAD PUDDLES  < %s >", gWetRoadPuddles ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_HDR_BLOOM], sizeof(rows[0]),
		"HDR BLOOM  < %s - RESTART >", gHdrBloom ? "ON" : "OFF");
#ifdef __ANDROID__
	snprintf(rows[VR_LIGHTING_GTAO], sizeof(rows[0]),
		"CONTACT AO (GTAO)  < PCVR ONLY >");
#else
	snprintf(rows[VR_LIGHTING_GTAO], sizeof(rows[0]),
		"CONTACT AO (GTAO)  < %s >", gGtao ? "ON" : "OFF");
#endif
	snprintf(rows[VR_LIGHTING_COLOR], sizeof(rows[0]),
		"COLOR FILTER  < %s >", gViceCityColorEnabled ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_FOG], sizeof(rows[0]),
		"DISTANCE FOG  < %s >", gDistanceFog ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_PARTICLES], sizeof(rows[0]),
		"PARTICLES & EFFECTS  < %s >", WorldSession::renderParticles ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_CLOUDS], sizeof(rows[0]),
		"CLOUDS & SKY  < %s >", WorldSession::renderClouds ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_WORLD_CLOUDS], sizeof(rows[0]),
		"3D WORLD CLOUDS  < %s >", WorldSession::worldSpaceClouds ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_CORONAS], sizeof(rows[0]),
		"CORONAS & GLOW  < %s >", WorldSession::renderCoronas ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_WEATHER_FX], sizeof(rows[0]),
		"WEATHER FX (RAIN/RUBBISH)  < %s >", WorldSession::renderWeatherFx ? "ON" : "OFF");
	strcpy(rows[VR_LIGHTING_BACK], "BACK TO GRAPHICS");
	for(int item = 0; item < VR_LIGHTING_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 154+item*20, 2,
			item == gVrLightingSelection, true, false);
	DrawVrMenuText("INTENSITY TAMES NEON-DENSE STREETS LIKE OCEAN DRIVE",
		VR_MENU_WIDTH/2, 620, 2, 210, 190, 145);
	DrawVrMenuText("SSR 0% OR A SHORT SSR DISTANCE GIVES THE CLASSIC LOOK",
		VR_MENU_WIDTH/2, 644, 2, 210, 190, 145);
}

void
DrawQuestWaterPage(void)
{
	BeginFullVrMenuPage("MODERN WATER",
		"WAVES, MIRROR AND SPECULARS OVER THE ORIGINAL WATER");
	char rows[VR_WATER_ITEM_COUNT][112];
	snprintf(rows[VR_WATER_ENABLED], sizeof(rows[0]),
		"MODERN WATER  < %s >", gModernWater ? "ON" : "OFF");
	snprintf(rows[VR_WATER_WAVES], sizeof(rows[0]),
		"WAVE STRENGTH  < %d%% >", gWaterWaves);
	snprintf(rows[VR_WATER_SPEED], sizeof(rows[0]),
		"WAVE SPEED  < %d%% >", gWaterSpeed);
	snprintf(rows[VR_WATER_DISTORTION], sizeof(rows[0]),
		"MIRROR DISTORTION  < %d%% >", gWaterDistortion);
	snprintf(rows[VR_WATER_REFLECTION], sizeof(rows[0]),
		"REFLECTION  < %d%% >", gWaterReflection);
	snprintf(rows[VR_WATER_SHEEN], sizeof(rows[0]),
		"SKY SHEEN  < %d%% >", gWaterSheen);
	snprintf(rows[VR_WATER_GLINT], sizeof(rows[0]),
		"SUN GLINT  < %d%% >", gWaterGlint);
	snprintf(rows[VR_WATER_SPARKS], sizeof(rows[0]),
		"LIGHT SPARKS  < %d%% >", gWaterSparks);
	strcpy(rows[VR_WATER_BACK], "BACK TO GRAPHICS");
	for(int item = 0; item < VR_WATER_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 166+item*42, 2,
			item == gVrWaterSelection, true, false);
	DrawVrMenuText("BLUR AND SHIMMER LIVE IN WAVES AND DISTORTION - TURN THEM DOWN",
		VR_MENU_WIDTH/2, 620, 2, 210, 190, 145);
	DrawVrMenuText("REFLECTION IS THE MIRROR, SHEEN THE SKY WHERE IT CANNOT REACH",
		VR_MENU_WIDTH/2, 644, 2, 210, 190, 145);
	DrawVrMenuText("SSR RESOLUTION IS SHARED IN LIGHTING & EFFECTS",
		VR_MENU_WIDTH/2, 668, 2, 210, 190, 145);
}

void
DrawQuestTrafficPage(void)
{
	BeginFullVrMenuPage("TRAFFIC SETTINGS",
		"LIVE DENSITY - SAFE ENTITIES CONVERGE WITHOUT HARD DELETION");
	char rows[VR_TRAFFIC_ITEM_COUNT][112];
	// Zero reads as OFF: no new spawns. What is already on the street
	// stays and leaves on its own, which is what the page promises.
	if(gTrafficPedPercent == 0)
		strcpy(rows[VR_TRAFFIC_PEDESTRIANS], "PEDESTRIANS  < OFF >");
	else
		snprintf(rows[VR_TRAFFIC_PEDESTRIANS], sizeof(rows[0]),
			"PEDESTRIANS  < %d%% >", gTrafficPedPercent);
	if(gTrafficCarPercent == 0)
		strcpy(rows[VR_TRAFFIC_VEHICLES], "VEHICLES  < OFF >");
	else
		snprintf(rows[VR_TRAFFIC_VEHICLES], sizeof(rows[0]),
			"VEHICLES  < %d%% >", gTrafficCarPercent);
	snprintf(rows[VR_TRAFFIC_PHYSICS_DIRECTOR], sizeof(rows[0]),
		"PHYSICS DIRECTOR  < %s >",
		QuestPhysicsDirectorGetModeName());
	snprintf(rows[VR_TRAFFIC_PHYSICS_PRESET], sizeof(rows[0]),
		"PHYSICS PRESET  < %s >",
		QuestPhysicsDirectorGetPresetName());
	snprintf(rows[VR_TRAFFIC_VISUAL_BUDGET], sizeof(rows[0]),
		"MODERN CAR VISUALS  < %s >",
		QuestVehicleVisualBudgetGetModeName());
	snprintf(rows[VR_TRAFFIC_VEHICLE_DEFORMATION], sizeof(rows[0]),
		"VEHICLE DEFORMATION  < OPEN - %s >",
		VehicleDeformation::IsVehicleDeformationEnabled() ? "ON" : "OFF");
	strcpy(rows[VR_TRAFFIC_RAGDOLLS], "RAGDOLL  < OPEN >");
	snprintf(rows[VR_TRAFFIC_POLICE_EVASION_DECAY], sizeof(rows[0]),
		"2*-6* POLICE EVASION DECAY  < %s >",
		WorldSession::singlePlayerHighStarEvasionDecay ? "ON" : "OFF");
	strcpy(rows[VR_TRAFFIC_DEFAULTS],
		"RESTORE DEFAULTS < 100/100% / MEASURE / BALANCED / STOCK / DEFORM OFF >");
	strcpy(rows[VR_TRAFFIC_BACK], "BACK TO SETTINGS");
	const bool modernVehicles = ModelSets::GetActiveForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN;
	for(int item = 0; item < VR_TRAFFIC_ITEM_COUNT; item++){
		const bool gpuWarning = modernVehicles &&
			(item == VR_TRAFFIC_VEHICLES ||
			 item == VR_TRAFFIC_VISUAL_BUDGET);
		DrawFullVrMenuRow(rows[item], 166+item*36, 2,
			item == gVrTrafficSelection, true, gpuWarning);
	}

	char status[112];
	const QuestPhysicsDirectorSnapshot physics =
		QuestPhysicsDirectorGetSnapshot();
	if(QuestPhysicsDirectorGetMode() == QUEST_PHYSICS_DIRECTOR_MEASURE &&
	   !QuestProfilerIsEnabled())
		strcpy(status, "ENABLE PROFILER FOR PHYSICS TIERS");
	else
		snprintf(status, sizeof(status),
			"%s  F/R/R/P %d/%d/%d/%d  %.2f/%.2fMS",
			QuestPhysicsDirectorGetStatusName(),
			physics.tierCount[QUEST_VEHICLE_PHYSICS_FULL],
			physics.tierCount[QUEST_VEHICLE_PHYSICS_REDUCED],
			physics.tierCount[QUEST_VEHICLE_PHYSICS_RAIL],
			physics.tierCount[QUEST_VEHICLE_PHYSICS_PROXY],
			physics.managedAverageMs, physics.budgetMs);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 478, 2,
		240, 178, 48);
	const QuestVehicleVisualBudgetSnapshot visual =
		QuestVehicleVisualBudgetGetSnapshot();
	if(visual.mode != QUEST_VEHICLE_VISUAL_STOCK)
		DrawVrMenuText("FORCED VLO CAN POP IN VR - STOCK IS RECOMMENDED",
			VR_MENU_WIDTH/2, 690, 2, 255, 105, 95);
	snprintf(status, sizeof(status),
		"VIS VHI/VLO %llu / %llu   SKIP/OCC %llu / %llu",
		(unsigned long long)visual.highVehicleSubmissions,
		(unsigned long long)visual.vloVehicleSubmissions,
		(unsigned long long)visual.atomicsSkipped,
		(unsigned long long)visual.occupantsSkipped);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 504, 2,
		240, 178, 48);
	snprintf(status, sizeof(status),
		"WALKERS %u / %.1f   CAP %d",
		CPopulation::ms_nTotalPeds, CPopulation::VrTargetAmbientPeds,
		CPopulation::MaxNumberOfPedsInUse);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 530, 3,
		240, 178, 48);
	CPedPool *pedPool = CPools::GetPedPool();
	snprintf(status, sizeof(status), "PED POOL %d / %d",
		pedPool != nil ? pedPool->GetNoOfUsedSpaces() : 0,
		pedPool != nil ? pedPool->GetSize() : 0);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 566, 3,
		240, 178, 48);
	CVehiclePool *vehPool = CPools::GetVehiclePool();
	snprintf(status, sizeof(status), "VEHICLE POOL %d / %d",
		vehPool != nil ? vehPool->GetNoOfUsedSpaces() : 0,
		vehPool != nil ? vehPool->GetSize() : 0);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 602, 3,
		240, 178, 48);
	DrawVrMenuText("RANGES 50-300%   STEP 5%",
		VR_MENU_WIDTH/2, 664, 2, 255, 222, 145);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestRagdollPage(void)
{
	BeginFullVrMenuPage("RAGDOLL", "BODY AND VEHICLE RESPONSE");
	char rows[VR_RAGDOLL_ITEM_COUNT][80];
	snprintf(rows[VR_RAGDOLL_ENABLED], sizeof(rows[0]),
		"RAGDOLL  < %s >", VrRagdoll::IsEnabled() ? "ON" : "OFF");
	snprintf(rows[VR_RAGDOLL_BRAKING], sizeof(rows[0]),
		"VEHICLE BRAKING  < %d%% >", VrRagdoll::GetBrakePercent());
	snprintf(rows[VR_RAGDOLL_WEIGHT], sizeof(rows[0]),
		"BODY WEIGHT  < %d%% >", VrRagdoll::GetWeightPercent());
	snprintf(rows[VR_RAGDOLL_GRIP], sizeof(rows[0]),
		"CAR BODY GRIP  < %d%% >", VrRagdoll::GetGripPercent());
	snprintf(rows[VR_RAGDOLL_SHOTS], sizeof(rows[0]),
		"BULLET REACTION  < %d%% >", VrRagdoll::GetShotPercent());
	strcpy(rows[VR_RAGDOLL_DEFAULTS], "RESET RAGDOLL DEFAULTS");
	strcpy(rows[VR_RAGDOLL_BACK], "BACK TO TRAFFIC");
	for(int item = 0; item < VR_RAGDOLL_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 180+item*40, 3,
			item == gVrRagdollSelection);

	static const char *help[VR_RAGDOLL_ITEM_COUNT][2] = {
		{"PHYSICAL FALLS AND CORPSE REACTIONS",
		 "OFF USES STANDARD DEATH ANIMATIONS"},
		{"HOW MUCH A BODY SLOWS A MOVING CAR",
		 "200%: DEFAULT   1000-2000%: VERY STRONG BRAKING"},
		{"MORE MASS: SMALLER RECOIL AND STRONGER CAR RESISTANCE",
		 "50-300%   100%: 70 KG   FALL SPEED UNCHANGED"},
		{"HIGHER VALUES HELP BODIES STAY ON THE HOOD",
		 "BODIES CAN STILL SLIDE OFF WHEN TURNING OR BRAKING"},
		{"HOW STRONGLY BODIES REACT TO BULLETS",
		 "100%: DEFAULT   LOWER: SUBTLER HITS"},
		{"RESTORES WEIGHT 200% / BRAKE 200% / GRIP 150%",
		 "SHOTS 100% / RAGDOLL OFF"},
		{"RETURN TO TRAFFIC SETTINGS", ""}
	};
	const int selected = Min(Max(gVrRagdollSelection, 0),
		VR_RAGDOLL_ITEM_COUNT-1);
	DrawVrMenuText(help[selected][0], VR_MENU_WIDTH/2, 470, 2,
		255, 222, 145);
	DrawVrMenuText(help[selected][1], VR_MENU_WIDTH/2, 494, 2,
		210, 190, 145);
	DrawVrMenuText("WEIGHT 50-300%   BRAKE 0-2000%   GRIP 0-300%   SHOTS 25-200%",
		VR_MENU_WIDTH/2, 548, 2, 210, 190, 145);
	DrawVrMenuText("CHANGES APPLY NOW AND SAVE AUTOMATICALLY",
		VR_MENU_WIDTH/2, 576, 2, 210, 190, 145);
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	DrawVrMenuText(VrRagdoll::DebugLine(), VR_MENU_WIDTH/2, 620, 2,
		240, 178, 48);
	DrawVrMenuText(VrRagdoll::VehicleDebugLine(), VR_MENU_WIDTH/2, 648, 2,
		240, 178, 48);
#endif
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestDeformationPage(void)
{
	BeginFullVrMenuPage("VEHICLE DEFORMATION", "CAR BODY RESPONSE");
	char rows[VR_DEFORMATION_ITEM_COUNT][80];
	snprintf(rows[VR_DEFORMATION_ENABLED], sizeof(rows[0]),
		"DEFORMATION  < %s >", VehicleDeformation::IsVehicleDeformationEnabled() ? "ON" : "OFF");
	snprintf(rows[VR_DEFORMATION_STRENGTH], sizeof(rows[0]),
		"IMPACT STRENGTH  < %d%% >", VehicleDeformation::GetStrengthPercent());
	snprintf(rows[VR_DEFORMATION_RADIUS], sizeof(rows[0]),
		"IMPACT RADIUS  < %d%% >", VehicleDeformation::GetRadiusPercent());
	snprintf(rows[VR_DEFORMATION_MAX_DENT], sizeof(rows[0]),
		"MAXIMUM DENT  < %d CM >", VehicleDeformation::GetMaxDentCentimeters());
	snprintf(rows[VR_DEFORMATION_THRESHOLD], sizeof(rows[0]),
		"IMPACT THRESHOLD  < %d%% >", VehicleDeformation::GetThresholdPercent());
	strcpy(rows[VR_DEFORMATION_DEFAULTS], "RESET DEFORMATION DEFAULTS");
	strcpy(rows[VR_DEFORMATION_BACK], "BACK TO TRAFFIC");
	for(int item = 0; item < VR_DEFORMATION_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 180+item*40, 3,
			item == gVrDeformationSelection);
	static const char *help[VR_DEFORMATION_ITEM_COUNT][2] = {
		{"PHYSICAL DENTS IN THE CAR BODY", "OFF RESTORES THE ORIGINAL BODY SHAPE"},
		{"HIGHER: MORE DEFORMATION FROM THE SAME HIT", "25-400%   STEP 25%"},
		{"HOW WIDE THE DENT SPREADS AROUND THE IMPACT", "50-200%   STEP 10%"},
		{"LIMITS HOW FAR THE BODY CAN MOVE", "10-60 CM   STEP 2 CM"},
		{"LOWER: SMALLER IMPACTS CAN DENT THE BODY", "25-200%   STEP 25%"},
		{"STRENGTH 100% / RADIUS 100% / MAX DENT 32 CM", "THRESHOLD 100% / DEFORMATION OFF"},
		{"RETURN TO TRAFFIC SETTINGS", ""}
	};
	const int selected = Min(Max(gVrDeformationSelection, 0), VR_DEFORMATION_ITEM_COUNT-1);
	DrawVrMenuText(help[selected][0], VR_MENU_WIDTH/2, 470, 2, 255, 222, 145);
	DrawVrMenuText(help[selected][1], VR_MENU_WIDTH/2, 494, 2, 210, 190, 145);
	DrawVrMenuText("CHANGES APPLY NOW AND SAVE AUTOMATICALLY",
		VR_MENU_WIDTH/2, 576, 2, 210, 190, 145);
	DrawVrMenuText("LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestModelAssetsPage(void)
{
	BeginFullVrMenuPage("APPEARANCE", "ASSET SOURCE AND PLAYER SKIN");
	char row[112];
	snprintf(row, sizeof(row), "ASSET SOURCE  < %s >%s",
		ModelSets::GetSourceName(ModelSets::GetRequested()),
		ModelSets::IsRestartRequired() ? "  RESTART" : "");
	DrawFullVrMenuRow(row, 210, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_PRESET, true);
#ifdef __ANDROID__
	constexpr int textureRowSpace = 42;
	snprintf(row, sizeof(row), "TEXTURE FORMAT  < %s >%s",
		ModelSets::IsAstcTextureRequested() ? "ASTC CACHE" : "ORIGINAL",
		ModelSets::IsTextureRestartRequired() ? "  RESTART" : "");
	DrawFullVrMenuRow(row, 252, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_TEXTURES, ModelSets::IsAstcTextureAvailable());
#else
	constexpr int textureRowSpace = 0;
#endif
	snprintf(row,sizeof(row),"XBOX NEO MATERIALS  < %s >",gNeoEffects?"ON":"OFF");
	DrawFullVrMenuRow(row,252 + textureRowSpace,2,gVrModelAssetsSelection==VR_MODEL_ASSETS_NEO,true);
	snprintf(row,sizeof(row),"XBOX RAIN DROPLETS  < %s >",gNeoDroplets?"ON":"OFF");
	DrawFullVrMenuRow(row,294 + textureRowSpace,2,gVrModelAssetsSelection==VR_MODEL_ASSETS_DROPLETS,true);
	snprintf(row, sizeof(row), "PLAYER SKIN  < %.48s >", QuestGameSettings::SkinName());
	DrawFullVrMenuRow(row, 336 + textureRowSpace, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_SKIN, true);
	snprintf(row, sizeof(row), "UPSTATE LIBERTY  %s%s",
		gVrUpstateAvailable ? (gVrUpstateRequested ? "< ON >" : "< OFF >") : "N/A",
		gVrUpstateAvailable && gVrUpstateRequested != QuestUpstate::Active() ? "  RESTART REQUIRED" : "");
	DrawFullVrMenuRow(row, 378 + textureRowSpace, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_UPSTATE, gVrUpstateAvailable);
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	DrawFullVrMenuRow("TRI-PACK III  < OPEN >", 420, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_TRI_PACK, true);
	constexpr int triPackRowSpace = 42;
#else
	constexpr int triPackRowSpace = 0;
#endif
	DrawFullVrMenuRow("BACK TO SETTINGS", 420 + textureRowSpace + triPackRowSpace, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_BACK, true);
#ifdef __ANDROID__
	DrawVrMenuText(ModelSets::IsAstcTextureActive() ? "ACTIVE TEXTURES: ASTC CACHE" :
		"ACTIVE TEXTURES: ORIGINAL", VR_MENU_WIDTH/2, 466, 2, 245, 205, 90);
	if(!ModelSets::IsAstcTextureAvailable())
		DrawVrMenuText("ASTC UNAVAILABLE FOR SELECTED ASSET SOURCE", VR_MENU_WIDTH/2, 497, 2, 210, 190, 145);
#endif
	DrawVrMenuText(ModelSets::IsOriginalXboxAudioActive() ? "ACTIVE AUDIO: ORIGINAL XBOX - SPEECH, SFX AND RADIO" :
		ModelSets::IsModernActive() ? "ACTIVE AUDIO: CLASSIC - REIMPORT XBOX ISO TO ADD AUDIO" : "ACTIVE AUDIO: CLASSIC PC",
		VR_MENU_WIDTH/2, 610, 2, 245, 205, 90);
	if(gVrUpstateSaveFailed)
		DrawVrMenuText("COULD NOT CHANGE UPSTATE LIBERTY", VR_MENU_WIDTH/2, 570, 2, 245, 205, 90);
	else if(QuestUpstate::Active())
		DrawVrMenuText("UPSTATE OVERRIDES THE SELECTED BASE ASSETS", VR_MENU_WIDTH/2, 570, 2, 245, 205, 90);
	if(!ModelSets::IsAvailable(ModelSets::MODEL_SET_CLASSIC))
		DrawVrMenuText("PC BASE NOT INSTALLED", VR_MENU_WIDTH/2, 530, 2, 210, 190, 145);
	if(!ModelSets::IsAvailable(ModelSets::MODEL_SET_MODERN))
		DrawVrMenuText("XBOX BASE NOT INSTALLED", VR_MENU_WIDTH/2, 550, 2, 210, 190, 145);
#ifdef __ANDROID__
	DrawVrMenuText("ASSET SOURCE AND TEXTURE CHANGES NEED A FULL RESTART", VR_MENU_WIDTH/2, 650, 2, 245, 205, 90);
#else
	DrawVrMenuText("ASSET SOURCE CHANGES REQUIRE A FULL RESTART", VR_MENU_WIDTH/2, 650, 2, 245, 205, 90);
#endif
}

void
DrawQuestTriPackPage(void)
{
	BeginFullVrMenuPage("TRI-PACK III", "PC CLASSIC ASSETS");
	const bool available = ModelSets::IsTriPackAvailable() && !WorldSession::IsViewer();
	const bool requested = ModelSets::IsTriPackRequested();
	const bool active = ModelSets::IsTriPackActive();
	char row[112];
	snprintf(row, sizeof(row), "HD VEHICLES & WHEELS  %s",
		available ? (requested ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 210, 2, gVrTriPackSelection == 0, available);
	const bool policeAvailable = available && ModelSets::IsTriPackPoliceAvailable();
	snprintf(row, sizeof(row), "POLICE CAR  %s", policeAvailable ?
		(ModelSets::IsTriPackPoliceBetaRequested() ? "< BETA >" : "< RELEASE >") : "N/A");
	DrawFullVrMenuRow(row, 252, 2, gVrTriPackSelection == 1, policeAvailable);
	const bool hudAvailable = available && ModelSets::IsTriPackHudAvailable();
	snprintf(row, sizeof(row), "HD HUD & RADAR  %s", hudAvailable ?
		(ModelSets::IsTriPackHudRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 294, 2, gVrTriPackSelection == 2, hudAvailable);
	const bool weaponsAvailable = available && ModelSets::IsTriPackWeaponsAvailable();
	snprintf(row, sizeof(row), "HD WEAPONS  %s", weaponsAvailable ?
		(ModelSets::IsTriPackWeaponsRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 336, 2, gVrTriPackSelection == 3, weaponsAvailable);
	const bool vehicleOptions = available && ModelSets::IsTriPackVehicleOptionsAvailable();
	const bool vehicleOptionsEnabled = vehicleOptions && requested;
	static const char *labels[] = {"PATRIOT LIVERY", "CUBAN HERMES LIVERY", "VEHICLE DATA"};
	static const char *choices[][6] = {
		{"DEFAULT", "PAINT 1", "PAINT 2", "PAINT 3", "PAINT 4", "PAINT 5"},
		{"GTA III", "VICE CITY"},
		{"CLASSIC", "TRI-PACK"},
	};
	bool vehicleOptionsPending = false;
	for (int i = 0; i < ModelSets::TRI_PACK_VEHICLE_OPTION_COUNT; ++i) {
		const auto option = static_cast<ModelSets::eTriPackVehicleOption>(i);
		const int value = ModelSets::GetTriPackVehicleOption(option);
		if (vehicleOptions)
			snprintf(row, sizeof(row), "%s  < %s >", labels[i], choices[i][value]);
		else
			snprintf(row, sizeof(row), "%s  N/A", labels[i]);
		DrawFullVrMenuRow(row, 378 + 42*i, 2, gVrTriPackSelection == 4 + i, vehicleOptionsEnabled);
		vehicleOptionsPending |= vehicleOptionsEnabled && value != ModelSets::GetTriPackVehicleOption(option, true);
	}
	const bool fontsAvailable = available && ModelSets::IsTriPackFontsAvailable();
	snprintf(row, sizeof(row), "HD FONTS  %s", fontsAvailable ?
		(ModelSets::IsTriPackFontsRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 504, 2, gVrTriPackSelection == 7, fontsAvailable);
	const bool particlesAvailable = available && ModelSets::IsTriPackParticlesAvailable();
	snprintf(row, sizeof(row), "HD PARTICLES  %s", particlesAvailable ?
		(ModelSets::IsTriPackParticlesRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 546, 2, gVrTriPackSelection == 8, particlesAvailable);
	const bool claudeAvailable = available && ModelSets::IsTriPackClaudeAvailable();
	snprintf(row, sizeof(row), "HD CLAUDE  %s", claudeAvailable ?
		(ModelSets::IsTriPackClaudeRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 588, 2, gVrTriPackSelection == 9, claudeAvailable);
	DrawFullVrMenuRow("BACK TO APPEARANCE", 630, 2, gVrTriPackSelection == 10, true);
	snprintf(row, sizeof(row), "ACTIVE: VEHICLES %s / HUD %s / WEAPONS %s",
		active ? "ON" : "OFF", ModelSets::IsTriPackHudActive() ? "ON" : "OFF",
		ModelSets::IsTriPackWeaponsActive() ? "ON" : "OFF");
	DrawVrMenuText(row, VR_MENU_WIDTH/2, 672, 2, 245, 205, 90);
	snprintf(row, sizeof(row), "FONTS %s / PARTICLES %s / CLAUDE %s",
		ModelSets::IsTriPackFontsActive() ? "ON" : "OFF", ModelSets::IsTriPackParticlesActive() ? "ON" : "OFF",
		ModelSets::IsTriPackClaudeActive() ? "ON" : "OFF");
	DrawVrMenuText(row, VR_MENU_WIDTH/2, 696, 2, 245, 205, 90);
	const char *status = gVrTriPackSaveFailed ? "COULD NOT SAVE SETTING" :
		!available ? (ModelSets::GetActive() != ModelSets::MODEL_SET_CLASSIC ?
			"SWITCH ASSET SOURCE TO PC AND RESTART" :
			"INSTALL TRI-PACK III IN MANAGER OR SETUP") :
		requested != active || (active && policeAvailable &&
		ModelSets::IsTriPackPoliceBetaRequested() != ModelSets::IsTriPackPoliceBetaActive()) ||
		(hudAvailable && ModelSets::IsTriPackHudRequested() != ModelSets::IsTriPackHudActive()) ||
		(weaponsAvailable && ModelSets::IsTriPackWeaponsRequested() != ModelSets::IsTriPackWeaponsActive()) ||
		(fontsAvailable && ModelSets::IsTriPackFontsRequested() != ModelSets::IsTriPackFontsActive()) ||
		(particlesAvailable && ModelSets::IsTriPackParticlesRequested() != ModelSets::IsTriPackParticlesActive()) ||
		(claudeAvailable && ModelSets::IsTriPackClaudeRequested() != ModelSets::IsTriPackClaudeActive()) ||
		vehicleOptionsPending ? "FULL RESTART REQUIRED" :
		vehicleOptions && !requested ? "ENABLE HD VEHICLES & WHEELS FOR LIVERIES AND VEHICLE DATA" :
		"CHANGES APPLY AFTER A FULL RESTART";
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 720, 2, 245, 205, 90);
}


} // namespace androidgame
