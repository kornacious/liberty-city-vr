// VR settings, cheats, missions, calibration, and about menu page renderers.
#include "common.h"
#include "VrDebugInternal.h"

namespace androidgame {

static void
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

static void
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

static void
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

static void
DrawQuestOptimizationsPage(void)
{
	BeginFullVrMenuPage("OPTIMIZATIONS", "WORLD DETAIL AND RENDERER EXPERIMENTS");
	char rows[VR_OPT_ITEM_COUNT][112];
	const char *fovNames[xrvk::FOVEATION_LEVEL_COUNT] = {
		"OFF", "LOW", "MEDIUM", "HIGH", "DYNAMIC"
	};
	const int fovIdx = clamp(gFoveationLevel, 0, xrvk::FOVEATION_LEVEL_COUNT - 1);
	snprintf(rows[VR_OPT_FOVEATION],sizeof(rows[0]),"FOVEATED RENDERING  < %s >",
		xrvk::isFoveationSupported() ? fovNames[fovIdx] : "UNAVAILABLE");
	snprintf(rows[VR_OPT_EYE_TRACKED_FOVEATION],sizeof(rows[0]),"EYE-TRACKED FOVEATION  < %s >",
		xrvk::isEyeTrackedFoveationSupported() ? (gEyeTrackedFoveation ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_OPT_SPACE_WARP],sizeof(rows[0]),"OPENXR SPACEWARP  < %s >",
		xrvk::isSpaceWarpSupported() ? (gSpaceWarp ? "ON" : "OFF") : "UNAVAILABLE");
	const char *sharpNames[xrvk::COMPOSITOR_SHARPENING_COUNT] = { "OFF", "NORMAL", "QUALITY" };
	const int sharpIdx = clamp(gCompositorSharpening, 0, xrvk::COMPOSITOR_SHARPENING_COUNT - 1);
	snprintf(rows[VR_OPT_COMPOSITOR_SHARPENING],sizeof(rows[0]),"COMPOSITOR SHARPENING  < %s >",
		xrvk::isCompositorSharpeningSupported() ? sharpNames[sharpIdx] : "UNAVAILABLE");
	snprintf(rows[VR_OPT_CURVED_THEATER],sizeof(rows[0]),"THEATER SCREEN SHAPE  < %s >",
		xrvk::isCurvedTheaterSupported() ? (gCurvedTheater ? "CURVED" : "FLAT") : "FLAT");
	snprintf(rows[VR_OPT_VISIBILITY_MASK],sizeof(rows[0]),"HIDDEN-AREA LENS MASK  < %s >",
		xrvk::isVisibilityMaskSupported() ? (gVisibilityMask ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_OPT_DEPTH_LAYER],sizeof(rows[0]),"POSITIONAL DEPTH LAYER  < %s - RESTART >",
		gDepthLayerSubmit ? "ON" : "OFF");
	const char *mode=gWorldLodMode==WorldLodPolicy::Off?"OFF - HIGH DETAIL":
		gWorldLodMode==WorldLodPolicy::Aggressive?"AGGRESSIVE - EARLY / HIDE":gWorldLodMode==WorldLodPolicy::Performance?"PERFORMANCE - 1X SWITCH":"ON - CURRENT 2.2X MIN";
	snprintf(rows[VR_OPT_WORLD_LOD],sizeof(rows[0]),"WORLD MODEL LOD  < %s >",mode);
	snprintf(rows[VR_OPT_OPAQUE_WORLD],sizeof(rows[0]),"OPAQUE WORLD FAST PATH  < %s >",gOpaqueWorldAlphaFastPath?"ON":"OFF");
	snprintf(rows[VR_OPT_MASKED_ALPHA_SKIP],sizeof(rows[0]),"MASKED ALPHA PASS SKIP  < %s >",gMaskedAlphaPassSkip?"ON":"OFF");
	snprintf(rows[VR_OPT_CLASSIC_FOLIAGE_CUTOUT],sizeof(rows[0]),"CLASSIC FOLIAGE CUTOUT  < %s >",gClassicFoliageCutout?"ON":"OFF");
	snprintf(rows[VR_OPT_OPAQUE_MESH_BATCH],sizeof(rows[0]),"OPAQUE MESH BATCH  < %s >",gOpaqueMeshBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_INSTANCES],sizeof(rows[0]),"STATIC INSTANCING  < %s >",gStaticInstances?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_SUBMISSION_CACHE],sizeof(rows[0]),"STATIC SUBMISSION CACHE  < %s >",gStaticSubmissionCache?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_MESH_CULL],sizeof(rows[0]),"STATIC MESH FRUSTUM CULL  < %s >",gStaticMeshCull?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_ARRAY_BATCH],sizeof(rows[0]),"STATIC TEXTURE ARRAY BATCHING  < %s >",gStaticArrayBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_CROSS_ARRAY_BATCH],sizeof(rows[0]),"CROSS-OBJECT ARRAY BATCHING  < %s >",gCrossArrayBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_OPAQUE_ORDER],sizeof(rows[0]),"OPAQUE ORDER EXPERIMENT  < %s >",gOpaqueOrderExperiment?"ON":"OFF");
	snprintf(rows[VR_OPT_WORLD_BACKFACE],sizeof(rows[0]),"WORLD BACKFACE CULL  < %s >",gWorldBackface?"ON":"OFF");
	snprintf(rows[VR_OPT_WORLD_OCCLUSION],sizeof(rows[0]),"WORLD OCCLUSION  < %s >",gWorldOcclusion?"ON":"OFF");
	snprintf(rows[VR_OPT_LOD_FADE],sizeof(rows[0]),"LOD FADE TRANSITION  < %s >",gLodFadeTransitions?"ON":"OFF");
	snprintf(rows[VR_OPT_FXAA_INTEGER],sizeof(rows[0]),"FXAA INTEGER SAMPLING  < %s >",gFxaaIntegerStencil?"ON":"OFF");
	strcpy(rows[VR_OPT_SIMULATION],"SIMULATION REPLAY  < OPEN >");
	strcpy(rows[VR_OPT_BACK],"BACK TO GRAPHICS");
	int visibleRow = 0;
	for(int item=0;item<VR_OPT_ITEM_COUNT;++item){
		if(item == VR_OPT_SIMULATION && !IsSimulationReplayAvailable()) continue;
		DrawFullVrMenuRow(rows[item],144+visibleRow++*20,2,item==gVrOptimizationSelection,true,false,
			item!=VR_OPT_BACK && item!=VR_OPT_SIMULATION, item==VR_OPT_SIMULATION);
	}
	DrawVrMenuText(gVrOptimizationSelection==VR_OPT_FOVEATION?"HARDWARE FOVEATION (FDM ON QUEST / VRS ON PCVR) - LIVE":
        gVrOptimizationSelection==VR_OPT_EYE_TRACKED_FOVEATION?"GAZE-STEERED FOVEATION ON EYE-TRACKED HEADSETS":
        gVrOptimizationSelection==VR_OPT_SPACE_WARP?"OPENXR MOTION-VECTOR FRAME SYNTHESIS - EXPERIMENTAL":
        gVrOptimizationSelection==VR_OPT_COMPOSITOR_SHARPENING?"OPENXR COMPOSITOR SUPERSAMPLING AND SHARPENING":
        gVrOptimizationSelection==VR_OPT_CURVED_THEATER?"CYLINDER CINEMA CURVE FOR MENUS AND CUTSCENES":
        gVrOptimizationSelection==VR_OPT_VISIBILITY_MASK?"EARLY-Z REJECTION FOR INVISIBLE LENS CORNERS":
        gVrOptimizationSelection==VR_OPT_DEPTH_LAYER?"SUBMIT STEREO DEPTH FOR POSITIONAL TIMEWARP (NO APPSW)":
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
		"ON PRESERVES THE CURRENT WORLD LOD DISTANCES",VR_MENU_WIDTH/2,618,2,240,178,48);
}

static void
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
    strcpy(rows[VR_VIZ_BACK],"BACK TO GRAPHICS");
    for(int i=0;i<VR_VIZ_ITEM_COUNT;++i)
        DrawFullVrMenuRow(rows[i],170+i*25,2,i==gVrVisualizationSelection);
    DrawVrMenuText(IsOverdraw()?"OVERDRAW: DARK TO ORANGE/WHITE = MORE SUBMITTED MESH LAYERS":
        "OVERLAYS: VISIBLE ENTITIES WITHIN RANGE - LIMIT 256",VR_MENU_WIDTH/2,625,2,240,178,48);
    DrawVrMenuText(s.shading==DepthOverdraw?"DEPTH TEST ON; DRAW-ORDER PASSES; WIREFRAME OVERRIDDEN":
        s.shading==Overdraw?"DEPTH TEST OFF; CPU CULLING KEPT; WIREFRAME OVERRIDDEN":
        "TERRAIN EMBEDDED IN BUILDING MESHES FOLLOWS BUILDINGS",VR_MENU_WIDTH/2,650,2,240,178,48);
}

static void
DrawQuestGraphicsPage(void)
{
	BeginFullVrMenuPage("GRAPHICS", "QUEST RENDERING AND PERFORMANCE");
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
	snprintf(rows[VR_GRAPHICS_MSAA], sizeof(rows[0]),
		"* STEREO MSAA  < %s - RESTART >",
		gQuestMsaaSamples >= 4 ? "4X" :
		gQuestMsaaSamples >= 2 ? "2X" : "OFF");
	snprintf(rows[VR_GRAPHICS_FXAA], sizeof(rows[0]),
		"SPATIAL AA  < %s >", gSpatialAaMode ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_PS2_ALPHA], sizeof(rows[0]),
		"* PS2 ALPHA (FENCE FIX)  < %s >",
		gPs2AlphaTest ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_MIPMAPS], sizeof(rows[0]),
		"* GENERATE MIPMAPS  < %s >",
		gGenerateMipmaps ? "ON (RESTART)" : "OFF");
	snprintf(rows[VR_GRAPHICS_FOLIAGE], sizeof(rows[0]),
		"* FOLIAGE SOFTNESS  < %s >",
		gFoliageSoftness == 3 ? "1.5 LEVELS" :
		gFoliageSoftness == 2 ? "1.0 LEVEL" :
		gFoliageSoftness == 1 ? "0.5 LEVEL" : "OFF");
	snprintf(rows[VR_GRAPHICS_DIAGNOSTICS], sizeof(rows[0]),
		"* RENDERER LOG  < %s >",
		gRenderDiagnostics ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_COLOR], sizeof(rows[0]),
		"COLOR FILTER  < %s >", gViceCityColorEnabled ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_PROFILER], sizeof(rows[0]),
		"SHOW FPS AND RENDERING STATS  < %s >",
		gProfilerDisplayMode == 3 ? "DETAILED" :
		gProfilerDisplayMode == 2 ? "MINIMAL" :
		gProfilerDisplayMode == 1 ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_CPU_PERFORMANCE], sizeof(rows[0]),
		"CPU PERFORMANCE < %s > ACTIVE %s",
		QuestCpuPerformanceModeName(gQuestCpuPerformanceMode),
		xrvk::getActivePerformanceMode() >= 0 ?
			QuestCpuPerformanceModeName(xrvk::getActivePerformanceMode()) :
			"PENDING");
	snprintf(rows[VR_GRAPHICS_GPU_PERFORMANCE], sizeof(rows[0]),
		"GPU PERFORMANCE < %s > ACTIVE %s",
		QuestCpuPerformanceModeName(gQuestGpuPerformanceMode),
		xrvk::getActiveGpuPerformanceMode() >= 0 ?
			QuestCpuPerformanceModeName(xrvk::getActiveGpuPerformanceMode()) :
			"PENDING");
	snprintf(rows[VR_GRAPHICS_SHADOWS], sizeof(rows[0]),
		"WORLD SHADOWS  < %s >",
		CShadows::IsRenderEnabled() ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_DYNAMIC_LIGHTS], sizeof(rows[0]),
		"EFFECTS  < OPEN >  LIGHTS %s",
		gDynamicLights >= 2 ? "ON + AIR GLOW" :
		gDynamicLights == 1 ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_OCCLUSION], sizeof(rows[0]),
		"OCCLUSION CULLING  < %s >",
		CRenderer::GetVrOcclusionCullingModeName());
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(VrCullViz::IsActive())
		snprintf(rows[VR_GRAPHICS_CULL_VIZ], sizeof(rows[0]),
			"CULLING VISUALIZER  < FROZEN - SELECT TO RESUME >");
	else
		snprintf(rows[VR_GRAPHICS_CULL_VIZ], sizeof(rows[0]),
			"CULLING VISUALIZER  < FREEZE AND PAINT >");
#endif
	snprintf(rows[VR_GRAPHICS_ACTIVE_PROFILING], sizeof(rows[0]),
		"ACTIVE PERFORMANCE PROFILING  < %s >",
		QuestProfilerIsRecording() ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_FOG], sizeof(rows[0]),
		"DISTANCE FOG  < %s >", gDistanceFog ? "ON" : "OFF");
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	snprintf(rows[VR_GRAPHICS_QUICK_START], sizeof(rows[0]),
		"QUICK TEST START  < %s - NEXT LAUNCH >",
		gQuestQuickTestStart ? "ON" : "OFF");
#endif
	snprintf(rows[VR_GRAPHICS_OPTIMIZATIONS],sizeof(rows[0]),"OPTIMIZATIONS  < OPEN >");
	snprintf(rows[VR_GRAPHICS_VISUALIZATION],sizeof(rows[0]),"VISUALIZATION DEBUG  < OPEN >");
	snprintf(rows[VR_GRAPHICS_DRAW_DISTANCE], sizeof(rows[0]), "DRAW DISTANCE  < %.2fX >", CMenuManager::m_PrefsLOD);
	strcpy(rows[VR_GRAPHICS_BACK], "BACK TO SETTINGS");
	for(int item = 0; item < VR_GRAPHICS_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_GRAPHICS, item)) continue;
#endif
		// Compact rows leave room for the status footer.
		DrawFullVrMenuRow(rows[item], 170+item*(VR_GRAPHICS_ITEM_COUNT>24 ? 20 : VR_GRAPHICS_ITEM_COUNT>23 ? 21 : 22), 2,
			item == gVrGraphicsSelection, true, false,
			item == VR_GRAPHICS_PROFILER ||
				item == VR_GRAPHICS_MIPMAPS ||
				item == VR_GRAPHICS_PS2_ALPHA ||
				item == VR_GRAPHICS_MSAA ||
				item == VR_GRAPHICS_DIAGNOSTICS ||
				item == VR_GRAPHICS_FOLIAGE,
			// Highlight the lighting submenu.
			item == VR_GRAPHICS_DYNAMIC_LIGHTS || item == VR_GRAPHICS_OPTIMIZATIONS || item == VR_GRAPHICS_VISUALIZATION);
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
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(VrCullViz::IsActive()){
		DrawVrMenuText(VrCullViz::StatusLine(),
			VR_MENU_WIDTH/2, 728, 2, 210, 190, 145);
		DrawVrMenuText("BLUE DRAWN   RED OFF-FRUSTUM   ORANGE OCCLUDED   YELLOW DISTANCE",
			VR_MENU_WIDTH/2, 746, 2, 210, 190, 145);
	}
	else
#endif
	if(gOcclusionCullingMode >= VR_OCCLUSION_CULLING_AUTHORED)
		DrawVrMenuText("AUTHORED CULLING IS EXPERIMENTAL: USE STEREO SAFE IF EYES DISAGREE",
			VR_MENU_WIDTH/2, 746, 2, 255, 105, 95);
	else if(gQuestRenderScalePercent >= 150)
		DrawVrMenuText("150/175% IS EXPERIMENTAL: HIGH GPU AND MEMORY LOAD",
			VR_MENU_WIDTH/2, 746, 2, 255, 120, 95);
	else if(gQuestRenderScalePercent > 100)
		DrawVrMenuText("HIGHER SCALE SHARPENS THE IMAGE BUT INCREASES GPU LOAD",
			VR_MENU_WIDTH/2, 746, 2, 255, 175, 95);
}

static void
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
	strcpy(rows[VR_WEAPONS_CALIBRATION], "WEAPON CALIBRATION  < OPEN >");
	strcpy(rows[VR_WEAPONS_BACK], "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_WEAPONS_ITEM_COUNT; item++){
		if(item == VR_WEAPONS_DUAL_WIELD) continue;
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_WEAPONS, item)) continue;
#endif
		DrawFullVrMenuRow(rows[item], 160+visibleRow++*41, 3,
			item == gVrWeaponsSelection);
	}
}

static void
DrawQuestLightingPage(void)
{
	BeginFullVrMenuPage("EFFECTS",
		"DYNAMIC LIGHTS, AIR GLOW AND CAR REFLECTIONS");
	char rows[VR_LIGHTING_ITEM_COUNT][112];
	snprintf(rows[VR_LIGHTING_MODE], sizeof(rows[0]),
		"MODE  < %s >",
		gDynamicLights >= 2 ? "ON + AIR GLOW" :
		gDynamicLights == 1 ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_INTENSITY], sizeof(rows[0]),
		"LIGHT INTENSITY  < %d%% >", gDynamicLightIntensity);
	snprintf(rows[VR_LIGHTING_GLOW_INTENSITY], sizeof(rows[0]),
		"AIR GLOW INTENSITY  < %d%% >", gDynamicLightGlowIntensity);
	snprintf(rows[VR_LIGHTING_MAX_LIGHTS], sizeof(rows[0]),
		"MAX LIGHTS  < %d >", gDynamicLightMax);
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
	snprintf(rows[VR_LIGHTING_MODERN_WATER], sizeof(rows[0]),
		"MODERN WATER  < OPEN - %s >", gModernWater ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_SUN_SHADOWS], sizeof(rows[0]),
		"SUN SHADOW MAP  < %s >", gSunShadows ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_WET_ROADS], sizeof(rows[0]),
		"WET ROAD PUDDLES  < %s >", gWetRoadPuddles ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_HDR_BLOOM], sizeof(rows[0]),
		"HDR BLOOM  < %s - RESTART >", gHdrBloom ? "ON" : "OFF");
	if(gRcasSharpening == 0)
		snprintf(rows[VR_LIGHTING_RCAS_SHARPENING], sizeof(rows[0]),
			"RCAS SHARPENING  < OFF >");
	else
		snprintf(rows[VR_LIGHTING_RCAS_SHARPENING], sizeof(rows[0]),
			"RCAS SHARPENING  < %d%% >", gRcasSharpening);
	snprintf(rows[VR_LIGHTING_MAX_ANISOTROPY], sizeof(rows[0]),
		"ANISOTROPIC FILTER  < %dX >", gMaxAnisotropy);
	strcpy(rows[VR_LIGHTING_BACK], "BACK TO GRAPHICS");
	for(int item = 0; item < VR_LIGHTING_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 148+item*28, 2,
			item == gVrLightingSelection, true, false);
	DrawVrMenuText("INTENSITY TAMES NEON-DENSE STREETS LIKE OCEAN DRIVE",
		VR_MENU_WIDTH/2, 620, 2, 210, 190, 145);
	DrawVrMenuText("SSR 0% OR A SHORT SSR DISTANCE GIVES THE CLASSIC LOOK",
		VR_MENU_WIDTH/2, 644, 2, 210, 190, 145);
}

static void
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
	snprintf(rows[VR_WATER_SSR_SCALE], sizeof(rows[0]),
		"SSR RESOLUTION  < %s - RESTART >",
		gCarReflectionScale == 1 ? "FULL" :
		gCarReflectionScale == 2 ? "HALF" :
		gCarReflectionScale == 4 ? "QUARTER" : "EIGHTH");
	strcpy(rows[VR_WATER_BACK], "BACK TO EFFECTS");
	for(int item = 0; item < VR_WATER_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 166+item*40, 2,
			item == gVrWaterSelection, true, false);
	DrawVrMenuText("BLUR AND SHIMMER LIVE IN WAVES AND DISTORTION - TURN THEM DOWN",
		VR_MENU_WIDTH/2, 620, 2, 210, 190, 145);
	DrawVrMenuText("REFLECTION IS THE MIRROR, SHEEN THE SKY WHERE IT CANNOT REACH",
		VR_MENU_WIDTH/2, 644, 2, 210, 190, 145);
	DrawVrMenuText("SSR RESOLUTION IS ONE COPY SHARED WITH CAR REFLECTIONS",
		VR_MENU_WIDTH/2, 668, 2, 210, 190, 145);
}

static void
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

static void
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

static void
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

static void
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
		ModelSets::IsAstcTextureRequested() ? "ASTC 6X6" : "ORIGINAL",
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
#if defined(_WIN32) && (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
	DrawFullVrMenuRow("TRI-PACK III  < OPEN >", 420, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_TRI_PACK, true);
	constexpr int triPackRowSpace = 42;
#else
	constexpr int triPackRowSpace = 0;
#endif
	DrawFullVrMenuRow("BACK TO SETTINGS", 420 + textureRowSpace + triPackRowSpace, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_BACK, true);
#ifdef __ANDROID__
	DrawVrMenuText(ModelSets::IsAstcTextureActive() ? "ACTIVE TEXTURES: ASTC 6X6 CACHE" :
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

static void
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

static void
DrawQuestHudPage(void)
{
	BeginFullVrMenuPage("HUD SETTINGS",
		"HEAD-LOCKED GAMEPLAY INTERFACE");
	char rows[VR_HUD_ITEM_COUNT][112];
	const int preset = CurrentHudPreset();
	snprintf(rows[VR_HUD_PRESET], sizeof(rows[0]),
		"HUD PRESET  < %s >",
		preset == VR_HUD_PRESET_IMMERSIVE ? "IMMERSIVE (EXPERIMENTAL)" :
			(preset == VR_HUD_PRESET_CLASSIC ? "CLASSIC (ON SCREEN)" :
			"CUSTOM"));
	snprintf(rows[VR_HUD_ENABLED], sizeof(rows[0]),
		"GAMEPLAY HUD  < %s >", gGameplayHudEnabled ? "ON" : "OFF");
	snprintf(rows[VR_HUD_HORIZONTAL_SCALE], sizeof(rows[0]),
		"HORIZONTAL WIDTH  < %d%% >", gHudWidthPercent);
	snprintf(rows[VR_HUD_SCALE], sizeof(rows[0]),
		"UNIFORM SCALE  < %d%% >", gHudScalePercent);
	snprintf(rows[VR_HUD_OFFSET_X], sizeof(rows[0]),
		"HORIZONTAL OFFSET  < %+d CM >", gHudOffsetXCm);
	snprintf(rows[VR_HUD_OFFSET_Y], sizeof(rows[0]),
		"VERTICAL OFFSET  < %+d CM >", gHudOffsetYCm);
	const int panel = gVrWristPanelEdit;
	snprintf(rows[VR_HUD_PANEL], sizeof(rows[0]),
		"PANEL  < %s >", WristPanelName(panel));
	snprintf(rows[VR_HUD_PANEL_SHOW], sizeof(rows[0]),
		"%s  < %s >", WristPanelName(panel),
		gWristPanelOn[panel] ? "WORN" : "OFF");
	snprintf(rows[VR_HUD_PANEL_HAND], sizeof(rows[0]),
		"WORN ON  < %s HAND >",
		gWristPanelHand[panel] ? "RIGHT" : "LEFT");
	snprintf(rows[VR_HUD_PANEL_SIDE], sizeof(rows[0]),
		"WORN  < %s >",
		gWristPanelUnderside[panel] ? "UNDER THE WRIST" : "ON TOP");
	snprintf(rows[VR_HUD_PANEL_CALIBRATE], sizeof(rows[0]),
		"PLACE AND SIZE %s  < OPEN >", WristPanelName(panel));
	snprintf(rows[VR_HUD_PANEL_GAZE], sizeof(rows[0]),
		"SHOW PANELS  < %s >",
		gWristPanelGaze ? "WHEN LOOKED AT" : "ALWAYS");
	snprintf(rows[VR_HUD_PANEL_GAZE_RANGE], sizeof(rows[0]),
		"LOOK RANGE  < %d CM >", gWristPanelGazeRangeCm);
	snprintf(rows[VR_HUD_WRIST_IN_VEHICLE], sizeof(rows[0]),
		"WRIST PANELS WHILE DRIVING  < %s >",
		gWristPanelsInVehicle ? "FIRST PERSON" : "OFF");
	snprintf(rows[VR_HUD_WEAPON_PANEL], sizeof(rows[0]),
		"WEAPON ICON AND AMMO  < %s >", gHudWeaponPanel ? "ON" : "OFF");
	snprintf(rows[VR_HUD_CLOCK], sizeof(rows[0]),
		"CLOCK  < %s >", gHudClock ? "ON" : "OFF");
	strcpy(rows[VR_HUD_SPEEDOMETER], "VEHICLE SPEEDOMETER  < OPEN >");
	strcpy(rows[VR_HUD_NOTIFICATIONS], "NOTIFICATIONS  < OPEN >");
	strcpy(rows[VR_HUD_BACK], "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_HUD_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_HUD, item))
			continue;
		DrawFullVrMenuRow(rows[item], 146+visibleRow++*33, 3,
			item == gVrHudSelection);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHudNotificationsPage(void)
{
	BeginFullVrMenuPage("HUD NOTIFICATIONS");
	for(int item = 0; item < kHudNotificationCount; item++){
		const auto &notification = gHudNotifications[item];
		char row[80];
		snprintf(row, sizeof(row), "%s  < %s >",
			notification.label, notification.enabled ? "ON" : "OFF");
		DrawFullVrMenuRow(row, 172+item*48, 3, item == gVrHudNotificationSelection);
	}
	DrawFullVrMenuRow("BACK TO HUD SETTINGS", 172+kHudNotificationCount*48, 3,
		gVrHudNotificationSelection == kHudNotificationCount);
	DrawVrMenuText("LEFT STICK SELECT   A TOGGLE   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestWristRadarPage(void)
{
	const int panel = gVrWristPanelEdit;
	const int side = gWristPanelUnderside[panel] ?
		WRIST_SIDE_INNER : WRIST_SIDE_OUTER;
	const char *sideName = side == WRIST_SIDE_INNER ? "INNER" : "OUTER";
	const char *otherName = side == WRIST_SIDE_INNER ? "OUTER" : "INNER";
	const char *panelName = WristPanelName(panel);
	const int context = gVrWristContextEdit;
	const int slot = WRIST_SLOT(context, side);
	float display[7]={gWristAlong[panel][slot]*.1f,gWristAcross[panel][slot]*.1f,gWristLift[panel][slot]*.1f,
		gWristPitch[panel][slot]*.1f,gWristYaw[panel][slot]*.1f,gWristRoll[panel][slot]*.1f,(float)gWristSize[panel][slot]};
	CVehicle *vehicle=FindPlayerVehicle();
	if(context!=WRIST_CONTEXT_DEFAULT && vehicle && context==ActiveWristContext()){
		const int set=ModelSets::GetVehiclePlacementSet(vehicle->GetModelIndex());
		const std::string prefix=VehiclePlacement::panelName(panel);
		const char *suffix[]={"Y","X","Z","Pitch","Yaw","Roll","Size"};
		for(int i=0;i<7;i++)display[i]=VehiclePlacement::runtime().value(set,vehicle->GetModelIndex(),prefix+suffix[i],i>=3&&i<=5?0:display[i]);
	}
	char heading[96];
	snprintf(heading, sizeof(heading), "WRIST %s - %s SIDE - %s",
		panelName, sideName, kWristContextName[context]);
	BeginFullVrMenuPage(heading, gVrWristCalibrationTurbo ?
		"Y: STEP 10 CM / DEG - LEFT HAND EDITS MIRROR TO RIGHT" :
		"Y: STEP 0.5 CM / DEG - LEFT HAND EDITS MIRROR TO RIGHT");
	char rows[VR_WRIST_ITEM_COUNT][112];
	snprintf(rows[VR_WRIST_CONTEXT], sizeof(rows[0]),
		"CALIBRATING FOR  < %s%s >", kWristContextName[context],
		context == WRIST_CONTEXT_DEFAULT ? "" :
			(gWristContextOwned[panel][context] ? "" :
				" - SAME AS ON FOOT"));
	snprintf(rows[VR_WRIST_SIDE], sizeof(rows[0]),
		"SIDE  < %s >", side == WRIST_SIDE_INNER ?
			"INNER (UNDER WRIST)" : "OUTER (TOP OF WRIST)");
	snprintf(rows[VR_WRIST_HAND], sizeof(rows[0]),
		"WORN ON  < %s HAND >",
		gWristPanelHand[panel] ? "RIGHT" : "LEFT");
	snprintf(rows[VR_WRIST_ALONG], sizeof(rows[0]),
		"ALONG THE ARM  < %+.1f CM >",
		display[0]);
	snprintf(rows[VR_WRIST_ACROSS], sizeof(rows[0]),
		"ACROSS THE WRIST  < %+.1f CM >",
		display[1]);
	snprintf(rows[VR_WRIST_LIFT], sizeof(rows[0]),
		"OFF THE WRIST  < %+.1f CM >", display[2]);
	snprintf(rows[VR_WRIST_PITCH], sizeof(rows[0]),
		"TILT  < %+.1f DEG >", display[3]);
	snprintf(rows[VR_WRIST_YAW], sizeof(rows[0]),
		"TURN  < %+.1f DEG >", display[4]);
	snprintf(rows[VR_WRIST_ROLL], sizeof(rows[0]),
		"SPIN  < %+.1f DEG >", display[5]);
	snprintf(rows[VR_WRIST_SIZE], sizeof(rows[0]),
		"SIZE  < %.0f%% >", display[6]);
	static const char *const colourName[3] = { "RED", "GREEN", "BLUE" };
	for(int channel = 0; channel < 3; channel++)
		snprintf(rows[VR_WRIST_COLOUR_RED+channel], sizeof(rows[0]),
			"TEXT %s  < %d >", colourName[channel],
			gAmmoColour[channel]);
	snprintf(rows[VR_WRIST_COPY], sizeof(rows[0]),
		"COPY FROM %s SIDE", otherName);
	if(context == WRIST_CONTEXT_DEFAULT)
		snprintf(rows[VR_WRIST_RESET], sizeof(rows[0]),
			"RESET %s SIDE", sideName);
	else
		strcpy(rows[VR_WRIST_RESET], "RESET PERSONAL PLACEMENT TO TEMPLATE");
	strcpy(rows[VR_WRIST_BACK], "BACK TO HUD SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_WRIST_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_WRIST_RADAR, item))
			continue;
		DrawFullVrMenuRow(rows[item], 148+visibleRow++*42, 3,
			item == gVrWristRadarSelection,
			item <= VR_WRIST_HAND || gWristPanelOn[panel]);
	}
	if(!gWristPanelOn[panel])
		DrawVrMenuText("THIS PANEL IS OFF - TURN IT ON IN HUD SETTINGS",
			VR_MENU_WIDTH/2, 690, 2, 245, 205, 90);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestVehiclePage(void)
{
	LoadPersistentBodyIKSettings();
	BeginFullVrMenuPage(gVrVehicleSubpage ? "VEHICLES / CONTROLS (2/2)" : "VEHICLES / VIEW (1/2)",
		"DRIVING CONTROLS AND PER-VEHICLE CALIBRATION");
	char rows[VR_VEHICLE_ITEM_COUNT][112];
	// Third person is a per-kind choice now, so the page reads the one it is
	// showing rather than whatever the player happens to be sitting in.
	const bool thirdPersonView = OculusVR::IsQuestVehicleKindThirdPerson();
	snprintf(rows[VR_VEHICLE_KIND], sizeof(rows[0]),
		"SETTINGS FOR  < %s >", OculusVR::GetQuestVehicleKindName());
	snprintf(rows[VR_VEHICLE_DRIVING_TYPE], sizeof(rows[0]),
		"DRIVING TYPE  < %s >", thirdPersonView ?
			"DEFAULT (THIRD PERSON)" :
			OculusVR::GetQuestVehicleKindDrivingTypeName());
	snprintf(rows[VR_VEHICLE_SITTING_BODY_IK], sizeof(rows[0]),
		"SITTING BODY IK  < %s >",
		gVehicleBodyIKEnabled ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_THIRD_PERSON], sizeof(rows[0]),
		"VIEW  < %s >",
		thirdPersonView ? "THIRD PERSON" : "FIRST PERSON");
	snprintf(rows[VR_VEHICLE_FORWARD_FIRE], sizeof(rows[0]),
		"DEFAULT FORWARD FIRE (B)  < %s >",
		OculusVR::IsQuestVehicleForwardFireEnabled() ? "ON" : "OFF");
	if(OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		snprintf(rows[VR_VEHICLE_DEFAULT_SEAT_HEIGHT], sizeof(rows[0]),
			"DEFAULT %s HEIGHT  < %+d CM >",
			OculusVR::GetQuestDefaultVehicleViewOffsetName(),
			OculusVR::GetQuestDefaultVehicleSeatHeightCm());
		snprintf(rows[VR_VEHICLE_DEFAULT_SEAT_FORWARD], sizeof(rows[0]),
			"DEFAULT %s FORWARD  < %+d CM >",
			OculusVR::GetQuestDefaultVehicleViewOffsetName(),
			OculusVR::GetQuestDefaultVehicleSeatDistanceCm());
	}else{
		strcpy(rows[VR_VEHICLE_DEFAULT_SEAT_HEIGHT],
			"DEFAULT VIEW HEIGHT  < ENTER DEFAULT CAR / BIKE >");
		strcpy(rows[VR_VEHICLE_DEFAULT_SEAT_FORWARD],
			"DEFAULT VIEW FORWARD  < ENTER DEFAULT CAR / BIKE >");
	}
	if(OculusVR::HasQuestVehicleSeatCalibrationTarget() &&
	   !OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		snprintf(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT], sizeof(rows[0]),
			"%s GLOBAL HEIGHT  < %+d CM >", OculusVR::GetQuestVehicleCategoryName(),
			OculusVR::GetQuestVehicleGlobalSeatHeightCm());
		snprintf(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD], sizeof(rows[0]),
			"%s GLOBAL FORWARD  < %+d CM >", OculusVR::GetQuestVehicleCategoryName(),
			OculusVR::GetQuestVehicleGlobalSeatDistanceCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], sizeof(rows[0]),
			"MODEL HEIGHT  < %+d CM >", OculusVR::GetQuestVehicleModelSeatHeightCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], sizeof(rows[0]),
			"MODEL FORWARD  < %+d CM >", OculusVR::GetQuestVehicleModelSeatDistanceCm());
	}else if(OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT],
			"GLOBAL HEIGHT  < IMMERSIVE / MOTION ONLY >");
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD],
			"GLOBAL FORWARD  < IMMERSIVE / MOTION ONLY >");
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], sizeof(rows[0]),
			"MODEL HEIGHT  < %+d CM >",
			OculusVR::GetQuestVehicleModelSeatHeightCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], sizeof(rows[0]),
			"MODEL FORWARD  < %+d CM >",
			OculusVR::GetQuestVehicleModelSeatDistanceCm());
	}else{
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT], "GLOBAL HEIGHT  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD], "GLOBAL FORWARD  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], "MODEL HEIGHT  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], "MODEL FORWARD  < ENTER VEHICLE >");
	}
	snprintf(rows[VR_VEHICLE_WINDOWS_VISIBLE], sizeof(rows[0]),
		"SHOW CAR WINDOWS  < %s >",
		OculusVR::AreQuestCarWindowsVisible() ? "VISIBLE" : "HIDDEN");
	snprintf(rows[VR_VEHICLE_DAMAGED_HOOD], sizeof(rows[0]),
		"DAMAGED HOOD  < %s >",
		OculusVR::GetQuestDamagedHoodModeName());
	snprintf(rows[VR_VEHICLE_PAGE], sizeof(rows[0]),
		"%s  < OPEN >", gVrVehicleSubpage ? "VIEW SETTINGS (1/2)" : "CONTROLS (2/2)");
	snprintf(rows[VR_VEHICLE_MOTION_HAND], sizeof(rows[0]),
		"MOTION STEERING HAND  < %s >",
		OculusVR::GetQuestMotionSteeringHand() == 0 ?
			"LEFT" : "RIGHT");
	snprintf(rows[VR_VEHICLE_WHEEL_VISIBLE], sizeof(rows[0]),
		"ALL CARS VIRTUAL WHEEL  < %s >",
		OculusVR::IsQuestImmersiveCarWheelVisible() ? "VISIBLE" : "HIDDEN");
	snprintf(rows[VR_VEHICLE_MODEL_WHEEL_VISIBLE], sizeof(rows[0]),
		"THIS MODEL VIRTUAL WHEEL  < %s >",
		OculusVR::GetQuestVehicleModelWheelVisibilityName());
	snprintf(rows[VR_VEHICLE_WHEEL_HAND_PULL_BACK], sizeof(rows[0]),
		"WHEEL HAND PULL BACK  < %+d MM >",
		OculusVR::GetQuestWheelHandPullBackMm());
	snprintf(rows[VR_VEHICLE_HANDLE_HIGHLIGHTS], sizeof(rows[0]),
		"GRIP HIGHLIGHTS  < %s >",
		OculusVR::AreQuestVehicleHandleHighlightsEnabled() ?
			"ON" : "OFF");
	snprintf(rows[VR_VEHICLE_CABIN_CONTROLS], sizeof(rows[0]),
		"CABIN HANDBRAKE / DOORS  < %s >",
		OculusVR::IsQuestPhysicalCabinControlsEnabled() ?
			"ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_LOCK_HORIZON], sizeof(rows[0]),
		"BIKE LOCK HORIZON  < %s >",
		OculusVR::IsQuestBikeHorizonLocked() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_THROTTLE], sizeof(rows[0]),
		"BIKE THROTTLE  < %s >",
		OculusVR::IsQuestBikeManualThrottle() ?
			"WRIST TWIST" : "RIGHT TRIGGER");
	snprintf(rows[VR_VEHICLE_BIKE_VISUAL_LEAN], sizeof(rows[0]),
		"BIKE LEAN SHOWN  < %d%% >",
		OculusVR::GetQuestBikeVisualLeanPercent());
	snprintf(rows[VR_VEHICLE_BIKE_VIEW_TILT], sizeof(rows[0]),
		"BIKE VIEW FOLLOWS TILT  < %s >",
		OculusVR::IsQuestBikeViewFollowingTilt() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_THROW_RIDER], sizeof(rows[0]),
		"THROWN OFF ON A CRASH  < %s >",
		OculusVR::CanQuestBikeRiderBeThrown() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_CALIBRATION], sizeof(rows[0]),
		"CONTROL CALIBRATION  < %s >",
		OculusVR::IsQuestVehicleCalibrationAvailable() ?
			"OPEN" : "ENTER VEHICLE");
	strcpy(rows[VR_VEHICLE_SPEEDOMETER], "SPEEDOMETER  < OPEN >");
	strcpy(rows[VR_VEHICLE_MIRRORS], "MIRRORS  < OPEN >");
	strcpy(rows[VR_VEHICLE_BACK], gVrVehicleSubpage ? "BACK TO VIEW SETTINGS" : "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_VEHICLE_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_VEHICLE, item))
			continue;
		// Which control the bike takes its throttle from decides whether the
		// thing moves at all, and it is the first row a new rider comes
		// looking for. It is marked so it can be found without reading.
		DrawFullVrMenuRow(rows[item], 158+visibleRow++*32, 2,
			item == gVrVehicleSelection, true,
			item == VR_VEHICLE_BIKE_THROTTLE);
	}
	DrawVrMenuText("VALUES ARE SAVED IN VR SETTINGS",
		VR_MENU_WIDTH/2, 694, 2, 240, 178, 48);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestMirrorsPage(void)
{
	BeginFullVrMenuPage("VEHICLE MIRRORS");
	for(int row = 0; row < QuestVehicleMirrors::MenuRows; row++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_MIRRORS, row)) continue;
		char text[112];
		QuestVehicleMirrors::MenuRow(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 145+row*33, 2, row == *CurrentMenuSelection(), true);
	}
	DrawVrMenuText(QuestVehicleMirrors::Status(), VR_MENU_WIDTH/2, 640, 2, 240, 178, 48);
}

static void
DrawQuestSpeedometerPage(void)
{
	BeginFullVrMenuPage("VEHICLE SPEEDOMETER");
	for(int row=0; row<QuestSpeedometer::MenuRows; ++row) {
		if(!IsMenuItemVisible(VR_MENU_PAGE_SPEEDOMETER, row)) continue;
		char text[112]; QuestSpeedometer::MenuRow(row,text,sizeof(text));
		DrawFullVrMenuRow(text,158+row*36,2,row==*CurrentMenuSelection(),true);
	}
	DrawVrMenuText(QuestSpeedometer::Status(),VR_MENU_WIDTH/2,640,2,240,178,48);
	DrawVrMenuText("PLACEMENT SAVES PER MODEL / MODELSET - BOTH STYLES SHARE IT",VR_MENU_WIDTH/2,678,2,210,190,145);
}

static void
DrawQuestRadioPage(void)
{
    BeginFullVrMenuPage("RADIO AND CUSTOM MUSIC");
    for(int row=0;row<QuestRadio::MenuRows;++row) {
		if(!IsMenuItemVisible(VR_MENU_PAGE_RADIO, row)) continue;
        char text[112]; QuestRadio::MenuRow(row,text,sizeof(text));
        DrawFullVrMenuRow(text,158+row*28,2,row==gVrRadioSelection,true);
    }
    DrawVrMenuText(QuestMusic::Status(),VR_MENU_WIDTH/2,626,2,110,230,170);
    DrawVrMenuText(QuestRadio::MenuStatus(),VR_MENU_WIDTH/2,654,2,240,178,48);
    DrawVrMenuText("POSITION CHANGES ARE PREVIEWS UNTIL SAVED",VR_MENU_WIDTH/2,686,2,210,190,145);
    DrawVrMenuText("LEFT STICK SELECT   L2 / R2 ADJUST   A SELECT   B BACK",VR_MENU_WIDTH/2,718,2,210,190,145);
}

static void
DrawQuestPdaPage(void)
{
	BeginFullVrMenuPage("LOVEPAD 2001 SETTINGS");
	for(int row = 0; row < QuestPda::MenuRows; ++row) {
		char text[112];
		QuestPda::MenuRow(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 158 + row * 40, 2, row == gVrPdaSelection, true);
	}
	DrawVrMenuText(QuestPda::MenuStatus(), VR_MENU_WIDTH / 2, 654, 2, 240, 178, 48);
}

static void
DrawQuestVehicleCalibrationPage(void)
{
	char heading[128];
	snprintf(heading, sizeof(heading), "VEHICLE CONTROLS - %s",
		OculusVR::GetQuestActiveVehicleName());
	BeginFullVrMenuPage(heading,
		"VALUES ARE SAVED FOR THIS VEHICLE MODEL");
	const int valueCount =
		OculusVR::GetQuestVehicleCalibrationItemCount();
	for(int rowIndex = 0; rowIndex <= valueCount; rowIndex++){
		char row[112];
		const int item = OculusVR::GetQuestVehicleCalibrationItemForRow(rowIndex);
		const char *label = OculusVR::GetQuestVehicleCalibrationItemName(item);
		if(item == OculusVR::QUEST_VEHICLE_CAL_HAND)
			snprintf(row, sizeof(row), "%s  < %s >", label,
				gVrVehicleCalibrationHand == 0 ?
					"LEFT" : "RIGHT");
		else if(rowIndex < valueCount){
			const int value =
				OculusVR::GetQuestVehicleCalibrationValue(
					gVrVehicleCalibrationHand, item);
			if(OculusVR::IsQuestVehicleCalibrationRotation(item))
				snprintf(row, sizeof(row),
					"%s  < %+.1f DEG >", label,
					(float)value/2.0f);
			else if(OculusVR::IsQuestVehicleCalibrationWholeCentimeters(item))
				snprintf(row, sizeof(row), "%s  < %d CM >",
					label, value);
			else
				snprintf(row, sizeof(row),
					"%s  < %+.1f CM >", label,
					(float)value/2.0f);
		}else
			strcpy(row, "BACK TO VEHICLE SETTINGS");
		DrawFullVrMenuRow(row, 166+rowIndex*29, 2,
			rowIndex == gVrVehicleCalibrationSelection,
			true);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestLocomotionPage(void)
{
	LoadPersistentBodyIKSettings();
	EnsureXboxHeadFitLoaded();
	BeginFullVrMenuPage("LOCOMOTION",
		"MOVEMENT AND COMFORT TURNING");
	char rows[VR_LOCOMOTION_ITEM_COUNT][112];
	snprintf(rows[VR_LOCOMOTION_COMFORT_PRESET], sizeof(rows[0]),
		"COMFORT PRESET  < %s >",
		VrComfortPresets::ComfortPresetName(VrComfortPresets::ClampPreset(gVrComfortPreset)));
	snprintf(rows[VR_LOCOMOTION_COMFORT_VIGNETTE], sizeof(rows[0]),
		"COMFORT VIGNETTE  < %s >", gComfortVignette ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_VIGNETTE_STRENGTH], sizeof(rows[0]),
		"VIGNETTE STRENGTH  < %d%% >", gComfortVignetteStrength);
	snprintf(rows[VR_LOCOMOTION_SEATED_MODE], sizeof(rows[0]),
		"SEATED MODE (+35 CM)  < %s >", gSeatedMode ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_SEATED_HEIGHT], sizeof(rows[0]),
		"HEIGHT OFFSET  < %+d CM >", gSeatedHeightOffsetCm);
	snprintf(rows[VR_LOCOMOTION_PHYSICAL_CROUCH], sizeof(rows[0]),
		"PHYSICAL IRL CROUCH  < %s >", gPhysicalCrouch ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_MOVEMENT_ORIENTATION], sizeof(rows[0]),
		"MOVEMENT DIRECTION  < %s >",
		gQuestMovementOrientation ==
			QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL ?
				"HEAD TURN EXP" :
		gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_HEAD ?
			"HEAD" : "BODY");
	snprintf(rows[VR_LOCOMOTION_TURN_MODE], sizeof(rows[0]),
		"TURNING  < %s >",
		gQuestTurnMode == QUEST_TURN_SNAP ? "SNAP" : "SMOOTH");
	if(gQuestMovementOrientation ==
	   QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL)
		snprintf(rows[VR_LOCOMOTION_TURN_SENSITIVITY], sizeof(rows[0]),
			"HEAD TURN SENSITIVITY  < %d%% >",
			gQuestHeadSteeringSensitivityPercent);
	else
		snprintf(rows[VR_LOCOMOTION_TURN_SENSITIVITY], sizeof(rows[0]),
			"SMOOTH TURN SENSITIVITY  < %d%% >",
			gQuestTurnSensitivityPercent);
	snprintf(rows[VR_LOCOMOTION_SNAP_ANGLE], sizeof(rows[0]),
		"SNAP TURN ANGLE  < %d DEG >", gQuestSnapTurnAngleDegrees);
	snprintf(rows[VR_LOCOMOTION_HEAD_BOBBING], sizeof(rows[0]),
		"WALKING HEAD BOB  < %s >", gQuestHeadBobbing ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_KNOCKDOWN_TILT], sizeof(rows[0]),
		"KNOCKDOWN VIEW  < %s >",
		ModelSets::IsModernActive() ?
			(gXboxHeadFit.value[QuestHeadCalibration::BONE_VIEW] ? "HEAD BONE" : "LEVEL HORIZON") :
			(androidgame::VrKnockdownTiltEnabled() ? "IMMERSIVE TILT" : "LEVEL HORIZON"));
	snprintf(rows[VR_LOCOMOTION_FALL_VIEW], sizeof(rows[0]),
		"FALL VIEW  < %s >",
		androidgame::VrImmersiveFallViewEnabled() ? "IMMERSIVE" : "STANDARD");
	snprintf(rows[VR_LOCOMOTION_CUTSCENES], sizeof(rows[0]),
		"CUTSCENES  < %s >",
		gCutsceneMode ? "STEREO  R3 CAMERA  L3 KEEP" : "CINEMA SCREEN");
	snprintf(rows[VR_LOCOMOTION_BODY_IK], sizeof(rows[0]),
		"BODY IK  < %s >", gBodyIKEnabled ? "ON" : "OFF");
	strcpy(rows[VR_LOCOMOTION_HEAD_CALIBRATION],"XBOX HEAD / BODY FIT  < OPEN >");
	snprintf(rows[VR_LOCOMOTION_REFRESH_RATE], sizeof(rows[0]),
		"REFRESH RATE  < %d HZ >", gQuestRefreshRateHz);
	strcpy(rows[VR_LOCOMOTION_RECENTER], "RECENTER VIEW");
	snprintf(rows[VR_LOCOMOTION_BORDERS], sizeof(rows[0]), "CINEMA SCREEN BORDERS  < %s >", CMenuManager::m_PrefsCutsceneBorders ? "ON" : "OFF");
	strcpy(rows[VR_LOCOMOTION_BACK], "BACK TO SETTINGS");
	std::vector<int> visibleItems;
	visibleItems.reserve(VR_LOCOMOTION_ITEM_COUNT);
	int selectedVisibleIndex = 0;
	for(int item = 0; item < VR_LOCOMOTION_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_LOCOMOTION, item)) continue;
#endif
		if(item == gVrLocomotionSelection)
			selectedVisibleIndex = static_cast<int>(visibleItems.size());
		visibleItems.push_back(item);
	}
	const int total = static_cast<int>(visibleItems.size());
	const int visibleWindow = 12;
	const int first = gNativeSettingsPage ? 0 : (selectedVisibleIndex / visibleWindow) * visibleWindow;
	const int last = gNativeSettingsPage ? total : Min(total, first + visibleWindow);
	for(int idx = first; idx < last; ++idx){
		const int item = visibleItems[idx];
		DrawFullVrMenuRow(rows[item], 154 + (idx - first) * 41, 2,
			item == gVrLocomotionSelection);
	}
	// The one setting a standing player can be hurt by without knowing why.
	if(gVrLocomotionSelection == VR_LOCOMOTION_MOVEMENT_ORIENTATION)
		DrawVrMenuText(
			"BODY IGNORES PHYSICAL TURNS - PRESS A TO REACH IT",
			VR_MENU_WIDTH/2, 668, 2, 255, 205, 90);
	else if(!gNativeSettingsPage && total > visibleWindow){
		char pageBuf[32];
		snprintf(pageBuf, sizeof(pageBuf), "PAGE %d / %d",
			(first / visibleWindow) + 1,
			(total + visibleWindow - 1) / visibleWindow);
		DrawVrMenuText(pageBuf, VR_MENU_WIDTH/2, 668, 2, 255, 205, 90);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHeadCalibrationPage(void)
{
	using namespace QuestHeadCalibration;
	EnsureXboxHeadFitLoaded();
	BeginFullVrMenuPage("XBOX HEAD / BODY FIT","LIVE ADJUSTMENTS - CENTIMETRES AND DEGREES");
	char rows[COUNT][112];
	snprintf(rows[FORWARD],sizeof(rows[0]),"CAMERA FORWARD  < %+d CM >",gXboxHeadFit.value[FORWARD]);
	snprintf(rows[HEIGHT],sizeof(rows[0]),"CAMERA HEIGHT  < %+d CM >",gXboxHeadFit.value[HEIGHT]);
	snprintf(rows[SIDE],sizeof(rows[0]),"CAMERA RIGHT  < %+d CM >",gXboxHeadFit.value[SIDE]);
	snprintf(rows[BODY_YAW],sizeof(rows[0]),"BODY YAW  < %+d DEG >",gXboxHeadFit.value[BODY_YAW]);
	snprintf(rows[LOCK],sizeof(rows[0]),"KNOCKDOWN MOVEMENT  < %s >",gXboxHeadFit.value[LOCK] ? "HEAD LOCKED" : "ROOMSCALE");
	snprintf(rows[BONE_VIEW],sizeof(rows[0]),"KNOCKDOWN VIEW  < %s >",gXboxHeadFit.value[BONE_VIEW] ? "HEAD BONE" : "LEVEL");
	strcpy(rows[SAVE],"SAVE AS MY DEFAULT"); strcpy(rows[RESTORE],"RESTORE MY DEFAULT");
	strcpy(rows[FACTORY],"RESET FACTORY FIT"); strcpy(rows[RECENTER],"RECENTER VIEW");
	strcpy(rows[BACK],"BACK TO LOCOMOTION");
	for(int row=0;row<COUNT;++row)
		DrawFullVrMenuRow(rows[row],150+row*42,3,row==gVrHeadCalibrationSelection);
	DrawVrMenuText(gXboxHeadFitNotice[0] ? gXboxHeadFitNotice :
		(ModelSets::IsModernActive() ? "XBOX FIT ACTIVE - ADJUSTMENTS ARE SAVED AUTOMATICALLY" : "SELECT ORIGINAL XBOX ASSETS TO PREVIEW THIS FIT"),
		VR_MENU_WIDTH/2,668,2,255,205,90);
	DrawVrMenuText("LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2,718,2,210,190,145);
}

static void
DrawQuestControlsPage(void)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
	const bool editable = gVrProfileStore.CanEditActiveProfile(ctrl);

	BeginFullVrMenuPage("CONTROLS",
		profile.isDefault ?
			"DEFAULT PROFILE IS LOCKED - STICKS, GRIP AND HAPTICS STAY EDITABLE" :
			"REMAP BUTTONS, STICKS, GRIP MODES AND HAPTICS");

	std::vector<VrControlsRow> rows;
	BuildVrControlsRows(rows);

	const int total = static_cast<int>(rows.size());
	const int visibleWindow = 12;
	const int first = gNativeSettingsPage ? 0 : (gVrControlsSelection / visibleWindow) * visibleWindow;
	const int last = gNativeSettingsPage ? total : Min(total, first + visibleWindow);

	char ctrlLabel[64];
	FormatControllerSelectorLabel(ctrlLabel, sizeof(ctrlLabel));

	for(int idx = first; idx < last; ++idx){
		const VrControlsRow row = rows[idx];
		char line[112];
		bool available = true;
		switch(row.kind){
		case VR_CTRL_ROW_CONTROLLER:
			snprintf(line, sizeof(line), "CONTROLLER  < %s >", ctrlLabel);
			break;
		case VR_CTRL_ROW_PROFILE:
			if(profile.isDefault)
				snprintf(line, sizeof(line), "PROFILE  < DEFAULT (LOCKED) >");
			else
				snprintf(line, sizeof(line), "PROFILE  < %s >", profile.name.c_str());
			break;
		case VR_CTRL_ROW_DIAGRAM:
			strcpy(line, "CONTROLLER DIAGRAM  < VIEW >");
			break;
		case VR_CTRL_ROW_NEW_PROFILE:
			available = gVrProfileStore.CanCreateProfile(ctrl);
			snprintf(line, sizeof(line), "NEW PROFILE (COPY DEFAULT)  < %s >",
			         available ? "CREATE" : "FULL");
			break;
		case VR_CTRL_ROW_DELETE_PROFILE:
			available = gVrProfileStore.CanDeleteActiveProfile(ctrl);
			if(!available)
				strcpy(line, "DELETE PROFILE");
			else if(gVrControlsDeleteArmed)
				strcpy(line, "DELETE PROFILE  < CONFIRM? >");
			else
				strcpy(line, "DELETE PROFILE");
			break;
		case VR_CTRL_ROW_BINDING:
			available = editable;
			snprintf(line, sizeof(line), "%s  < %s >",
			         VrPadSourceName(row.source),
			         VrPadTargetName(profile.bindings[row.source]));
			break;
		case VR_CTRL_ROW_LOOK_BEHIND:
			available = editable;
			snprintf(line, sizeof(line), "R3 LOOKS BEHIND  < %s >",
			         profile.stickLookBehind ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_CROUCH:
			available = editable;
			snprintf(line, sizeof(line), "L3 CROUCHES  < %s >",
			         profile.stickCrouch ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_GRIP_FORCE_GATE:
			available = editable;
			snprintf(line, sizeof(line), "INDEX GRIP FORCE GATE  < %s >",
			         profile.gripForceGate ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_GRIP_THRESHOLD:
			available = editable && profile.gripForceGate;
			snprintf(line, sizeof(line), "GRIP FORCE THRESHOLD  < %d%% >",
			         profile.gripThresholdPercent);
			break;
		case VR_CTRL_ROW_SOUTHPAW:
			snprintf(line, sizeof(line), "SOUTHPAW (SWAP STICKS)  < %s >",
			         gSouthpawMode ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_STICK_DEADZONE:
			snprintf(line, sizeof(line), "STICK DEADZONE  < %d%% >",
			         gStickDeadzonePercent);
			break;
		case VR_CTRL_ROW_STICK_CURVE:
			snprintf(line, sizeof(line), "STICK RESPONSE CURVE  < %.2f%s >",
			         gStickResponseCurvePercent * 0.01f,
			         gStickResponseCurvePercent == 100 ? " LINEAR" : " EXPO");
			break;
		case VR_CTRL_ROW_HAPTIC_STRENGTH:
			snprintf(line, sizeof(line), "HAPTIC STRENGTH  < %d%% >",
			         gHapticStrengthPercent);
			break;
		case VR_CTRL_ROW_DRIVING_GRIP_TOGGLE:
			snprintf(line, sizeof(line), "STEERING WHEEL GRIP  < %s >",
			         gDrivingGripToggle ? "TOGGLE" : "HOLD");
			break;
		case VR_CTRL_ROW_FOREGRIP_TOGGLE:
			snprintf(line, sizeof(line), "TWO-HAND FOREGRIP  < %s >",
			         gForegripToggle ? "TOGGLE" : "HOLD");
			break;
		case VR_CTRL_ROW_VEHICLE_REMAPPING:
			snprintf(line, sizeof(line), "VEHICLE BUTTON REMAP  < %s >",
			         gVehicleRemapping ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_BACK:
		default:
			strcpy(line, "BACK TO SETTINGS");
			break;
		}
		DrawFullVrMenuRow(line, 162 + (idx - first) * 42, 2,
		                  idx == gVrControlsSelection, available);
	}
	if(!gNativeSettingsPage && total > visibleWindow){
		char pageBuf[32];
		snprintf(pageBuf, sizeof(pageBuf), "PAGE %d / %d",
		         (first / visibleWindow) + 1,
		         (total + visibleWindow - 1) / visibleWindow);
		DrawVrMenuText(pageBuf, VR_MENU_WIDTH/2, 676, 2, 255, 205, 90);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestControllerDiagramPage(void)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
	const bool isDetected = gVrProfileStore.IsDetectedControllerKnown() &&
	                        ctrl == gVrProfileStore.DetectedController();

	BeginFullVrMenuPage("CONTROLLER DIAGRAM",
		"LIVE BUTTON MAP FOR ACTIVE PROFILE");

#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
	if(gNativeSettingsPage){
		gNativeSettingsPage->controllerDiagram = true;
		gNativeSettingsPage->diagramController = static_cast<int>(ctrl);
		gNativeSettingsPage->diagramLegendMode = gVrDiagramLegendMode;
		gNativeSettingsPage->diagramDetected = isDetected;
		gNativeSettingsPage->diagramProfile = profile;
		return;
	}
#endif
	VrControllerDiagram::RenderRequest req;
	req.controller = ctrl;
	req.profile = profile;
	req.legendMode = VrControllerDiagram::ClampLegendMode(gVrDiagramLegendMode);
	req.isDetectedController = isDetected;
	req.showHeader = true;
	VrControllerDiagram::Render(
		gVrMenuPixels, VR_MENU_WIDTH, VR_MENU_HEIGHT,
		44, 134, VR_MENU_WIDTH - 88, 548,
		req, VrControllerDiagram::MakeVrOverlayPalette());
	DrawVrMenuText(
		"L2 / R2 CONTROLLER   A ON-FOOT / VEHICLE   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestWeaponCalibrationPage(void)
{
	using namespace VrWeaponCalibrationMenu;
	const int weaponType = OculusVR::GetQuestCalibrationWeaponType(gVrCalibrationHand);
	char weaponName[48], heading[128];
	CopyMenuText(weaponName, ARRAY_SIZE(weaponName), GetVrWeaponName(weaponType));
	static const char *groups[GROUP_COUNT] = {
		"AIM OFFSET", "AIM LOCAL ROTATION", "WEAPON OFFSET", "WEAPON LOCAL ROTATION",
		"SUPPORT GRIP OFFSET", "SUPPORT GRIP ROTATION"
	};
	snprintf(heading, sizeof(heading), "CALIBRATION - %s - %s",
		weaponName, gVrCalibrationHand == 0 ? "LEFT" : "RIGHT");
	char subtitle[112];
	snprintf(subtitle, sizeof(subtitle), "%s - EDITS AUTO-SAVE",
		gVrCalibrationGroup < 0 ? "PER-WEAPON / PER-HAND DEFAULTS" : groups[gVrCalibrationGroup]);
	BeginFullVrMenuPage(heading, subtitle);
	for(int rowIndex = 0; rowIndex < Count(gVrCalibrationGroup); ++rowIndex){
		char row[112];
		const int item = ValueItem(gVrCalibrationGroup, rowIndex);
		if(rowIndex == HAND)
			snprintf(row, sizeof(row), "EDIT HAND  < %s >", gVrCalibrationHand == 0 ? "LEFT" : "RIGHT");
		else if(rowIndex == STEP)
			snprintf(row, sizeof(row), "STEP  < %s >", gVrCalibrationTurbo ? "TURBO 10.0" : "NORMAL 0.5");
		else if(item >= 0)
			snprintf(row, sizeof(row), "%s %c  < %+.1f %s >", groups[gVrCalibrationGroup],
				'X'+rowIndex-2, (float)OculusVR::GetQuestCalibrationValue(gVrCalibrationHand, weaponType, item)/2.0f,
				IsRotation(item) ? "DEG" : "CM");
		else if(gVrCalibrationGroup >= 0)
			strcpy(row, "BACK TO WEAPON CALIBRATION");
		else if(rowIndex >= AIM_OFFSET && rowIndex <= SUPPORT_ROTATION)
			snprintf(row, sizeof(row), "%s  < OPEN >", groups[rowIndex-AIM_OFFSET]);
		else if(rowIndex == STYLE)
			snprintf(row, sizeof(row), "SUPPORT GRIP STYLE  < %s >",
				OculusVR::GetQuestCalibrationValue(gVrCalibrationHand, weaponType, 18) == 1 ? "FROM BELOW" : "MAGAZINE");
		else if(rowIndex == LASER){
			const int laser = OculusVR::GetQuestWeaponLaserOverride(weaponType);
			snprintf(row, sizeof(row), "LASER SIGHT  < %s >", laser < 0 ? "FOLLOW WEAPONS PAGE" : laser ? "ON" : "OFF");
		}else if(rowIndex == DUAL_WIELD){
			snprintf(row, sizeof(row), "DUAL WIELD  < %s >",
				OculusVR::IsQuestDualWieldEligible(weaponType) ?
					(OculusVR::IsQuestDualWieldEnabled(weaponType) ? "ON" : "OFF") : "UNAVAILABLE");
		}else if(rowIndex == SAVE_DEFAULT) strcpy(row, "SAVE AS DEFAULT");
		else if(rowIndex == RESTORE_DEFAULT) strcpy(row, "RESTORE DEFAULT");
		else if(rowIndex == COPY_HAND)
			snprintf(row, sizeof(row), "COPY VALUES TO %s HAND", gVrCalibrationHand == 0 ? "RIGHT" : "LEFT");
		else if(rowIndex == FACTORY_DEFAULT) strcpy(row, "RESTORE FACTORY VALUES");
		else strcpy(row, "BACK TO WEAPONS");
		DrawFullVrMenuRow(row, 182+rowIndex*31, 2, rowIndex == gVrCalibrationSelection);
	}
	DrawVrMenuText(gVrCalibrationNotice, VR_MENU_WIDTH/2, 672, 2, 180, 220, 145);
	DrawVrMenuText("LEFT STICK SELECT  L2 MINUS  R2 / A PLUS  Y STEP  B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHolsterPage(void)
{
	BeginFullVrMenuPage("HOLSTER LOADOUT",
		"SEVEN BODY POINTS - CENTER SELECTS GRENADE OR MOLOTOV");
	const int points = OculusVR::GetQuestHolsterPointCount();
	for(int item = 0; item <= points+2; item++){
		char row[128];
		if(item < points){
			const int slot =
				OculusVR::GetQuestHolsterPointSlot(item);
			const char *slotName = OculusVR::GetVrHolsterSlotName(slot);
			snprintf(row, sizeof(row), "%s  %c %s %c",
				OculusVR::GetQuestHolsterPointName(item),
				'<', slotName, '>');
		}else if(item == points)
			snprintf(row, sizeof(row), "FRONT GRAB DISTANCE  < %s >",
				OculusVR::GetQuestHolsterGrabDistanceName());
		else if(item == points+1)
			snprintf(row, sizeof(row), "HOLSTERED WEAPONS  < %s >",
				OculusVR::AreQuestHolsteredWeaponsVisible() ? "SHOW" : "HIDE");
		else
			strcpy(row, "BACK TO SETTINGS");
		DrawFullVrMenuRow(row, 180+item*48, 3,
			item == gVrHolsterSelection);
	}
	DrawVrMenuText(
		"HIDDEN WEAPONS CAN STILL BE GRABBED AT THEIR BODY POINTS",
		VR_MENU_WIDTH/2, 650, 2, 255, 222, 145);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestCheatPage(void)
{
	if(gVrCheatCategory < 0){
		BeginFullVrMenuPage("CHEATS", "CHOOSE A CATEGORY");
		for(int item = 0; item < VrCheatMenu::CATEGORY_COUNT+2; ++item){
			char row[96];
			if(item < VrCheatMenu::CATEGORY_COUNT)
				snprintf(row, sizeof(row), "%s  < OPEN >",
					VrCheatMenu::CategoryName(item));
			else
				snprintf(row, sizeof(row), "%s",
					item == VrCheatMenu::CATEGORY_COUNT ?
					"MISSION SELECTOR  < OPEN >" : "BACK TO SETTINGS");
			DrawFullVrMenuRow(row, 166+item*49, 2,
				item == gVrCheatCategorySelection);
		}
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK UP/DOWN SELECT   A ACTIVATE/OPEN   B BACK TO SETTINGS",
			VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
		return;
	}
	if(gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR){
		BeginFullVrMenuPage("CHEATS / VEHICLE SPAWN");
		char spawnToggle[64];
		snprintf(spawnToggle, sizeof(spawnToggle), "SPAWN INSIDE VEHICLE - %s",
			gVrSpawnInsideVehicle ? "ON" : "OFF");
		DrawFullVrMenuRow(spawnToggle, 158, 2,
			gVrCheatSelection == 0, true, !gVrSpawnInsideVehicle, gVrSpawnInsideVehicle);
		const int vehicles = SpawnVehiclePageSize();
		for(int row = 0; row < vehicles; ++row){
			const char *name = GetVrVehicleModelName(GetVrSpawnVehicleModel(gVrSpawnVehiclePage*VR_SPAWN_VEHICLES_PER_PAGE+row));
			DrawFullVrMenuRow(name, 195+row*37, 2, gVrCheatSelection == row+1);
		}
		char page[48];
		snprintf(page, sizeof(page), "PAGE %d OF %d", gVrSpawnVehiclePage+1, SpawnVehiclePageCount());
		DrawVrMenuText(page, VR_MENU_WIDTH/2, 680, 2, 240, 178, 48);
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK SELECT   LEFT/RIGHT PAGE   A SPAWN/TOGGLE   B BACK",
			VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
		return;
	}
	char heading[96];
	snprintf(heading, sizeof(heading), "CHEATS / %s",
		VrCheatMenu::CategoryName(gVrCheatCategory));
	BeginFullVrMenuPage(heading,
		gVrCheatCategory == VrCheatMenu::GENERAL ? "FLIGHT: STICK MOVE / A UP / B DOWN / R2 BOOST" : nullptr);
	const int cheatCount = VrCheatMenu::Count(gVrCheatCategory,
		GetVrCheatCount());
	const int count = gVrCheatCategory == VrCheatMenu::WEAPONS ?
		1+VrCheatWeapons::Count() : cheatCount;
	const int first = count > 0 ?
		(gVrCheatSelection/VR_CHEAT_ITEMS_PER_PAGE)*
			VR_CHEAT_ITEMS_PER_PAGE : 0;
	for(int row = 0;
	    row < VR_CHEAT_ITEMS_PER_PAGE && first+row < count;
	    row++){
		const int item = first+row;
		const int source = VrCheatMenu::SourceIndex(gVrCheatCategory,
			item, GetVrCheatCount());
		const char *name = gVrCheatCategory == VrCheatMenu::WEAPONS ?
			(item == 0 ? "GIVE ALL WEAPONS" : VrCheatWeapons::kWeapons[item-1].name) :
			GetVrCheatName(source);
		bool toggleEnabled = false;
		const bool isToggle = source >= 0 &&
			GetVrCheatToggleState(source, &toggleEnabled);
		char label[128];
		int nameLength = (int)strlen(name);
		// Older backend names already carry a state suffix. Render it once,
		// using the live toggle state for both old and new cheats.
		if(isToggle){
			if(nameLength >= 5 && strcmp(name+nameLength-5, " - ON") == 0)
				nameLength -= 5;
			else if(nameLength >= 6 && strcmp(name+nameLength-6, " - OFF") == 0)
				nameLength -= 6;
		}
		snprintf(label, sizeof(label), isToggle ? "%.*s - %s" : "%.*s",
			nameLength, name, toggleEnabled ? "ON" : "OFF");
		DrawFullVrMenuRow(label, (gVrCheatCategory == VrCheatMenu::GENERAL ? 178 : 158)+row*37, 2,
			item == gVrCheatSelection, true,
			isToggle && !toggleEnabled, isToggle && toggleEnabled);
	}
	char page[48];
	const int pageCount = Max(1,
		(count+VR_CHEAT_ITEMS_PER_PAGE-1)/VR_CHEAT_ITEMS_PER_PAGE);
	snprintf(page, sizeof(page), "PAGE %d OF %d",
		first/VR_CHEAT_ITEMS_PER_PAGE+1, pageCount);
	DrawVrMenuText(page, VR_MENU_WIDTH/2, 680, 2,
		240, 178, 48);
	DrawVrMenuText(
		gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK UP/DOWN SELECT   LEFT/RIGHT MODEL   A ACTIVATE   B BACK",
		VR_MENU_WIDTH/2, 718, 2,
		gVrCheatStatusFrames > 0 ? 255 : 210,
		gVrCheatStatusFrames > 0 ? 220 : 190,
		gVrCheatStatusFrames > 0 ? 80 : 145);
}

static void
DrawQuestMissionPage(void)
{
	if(gVrMissionCategory < 0){
		BeginFullVrMenuPage("CHEATS / MISSIONS",
			"STARTS IN THE CURRENT SAVE STATE");
		const int count = GetVrMissionCategoryCount();
		for(int item = 0; item < count; item++){
			char row[112];
			snprintf(row, sizeof(row), "%s  < OPEN >",
				GetVrMissionCategoryName(item));
			DrawFullVrMenuRow(row, 195+item*85, 3,
				item == gVrMissionCategorySelection);
		}
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"UP/DOWN SELECT   A OPEN   B BACK TO CHEATS",
			VR_MENU_WIDTH/2, 718, 2,
			gVrCheatStatusFrames > 0 ? 255 : 210,
			gVrCheatStatusFrames > 0 ? 220 : 190,
			gVrCheatStatusFrames > 0 ? 80 : 145);
		return;
	}

	BeginFullVrMenuPage("CHEATS / MISSIONS", GetVrMissionCategoryName(gVrMissionCategory));
	const int count = GetVrMissionCount(gVrMissionCategory);
	const int first = (gVrMissionSelection/VR_CHEAT_ITEMS_PER_PAGE)*
		VR_CHEAT_ITEMS_PER_PAGE;
	for(int row = 0; row < VR_CHEAT_ITEMS_PER_PAGE && first+row < count;
	    row++){
		const int item = first+row;
		DrawFullVrMenuRow(GetVrMissionName(gVrMissionCategory, item),
			180+row*34, 2, item == gVrMissionSelection);
	}
	char page[48];
	const int pageCount = Max(1,
		(count+VR_CHEAT_ITEMS_PER_PAGE-1)/VR_CHEAT_ITEMS_PER_PAGE);
	snprintf(page, sizeof(page), "PAGE %d OF %d",
		first/VR_CHEAT_ITEMS_PER_PAGE+1, pageCount);
	DrawVrMenuText(page, VR_MENU_WIDTH/2, 650, 2, 240, 178, 48);
	DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
		"A STARTS THE MISSION   B RETURNS TO CATEGORIES",
		VR_MENU_WIDTH/2, 718, 2,
		gVrCheatStatusFrames > 0 ? 255 : 210,
		gVrCheatStatusFrames > 0 ? 220 : 190,
		gVrCheatStatusFrames > 0 ? 80 : 145);
}

static void
DrawQuestAboutPage(void)
{
	BeginFullVrMenuPage(gVrWelcomeFirstRun ?
		"WELCOME TO LIBERTY CITY VR" : "ABOUT LIBERTY CITY VR",
		"VERSION " LIBERTYVR_VERSION_TEXT " " LIBERTYVR_RELEASE_STAGE " - NOT FOR SALE");
	ReleaseUpdateCheck::Snapshot updateSnapshot;
	ReleaseUpdateCheck::GetSnapshot(updateSnapshot);
	std::string updateBanner;
	if(updateSnapshot.updateAvailable && !updateSnapshot.latestVersion.empty()){
		updateBanner = "NEW RELEASE AVAILABLE: V" + updateSnapshot.latestVersion +
			" (INSTALLED: V" LIBERTYVR_VERSION_TEXT ")";
	}
	static const char *lines[] = {
		"OPEN THE VR MENU: HOLD BOTH GRIPS + MENU",
		"CHEATS: VR MENU OR BOTH GRIPS + B",
		"CHOOSE IMMERSIVE DRIVING IN VEHICLE SETTINGS",
		"CALIBRATE WEAPONS IF A MODEL OR GRIP IS MISALIGNED",
		"ASSET SOURCE SELECTS VISUALS AND AUDIO TOGETHER",
		"CLASSIC VEGETATION IS RECOMMENDED FOR QUEST PERFORMANCE",
		"MODERN VEHICLES + HIGH TRAFFIC CAN HEAVILY LOAD THE GPU",
		"AUTHORED CULLING HELPS PERFORMANCE BUT MAY SHOW RARE ARTIFACTS",
		"IF EYES DISAGREE: GRAPHICS > OCCLUSION > STEREO SAFE OR OFF",
		"PHYSICS DIRECTOR V2 IS EXPERIMENTAL",
		"IF TRAFFIC MISBEHAVES: TRAFFIC > PHYSICS DIRECTOR > ORIGINAL",
		"THE FULL CAMPAIGN IS PLAYABLE, BUT THE MOD IS STILL IN DEVELOPMENT",
		"DISCUSSION: FLAT2VR DISCORD",
		"discord.com/channels/747967102895390741/1574137259706548284",
		"PRESS ANY BUTTON TO CLOSE"
	};
	const bool hasUpdate = !updateBanner.empty();
	const int rowPitch = hasUpdate ? 29 : 32;
	int y = 170;
	if(hasUpdate){
		DrawVrMenuText(updateBanner.c_str(), VR_MENU_WIDTH/2, y, 2, 145, 235, 145);
		y += rowPitch;
		DrawVrMenuText(ReleaseUpdateCheck::kDisplayReleaseUrl, VR_MENU_WIDTH/2, y, 2, 145, 235, 145);
		y += rowPitch;
	}
	for(int index = 0; index < (int)ARRAY_SIZE(lines); index++){
		const bool warning = index >= 6 && index <= 10;
		const bool close = index == (int)ARRAY_SIZE(lines)-1;
		DrawVrMenuText(lines[index], VR_MENU_WIDTH/2, y + index * rowPitch,
			2, close ? 255 : (warning ? 255 : 240),
			close ? 205 : (warning ? 145 : 178),
			close ? 80 : (warning ? 70 : 48));
	}
}

const char *
SpawnDenyReasonName(int reason)
{
	static const char *const names[16] = {
		"MODEL", "COORS", "DICE", "COLLIDE", "CLOSE", "LANES",
		"NOWHERE", "GROUND", "FAR", "VIEW", "APPROACH", "COPS",
		"OK", "CELL", "POOL", "DEMAND"
	};
	return reason >= 0 && reason < 16 ? names[reason] : "NONE";
}

void
DrawCutsceneCameraAnchorCalibrationPage(void)
{
	// This is a head-locked translucent status card, not a full-screen menu:
	// keep the cutscene visible so the player can judge the anchor live.
	FillVrMenuRect(0, 0, VR_MENU_WIDTH, VR_MENU_HEIGHT, 0, 0, 0, 0);
	FillVrMenuRect(120, 28, VR_MENU_WIDTH-120, 258,
		50, 49, 65, 220);
	FillVrMenuRect(120, 28, VR_MENU_WIDTH-120, 34,
		240, 178, 48, 235);
	DrawVrMenuText("CUTSCENE CAMERA ANCHOR", VR_MENU_WIDTH/2, 48, 3,
		240, 178, 48);
	char modelName[48];
	float sideCm = 0.0f, forwardCm = 0.0f, heightCm = 0.0f;
	int modelIndex = -1;
	androidgame::VrGetCutsceneCameraAnchorCalibrationStatus(modelName,
		sizeof(modelName), &sideCm, &forwardCm, &heightCm, &modelIndex);
	char line[160];
	snprintf(line, sizeof(line), "MODEL %s  INDEX %d", modelName,
		modelIndex);
	DrawVrMenuText(line, VR_MENU_WIDTH/2, 88, 2, 240, 178, 48);
	snprintf(line, sizeof(line), "SIDE %+05.1f CM  FORWARD %+05.1f CM  HEIGHT %+05.1f CM",
		sideCm, forwardCm, heightCm);
	DrawVrMenuText(line, VR_MENU_WIDTH/2, 120, 2, 240, 178, 48);
	DrawVrMenuText("LEFT STICK X SIDE  LEFT STICK Y HEIGHT",
		VR_MENU_WIDTH/2, 158, 2, 210, 190, 145);
	DrawVrMenuText("RIGHT STICK Y FORWARD BACK",
		VR_MENU_WIDTH/2, 186, 2, 210, 190, 145);
	DrawVrMenuText("A SAVE AND EXIT   B OR L3+R3 CANCEL",
		VR_MENU_WIDTH/2, 216, 2, 255, 222, 145);
}

void
DrawCutsceneCameraAnchorNotice(void)
{
	FillVrMenuRect(0, 0, VR_MENU_WIDTH, VR_MENU_HEIGHT, 0, 0, 0, 0);
	FillVrMenuRect(180, 48, VR_MENU_WIDTH-180, 136,
		50, 49, 65, 220);
	DrawVrMenuText(gCutsceneAnchorNotice, VR_MENU_WIDTH/2, 82, 3,
		255, 222, 145);
}

// Fills the same 1024x768 menu surface as desktop. Compact diagnostics use
// 512x64 for minimal FPS/frame time, 512x128 for the legacy FPS line,
// and 512x482 for the full profiler.
const unsigned char *
VrSimulationRecordingPixels(void)
{
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) return nil;
	char text[80];
	const bool recording = SimulationReplayRecordingText(text,sizeof(text));
	const bool playback = !recording && !gVrMenuVisible &&
		QuestProfilerGetDisplayMode() == 2 && SimulationReplayPlaybackText(text,sizeof(text));
	if(!recording && !playback) return nil;
	// Reuse the bitmap font, then retain a separate strip before the profiler
	// paints its own surface. Recording is independent of profiling; playback
	// adds one line below the minimal profiler through the same stereo-safe strip.
	static uint8 pixels[VR_DEBUG_WIDTH*64*4];
	for(int i=0;i<VR_DEBUG_WIDTH*64;++i){
		gDebugPixels[i*4+0]=5;gDebugPixels[i*4+1]=4;
		gDebugPixels[i*4+2]=12;gDebugPixels[i*4+3]=225;
	}
	if(recording){
		DrawDebugText("RECORDING",VR_DEBUG_WIDTH/2,8,3,255,170,80);
		DrawDebugText(text,VR_DEBUG_WIDTH/2,36,3,255,230,145);
	}else{
		DrawDebugText(text,VR_DEBUG_WIDTH/2,22,3,255,230,145);
	}
	memcpy(pixels,gDebugPixels,sizeof(pixels));
	return pixels;
}

void
DrawSharedSettingsPage()
{
		switch(gVrMenuPage){
		case VR_MENU_PAGE_AUDIO:
			DrawQuestGameSettingsPage(true);
			break;
		case VR_MENU_PAGE_LANGUAGE:
			DrawQuestGameSettingsPage(false);
			break;
		case VR_MENU_PAGE_OPTIMIZATIONS:
			DrawQuestOptimizationsPage();
			break;
		case VR_MENU_PAGE_VISUALIZATION:
			DrawQuestVisualizationPage();
			break;
		case VR_MENU_PAGE_GRAPHICS:
			DrawQuestGraphicsPage();
			break;
		case VR_MENU_PAGE_LIGHTING:
			DrawQuestLightingPage();
			break;
		case VR_MENU_PAGE_WATER:
			DrawQuestWaterPage();
			break;
		case VR_MENU_PAGE_WEAPONS:
			DrawQuestWeaponsPage();
			break;
		case VR_MENU_PAGE_HUD:
			DrawQuestHudPage();
			break;
		case VR_MENU_PAGE_HUD_NOTIFICATIONS:
			DrawQuestHudNotificationsPage();
			break;
		case VR_MENU_PAGE_WRIST_RADAR:
			DrawQuestWristRadarPage();
			break;
		case VR_MENU_PAGE_TRAFFIC:
			DrawQuestTrafficPage();
			break;
		case VR_MENU_PAGE_RAGDOLL:
			DrawQuestRagdollPage();
			break;
		case VR_MENU_PAGE_DEFORMATION:
			DrawQuestDeformationPage();
			break;
		case VR_MENU_PAGE_MODEL_ASSETS:
			DrawQuestModelAssetsPage();
			break;
		case VR_MENU_PAGE_TRI_PACK:
			DrawQuestTriPackPage();
			break;
		case VR_MENU_PAGE_MIRRORS:
			DrawQuestMirrorsPage();
			break;
		case VR_MENU_PAGE_SPEEDOMETER:
			DrawQuestSpeedometerPage();
			break;
		case VR_MENU_PAGE_RADIO:
			DrawQuestRadioPage();
			break;
		case VR_MENU_PAGE_PDA:
			DrawQuestPdaPage();
			break;
		case VR_MENU_PAGE_VEHICLE:
			DrawQuestVehiclePage();
			break;
		case VR_MENU_PAGE_VEHICLE_CALIBRATION:
			DrawQuestVehicleCalibrationPage();
			break;
		case VR_MENU_PAGE_LOCOMOTION:
			DrawQuestLocomotionPage();
			break;
		case VR_MENU_PAGE_HEAD_CALIBRATION:
			DrawQuestHeadCalibrationPage();
			break;
		case VR_MENU_PAGE_CONTROLS:
			DrawQuestControlsPage();
			break;
		case VR_MENU_PAGE_CONTROLLER_DIAGRAM:
			DrawQuestControllerDiagramPage();
			break;
		case VR_MENU_PAGE_CALIBRATION:
			DrawQuestWeaponCalibrationPage();
			break;
		case VR_MENU_PAGE_HOLSTERS:
			DrawQuestHolsterPage();
			break;
		case VR_MENU_PAGE_CHEATS:
			DrawQuestCheatPage();
			break;
		case VR_MENU_PAGE_MISSIONS:
			DrawQuestMissionPage();
			break;
		case VR_MENU_PAGE_ABOUT:
			DrawQuestAboutPage();
			break;
		case VR_MENU_PAGE_SIMULATION:
			DrawQuestSimulationPage();
			break;
		default:
			DrawQuestSettingsPage();
			break;
		}
}


} // namespace androidgame
